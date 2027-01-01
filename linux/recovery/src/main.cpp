// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// Xyldara Recovery 0.1.0 preview: recovery environment and read-only recovery
// diagnostics for XYLDARA OS. The "XYLDARA OS Recovery" systemd-boot entry
// boots the live ISO with xyldara.recovery=1; tty1 then runs `xyldara-recovery
// console` (a text recovery console) instead of the login manager and the
// desktop. The tool is local and read-only: it reports boot mode, live root,
// memory, installed components, trusted keys, the Defender database and
// signature, the integrity baseline, the security sysctl baseline, and enabled
// services. Nothing is uploaded and no system setting is changed.
//
// CLI: xyldara-recovery version | help | info [--json] | diagnose [--json] |
//      report [--json] | export <dir> | console
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QProcess>
#include <QStringList>
#include <QSysInfo>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <syslog.h>
#include <unistd.h>

namespace {

const char *kVersion = "0.1.0";
const char *kProduct = "Xyldara Recovery";
const char *kDefaultExportDir = "/tmp/xyldara-recovery-report";
const int kCheckCount = 10;

enum ExitCode {
    Ok = 0,
    Usage = 2,
    OpFailed = 3,
    CheckFailed = 4,
};

using Clock = std::chrono::steady_clock;

double elapsedMs(Clock::time_point start, Clock::time_point end)
{
    return std::chrono::duration<double, std::milli>(end - start).count();
}

double round1(double value)
{
    return std::round(value * 10.0) / 10.0;
}

QString fmt1(double value)
{
    return QString::number(value, 'f', 1);
}

void printOut(const QString &line)
{
    fprintf(stdout, "%s\n", line.toUtf8().constData());
    fflush(stdout);
}

void printErr(const QString &message)
{
    fprintf(stderr, "xyldara-recovery: %s\n", message.toUtf8().constData());
    fflush(stderr);
}

QString readText(const QString &path, int maxBytes = 262144)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    const QByteArray data = file.read(maxBytes);
    return QString::fromUtf8(data);
}

QString cleanText(QString value)
{
    value.replace(QLatin1Char('"'), QLatin1Char('\''));
    value.replace(QLatin1Char('\n'), QLatin1Char(' '));
    value.replace(QLatin1Char('\r'), QLatin1Char(' '));
    return value.simplified();
}

QString quoteText(const QString &value)
{
    return QStringLiteral("\"") + cleanText(value) + QStringLiteral("\"");
}

QJsonObject toolInfo()
{
    QJsonObject tool;
    tool.insert(QStringLiteral("name"), QString::fromLatin1(kProduct));
    tool.insert(QStringLiteral("version"), QString::fromLatin1(kVersion));
    tool.insert(QStringLiteral("preview"), true);
    tool.insert(QStringLiteral("read_only"), true);
    tool.insert(QStringLiteral("local_only"), true);
    return tool;
}

QString osPrettyName()
{
    for (const QString &path : {QStringLiteral("/etc/os-release"), QStringLiteral("/usr/lib/os-release")}) {
        for (const QString &line : readText(path).split(QLatin1Char('\n'))) {
            if (line.startsWith(QLatin1String("PRETTY_NAME="))) {
                QString pretty = line.mid(12).trimmed();
                if (pretty.size() >= 2 && pretty.startsWith(QLatin1Char('"')) && pretty.endsWith(QLatin1Char('"')))
                    pretty = pretty.mid(1, pretty.size() - 2);
                if (!pretty.isEmpty())
                    return pretty;
            }
        }
    }
    return QSysInfo::prettyProductName();
}

// ------------------------------------------------------------- boot and root

QString cmdline()
{
    return cleanText(readText(QStringLiteral("/proc/cmdline")));
}

bool isRecoveryMode()
{
    return cmdline().split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(QStringLiteral("xyldara.recovery=1"));
}

QString bootMode()
{
    return isRecoveryMode() ? QStringLiteral("recovery") : QStringLiteral("normal");
}

struct RootMount {
    bool found = false;
    QString fstype;
    bool archisoLower = false;
};

RootMount rootMount()
{
    RootMount m;
    for (const QString &line : readText(QStringLiteral("/proc/mounts")).split(QLatin1Char('\n'))) {
        const QStringList f = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (f.size() >= 4 && f.at(1) == QLatin1String("/")) {
            m.found = true;
            m.fstype = f.at(2);
            m.archisoLower = line.contains(QLatin1String("lowerdir=/run/archiso/airootfs"));
            break;
        }
    }
    return m;
}

