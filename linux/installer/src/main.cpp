// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// Xyldara Installer 0.1.0 preview: installs XYLDARA OS from the running live
// image to a whole disk. It erases the selected disk and writes:
//   - a GPT with a 512 MiB EFI system partition (FAT32, XYLDARA_ESP) and an
//     ext4 root partition (xyldara-root) that takes the rest of the disk,
//   - the live root filesystem copy (hostname xyldara, new machine-id, fstab,
//     mkinitcpio archiso hook config removed),
//   - a real user account with the chosen user name and password (uid 1000,
//     groups wheel,seat,audio,video,input,render, sudo through wheel), the
//     preview account xyldara removed, the root password locked, and
//     /etc/sudoers.d/10-xyldara-wheel,
//   - a new initramfs generated inside the target with mkinitcpio,
//   - systemd-boot on the ESP with the kernel, the initramfs, and one entry
//     that boots the ext4 root by UUID,
//   - the install manifest /etc/xyldara/install.json (no password is written
//     to the manifest or the report).
// Safety: the install command needs root, a whole disk of at least 8 GiB,
// --confirm-erase equal to --disk, and a valid user name and password.
// Mounted disks, the live boot medium, read-only disks, and virtual/loop/ROM
// devices are never eligible targets.
//
// CLI: xyldara-installer version | help | info [--json] | disks [--json] |
//      plan [--disk DEV] [--json] |
//      install --disk DEV --confirm-erase DEV --user NAME --password PASS [--json]
// GUI: xyldara-installer (no arguments) opens the Qt Quick "Xyldara Installer"
//      window. Results and errors are printed as XYLDARA_INSTALLER_* markers.
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QObject>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlError>
#include <QRegularExpression>
#include <QStringList>
#include <QSysInfo>
#include <QThread>
#include <QUrl>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

namespace {

const char *kVersion = "0.1.0";
const char *kProduct = "Xyldara Installer";
const char *kQmlDefault = "/usr/share/xyldara/installer";
const char *kLiveRootfs = "/run/archiso/airootfs";
const char *kWorkDir = "/run/xyldara-installer/target";
const char *kReportPath = "/run/xyldara/installer-report.json";
const char *kInstalledHostname = "xyldara";
const char *kInstalledTitle = "XYLDARA OS 1.0.2 (installed)";
const char *kBootloader = "systemd-boot";
const quint64 kMinDiskBytes = 8ULL * 1024ULL * 1024ULL * 1024ULL;
const qint64 kEspSectors = 1048576; // 512 MiB in 512-byte sectors
const quint64 kEspBytes = 512ULL * 1024ULL * 1024ULL;
const quint64 kReservedBytes = 513ULL * 1024ULL * 1024ULL; // 1 MiB GPT start + 512 MiB ESP

enum ExitCode {
    Ok = 0,
    Usage = 2,
    OpFailed = 3,
};

using Clock = std::chrono::steady_clock;

double elapsedMs(Clock::time_point start, Clock::time_point end)
{
    return std::chrono::duration<double, std::milli>(end - start).count();
}

QString fmt1(double value)
{
    return QString::number(value, 'f', 1);
}

double bytesToGiB(quint64 bytes)
{
    return static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0);
}

void printOut(const QString &line)
{
    fprintf(stdout, "%s\n", line.toUtf8().constData());
    fflush(stdout);
}

void printErr(const QString &message)
{
    fprintf(stderr, "xyldara-installer: %s\n", message.toUtf8().constData());
    fflush(stderr);
}

QString cleanText(QString value)
{
    value.replace(QLatin1Char('"'), QLatin1Char('\''));
    value.replace(QLatin1Char('\n'), QLatin1Char(' '));
    value.replace(QLatin1Char('\r'), QLatin1Char(' '));
    if (value.size() > 200)
        value = value.left(200);
    return value.simplified();
}

QString readText(const QString &path, int maxBytes = 65536)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    return QString::fromUtf8(file.read(maxBytes));
}

QString readTrim(const QString &path)
{
    return readText(path).trimmed();
}

bool writeFile(const QString &path, const QByteArray &data, mode_t mode = 0644)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    const bool ok = file.write(data) == data.size();
    file.close();
    if (ok)
        ::chmod(path.toUtf8().constData(), mode);
    return ok;
}

bool copyFileOverwrite(const QString &src, const QString &dst)
{
    if (!QFileInfo::exists(src))
        return false;
    if (QFileInfo::exists(dst))
        QFile::remove(dst);
    return QFile::copy(src, dst);
}

QString compactJson(const QJsonObject &o)
{
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

QString indentedJson(const QJsonObject &o)
{
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Indented)).trimmed();
}

struct ProcResult {
    bool finished = false;
    bool timedOut = false;
    int exitCode = -1;
    QString out;
    QString err;

    bool ok() const { return finished && !timedOut && exitCode == 0; }
};

ProcResult runProc(const QString &program, const QStringList &args,
                   int timeoutMs = 120000, const QByteArray &stdinData = QByteArray())
{
    ProcResult r;
    QProcess p;
    p.setProgram(program);
    p.setArguments(args);
    p.setProcessChannelMode(QProcess::SeparateChannels);
    p.start();
    if (!p.waitForStarted(5000)) {
        r.err = QStringLiteral("could not start %1").arg(program);
        return r;
    }
    if (!stdinData.isEmpty() || true) {
        if (!stdinData.isEmpty())
            p.write(stdinData);
        p.closeWriteChannel();
    }
    if (!p.waitForFinished(timeoutMs)) {
        r.timedOut = true;
        p.kill();
        p.waitForFinished(2000);
    } else {
        r.finished = true;
        r.exitCode = p.exitCode();
    }
    r.out = QString::fromUtf8(p.readAllStandardOutput());
    r.err = QString::fromUtf8(p.readAllStandardError());
    return r;
}

QString procErrorLine(const ProcResult &r, const QString &fallback)
{
    if (r.timedOut)
        return QStringLiteral("timeout");
    const QStringList lines = (r.err + QStringLiteral("\n") + r.out).split(QLatin1Char('\n'));
    for (int i = lines.size() - 1; i >= 0; --i) {
        const QString line = lines.at(i).trimmed();
        if (!line.isEmpty())
            return cleanText(line);
    }
    if (r.err.trimmed().isEmpty() && r.out.trimmed().isEmpty() && r.exitCode != 0)
        return QStringLiteral("%1 (exit %2)").arg(fallback).arg(r.exitCode);
    return cleanText(r.err.trimmed().isEmpty() ? r.out : r.err);
}

// ---- Hardware / live system facts ---------------------------------------

QString liveKernelVersion()
{
    const QStringList entries = QDir(QString::fromLatin1(kLiveRootfs) + QStringLiteral("/usr/lib/modules"))
                                    .entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    QString best;
    for (const QString &kver : entries) {
        const QString vmlinuz = QString::fromLatin1(kLiveRootfs) + QStringLiteral("/usr/lib/modules/")
                                + kver + QStringLiteral("/vmlinuz");
        if (QFileInfo::exists(vmlinuz) && kver > best)
            best = kver;
    }
    return best;
}

bool liveRootfsReady()
{
    if (!QDir(QString::fromLatin1(kLiveRootfs)).exists())
        return false;
    if (liveKernelVersion().isEmpty())
        return false;
    if (!QFileInfo::exists(QString::fromLatin1(kLiveRootfs)
                           + QStringLiteral("/usr/lib/systemd/boot/efi/systemd-bootx64.efi")))
        return false;
    return true;
}

QString bootMedium()
{
    QFile file(QStringLiteral("/proc/mounts"));
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const QStringList f = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (f.size() >= 2 && f.at(1) == QStringLiteral("/run/archiso/bootmnt"))
            return f.at(0);
    }
    return QString();
}

struct MountEntry {
    QString source;    // canonical /dev path when possible, else raw source field
    QString mountPoint;
};

QList<MountEntry> mountTable()
{
    QList<MountEntry> out;
    QFile file(QStringLiteral("/proc/mounts"));
    if (!file.open(QIODevice::ReadOnly))
        return out;
    const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        QStringList f = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (f.size() < 2)
            continue;
        QString source = f.at(0);
        source.replace(QStringLiteral("\\040"), QStringLiteral(" "));
        QString canonical = source;
        if (source.startsWith(QStringLiteral("/dev/"))) {
            const QString resolved = QFileInfo(source).canonicalFilePath();
            if (!resolved.isEmpty())
                canonical = resolved;
        }
        out.append({canonical, f.at(1)});
    }
    return out;
}

bool nameBelongsToDisk(const QString &candidate, const QString &diskName)
{
    if (candidate == diskName)
        return true;
    if (!candidate.startsWith(diskName) || candidate.size() <= diskName.size())
        return false;
    const QChar next = candidate.at(diskName.size());
    return next.isDigit() || next == QLatin1Char('p');
}

struct DiskInfo {
    QString name;
    QString path;
    QString model;
    QString reason;
    quint64 sizeBytes = 0;
    bool removable = false;
    bool readOnly = false;
    bool mounted = false;
    bool liveMedium = false;
    bool eligible = false;
};

QList<DiskInfo> enumerateDisks()
{
    QList<DiskInfo> out;
    const QList<MountEntry> mounts = mountTable();
    QDir blockDir(QStringLiteral("/sys/class/block"));
    const QStringList names = blockDir.entryList(QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot,
                                                 QDir::Name);
    for (const QString &name : names) {
        if (name.startsWith(QStringLiteral("loop")) || name.startsWith(QStringLiteral("ram"))
            || name.startsWith(QStringLiteral("zram")) || name.startsWith(QStringLiteral("sr"))
            || name.startsWith(QStringLiteral("fd")) || name.startsWith(QStringLiteral("nbd"))
            || name.startsWith(QStringLiteral("dm-")) || name.startsWith(QStringLiteral("md")))
            continue;
        const QString base = QStringLiteral("/sys/class/block/") + name;
        if (QFileInfo::exists(base + QStringLiteral("/partition")))
            continue;
        const QString devLink = base + QStringLiteral("/device");
        if (!QFileInfo::exists(devLink))
            continue;
        bool sizeOk = false;
        const quint64 sectors = readTrim(base + QStringLiteral("/size")).toULongLong(&sizeOk);
        if (!sizeOk || sectors == 0)
            continue;

        DiskInfo d;
        d.name = name;
        d.path = QStringLiteral("/dev/") + name;
        d.sizeBytes = sectors * 512ULL;
        d.model = readTrim(base + QStringLiteral("/device/model"));
        if (d.model.isEmpty())
            d.model = readTrim(base + QStringLiteral("/device/name"));
        if (d.model.isEmpty())
            d.model = QStringLiteral("disk");
        d.removable = readTrim(base + QStringLiteral("/removable")) == QStringLiteral("1");
        d.readOnly = readTrim(base + QStringLiteral("/ro")) == QStringLiteral("1");

        for (const MountEntry &m : mounts) {
            const QString src = m.source;
            const QString srcBase = QFileInfo(src).fileName();
            if (!srcBase.isEmpty() && nameBelongsToDisk(srcBase, name))
                d.mounted = true;
            if (m.mountPoint.startsWith(QStringLiteral("/run/archiso")) && !srcBase.isEmpty()
                && nameBelongsToDisk(srcBase, name))
                d.liveMedium = true;
        }

        QStringList reasons;
        if (d.readOnly)
            reasons.append(QStringLiteral("read-only"));
        if (d.sizeBytes < kMinDiskBytes)
            reasons.append(QStringLiteral("too small (min 8 GiB)"));
        if (d.liveMedium)
            reasons.append(QStringLiteral("live boot medium"));
        else if (d.mounted)
            reasons.append(QStringLiteral("in use (mounted)"));
        d.eligible = reasons.isEmpty();
        d.reason = d.eligible ? QStringLiteral("ready") : reasons.join(QStringLiteral(", "));
        out.append(d);
    }
    std::sort(out.begin(), out.end(), [](const DiskInfo &a, const DiskInfo &b) {
        return a.name < b.name;
    });
    return out;
}

QString partDevice(const QString &diskName, int index)
{
    const QChar last = diskName.at(diskName.size() - 1);
    return QStringLiteral("/dev/") + diskName + (last.isDigit() ? QStringLiteral("p") : QString())
           + QString::number(index);
}

QString sysPartName(const QString &diskName, int index)
{
    const QChar last = diskName.at(diskName.size() - 1);
    return diskName + (last.isDigit() ? QStringLiteral("p") : QString()) + QString::number(index);
}

QJsonObject systemInfoJson()
{
    QJsonObject o;
    QString host = readTrim(QStringLiteral("/etc/hostname"));
    if (host.isEmpty())
        host = QSysInfo::machineHostName();
    const QString kver = liveKernelVersion();
    o.insert(QStringLiteral("hostname"), host);
    o.insert(QStringLiteral("kernel"), readTrim(QStringLiteral("/proc/sys/kernel/osrelease")));
    o.insert(QStringLiteral("kernel_version"), kver);
    o.insert(QStringLiteral("rootfs"), QString::fromLatin1(kLiveRootfs));
    o.insert(QStringLiteral("rootfs_ready"), liveRootfsReady());
    o.insert(QStringLiteral("boot_medium"), bootMedium());
    o.insert(QStringLiteral("is_root"), ::geteuid() == 0);
    o.insert(QStringLiteral("uefi"), QDir(QStringLiteral("/sys/firmware/efi")).exists());
    o.insert(QStringLiteral("min_disk_bytes"), static_cast<qint64>(kMinDiskBytes));
    o.insert(QStringLiteral("min_disk_gib"), 8);
    return o;
}

QJsonObject toolInfo(bool erasesTarget)
{
    QJsonObject t;
    t.insert(QStringLiteral("name"), QString::fromLatin1(kProduct));
    t.insert(QStringLiteral("version"), QString::fromLatin1(kVersion));
    t.insert(QStringLiteral("preview"), true);
    t.insert(QStringLiteral("erases_target"), erasesTarget);
    t.insert(QStringLiteral("local_only"), true);
    return t;
}

QJsonObject diskJson(const DiskInfo &d, bool target)
{
    QJsonObject o;
    o.insert(QStringLiteral("name"), d.name);
    o.insert(QStringLiteral("path"), d.path);
    o.insert(QStringLiteral("size_bytes"), static_cast<qint64>(d.sizeBytes));
    o.insert(QStringLiteral("size_gib"), bytesToGiB(d.sizeBytes));
    o.insert(QStringLiteral("model"), d.model);
    o.insert(QStringLiteral("removable"), d.removable);
    o.insert(QStringLiteral("read_only"), d.readOnly);
    o.insert(QStringLiteral("mounted"), d.mounted);
    o.insert(QStringLiteral("live_medium"), d.liveMedium);
    o.insert(QStringLiteral("eligible"), d.eligible);
    o.insert(QStringLiteral("reason"), d.reason);
    o.insert(QStringLiteral("target"), target);
    return o;
}

QJsonArray disksJson(const QList<DiskInfo> &disks, const QString &targetPath, int *eligibleOut = nullptr)
{
    QJsonArray arr;
    int eligible = 0;
    for (const DiskInfo &d : disks) {
        if (d.eligible)
            ++eligible;
        arr.append(diskJson(d, d.eligible && d.path == targetPath));
    }
    if (eligibleOut)
        *eligibleOut = eligible;
    return arr;
}

QString firstEligiblePath(const QList<DiskInfo> &disks)
{
    for (const DiskInfo &d : disks) {
        if (d.eligible)
            return d.path;
    }
    return QString();
}

QString normalizeDiskPath(const QString &value)
{
    if (value.startsWith(QStringLiteral("/dev/")))
        return value;
    if (!value.contains(QLatin1Char('/')))
        return QStringLiteral("/dev/") + value;
    return value;
}

bool validDiskPath(const QString &value)
{
    static const QRegularExpression re(QStringLiteral("^/dev/[A-Za-z0-9._-]+$"));
    return re.match(value).hasMatch();
}

// The installed system gets one real account. The preview account from the
// live image (xyldara) is removed and created again with the chosen name, so
// that name is allowed; every other existing account name is refused.
bool liveAccountNameTaken(const QString &name)
{
    QFile file(QStringLiteral("/etc/passwd"));
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const QStringList f = line.split(QLatin1Char(':'));
        if (!f.isEmpty() && f.at(0) == name)
            return name != QStringLiteral("xyldara");
    }
    return false;
}

bool validateUserName(const QString &name, QString *error)
{
    static const QRegularExpression re(QStringLiteral("^[a-z][a-z0-9_-]{0,31}$"));
    if (!re.match(name).hasMatch()) {
        *error = QStringLiteral("user name must be 1-32 lowercase letters, digits, '_' or '-', "
                                "and start with a letter");
        return false;
    }
    if (name == QStringLiteral("root") || liveAccountNameTaken(name)) {
        *error = QStringLiteral("user name %1 is reserved").arg(name);
        return false;
    }
    return true;
}