qint64 meminfoKib(const QString &key)
{
    for (const QString &line : readText(QStringLiteral("/proc/meminfo")).split(QLatin1Char('\n'))) {
        if (line.startsWith(key + QLatin1Char(':'))) {
            const QStringList f = line.mid(key.size() + 1).simplified().split(QLatin1Char(' '));
            bool ok = false;
            const qint64 value = f.isEmpty() ? 0 : f.at(0).toLongLong(&ok);
            return ok ? value : 0;
        }
    }
    return 0;
}

int memoryTotalMib()
{
    return static_cast<int>(meminfoKib(QStringLiteral("MemTotal")) / 1024);
}

int memoryAvailableMib()
{
    return static_cast<int>(meminfoKib(QStringLiteral("MemAvailable")) / 1024);
}

int uptimeSeconds()
{
    const QString text = readText(QStringLiteral("/proc/uptime")).trimmed().section(QLatin1Char(' '), 0, 0);
    bool ok = false;
    const double value = text.toDouble(&ok);
    return ok ? static_cast<int>(value) : 0;
}

QJsonObject systemInfo()
{
    QString hostname = readText(QStringLiteral("/proc/sys/kernel/hostname")).trimmed();
    if (hostname.isEmpty())
        hostname = QSysInfo::machineHostName();
    QString kernel = readText(QStringLiteral("/proc/sys/kernel/osrelease")).trimmed();
    if (kernel.isEmpty())
        kernel = QSysInfo::kernelVersion();
    const RootMount root = rootMount();

    QJsonObject system;
    system.insert(QStringLiteral("mode"), bootMode());
    system.insert(QStringLiteral("recovery"), isRecoveryMode());
    system.insert(QStringLiteral("cmdline"), cmdline());
    system.insert(QStringLiteral("os"), osPrettyName());
    system.insert(QStringLiteral("hostname"), hostname);
    system.insert(QStringLiteral("kernel"), kernel);
    system.insert(QStringLiteral("architecture"), QSysInfo::currentCpuArchitecture());
    system.insert(QStringLiteral("memory_total_mib"), memoryTotalMib());
    system.insert(QStringLiteral("memory_available_mib"), memoryAvailableMib());
    system.insert(QStringLiteral("root_filesystem"), root.found ? root.fstype : QStringLiteral("unknown"));
    system.insert(QStringLiteral("uptime_seconds"), uptimeSeconds());
    return system;
}

// ------------------------------------------------------------------ checks

struct CheckResult {
    QString name;
    QString label;
    QString category;
    QString detail;
    bool ok = false;
};

QJsonObject checkToJson(const CheckResult &c)
{
    QJsonObject o;
    o.insert(QStringLiteral("name"), c.name);
    o.insert(QStringLiteral("label"), c.label);
    o.insert(QStringLiteral("category"), c.category);
    o.insert(QStringLiteral("detail"), c.detail);
    o.insert(QStringLiteral("ok"), c.ok);
    return o;
}

const QStringList &componentBinaryNames()
{
    static const QStringList names = {
        QStringLiteral("xyldara-shell"),   QStringLiteral("xyldara-control"),
        QStringLiteral("xyldara-files"),   QStringLiteral("xyldara-store"),
        QStringLiteral("xyldara-browser"), QStringLiteral("xyldara-defender"),
        QStringLiteral("xyldara-xyr"),     QStringLiteral("xyldara-ai"),
        QStringLiteral("xyldara-perf"),    QStringLiteral("xyldara-security"),
        QStringLiteral("xyldara-recovery"), QStringLiteral("xyldara-lockscreen"),
        QStringLiteral("xyldara-hwd"),
    };
    return names;
}

const QStringList &desktopConfigFiles()
{
    static const QStringList files = {
        QStringLiteral("/etc/xdg/labwc/rc.xml"),
        QStringLiteral("/etc/xdg/labwc/autostart"),
        QStringLiteral("/etc/xyldara-login/labwc/rc.xml"),
        QStringLiteral("/etc/pam.d/xyldara-login"),
    };
    return files;
}

const QStringList &enabledUnitLinks()
{
    static const QStringList units = {
        QStringLiteral("NetworkManager.service"),
        QStringLiteral("systemd-resolved.service"),
        QStringLiteral("xyldara-hwd.service"),
    };
    return units;
}