bool validatePassword(const QString &user, const QString &password, QString *error)
{
    if (password.size() < 8) {
        *error = QStringLiteral("password must be at least 8 characters");
        return false;
    }
    if (password.size() > 128) {
        *error = QStringLiteral("password must be at most 128 characters");
        return false;
    }
    for (const QChar ch : password) {
        const ushort u = ch.unicode();
        if (u < 0x21 || u > 0x7e || ch == QLatin1Char(':')) {
            *error = QStringLiteral("password must use printable ASCII characters (no space or ':')");
            return false;
        }
    }
    if (password == user) {
        *error = QStringLiteral("password must not equal the user name");
        return false;
    }
    if (password == QStringLiteral("xyldara") || password == QStringLiteral("xyldarauser")) {
        *error = QStringLiteral("choose a password other than a preview password");
        return false;
    }
    return true;
}

bool validateCredentials(const QString &user, const QString &password, QString *error)
{
    return validateUserName(user, error) && validatePassword(user, password, error);
}

QJsonObject planJson(const DiskInfo &d)
{
    const QString rootPart = partDevice(d.name, 2);
    const QString espPart = partDevice(d.name, 1);
    QJsonObject esp;
    esp.insert(QStringLiteral("partition"), espPart);
    esp.insert(QStringLiteral("size_mib"), 512);
    esp.insert(QStringLiteral("filesystem"), QStringLiteral("vfat"));
    esp.insert(QStringLiteral("label"), QStringLiteral("XYLDARA_ESP"));
    QJsonObject root;
    root.insert(QStringLiteral("partition"), rootPart);
    root.insert(QStringLiteral("size_gib"), bytesToGiB(d.sizeBytes > kReservedBytes ? d.sizeBytes - kReservedBytes : 0));
    root.insert(QStringLiteral("filesystem"), QStringLiteral("ext4"));
    root.insert(QStringLiteral("label"), QStringLiteral("xyldara-root"));

    QJsonObject o;
    o.insert(QStringLiteral("ok"), true);
    o.insert(QStringLiteral("disk"), d.path);
    o.insert(QStringLiteral("size_bytes"), static_cast<qint64>(d.sizeBytes));
    o.insert(QStringLiteral("size_gib"), bytesToGiB(d.sizeBytes));
    o.insert(QStringLiteral("partition_table"), QStringLiteral("gpt"));
    o.insert(QStringLiteral("esp"), esp);
    o.insert(QStringLiteral("root"), root);
    o.insert(QStringLiteral("bootloader"), QString::fromLatin1(kBootloader));
    o.insert(QStringLiteral("rootfs"), QString::fromLatin1(kLiveRootfs));
    o.insert(QStringLiteral("kernel"), liveKernelVersion());
    o.insert(QStringLiteral("hostname"), QString::fromLatin1(kInstalledHostname));
    o.insert(QStringLiteral("mode"), QStringLiteral("uefi"));
    o.insert(QStringLiteral("destructive"), true);
    return o;
}

QString planTextLine(const QJsonObject &p)
{
    const QJsonObject esp = p.value(QStringLiteral("esp")).toObject();
    const QJsonObject root = p.value(QStringLiteral("root")).toObject();
    return QStringLiteral("XYLDARA_INSTALLER_PLAN ok=1 disk=%1 size_bytes=%2 size_gib=%3 "
                          "esp_partition=%4 esp_mib=512 esp_fs=vfat root_partition=%5 root_gib=%6 "
                          "root_fs=ext4 bootloader=systemd-boot rootfs=%7 kernel=%8 hostname=%9 "
                          "destructive=1")
        .arg(p.value(QStringLiteral("disk")).toString())
        .arg(static_cast<qint64>(p.value(QStringLiteral("size_bytes")).toDouble()))
        .arg(fmt1(p.value(QStringLiteral("size_gib")).toDouble()))
        .arg(esp.value(QStringLiteral("partition")).toString())
        .arg(root.value(QStringLiteral("partition")).toString())
        .arg(fmt1(root.value(QStringLiteral("size_gib")).toDouble()))
        .arg(p.value(QStringLiteral("rootfs")).toString())
        .arg(p.value(QStringLiteral("kernel")).toString())
        .arg(p.value(QStringLiteral("hostname")).toString());
}

// ---- Install steps -------------------------------------------------------

struct StepResult {
    QString name;
    bool ok = false;
    QString detail;
    double ms = 0.0;
};

struct InstallResult {
    bool ok = false;
    QString error;
    QString failedStep;
    QString diskPath;
    quint64 sizeBytes = 0;
    QString espPart;
    QString rootPart;
    QString espUuid;
    QString rootUuid;
    QString kernel;
    QString user;
    QList<StepResult> steps;
    double durationMs = 0.0;
    QJsonObject manifest;
};

QJsonObject resultJson(const InstallResult &r, const QString &mode)
{
    QJsonArray steps;
    int okSteps = 0;
    for (const StepResult &s : r.steps) {
        QJsonObject so;
        so.insert(QStringLiteral("name"), s.name);
        so.insert(QStringLiteral("ok"), s.ok);
        so.insert(QStringLiteral("detail"), s.detail);
        so.insert(QStringLiteral("duration_ms"), s.ms);
        steps.append(so);
        if (s.ok)
            ++okSteps;
    }
    QJsonObject o;
    o.insert(QStringLiteral("ok"), r.ok);
    o.insert(QStringLiteral("tool"), toolInfo(true));
    o.insert(QStringLiteral("mode"), mode);
    o.insert(QStringLiteral("disk"), r.diskPath);
    o.insert(QStringLiteral("size_bytes"), static_cast<qint64>(r.sizeBytes));
    o.insert(QStringLiteral("esp_partition"), r.espPart);
    o.insert(QStringLiteral("root_partition"), r.rootPart);
    o.insert(QStringLiteral("esp_uuid"), r.espUuid);
    o.insert(QStringLiteral("root_uuid"), r.rootUuid);
    o.insert(QStringLiteral("kernel"), r.kernel);
    o.insert(QStringLiteral("hostname"), QString::fromLatin1(kInstalledHostname));
    o.insert(QStringLiteral("user"), r.user);
    o.insert(QStringLiteral("preview_credentials"), false);
    o.insert(QStringLiteral("bootloader"), QString::fromLatin1(kBootloader));
    o.insert(QStringLiteral("steps_ok"), okSteps);
    o.insert(QStringLiteral("steps_total"), r.steps.size());
    o.insert(QStringLiteral("steps"), steps);
    o.insert(QStringLiteral("duration_ms"), r.durationMs);
    if (!r.ok) {
        o.insert(QStringLiteral("failed_step"), r.failedStep);
        o.insert(QStringLiteral("error"), r.error);
    }
    o.insert(QStringLiteral("manifest"), r.manifest);
    return o;
}

void writeReportFile(const QJsonObject &report)
{
    QDir().mkpath(QStringLiteral("/run/xyldara"));
    writeFile(QString::fromLatin1(kReportPath),
              QJsonDocument(report).toJson(QJsonDocument::Indented) + "\n", 0644);
}

void cleanupMounts(const QString &workDir)
{
    runProc(QStringLiteral("umount"), {workDir + QStringLiteral("/efi")}, 20000);
    for (int i = 0; i < 8; ++i) {
        const ProcResult r = runProc(QStringLiteral("umount"), {workDir}, 20000);
        if (r.ok())
            break;
        QThread::msleep(300);
    }
    QDir().rmdir(workDir + QStringLiteral("/efi"));
    QDir().rmdir(workDir);
}

InstallResult performInstall(const QString &diskPath, const QString &user, const QString &password,
                             const QString &mode,
                             const std::function<void(const QString &, bool, const QString &)> &onStep = {})
{
    Q_UNUSED(mode);
    InstallResult res;
    res.diskPath = diskPath;
    res.user = user;
    const Clock::time_point t0 = Clock::now();
    const QString workDir = QString::fromLatin1(kWorkDir);
    const QString liveRoot = QString::fromLatin1(kLiveRootfs);

    auto record = [&res, &onStep](const QString &name, bool ok, const QString &detail,
                                  Clock::time_point start) {
        StepResult s;
        s.name = name;
        s.ok = ok;
        s.detail = cleanText(detail);
        s.ms = elapsedMs(start, Clock::now());
        res.steps.append(s);
        if (onStep)
            onStep(s.name, s.ok, s.detail);
    };
    auto fail = [&res, &workDir](const QString &step, const QString &msg) {
        res.ok = false;
        res.failedStep = step;
        res.error = cleanText(msg);
        cleanupMounts(workDir);
        res.durationMs = 0.0;
        return res;
    };

    // 1. validate
    {
        const Clock::time_point s = Clock::now();
        if (::geteuid() != 0)
            return fail(QStringLiteral("validate"), QStringLiteral("install requires root privileges"));
        if (!validDiskPath(diskPath))
            return fail(QStringLiteral("validate"), QStringLiteral("invalid disk path: %1").arg(diskPath));
        const QList<DiskInfo> disks = enumerateDisks();
        bool found = false;
        DiskInfo target;
        for (const DiskInfo &d : disks) {
            if (d.path == diskPath) {
                found = true;
                target = d;
                break;
            }
        }
        if (!found)
            return fail(QStringLiteral("validate"),
                        QStringLiteral("disk %1 is not a supported target disk").arg(diskPath));
        if (!target.eligible)
            return fail(QStringLiteral("validate"),
                        QStringLiteral("disk %1 is not eligible: %2").arg(diskPath, target.reason));
        if (!liveRootfsReady())
            return fail(QStringLiteral("validate"),
                        QStringLiteral("live root filesystem %1 is not ready").arg(liveRoot));
        const QString kver = liveKernelVersion();
        if (!QRegularExpression(QStringLiteral("^[A-Za-z0-9._-]+$")).match(kver).hasMatch())
            return fail(QStringLiteral("validate"), QStringLiteral("invalid kernel version: %1").arg(kver));
        QString credError;
        if (!validateCredentials(user, password, &credError))
            return fail(QStringLiteral("validate"), credError);
        res.diskPath = target.path;
        res.sizeBytes = target.sizeBytes;
        res.espPart = partDevice(target.name, 1);
        res.rootPart = partDevice(target.name, 2);
        res.kernel = kver;
        res.user = user;
        record(QStringLiteral("validate"), true,
               QStringLiteral("target %1 (%2 GiB), kernel %3, live rootfs ready, user %4")
                   .arg(target.path).arg(fmt1(bytesToGiB(target.sizeBytes)), kver, user),
               s);
    }

    const QString disk = res.diskPath;
    const QString espPart = res.espPart;
    const QString rootPart = res.rootPart;
    const QString kver = res.kernel;

    // 2. wipe
    {
        const Clock::time_point s = Clock::now();
        const ProcResult r = runProc(QStringLiteral("wipefs"), {QStringLiteral("-a"), disk}, 60000);
        if (!r.ok())
            return fail(QStringLiteral("wipe"), procErrorLine(r, QStringLiteral("wipefs failed")));
        record(QStringLiteral("wipe"), true, QStringLiteral("signatures removed from %1").arg(disk), s);
    }

    // 3. partition
    {
        const Clock::time_point s = Clock::now();
        const QByteArray script = QStringLiteral("label: gpt\nstart=2048, size=%1, type=U\ntype=L\n")
                                      .arg(kEspSectors).toUtf8();
        const ProcResult r = runProc(QStringLiteral("sfdisk"),
                                     {QStringLiteral("--wipe"), QStringLiteral("always"),
                                      QStringLiteral("--wipe-partitions"), QStringLiteral("always"), disk},
                                     60000, script);
        if (!r.ok())
            return fail(QStringLiteral("partition"), procErrorLine(r, QStringLiteral("sfdisk failed")));
        runProc(QStringLiteral("udevadm"), {QStringLiteral("settle"), QStringLiteral("--timeout=10")}, 15000);
        const QString p1Sys = QStringLiteral("/sys/class/block/") + sysPartName(QFileInfo(disk).fileName(), 1);
        const QString p2Sys = QStringLiteral("/sys/class/block/") + sysPartName(QFileInfo(disk).fileName(), 2);
        bool partsThere = false;
        for (int i = 0; i < 60; ++i) {
            if (QFileInfo::exists(p1Sys) && QFileInfo::exists(p2Sys)) {
                partsThere = true;
                break;
            }
            QThread::msleep(200);
        }
        if (!partsThere)
            return fail(QStringLiteral("partition"),
                        QStringLiteral("partition devices %1 and %2 did not appear").arg(espPart, rootPart));
        record(QStringLiteral("partition"), true,
               QStringLiteral("GPT: %1 512 MiB EFI System, %2 %3 GiB Linux root")
                   .arg(espPart, rootPart, fmt1(bytesToGiB(res.sizeBytes - kReservedBytes))),
               s);
    }

    // 4. mkfs_esp
    {
        const Clock::time_point s = Clock::now();
        const ProcResult r = runProc(QStringLiteral("mkfs.fat"),
                                     {QStringLiteral("-F"), QStringLiteral("32"),
                                      QStringLiteral("-n"), QStringLiteral("XYLDARA_ESP"), espPart},
                                     180000);
        if (!r.ok())
            return fail(QStringLiteral("mkfs_esp"), procErrorLine(r, QStringLiteral("mkfs.fat failed")));
        record(QStringLiteral("mkfs_esp"), true, QStringLiteral("FAT32 XYLDARA_ESP on %1").arg(espPart), s);
    }

    // 5. mkfs_root
    {
        const Clock::time_point s = Clock::now();
        const ProcResult r = runProc(QStringLiteral("mkfs.ext4"),
                                     {QStringLiteral("-F"), QStringLiteral("-q"),
                                      QStringLiteral("-L"), QStringLiteral("xyldara-root"), rootPart},
                                     600000);
        if (!r.ok())
            return fail(QStringLiteral("mkfs_root"), procErrorLine(r, QStringLiteral("mkfs.ext4 failed")));
        const ProcResult u = runProc(QStringLiteral("blkid"),
                                     {QStringLiteral("-s"), QStringLiteral("UUID"), QStringLiteral("-o"),
                                      QStringLiteral("value"), rootPart}, 20000);
        res.rootUuid = u.out.trimmed();
        record(QStringLiteral("mkfs_root"), true, QStringLiteral("ext4 xyldara-root on %1").arg(rootPart), s);
    }
    {
        const ProcResult u = runProc(QStringLiteral("blkid"),
                                     {QStringLiteral("-s"), QStringLiteral("UUID"), QStringLiteral("-o"),
                                      QStringLiteral("value"), espPart}, 20000);
        res.espUuid = u.out.trimmed();
    }
    // ext4 UUIDs are 36 characters; FAT32 volume IDs are XXXX-XXXX (8 hex
    // digits and a dash), so the ESP UUID has its own pattern.
    const QRegularExpression rootUuidRe(
        QStringLiteral("^[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$"));
    const QRegularExpression espUuidRe(
        QStringLiteral("^([0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}|[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12})$"));
    if (!rootUuidRe.match(res.rootUuid).hasMatch() || !espUuidRe.match(res.espUuid).hasMatch())
        return fail(QStringLiteral("mkfs_root"),
                    QStringLiteral("could not read partition UUIDs (root '%1', esp '%2')")
                        .arg(res.rootUuid, res.espUuid));

    // 6. mount
    {
        const Clock::time_point s = Clock::now();
        if (!QDir().mkpath(workDir))
            return fail(QStringLiteral("mount"), QStringLiteral("could not create %1").arg(workDir));
        ProcResult r = runProc(QStringLiteral("mount"), {QStringLiteral("-t"), QStringLiteral("ext4"),
                                                         rootPart, workDir}, 60000);
        if (!r.ok())
            return fail(QStringLiteral("mount"), procErrorLine(r, QStringLiteral("mount root failed")));
        if (!QDir().mkpath(workDir + QStringLiteral("/efi")))
            return fail(QStringLiteral("mount"), QStringLiteral("could not create %1/efi").arg(workDir));
        r = runProc(QStringLiteral("mount"), {QStringLiteral("-t"), QStringLiteral("vfat"),
                                              espPart, workDir + QStringLiteral("/efi")}, 60000);
        if (!r.ok())
            return fail(QStringLiteral("mount"), procErrorLine(r, QStringLiteral("mount ESP failed")));
        record(QStringLiteral("mount"), true,
               QStringLiteral("root at %1, ESP at %1/efi").arg(workDir), s);
    }

    // 7. copy_rootfs
    {
        const Clock::time_point s = Clock::now();
        const ProcResult r = runProc(QStringLiteral("cp"),
                                     {QStringLiteral("-a"), liveRoot + QStringLiteral("/."), workDir + QStringLiteral("/")},
                                     3600000);
        if (!r.ok())
            return fail(QStringLiteral("copy_rootfs"), procErrorLine(r, QStringLiteral("copy rootfs failed")));
        // The live system gets /etc/os-release as a symlink in its writable
        // overlay at boot; the read-only squashfs base has only
        // /usr/lib/os-release, so recreate the symlink when it is missing.
        const QString osRelease = workDir + QStringLiteral("/etc/os-release");
        if (!QFileInfo::exists(osRelease) && QFileInfo::exists(workDir + QStringLiteral("/usr/lib/os-release"))) {
            if (!QFile::link(QStringLiteral("../usr/lib/os-release"), osRelease))
                return fail(QStringLiteral("copy_rootfs"),
                            QStringLiteral("could not create /etc/os-release symlink"));
        }
        if (!QFileInfo::exists(osRelease))
            return fail(QStringLiteral("copy_rootfs"), QStringLiteral("copied root filesystem has no /etc/os-release"));
        record(QStringLiteral("copy_rootfs"), true, QStringLiteral("live root filesystem copied"), s);
    }

    // 8. configure
    {
        const Clock::time_point s = Clock::now();
        const QString tgt = workDir;
        if (!writeFile(tgt + QStringLiteral("/etc/hostname"),
                       QByteArray(kInstalledHostname) + "\n", 0644))
            return fail(QStringLiteral("configure"), QStringLiteral("could not write /etc/hostname"));
        const QString archisoConf = tgt + QStringLiteral("/etc/mkinitcpio.conf.d/archiso.conf");
        if (QFileInfo::exists(archisoConf) && !QFile::remove(archisoConf))
            return fail(QStringLiteral("configure"),
                        QStringLiteral("could not remove /etc/mkinitcpio.conf.d/archiso.conf"));
        const QString machineId = tgt + QStringLiteral("/etc/machine-id");
        if (QFileInfo::exists(machineId) && !QFile::remove(machineId))
            return fail(QStringLiteral("configure"), QStringLiteral("could not remove /etc/machine-id"));
        const QString fstab = QStringLiteral("# /etc/fstab: written by Xyldara Installer %1\n"
                                             "# <file system>  <dir>  <type>  <options>  <dump>  <pass>\n"
                                             "UUID=%2  /     ext4  rw,relatime  0 1\n"
                                             "UUID=%3  /efi  vfat  rw,umask=0077  0 2\n")
                                  .arg(QString::fromLatin1(kVersion), res.rootUuid, res.espUuid);
        if (!writeFile(tgt + QStringLiteral("/etc/fstab"), fstab.toUtf8(), 0644))
            return fail(QStringLiteral("configure"), QStringLiteral("could not write /etc/fstab"));
        const QByteArray motd = QByteArrayLiteral("XYLDARA OS 1.0.2 (installed system)\n"
                                                  "Sign in on the login screen with the user account created by the installer.\n");
        if (!writeFile(tgt + QStringLiteral("/etc/motd"), motd, 0644))
            return fail(QStringLiteral("configure"), QStringLiteral("could not write /etc/motd"));
        record(QStringLiteral("configure"), true,
               QStringLiteral("hostname=%1, fstab written, installed motd written, archiso hook config removed")
                   .arg(QString::fromLatin1(kInstalledHostname)),
               s);
    }

    // 9. user (real account, chosen password, root locked, preview account
    // removed). The user name is validated above and the password is passed
    // to chpasswd on stdin, so neither value is part of the shell script.
    {
        const Clock::time_point s = Clock::now();
        const QString script = QStringLiteral(
            "set -e\n"
            "if id xyldara >/dev/null 2>&1; then userdel -r xyldara 2>/dev/null || { userdel xyldara; rm -rf /home/xyldara; }; fi\n"
            "rm -rf /home/xyldara\n"
            "if id %1 >/dev/null 2>&1; then userdel -r %1 2>/dev/null || true; fi\n"
            "rm -rf /home/%1\n"
            "useradd -m -s /bin/bash -G wheel,seat,audio,video,input,render %1\n"
            "chmod 700 /home/%1\n"
            "passwd -l root >/dev/null\n"
            "install -d -m 0750 /etc/sudoers.d\n"
            "echo '%wheel ALL=(ALL:ALL) ALL' > /etc/sudoers.d/10-xyldara-wheel\n"
            "chmod 0440 /etc/sudoers.d/10-xyldara-wheel\n"
            "grep -q '^@includedir /etc/sudoers.d' /etc/sudoers || echo '@includedir /etc/sudoers.d' >> /etc/sudoers\n"
            "id %1 >/dev/null\n").arg(user);
        const ProcResult r = runProc(QStringLiteral("arch-chroot"),
                                     {workDir, QStringLiteral("/bin/bash"), QStringLiteral("-c"), script},
                                     120000);
        if (!r.ok())
            return fail(QStringLiteral("user"), procErrorLine(r, QStringLiteral("user setup failed")));
        const ProcResult pw = runProc(QStringLiteral("arch-chroot"),
                                      {workDir, QStringLiteral("/usr/bin/chpasswd")}, 60000,
                                      (user + QLatin1Char(':') + password + QLatin1Char('\n')).toUtf8());
        if (!pw.ok())
            return fail(QStringLiteral("user"), procErrorLine(pw, QStringLiteral("chpasswd failed")));
        bool userHashOk = false;
        bool rootLocked = false;
        const QStringList shadowLines = readText(workDir + QStringLiteral("/etc/shadow")).split(QLatin1Char('\n'));
        for (const QString &line : shadowLines) {
            const QStringList f = line.split(QLatin1Char(':'));
            if (f.size() < 2)
                continue;
            if (f.at(0) == user && f.at(1).startsWith(QLatin1Char('$')))
                userHashOk = true;
            if (f.at(0) == QStringLiteral("root") && f.at(1).startsWith(QLatin1Char('!')))
                rootLocked = true;
        }
        if (!userHashOk || !rootLocked)
            return fail(QStringLiteral("user"),
                        QStringLiteral("account check failed (password hash=%1, root locked=%2)")
                            .arg(userHashOk ? QStringLiteral("yes") : QStringLiteral("no"),
                                 rootLocked ? QStringLiteral("yes") : QStringLiteral("no")));
        record(QStringLiteral("user"), true,
               QStringLiteral("user %1 created (uid 1000, groups wheel,seat,audio,video,input,render), password set, root locked, preview account xyldara removed")
                   .arg(user),
               s);
    }

    // 10. initramfs (machine-id and initramfs generation inside the target chroot)
    {
        const Clock::time_point s = Clock::now();
        const QString script = QStringLiteral("systemd-machine-id-setup && mkinitcpio -k %1 -S autodetect "
                                              "-g /boot/initramfs-linux.img").arg(kver);
        const ProcResult r = runProc(QStringLiteral("arch-chroot"),
                                     {workDir, QStringLiteral("/bin/bash"), QStringLiteral("-c"), script},
                                     1200000);
        const QString initramfs = workDir + QStringLiteral("/boot/initramfs-linux.img");
        const QString machineId = workDir + QStringLiteral("/etc/machine-id");
        if (!r.ok())
            return fail(QStringLiteral("initramfs"), procErrorLine(r, QStringLiteral("mkinitcpio failed")));
        const qint64 imgSize = QFileInfo(initramfs).size();
        if (imgSize < 1024 * 1024)
            return fail(QStringLiteral("initramfs"),
                        QStringLiteral("initramfs-linux.img missing or too small (%1 bytes)").arg(imgSize));
        if (readTrim(machineId).size() != 32)
            return fail(QStringLiteral("initramfs"), QStringLiteral("new /etc/machine-id was not generated"));
        record(QStringLiteral("initramfs"), true,
               QStringLiteral("initramfs-linux.img %1 MB, machine-id generated").arg(fmt1(imgSize / 1048576.0)),
               s);
    }

    // 11. bootloader (systemd-boot + kernel + initramfs + entry on the ESP)
    {
        const Clock::time_point s = Clock::now();
        const QString esp = workDir + QStringLiteral("/efi");
        const QString efiSrc = workDir + QStringLiteral("/usr/lib/systemd/boot/efi/systemd-bootx64.efi");
        const QString kernelSrc = workDir + QStringLiteral("/usr/lib/modules/") + kver + QStringLiteral("/vmlinuz");
        const QString initrdSrc = workDir + QStringLiteral("/boot/initramfs-linux.img");
        if (!QFileInfo::exists(efiSrc))
            return fail(QStringLiteral("bootloader"),
                        QStringLiteral("systemd-boot EFI binary not found in target rootfs"));
        if (!QFileInfo::exists(kernelSrc))
            return fail(QStringLiteral("bootloader"),
                        QStringLiteral("kernel vmlinuz not found for %1").arg(kver));
        if (!QFileInfo::exists(initrdSrc))
            return fail(QStringLiteral("bootloader"), QStringLiteral("generated initramfs not found"));
        const QStringList dirs = {
            esp + QStringLiteral("/EFI/BOOT"), esp + QStringLiteral("/EFI/systemd"),
            esp + QStringLiteral("/loader/entries"), esp + QStringLiteral("/xyldara"),
        };
        for (const QString &d : dirs) {
            if (!QDir().mkpath(d))
                return fail(QStringLiteral("bootloader"), QStringLiteral("could not create %1").arg(d));
        }
        if (!copyFileOverwrite(efiSrc, esp + QStringLiteral("/EFI/BOOT/BOOTX64.EFI"))
            || !copyFileOverwrite(efiSrc, esp + QStringLiteral("/EFI/systemd/systemd-bootx64.efi")))
            return fail(QStringLiteral("bootloader"), QStringLiteral("could not copy systemd-boot to the ESP"));
        if (!copyFileOverwrite(kernelSrc, esp + QStringLiteral("/xyldara/vmlinuz-linux")))
            return fail(QStringLiteral("bootloader"), QStringLiteral("could not copy the kernel to the ESP"));
        if (!copyFileOverwrite(initrdSrc, esp + QStringLiteral("/xyldara/initramfs-linux.img")))
            return fail(QStringLiteral("bootloader"), QStringLiteral("could not copy the initramfs to the ESP"));
        const QByteArray loaderConf = QStringLiteral("default xyldara.conf\ntimeout 2\n").toUtf8();
        if (!writeFile(esp + QStringLiteral("/loader/loader.conf"), loaderConf, 0644))
            return fail(QStringLiteral("bootloader"), QStringLiteral("could not write loader.conf"));
        const QString entry = QStringLiteral("title %1\n"
                                             "linux /xyldara/vmlinuz-linux\n"
                                             "initrd /xyldara/initramfs-linux.img\n"
                                             "options root=UUID=%2 rw console=tty0 console=ttyS0,115200 quiet loglevel=3\n")
                                  .arg(QString::fromLatin1(kInstalledTitle), res.rootUuid);
        if (!writeFile(esp + QStringLiteral("/loader/entries/xyldara.conf"), entry.toUtf8(), 0644))
            return fail(QStringLiteral("bootloader"), QStringLiteral("could not write loader entry"));
        record(QStringLiteral("bootloader"), true,
               QStringLiteral("systemd-boot on ESP, kernel %1, entry xyldara.conf").arg(kver), s);
    }

    // 12. manifest
    {
        const Clock::time_point s = Clock::now();
        QJsonObject m;
        m.insert(QStringLiteral("installer"), QStringLiteral("xyldara-installer"));
        m.insert(QStringLiteral("installer_version"), QString::fromLatin1(kVersion));
        m.insert(QStringLiteral("installed_at"),
                 QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
        m.insert(QStringLiteral("disk"), res.diskPath);
        m.insert(QStringLiteral("size_bytes"), static_cast<qint64>(res.sizeBytes));
        m.insert(QStringLiteral("esp_partition"), res.espPart);
        m.insert(QStringLiteral("root_partition"), res.rootPart);
        m.insert(QStringLiteral("esp_uuid"), res.espUuid);
        m.insert(QStringLiteral("root_uuid"), res.rootUuid);
        m.insert(QStringLiteral("partition_table"), QStringLiteral("gpt"));
        m.insert(QStringLiteral("root_filesystem"), QStringLiteral("ext4"));
        m.insert(QStringLiteral("esp_filesystem"), QStringLiteral("vfat"));
        m.insert(QStringLiteral("bootloader"), QString::fromLatin1(kBootloader));
        m.insert(QStringLiteral("kernel"), res.kernel);
        m.insert(QStringLiteral("hostname"), QString::fromLatin1(kInstalledHostname));
        m.insert(QStringLiteral("live_rootfs"), liveRoot);
        m.insert(QStringLiteral("user"), user);
        m.insert(QStringLiteral("user_uid"), 1000);
        m.insert(QStringLiteral("user_admin_group"), QStringLiteral("wheel"));
        m.insert(QStringLiteral("root_locked"), true);
        m.insert(QStringLiteral("preview_credentials"), false);
        const QString dir = workDir + QStringLiteral("/etc/xyldara");
        if (!QDir().mkpath(dir)
            || !writeFile(dir + QStringLiteral("/install.json"),
                          QJsonDocument(m).toJson(QJsonDocument::Indented) + "\n", 0644))
            return fail(QStringLiteral("manifest"),
                        QStringLiteral("could not write /etc/xyldara/install.json"));
        res.manifest = m;
        record(QStringLiteral("manifest"), true, QStringLiteral("wrote /etc/xyldara/install.json"), s);
    }

    // 13. unmount
    {
        const Clock::time_point s = Clock::now();
        ::sync();
        ProcResult r = runProc(QStringLiteral("umount"), {workDir + QStringLiteral("/efi")}, 30000);
        if (!r.ok())
            return fail(QStringLiteral("unmount"), procErrorLine(r, QStringLiteral("umount ESP failed")));
        r = runProc(QStringLiteral("umount"), {workDir}, 30000);
        if (!r.ok())
            return fail(QStringLiteral("unmount"), procErrorLine(r, QStringLiteral("umount root failed")));
        QDir().rmdir(workDir + QStringLiteral("/efi"));
        QDir().rmdir(workDir);
        record(QStringLiteral("unmount"), true, QStringLiteral("target unmounted and synced"), s);
    }

    res.ok = true;
    res.durationMs = elapsedMs(t0, Clock::now());
    return res;
}

// ---- CLI -----------------------------------------------------------------

void printUsage(FILE *out)
{
    fprintf(out,
            "xyldara-installer %s - Xyldara Installer (XYLDARA OS 1.0.2)\n"
            "\n"
            "Usage:\n"
            "  xyldara-installer [help | version]\n"
            "  xyldara-installer info [--json]\n"
            "  xyldara-installer disks [--json]\n"
            "  xyldara-installer plan [--disk DEV] [--json]\n"
            "  xyldara-installer install --disk DEV --confirm-erase DEV --user NAME --password PASS [--json]\n"
            "  xyldara-installer                 (no arguments: open the window)\n"
            "\n"
            "info, disks, and plan are read-only. plan without --disk selects the only\n"
            "eligible disk. install erases the whole disk DEV (must be at least 8 GiB,\n"
            "not mounted, not the live boot medium), needs --confirm-erase DEV, and\n"
            "creates one real user account NAME with password PASS (at least 8\n"
            "printable ASCII characters, no space or ':', not a preview password).\n"
            "The installer removes the preview account xyldara and locks root; NAME\n"
            "is added to wheel (sudo), seat, audio, video, input, and render.\n"
            "Exit codes: 0 ok, 2 usage error, 3 operation failed.\n",
            kVersion);
    fflush(out);
}

QJsonObject errorJson(const QString &error, const QString &step = QString())
{
    QJsonObject o;
    o.insert(QStringLiteral("ok"), false);
    o.insert(QStringLiteral("tool"), toolInfo(true));
    o.insert(QStringLiteral("error"), error);
    if (!step.isEmpty())
        o.insert(QStringLiteral("failed_step"), step);
    return o;
}

int runCli(const QStringList &args)
{
    const QString cmd = args.value(1);
    const bool json = args.contains(QStringLiteral("--json"));

    if (cmd == QStringLiteral("help") || cmd == QStringLiteral("--help") || cmd == QStringLiteral("-h")) {
        printUsage(stdout);
        return Ok;
    }
    if (cmd == QStringLiteral("version") || cmd == QStringLiteral("--version")) {
        printOut(QStringLiteral("xyldara-installer %1").arg(QString::fromLatin1(kVersion)));
        return Ok;
    }
    if (cmd == QStringLiteral("info")) {
        for (int i = 2; i < args.size(); ++i) {
            if (args.at(i) != QStringLiteral("--json")) {
                printErr(QStringLiteral("unknown argument: %1").arg(args.at(i)));
                return Usage;
            }
        }
        const QJsonObject sys = systemInfoJson();
        const QList<DiskInfo> disks = enumerateDisks();
        const QString target = firstEligiblePath(disks);
        int eligible = 0;
        const QJsonArray arr = disksJson(disks, target, &eligible);
        QJsonObject o;
        o.insert(QStringLiteral("ok"), true);
        o.insert(QStringLiteral("tool"), toolInfo(true));
        o.insert(QStringLiteral("system"), sys);
        o.insert(QStringLiteral("disks"), arr);
        o.insert(QStringLiteral("eligible"), eligible);
        o.insert(QStringLiteral("target"), target.isEmpty() ? QJsonValue() : QJsonValue(target));
        if (json) {
            printOut(indentedJson(o));
        } else {
            printOut(QStringLiteral("XYLDARA_INSTALLER_INFO version=%1 hostname=%2 kernel=%3 kernel_version=%4 "
                                    "rootfs=%5 rootfs_ready=%6 boot_medium=%7 root=%8 uefi=%9 disks=%10 "
                                    "eligible=%11 min_gib=8")
                         .arg(QString::fromLatin1(kVersion),
                              sys.value(QStringLiteral("hostname")).toString(),
                              sys.value(QStringLiteral("kernel")).toString(),
                              sys.value(QStringLiteral("kernel_version")).toString(),
                              sys.value(QStringLiteral("rootfs")).toString(),
                              sys.value(QStringLiteral("rootfs_ready")).toBool()
                                  ? QStringLiteral("1") : QStringLiteral("0"),
                              sys.value(QStringLiteral("boot_medium")).toString(),
                              sys.value(QStringLiteral("is_root")).toBool()
                                  ? QStringLiteral("1") : QStringLiteral("0"),
                              sys.value(QStringLiteral("uefi")).toBool()
                                  ? QStringLiteral("1") : QStringLiteral("0"))
                         .arg(disks.size())
                         .arg(eligible));
        }
        return Ok;
    }
    if (cmd == QStringLiteral("disks")) {
        for (int i = 2; i < args.size(); ++i) {
            if (args.at(i) != QStringLiteral("--json")) {
                printErr(QStringLiteral("unknown argument: %1").arg(args.at(i)));
                return Usage;
            }
        }
        const QList<DiskInfo> disks = enumerateDisks();
        const QString target = firstEligiblePath(disks);
        int eligible = 0;
        if (json) {
            QJsonObject o;
            o.insert(QStringLiteral("ok"), true);
            o.insert(QStringLiteral("tool"), toolInfo(true));
            o.insert(QStringLiteral("disks"), disksJson(disks, target, &eligible));
            o.insert(QStringLiteral("total"), disks.size());
            o.insert(QStringLiteral("eligible"), eligible);
            o.insert(QStringLiteral("target"), target.isEmpty() ? QJsonValue() : QJsonValue(target));
            printOut(indentedJson(o));
        } else {
            for (const DiskInfo &d : disks) {
                if (d.eligible)
                    ++eligible;
            }
            for (const DiskInfo &d : disks) {
                printOut(QStringLiteral("XYLDARA_INSTALLER_DISK name=%1 path=%2 size_bytes=%3 size_gib=%4 "
                                        "model=\"%5\" removable=%6 read_only=%7 eligible=%8 reason=\"%9\" target=%10")
                             .arg(d.name, d.path)
                             .arg(static_cast<qint64>(d.sizeBytes))
                             .arg(fmt1(bytesToGiB(d.sizeBytes)), cleanText(d.model))
                             .arg(d.removable ? 1 : 0)
                             .arg(d.readOnly ? 1 : 0)
                             .arg(d.eligible ? 1 : 0)
                             .arg(cleanText(d.reason))
                             .arg(d.eligible && d.path == target ? 1 : 0));
            }
            printOut(QStringLiteral("XYLDARA_INSTALLER_DISKS total=%1 eligible=%2 target=%3")
                         .arg(disks.size()).arg(eligible)
                         .arg(target.isEmpty() ? QStringLiteral("none") : target));
        }
        return Ok;
    }

    // plan / install option parsing
    QString diskOpt;
    QString confirmOpt;
    QString userOpt;
    QString passOpt;
    bool hasConfirm = false;
    bool hasUser = false;
    bool hasPassword = false;
    for (int i = 2; i < args.size(); ++i) {
        const QString a = args.at(i);
        if (a == QStringLiteral("--json"))
            continue;
        if (a == QStringLiteral("--disk") || a == QStringLiteral("--confirm-erase")
            || a == QStringLiteral("--user") || a == QStringLiteral("--password")) {
            if (i + 1 >= args.size()) {
                const QString err = QStringLiteral("%1 needs a value").arg(a);
                printErr(err);
                if (json)
                    printOut(compactJson(errorJson(err)));
                return Usage;
            }
            if (a == QStringLiteral("--disk"))
                diskOpt = args.at(++i);
            else if (a == QStringLiteral("--confirm-erase")) {
                confirmOpt = args.at(++i);
                hasConfirm = true;
            } else if (a == QStringLiteral("--user")) {
                userOpt = args.at(++i);
                hasUser = true;
            } else {
                passOpt = args.at(++i);
                hasPassword = true;
            }
            continue;
        }
        const QString err = QStringLiteral("unknown argument: %1").arg(a);
        printErr(err);
        if (json)
            printOut(compactJson(errorJson(err)));
        return Usage;
    }

    if (cmd == QStringLiteral("plan")) {
        if (hasConfirm || hasUser || hasPassword) {
            printErr(QStringLiteral("--confirm-erase, --user, and --password are only valid with install"));
            return Usage;
        }
        const QList<DiskInfo> disks = enumerateDisks();
        DiskInfo target;
        bool found = false;
        if (!diskOpt.isEmpty()) {
            const QString wanted = normalizeDiskPath(diskOpt);
            for (const DiskInfo &d : disks) {
                if (d.path == wanted || d.name == diskOpt) {
                    target = d;
                    found = true;
                    break;
                }
            }
            if (!found) {
                const QString err = QStringLiteral("disk %1 is not a supported target disk "
                                                   "(only whole fixed or removable disks are supported)").arg(diskOpt);
                printErr(err);
                if (json)
                    printOut(indentedJson(errorJson(err)));
                return OpFailed;
            }
            if (!target.eligible) {
                const QString err = QStringLiteral("disk %1 is not eligible: %2").arg(target.path, target.reason);
                printErr(err);
                if (json)
                    printOut(indentedJson(errorJson(err)));
                return OpFailed;
            }
        } else {
            for (const DiskInfo &d : disks) {
                if (d.eligible) {
                    target = d;
                    found = true;
                    break;
                }
            }
            if (!found) {
                const QString err = QStringLiteral("no eligible target disk found (need a whole disk of at least 8 GiB)");
                printErr(err);
                if (json)
                    printOut(indentedJson(errorJson(err)));
                return OpFailed;
            }
        }
        const QJsonObject p = planJson(target);
        printOut(json ? indentedJson(p) : planTextLine(p));
        return Ok;
    }

    if (cmd == QStringLiteral("install")) {
        if (diskOpt.isEmpty() || !hasConfirm) {
            const QString err = QStringLiteral("install needs --disk DEV and --confirm-erase DEV");
            printErr(err);
            if (json)
                printOut(compactJson(errorJson(err, QStringLiteral("args"))));
            return Usage;
        }
        if (!validDiskPath(diskOpt)) {
            const QString err = QStringLiteral("invalid disk path: %1").arg(diskOpt);
            printErr(err);
            if (json)
                printOut(compactJson(errorJson(err, QStringLiteral("args"))));
            return Usage;
        }
        if (confirmOpt != diskOpt) {
            const QString err = QStringLiteral("confirmation mismatch: --confirm-erase must equal --disk "
                                               "(%1); nothing was written").arg(diskOpt);
            printErr(err);
            if (json)
                printOut(compactJson(errorJson(err, QStringLiteral("args"))));
            return Usage;
        }
        if (!hasUser || !hasPassword) {
            const QString err = QStringLiteral("install needs --user NAME and --password PASS; nothing was written");
            printErr(err);
            if (json)
                printOut(compactJson(errorJson(err, QStringLiteral("args"))));
            return Usage;
        }
        QString credError;
        if (!validateCredentials(userOpt, passOpt, &credError)) {
            printErr(credError + QStringLiteral("; nothing was written"));
            if (json)
                printOut(compactJson(errorJson(credError, QStringLiteral("args"))));
            return Usage;
        }
        const InstallResult res = performInstall(diskOpt, userOpt, passOpt, QStringLiteral("cli"));
        const QJsonObject report = resultJson(res, QStringLiteral("cli"));
        writeReportFile(report);
        if (json) {
            printOut(indentedJson(report));
        } else {
            for (const StepResult &s : res.steps) {
                printOut(QStringLiteral("XYLDARA_INSTALLER_STEP name=%1 status=%2 duration_ms=%3 detail=\"%4\"")
                             .arg(s.name, s.ok ? QStringLiteral("ok") : QStringLiteral("failed"))
                             .arg(fmt1(s.ms), s.detail));
            }
            if (res.ok) {
                printOut(QStringLiteral("XYLDARA_INSTALLER_DONE ok=1 disk=%1 root_uuid=%2 esp_uuid=%3 "
                                        "steps=%4 user=%5 duration_s=%6")
                             .arg(res.diskPath, res.rootUuid, res.espUuid)
                             .arg(res.steps.size())
                             .arg(res.user)
                             .arg(fmt1(res.durationMs / 1000.0)));
            } else {
                printOut(QStringLiteral("XYLDARA_INSTALLER_DONE ok=0 disk=%1 failed_step=%2 error=\"%3\"")
                             .arg(diskOpt, res.failedStep, res.error));
            }
        }
        return res.ok ? Ok : OpFailed;
    }

    printErr(QStringLiteral("unknown command: %1").arg(cmd));
    printUsage(stderr);
    return Usage;
}

} // namespace