struct KeyTally {
    int count = 0;
    int problems = 0;
    QStringList bad;
};

void scanTrustedKeys(KeyTally *tally)
{
    const QDir etc(QStringLiteral("/etc/xyldara"));
    const QFileInfoList dirs = etc.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
    for (const QFileInfo &sub : dirs) {
        const QString path = sub.absoluteFilePath() + QStringLiteral("/trusted");
        if (!QDir(path).exists())
            continue;
        const QFileInfoList keys = QDir(path).entryInfoList(QStringList() << QStringLiteral("*.pem"),
                                                            QDir::Files | QDir::Hidden | QDir::NoSymLinks);
        for (const QFileInfo &key : keys) {
            ++tally->count;
            struct stat st;
            bool safe = ::lstat(QFile::encodeName(key.absoluteFilePath()).constData(), &st) == 0
                        && S_ISREG(st.st_mode) && st.st_uid == 0 && (st.st_mode & 0022) == 0;
            if (safe) {
                QFile file(key.absoluteFilePath());
                if (file.open(QIODevice::ReadOnly)) {
                    const QByteArray data = file.read(65536);
                    if (data.contains("PRIVATE KEY"))
                        safe = false;
                } else {
                    safe = false;
                }
            }
            if (!safe) {
                ++tally->problems;
                if (tally->bad.size() < 5)
                    tally->bad.append(key.absoluteFilePath());
            }
        }
    }
}

struct IntegrityProbe {
    bool ran = false;
    bool ok = false;
    int checked = 0;
    int mismatches = 0;
    int missing = 0;
    int exitCode = -1;
    QString error;
};

IntegrityProbe runDefenderIntegrity()
{
    IntegrityProbe probe;
    if (!QFileInfo::exists(QStringLiteral("/usr/local/bin/xyldara-defender"))) {
        probe.error = QStringLiteral("xyldara-defender is missing");
        return probe;
    }
    QProcess proc;
    proc.start(QStringLiteral("/usr/local/bin/xyldara-defender"),
               {QStringLiteral("integrity"), QStringLiteral("--json")});
    if (!proc.waitForFinished(15000)) {
        proc.kill();
        probe.error = QStringLiteral("xyldara-defender integrity timed out");
        return probe;
    }
    probe.ran = true;
    probe.exitCode = proc.exitCode();
    const QByteArray out = proc.readAllStandardOutput().trimmed();
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(out, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        probe.error = QStringLiteral("xyldara-defender integrity returned no JSON (exit %1)").arg(probe.exitCode);
        return probe;
    }
    const QJsonObject o = doc.object();
    probe.checked = o.value(QStringLiteral("checked")).toInt();
    probe.mismatches = o.value(QStringLiteral("mismatches")).toArray().size();
    probe.missing = o.value(QStringLiteral("missing")).toArray().size();
    probe.ok = proc.exitStatus() == QProcess::NormalExit && probe.exitCode == 0
               && o.value(QStringLiteral("ok")).toBool() && probe.checked > 0;
    if (!probe.ok)
        probe.error = QStringLiteral("xyldara-defender integrity found %1 mismatches and %2 missing files")
                          .arg(probe.mismatches)
                          .arg(probe.missing);
    return probe;
}

struct DefenderDb {
    bool ok = false;
    int rules = 0;
    int files = 0;
    QStringList missing;
};

DefenderDb scanDefenderDb()
{
    DefenderDb db;
    const QStringList files = {
        QStringLiteral("/etc/xyldara/defender/signatures.json"),
        QStringLiteral("/etc/xyldara/defender/signatures.json.sig"),
        QStringLiteral("/usr/share/xyldara/defender/integrity.sha256"),
        QStringLiteral("/usr/share/xyldara/defender/integrity.sha256.sig"),
    };
    for (const QString &path : files) {
        const QFileInfo info(path);
        if (!info.exists() || !info.isFile() || info.size() == 0)
            db.missing.append(path);
    }
    const QJsonDocument sigDoc = QJsonDocument::fromJson(
        readText(QStringLiteral("/etc/xyldara/defender/signatures.json")).toUtf8());
    if (sigDoc.isObject())
        db.rules = sigDoc.object().value(QStringLiteral("rules")).toArray().size();
    for (const QString &line : readText(QStringLiteral("/usr/share/xyldara/defender/integrity.sha256"))
                                     .split(QLatin1Char('\n'))) {
        if (!line.trimmed().isEmpty())
            ++db.files;
    }
    db.ok = db.missing.isEmpty() && db.rules > 0 && db.files > 0;
    return db;
}

struct SysctlBaseline {
    bool ok = false;
    QString kptr;
    QString dmesg;
};

QString sysctlValue(const QString &text, const QString &key)
{
    for (const QString &line : text.split(QLatin1Char('\n'))) {
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(QLatin1Char('#')) || !trimmed.startsWith(key))
            continue;
        const int eq = trimmed.indexOf(QLatin1Char('='));
        if (eq < 0)
            continue;
        if (trimmed.left(eq).trimmed() == key)
            return trimmed.mid(eq + 1).trimmed();
    }
    return QString();
}

SysctlBaseline scanSecurityBaseline()
{
    SysctlBaseline baseline;
    const QString text = readText(QStringLiteral("/etc/sysctl.d/80-xyldara-security.conf"));
    baseline.kptr = sysctlValue(text, QStringLiteral("kernel.kptr_restrict"));
    baseline.dmesg = sysctlValue(text, QStringLiteral("kernel.dmesg_restrict"));
    baseline.ok = baseline.kptr == QLatin1String("1") && baseline.dmesg == QLatin1String("1");
    return baseline;
}

QList<CheckResult> runChecks()
{
    QList<CheckResult> checks;
    auto add = [&checks](const QString &name, const QString &label, const QString &category, bool ok,
                         const QString &detail) {
        CheckResult c;
        c.name = name;
        c.label = label;
        c.category = category;
        c.detail = detail;
        c.ok = ok;
        checks.append(c);
    };

    // 1. boot_mode
    add(QStringLiteral("boot_mode"), QStringLiteral("Boot mode is detected"), QStringLiteral("system"), true,
        bootMode());

    // 2. live_root
    {
        const RootMount root = rootMount();
        const bool ok = root.found && root.fstype == QLatin1String("overlay") && root.archisoLower;
        QString detail;
        if (ok)
            detail = QStringLiteral("overlay on squashfs");
        else if (!root.found)
            detail = QStringLiteral("root mount not found");
        else
            detail = root.fstype;
        add(QStringLiteral("live_root"), QStringLiteral("The live root is an overlay on squashfs"),
            QStringLiteral("system"), ok, detail);
    }

    // 3. memory
    {
        const int available = memoryAvailableMib();
        add(QStringLiteral("memory"), QStringLiteral("Enough memory is available"), QStringLiteral("system"),
            available >= 256, QStringLiteral("%1 MiB available").arg(available));
    }

    // 4. components
    {
        QStringList missing;
        for (const QString &name : componentBinaryNames()) {
            const QFileInfo info(QStringLiteral("/usr/local/bin/") + name);
            if (!info.exists() || !info.isExecutable())
                missing.append(name);
        }
        const bool ok = missing.isEmpty();
        add(QStringLiteral("components"), QStringLiteral("XYLDARA OS components are installed"),
            QStringLiteral("files"), ok,
            ok ? QStringLiteral("%1 binaries").arg(componentBinaryNames().size())
               : QStringLiteral("missing: %1").arg(missing.join(QLatin1Char(','))));
    }

    // 5. desktop_config
    {
        QStringList missing;
        for (const QString &path : desktopConfigFiles()) {
            if (!QFileInfo::exists(path))
                missing.append(path);
        }
        const bool ok = missing.isEmpty();
        add(QStringLiteral("desktop_config"), QStringLiteral("Desktop and login configuration is present"),
            QStringLiteral("files"), ok,
            ok ? QStringLiteral("%1 files").arg(desktopConfigFiles().size())
               : QStringLiteral("missing: %1").arg(missing.join(QLatin1Char(','))));
    }

    // 6. trusted_keys
    {
        KeyTally tally;
        scanTrustedKeys(&tally);
        const bool ok = tally.count >= 3 && tally.problems == 0;
        add(QStringLiteral("trusted_keys"), QStringLiteral("Trusted signing keys are present and public"),
            QStringLiteral("files"), ok,
            ok ? QStringLiteral("%1 public keys").arg(tally.count)
               : QStringLiteral("%1 keys, %2 problems").arg(tally.count).arg(tally.problems));
    }

    // 7. defender_db
    {
        const DefenderDb db = scanDefenderDb();
        add(QStringLiteral("defender_db"), QStringLiteral("Defender database and integrity baseline are signed"),
            QStringLiteral("integrity"), db.ok,
            db.ok ? QStringLiteral("%1 rules, %2 files").arg(db.rules).arg(db.files)
                  : QStringLiteral("missing: %1").arg(db.missing.join(QLatin1Char(','))));
    }

    // 8. integrity
    {
        const IntegrityProbe probe = runDefenderIntegrity();
        add(QStringLiteral("integrity"), QStringLiteral("System file integrity baseline verifies"),
            QStringLiteral("integrity"), probe.ok,
            probe.ok ? QStringLiteral("%1 files verified").arg(probe.checked) : probe.error);
    }

    // 9. security_baseline
    {
        const SysctlBaseline baseline = scanSecurityBaseline();
        add(QStringLiteral("security_baseline"), QStringLiteral("Security sysctl baseline is installed"),
            QStringLiteral("config"), baseline.ok,
            baseline.ok ? QStringLiteral("kptr_restrict=%1").arg(baseline.kptr)
                        : QStringLiteral("missing kptr_restrict=1 or dmesg_restrict=1"));
    }

    // 10. network_services
    {
        QStringList missing;
        for (const QString &unit : enabledUnitLinks()) {
            if (!QFileInfo::exists(QStringLiteral("/etc/systemd/system/multi-user.target.wants/") + unit))
                missing.append(unit);
        }
        const bool ok = missing.isEmpty();
        add(QStringLiteral("network_services"), QStringLiteral("Network services are enabled"),
            QStringLiteral("config"), ok,
            ok ? QStringLiteral("%1 units enabled").arg(enabledUnitLinks().size())
               : QStringLiteral("missing: %1").arg(missing.join(QLatin1Char(','))));
    }

    return checks;
}