class InstallerBackend : public QObject
{
    Q_OBJECT
public:
    explicit InstallerBackend(QObject *parent = nullptr) : QObject(parent) {}

signals:
    void installFinished(const QString &resultJson);
    void stepFinished(const QString &name, bool ok, const QString &detail);

public:

    Q_INVOKABLE QString refresh()
    {
        const QJsonObject sys = systemInfoJson();
        const QList<DiskInfo> disks = enumerateDisks();
        const QString target = firstEligiblePath(disks);
        int eligible = 0;
        const QJsonArray arr = disksJson(disks, target, &eligible);
        if (!m_readyPrinted) {
            printOut(QStringLiteral("XYLDARA_INSTALLER_READY version=%1 disks=%2 eligible=%3 target=%4 esp_mib=512")
                         .arg(QString::fromLatin1(kVersion))
                         .arg(disks.size())
                         .arg(eligible)
                         .arg(target.isEmpty() ? QStringLiteral("none") : target));
            m_readyPrinted = true;
        }
        QJsonObject o;
        o.insert(QStringLiteral("ok"), true);
        o.insert(QStringLiteral("system"), sys);
        o.insert(QStringLiteral("disks"), arr);
        o.insert(QStringLiteral("eligible"), eligible);
        o.insert(QStringLiteral("target"), target.isEmpty() ? QJsonValue() : QJsonValue(target));
        QString message;
        if (disks.isEmpty()) {
            message = QStringLiteral("No target disk found. Attach a blank disk of at least 8 GiB.");
        } else if (eligible == 0) {
            message = QStringLiteral("No eligible disk. Need a whole disk of at least 8 GiB that is not mounted.");
        } else {
            message = QStringLiteral("Ready. Target %1 selected. Press Install XYLDARA OS to set your account and install.")
                          .arg(target);
        }
        o.insert(QStringLiteral("message"), message);
        return compactJson(o);
    }