struct DiagnoseRun {
    QList<CheckResult> checks;
    int passed = 0;
    int failed = 0;
    double durationMs = 0.0;
};

DiagnoseRun runDiagnose()
{
    const auto start = Clock::now();
    DiagnoseRun run;
    run.checks = runChecks();
    for (const CheckResult &c : run.checks) {
        if (c.ok)
            ++run.passed;
        else
            ++run.failed;
    }
    run.durationMs = round1(elapsedMs(start, Clock::now()));
    return run;
}

QJsonArray checksJson(const QList<CheckResult> &checks)
{
    QJsonArray array;
    for (const CheckResult &c : checks)
        array.append(checkToJson(c));
    return array;
}

bool runOk(const DiagnoseRun &run)
{
    return run.failed == 0 && run.passed == kCheckCount;
}

QJsonObject diagnoseJson(const DiagnoseRun &run)
{
    QJsonObject o;
    o.insert(QStringLiteral("ok"), runOk(run));
    o.insert(QStringLiteral("tool"), toolInfo());
    o.insert(QStringLiteral("checks"), checksJson(run.checks));
    o.insert(QStringLiteral("passed"), run.passed);
    o.insert(QStringLiteral("failed"), run.failed);
    o.insert(QStringLiteral("duration_ms"), run.durationMs);
    return o;
}

QJsonObject reportJson(const DiagnoseRun &run)
{
    QJsonObject o = diagnoseJson(run);
    o.insert(QStringLiteral("system"), systemInfo());
    return o;
}

QJsonObject infoJson()
{
    QJsonObject o;
    o.insert(QStringLiteral("ok"), true);
    o.insert(QStringLiteral("tool"), toolInfo());
    o.insert(QStringLiteral("system"), systemInfo());
    return o;
}

// ---------------------------------------------------------------- text output

QString infoTextLine()
{
    return QStringLiteral("XYLDARA_RECOVERY_INFO name=%1 version=%2")
        .arg(quoteText(QString::fromLatin1(kProduct)), QString::fromLatin1(kVersion));
}

QString systemTextLine(const QJsonObject &system)
{
    return QStringLiteral("XYLDARA_RECOVERY_SYSTEM hostname=%1 kernel=%2 arch=%3 mode=%4 os=%5 "
                          "memory_total_mib=%6 memory_available_mib=%7 root=%8")
        .arg(cleanText(system.value(QStringLiteral("hostname")).toString()),
             cleanText(system.value(QStringLiteral("kernel")).toString()),
             cleanText(system.value(QStringLiteral("architecture")).toString()),
             cleanText(system.value(QStringLiteral("mode")).toString()),
             quoteText(system.value(QStringLiteral("os")).toString()))
        .arg(system.value(QStringLiteral("memory_total_mib")).toInt())
        .arg(system.value(QStringLiteral("memory_available_mib")).toInt())
        .arg(cleanText(system.value(QStringLiteral("root_filesystem")).toString()));
}

QStringList checkTextLines(const DiagnoseRun &run)
{
    QStringList lines;
    for (const CheckResult &c : run.checks) {
        lines.append(QStringLiteral("XYLDARA_RECOVERY_CHECK name=%1 category=%2 state=%3 detail=%4")
                         .arg(c.name, c.category, c.ok ? QStringLiteral("pass") : QStringLiteral("fail"),
                              quoteText(c.detail)));
    }
    return lines;
}

QString reportTextLine(const DiagnoseRun &run)
{
    return QStringLiteral("XYLDARA_RECOVERY_REPORT ok=%1 passed=%2 failed=%3 duration_ms=%4")
        .arg(runOk(run) ? QStringLiteral("1") : QStringLiteral("0"))
        .arg(run.passed)
        .arg(run.failed)
        .arg(fmt1(run.durationMs));
}

QStringList infoTextLines()
{
    return {infoTextLine(), systemTextLine(systemInfo())};
}

QStringList diagnoseTextLines(const DiagnoseRun &run)
{
    QStringList lines;
    lines.append(infoTextLine());
    lines.append(checkTextLines(run));
    lines.append(reportTextLine(run));
    return lines;
}

QStringList reportTextLines(const DiagnoseRun &run)
{
    QStringList lines;
    lines.append(infoTextLine());
    lines.append(systemTextLine(systemInfo()));
    lines.append(checkTextLines(run));
    lines.append(reportTextLine(run));
    return lines;
}

// -------------------------------------------------------------------- export

struct ExportResult {
    bool ok = false;
    QString dir;
    QString error;
};

ExportResult exportReport(const DiagnoseRun &run, const QString &dirPath)
{
    ExportResult result;
    const QFileInfo dirInfo(dirPath);
    if (!QDir().mkpath(dirPath) || !QFileInfo(dirPath).isDir()) {
        result.error = QStringLiteral("cannot create directory: %1").arg(dirPath);
        return result;
    }
    const QDir dir(dirPath);
    const QString jsonPath = dir.filePath(QStringLiteral("recovery-report.json"));
    const QString textPath = dir.filePath(QStringLiteral("recovery-report.txt"));
    QFile jsonFile(jsonPath);
    if (!jsonFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        result.error = QStringLiteral("cannot write %1").arg(jsonPath);
        return result;
    }
    const QByteArray jsonData = QJsonDocument(reportJson(run)).toJson(QJsonDocument::Indented);
    if (jsonFile.write(jsonData) != jsonData.size()) {
        result.error = QStringLiteral("cannot write %1").arg(jsonPath);
        return result;
    }
    jsonFile.close();
    QFile textFile(textPath);
    if (!textFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        result.error = QStringLiteral("cannot write %1").arg(textPath);
        return result;
    }
    const QByteArray textData = reportTextLines(run).join(QLatin1Char('\n')).toUtf8() + '\n';
    if (textFile.write(textData) != textData.size()) {
        result.error = QStringLiteral("cannot write %1").arg(textPath);
        return result;
    }
    textFile.close();
    result.ok = true;
    result.dir = dirPath;
    return result;
}

// --------------------------------------------------------------------- CLI

void printUsage(FILE *out)
{
    fprintf(out, "xyldara-recovery %s (Xyldara Recovery, XYLDARA OS)\n", kVersion);
    fprintf(out, "Usage:\n");
    fprintf(out, "  xyldara-recovery version\n");
    fprintf(out, "  xyldara-recovery help\n");
    fprintf(out, "  xyldara-recovery info [--json]                boot mode and system snapshot\n");
    fprintf(out, "  xyldara-recovery diagnose [--json]            10 local recovery checks\n");
    fprintf(out, "  xyldara-recovery report [--json]              system snapshot and 10 checks\n");
    fprintf(out, "  xyldara-recovery export <dir>                 write recovery-report.json and .txt\n");
    fprintf(out, "  xyldara-recovery console                      text recovery console (tty1)\n");
}