    // Runs the install in a worker thread so the window keeps repainting and
    // answering input. Step and final results come back over queued signals.
    Q_INVOKABLE void startInstall(const QString &diskPath, const QString &userName,
                                  const QString &password, const QString &confirmPassword)
    {
        if (m_busy.load()) {
            emit installFinished(compactJson(errorJson(QStringLiteral("an install is already running"),
                                                       QStringLiteral("busy"))));
            return;
        }
        const QString disk = cleanText(diskPath);
        const QString user = cleanText(userName);
        QString credError;
        if (password != confirmPassword)
            credError = QStringLiteral("passwords do not match");
        else if (!validateCredentials(user, password, &credError))
            ;
        if (!credError.isEmpty()) {
            printOut(QStringLiteral("XYLDARA_INSTALLER_ERROR %1; nothing was written").arg(credError));
            QJsonObject o;
            o.insert(QStringLiteral("ok"), true);
            o.insert(QStringLiteral("statusOk"), false);
            o.insert(QStringLiteral("disk"), disk);
            o.insert(QStringLiteral("steps"), QJsonArray());
            o.insert(QStringLiteral("manifest"), QJsonObject());
            o.insert(QStringLiteral("duration_ms"), 0.0);
            o.insert(QStringLiteral("failed_step"), QStringLiteral("validate"));
            o.insert(QStringLiteral("error"), credError);
            o.insert(QStringLiteral("message"),
                     QStringLiteral("Install failed at step validate: %1; nothing was written.").arg(credError));
            emit installFinished(compactJson(o));
            return;
        }
        m_busy.store(true);
        printOut(QStringLiteral("XYLDARA_INSTALLER_START disk=%1 user=%2").arg(disk, user));
        QThread *worker = QThread::create([this, disk, diskPath, user, password]() {
            const InstallResult res = performInstall(
                diskPath, user, password, QStringLiteral("window"),
                [this](const QString &name, bool ok, const QString &detail) {
                    printOut(QStringLiteral("XYLDARA_INSTALLER_STEP name=%1 ok=%2 detail=\"%3\"")
                                 .arg(name, ok ? QStringLiteral("1") : QStringLiteral("0"), detail));
                    QMetaObject::invokeMethod(this, [this, name, ok, detail]() {
                        emit stepFinished(name, ok, detail);
                    }, Qt::QueuedConnection);
                });
            const QJsonObject report = resultJson(res, QStringLiteral("window"));
            writeReportFile(report);
            int okSteps = 0;
            for (const StepResult &s : res.steps) {
                if (s.ok)
                    ++okSteps;
            }
            printOut(QStringLiteral("XYLDARA_INSTALLER_RUN ok=%1 disk=%2 steps=%3/%4 duration_s=%5 "
                                    "root_uuid=%6 esp_uuid=%7 user=%8")
                         .arg(res.ok ? QStringLiteral("1") : QStringLiteral("0"))
                         .arg(res.diskPath.isEmpty() ? disk : res.diskPath)
                         .arg(okSteps)
                         .arg(res.steps.size())
                         .arg(fmt1(res.durationMs / 1000.0), res.rootUuid, res.espUuid, res.user));
            if (!res.ok)
                printOut(QStringLiteral("XYLDARA_INSTALLER_ERROR %1").arg(res.error));
            m_busy.store(false);

            QJsonObject o;
            o.insert(QStringLiteral("ok"), true);
            o.insert(QStringLiteral("statusOk"), res.ok);
            o.insert(QStringLiteral("disk"), res.diskPath.isEmpty() ? disk : res.diskPath);
            o.insert(QStringLiteral("steps"), report.value(QStringLiteral("steps")));
            o.insert(QStringLiteral("manifest"), res.manifest);
            o.insert(QStringLiteral("duration_ms"), res.durationMs);
            o.insert(QStringLiteral("failed_step"), res.failedStep);
            o.insert(QStringLiteral("error"), res.error);
            QString message;
            if (res.ok) {
                message = QStringLiteral("XYLDARA OS is installed on %1. Sign in as %2. Remove the live medium and boot from the disk.")
                              .arg(res.diskPath, res.user);
            } else {
                message = QStringLiteral("Install failed at step %1: %2").arg(res.failedStep, res.error);
            }
            o.insert(QStringLiteral("message"), message);
            const QString out = compactJson(o);
            QMetaObject::invokeMethod(this, [this, out]() {
                emit installFinished(out);
            }, Qt::QueuedConnection);
        });
        QObject::connect(worker, &QThread::finished, worker, &QObject::deleteLater);
        worker->start();
    }

private:
    bool m_readyPrinted = false;
    std::atomic<bool> m_busy{false};
};