// ----------------------------------------------------------------- console

bool waitForEnter()
{
    printOut(QStringLiteral("Press Enter to return to the recovery menu."));
    std::string line;
    return static_cast<bool>(std::getline(std::cin, line));
}

void openShell()
{
    printOut(QStringLiteral("Type exit to return to the recovery console."));
    const pid_t pid = ::fork();
    if (pid == 0) {
        ::execl("/bin/bash", "bash", "-i", static_cast<char *>(nullptr));
        ::_exit(127);
    }
    if (pid > 0) {
        int status = 0;
        ::waitpid(pid, &status, 0);
    }
}

bool requestPowerAction(const QString &action)
{
    QProcess proc;
    proc.start(QStringLiteral("systemctl"), {action});
    if (!proc.waitForFinished(15000)) {
        proc.kill();
        return false;
    }
    return proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0;
}

void printConsoleMenu()
{
    printOut(QStringLiteral("================================================================"));
    printOut(QStringLiteral("  XYLDARA OS Recovery 0.1  -  recovery environment"));
    printOut(QStringLiteral("  Local only. Read-only diagnostics. No changes are made."));
    printOut(QStringLiteral("================================================================"));
    printOut(QStringLiteral("  [1] System information"));
    printOut(QStringLiteral("  [2] Run diagnostics (%1 checks)").arg(kCheckCount));
    printOut(QStringLiteral("  [3] Verify system files (Xyldara Defender integrity)"));
    printOut(QStringLiteral("  [4] Export recovery report to %1").arg(QString::fromLatin1(kDefaultExportDir)));
    printOut(QStringLiteral("  [5] Open a root shell"));
    printOut(QStringLiteral("  [6] Reboot"));
    printOut(QStringLiteral("  [7] Power off"));
    fprintf(stdout, "Choice: ");
    fflush(stdout);
}

int runConsole()
{
    const QString ready = QStringLiteral("XYLDARA_RECOVERY_CONSOLE_READY mode=%1 version=%2 checks=%3")
                              .arg(bootMode(), QString::fromLatin1(kVersion))
                              .arg(kCheckCount);
    openlog("xyldara-recovery", LOG_PID, LOG_USER);
    syslog(LOG_INFO, "%s", ready.toUtf8().constData());
    closelog();
    QFile kmsg(QStringLiteral("/dev/kmsg"));
    if (kmsg.open(QIODevice::WriteOnly)) {
        kmsg.write(QStringLiteral("<6>%1\n").arg(ready).toUtf8());
        kmsg.close();
    }

    fputs("\033[2J\033[H", stdout);
    fflush(stdout);
    printOut(QStringLiteral("XYLDARA OS Recovery 0.1 console started. Mode: %1.").arg(bootMode()));
    printOut(QString());

    std::string line;
    for (;;) {
        printConsoleMenu();
        if (!std::getline(std::cin, line))
            return Ok;
        const QString choice = QString::fromStdString(line).trimmed();
        if (choice.isEmpty())
            continue;
        if (choice == QLatin1String("1")) {
            for (const QString &l : infoTextLines())
                printOut(l);
            if (!waitForEnter())
                return Ok;
        } else if (choice == QLatin1String("2")) {
            for (const QString &l : reportTextLines(runDiagnose()))
                printOut(l);
            if (!waitForEnter())
                return Ok;
        } else if (choice == QLatin1String("3")) {
            const IntegrityProbe probe = runDefenderIntegrity();
            if (probe.ok) {
                printOut(QStringLiteral("XYLDARA_RECOVERY_INTEGRITY ok=1 verified=%1 mismatch=0 missing=0")
                             .arg(probe.checked));
            } else if (probe.ran) {
                printOut(QStringLiteral("XYLDARA_RECOVERY_INTEGRITY ok=0 verified=%1 mismatch=%2 missing=%3")
                             .arg(probe.checked)
                             .arg(probe.mismatches)
                             .arg(probe.missing));
                if (!probe.error.isEmpty())
                    printOut(QStringLiteral("XYLDARA_RECOVERY_INTEGRITY_ERROR %1").arg(probe.error));
            } else {
                printOut(QStringLiteral("XYLDARA_RECOVERY_INTEGRITY ok=0 error=%1").arg(quoteText(probe.error)));
            }
            if (!waitForEnter())
                return Ok;
        } else if (choice == QLatin1String("4")) {
            const ExportResult result = exportReport(runDiagnose(), QString::fromLatin1(kDefaultExportDir));
            if (result.ok)
                printOut(QStringLiteral("XYLDARA_RECOVERY_EXPORT dir=%1 files=2").arg(result.dir));
            else
                printOut(QStringLiteral("XYLDARA_RECOVERY_ERROR %1").arg(cleanText(result.error)));
            if (!waitForEnter())
                return Ok;
        } else if (choice == QLatin1String("5")) {
            openShell();
        } else if (choice == QLatin1String("6") || choice == QLatin1String("7")) {
            const bool reboot = choice == QLatin1String("6");
            const QString action = reboot ? QStringLiteral("reboot") : QStringLiteral("poweroff");
            printOut(reboot ? QStringLiteral("Rebooting...") : QStringLiteral("Powering off..."));
            if (requestPowerAction(action)) {
                for (;;)
                    ::pause();
            }
            printOut(QStringLiteral("XYLDARA_RECOVERY_ERROR systemctl %1 failed").arg(action));
            if (!waitForEnter())
                return Ok;
        } else if (choice == QLatin1String("0") || choice == QLatin1String("q")
                   || choice == QLatin1String("quit")) {
            return Ok;
        } else {
            printOut(QStringLiteral("Unknown choice. Enter a number from 1 to 7."));
            if (!waitForEnter())
                return Ok;
        }
    }
}

int runCli(const QStringList &args)
{
    if (args.size() < 2) {
        printUsage(stderr);
        return Usage;
    }
    const QString cmd = args.at(1);
    if (cmd == QLatin1String("version") || cmd == QLatin1String("--version")) {
        if (args.size() != 2) {
            printErr(QStringLiteral("version takes no arguments"));
            return Usage;
        }
        printOut(QStringLiteral("xyldara-recovery %1 (Xyldara Recovery, XYLDARA OS)").arg(QString::fromLatin1(kVersion)));
        return Ok;
    }
    if (cmd == QLatin1String("help") || cmd == QLatin1String("--help") || cmd == QLatin1String("-h")) {
        printUsage(stdout);
        return Ok;
    }
    if (cmd == QLatin1String("info") || cmd == QLatin1String("diagnose") || cmd == QLatin1String("report")) {
        bool json = false;
        for (int i = 2; i < args.size(); ++i) {
            if (args.at(i) == QLatin1String("--json"))
                json = true;
            else {
                printErr(QStringLiteral("unknown option: %1").arg(args.at(i)));
                return Usage;
            }
        }
        if (cmd == QLatin1String("info")) {
            const QJsonObject info = infoJson();
            if (json) {
                printOut(QString::fromUtf8(QJsonDocument(info).toJson(QJsonDocument::Indented)).trimmed());
            } else {
                for (const QString &l : infoTextLines())
                    printOut(l);
            }
            return Ok;
        }
        const DiagnoseRun run = runDiagnose();
        const QJsonObject result = cmd == QLatin1String("diagnose") ? diagnoseJson(run) : reportJson(run);
        if (json) {
            printOut(QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Indented)).trimmed());
        } else {
            const QStringList lines = cmd == QLatin1String("diagnose") ? diagnoseTextLines(run)
                                                                        : reportTextLines(run);
            for (const QString &l : lines)
                printOut(l);
        }
        return runOk(run) ? Ok : CheckFailed;
    }
    if (cmd == QLatin1String("export")) {
        if (args.size() != 3 || args.at(2).startsWith(QLatin1Char('-'))) {
            printErr(QStringLiteral("export needs a target directory"));
            return Usage;
        }
        const ExportResult result = exportReport(runDiagnose(), args.at(2));
        if (!result.ok) {
            printErr(result.error);
            return OpFailed;
        }
        printOut(QStringLiteral("XYLDARA_RECOVERY_EXPORT dir=%1 files=2").arg(result.dir));
        return Ok;
    }
    if (cmd == QLatin1String("console")) {
        if (args.size() != 2) {
            printErr(QStringLiteral("console takes no arguments"));
            return Usage;
        }
        return runConsole();
    }
    printErr(QStringLiteral("unknown command: %1").arg(cmd));
    printUsage(stderr);
    return Usage;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("xyldara-recovery"));
    app.setApplicationVersion(QString::fromLatin1(kVersion));
    return runCli(app.arguments());
}