int main(int argc, char **argv)
{
    if (argc > 1) {
        QCoreApplication app(argc, argv);
        app.setApplicationName(QStringLiteral("xyldara-installer"));
        app.setApplicationVersion(QString::fromLatin1(kVersion));
        return runCli(app.arguments());
    }

    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("xyldara-installer"));
    app.setApplicationDisplayName(QStringLiteral("Xyldara Installer"));
    app.setApplicationVersion(QString::fromLatin1(kVersion));
    app.setOrganizationName(QStringLiteral("Xyldara"));

    QFont font(QStringLiteral("DejaVu Sans"));
    font.setPointSize(10);
    app.setFont(font);

    QString qmlDir = qEnvironmentVariable("XYLDARA_INSTALLER_QML");
    if (qmlDir.isEmpty())
        qmlDir = QString::fromLatin1(kQmlDefault);
    const QUrl url = QUrl::fromLocalFile(QDir(qmlDir).filePath(QStringLiteral("main.qml")));
    if (!QFileInfo::exists(url.toLocalFile())) {
        printErr(QStringLiteral("main.qml not found in %1").arg(qmlDir));
        return OpFailed;
    }

    InstallerBackend backend;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("installer"), &backend);
    QObject::connect(&engine, &QQmlApplicationEngine::warnings, &app,
                     [](const QList<QQmlError> &warnings) {
                         for (const QQmlError &warning : warnings) {
                             printErr(QStringLiteral("QML: %1").arg(warning.toString()));
                             printOut(QStringLiteral("XYLDARA_INSTALLER_ERROR qml"));
                         }
                     });
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreated, &app,
        [url](QObject *object, const QUrl &objectUrl) {
            if (!object && objectUrl == url) {
                qCritical() << "xyldara-installer: failed to load" << url.toString();
                printOut(QStringLiteral("XYLDARA_INSTALLER_ERROR qml load failed"));
                QCoreApplication::exit(OpFailed);
            }
        },
        Qt::QueuedConnection);
    engine.load(url);
    if (engine.rootObjects().isEmpty())
        return OpFailed;
    return app.exec();
}

#include "main.moc"
