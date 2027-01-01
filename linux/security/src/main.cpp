// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// Xyldara Security 0.2.0 preview: a local, read-only security audit for
// XYLDARA OS. It checks account records, file permissions, kernel hardening
// settings, TCP listeners, trusted signing keys, and remote login tools.
// Nothing is uploaded and no system setting is changed. Every audit run
// (CLI, window, or the daily systemd timer) appends one line to the audit
// history file /var/lib/xyldara/security/history.jsonl (last 200 runs).
//
// CLI: xyldara-security version | help | info [--json] |
//      audit [--json] [--no-save] [--source cli|scheduled] |
//      report [--json] | history [--json] [--limit N] [--clear]
// GUI: xyldara-security (no arguments) opens the Qt Quick "Xyldara Security"
//      window. Results and errors are printed as XYLDARA_SECURITY_* markers.
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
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
#include <QStandardPaths>
#include <QStringList>
#include <QSysInfo>
#include <QUrl>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

namespace {

const char *kVersion = "0.2.0";
const char *kProduct = "Xyldara Security";
const char *kQmlDefault = "/usr/share/xyldara/security";
const char *kHistoryDefault = "/var/lib/xyldara/security/history.jsonl";
const int kCheckCount = 14;
const int kHistoryMax = 200;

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
    fprintf(stderr, "xyldara-security: %s\n", message.toUtf8().constData());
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
    tool.insert(QStringLiteral("history"), true);
    tool.insert(QStringLiteral("scheduled"), true);
    return tool;
}

QString compactString(const QJsonObject &object)
{
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

QString modeOctal(mode_t mode)
{
    return QString::number(mode & 0777, 8);
}

QString ownerName(uid_t uid)
{
    return uid == 0 ? QStringLiteral("root") : QString::number(static_cast<uint>(uid));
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

// ---------------------------------------------------------------- account data

struct PasswdEntry {
    QString name;
    QString passwd;
    int uid = -1;
    int gid = -1;
    QString dir;
    QString shell;
};

QList<PasswdEntry> readPasswd()
{
    QList<PasswdEntry> entries;
    for (const QString &line : readText(QStringLiteral("/etc/passwd")).split(QLatin1Char('\n'))) {
        const QStringList f = line.split(QLatin1Char(':'));
        if (f.size() < 7)
            continue;
        bool ok = false;
        const int uid = f.at(2).toInt(&ok);
        if (!ok)
            continue;
        PasswdEntry e;
        e.name = f.at(0);
        e.passwd = f.at(1);
        e.uid = uid;
        e.gid = f.at(3).toInt();
        e.dir = f.at(5);
        e.shell = f.at(6);
        entries.append(e);
    }
    return entries;
}

bool isLoginShell(const QString &shell)
{
    return !(shell.endsWith(QLatin1String("nologin")) || shell.endsWith(QLatin1String("/false"))
             || shell.endsWith(QLatin1String("/sync")) || shell.endsWith(QLatin1String("/shutdown"))
             || shell.endsWith(QLatin1String("/halt")));
}

struct ShadowEntry {
    QString name;
    QString hash;
};

bool readShadow(QList<ShadowEntry> &entries)
{
    QFile file(QStringLiteral("/etc/shadow"));
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray data = file.read(1024 * 1024);
    for (const QString &line : QString::fromUtf8(data).split(QLatin1Char('\n'))) {
        const QStringList f = line.split(QLatin1Char(':'));
        if (f.size() < 2)
            continue;
        ShadowEntry e;
        e.name = f.at(0);
        e.hash = f.at(1);
        entries.append(e);
    }
    return true;
}

QStringList groupsOfUser(const QString &user, int gid)
{
    QStringList out;
    for (const QString &line : readText(QStringLiteral("/etc/group")).split(QLatin1Char('\n'))) {
        const QStringList f = line.split(QLatin1Char(':'));
        if (f.size() < 4)
            continue;
        bool ok = false;
        const int g = f.at(2).toInt(&ok);
        const bool member = f.at(3).split(QLatin1Char(',')).contains(user);
        if (member || (ok && g == gid))
            out.append(f.at(0));
    }
    out.removeDuplicates();
    return out;
}

// Installed systems record the chosen account in /etc/xyldara/install.json.
// The live ISO has no manifest and keeps the preview account policy.
struct InstallInfo {
    bool installed = false;
    QString user;
    QString adminGroup = QStringLiteral("wheel");
    int uid = 1000;
    bool rootLocked = false;
};

InstallInfo readInstallInfo()
{
    InstallInfo info;
    const QString text = readText(QStringLiteral("/etc/xyldara/install.json"));
    if (text.isEmpty())
        return info;
    const QJsonDocument doc = QJsonDocument::fromJson(text.toUtf8());
    if (!doc.isObject())
        return info;
    const QJsonObject o = doc.object();
    const bool isManifest = o.value(QStringLiteral("installer")).toString() == QLatin1String("xyldara-installer")
                            || o.contains(QStringLiteral("user"));
    if (!isManifest)
        return info;
    info.installed = true;
    info.user = o.value(QStringLiteral("user")).toString();
    const QString group = o.value(QStringLiteral("user_admin_group")).toString();
    if (!group.isEmpty())
        info.adminGroup = group;
    const int uid = o.value(QStringLiteral("user_uid")).toInt(1000);
    if (uid > 0)
        info.uid = uid;
    info.rootLocked = o.value(QStringLiteral("root_locked")).toBool(false);
    return info;
}

const PasswdEntry *findPasswd(const QList<PasswdEntry> &passwd, const QString &name)
{
    for (const PasswdEntry &e : passwd) {
        if (e.name == name)
            return &e;
    }
    return nullptr;
}

bool isLockedHash(const QString &hash)
{
    return hash.startsWith(QLatin1Char('!')) || hash.startsWith(QLatin1Char('*'));
}

// ------------------------------------------------------------- file scans

struct WorldWritableTally {
    int count = 0;
    QStringList bad;
};

void scanWorldWritable(const QString &root, WorldWritableTally *tally)
{
    QDirIterator it(root,
                    QDir::AllEntries | QDir::NoDotAndDotDot | QDir::NoSymLinks | QDir::Hidden | QDir::System,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QFileInfo info = it.fileInfo();
        if (info.isSymLink() || !info.isFile())
            continue;
        struct stat st;
        if (::lstat(QFile::encodeName(it.filePath()).constData(), &st) != 0)
            continue;
        if (!S_ISREG(st.st_mode))
            continue;
        if (st.st_mode & S_IWOTH) {
            ++tally->count;
            if (tally->bad.size() < 5)
                tally->bad.append(it.filePath());
        }
    }
}

struct SuidTally {
    int count = 0;
    int unsafe = 0;
    QStringList bad;
};

void scanSuid(const QString &root, SuidTally *tally)
{
    // In Arch /usr/sbin is a symlink to bin; skip symlinked roots so the same
    // binaries are not counted twice.
    if (QFileInfo(root).isSymLink())
        return;
    QDirIterator it(root, QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        struct stat st;
        if (::lstat(QFile::encodeName(it.filePath()).constData(), &st) != 0)
            continue;
        if (!S_ISREG(st.st_mode) || (st.st_mode & (S_ISUID | S_ISGID)) == 0)
            continue;
        ++tally->count;
        if (st.st_uid != 0 || (st.st_mode & S_IWOTH)) {
            ++tally->unsafe;
            if (tally->bad.size() < 5)
                tally->bad.append(it.filePath());
        }
    }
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

// ---------------------------------------------------------------- kernel and network

int readIntFile(const QString &path, bool *ok)
{
    *ok = false;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return -1;
    bool parsed = false;
    const int value = QString::fromUtf8(file.read(256)).trimmed().toInt(&parsed);
    *ok = parsed;
    return parsed ? value : -1;
}

struct ListenerTally {
    int nonLoopback = 0;
    QStringList ports;
    QStringList unexpected;
};

void scanTcpListeners(const QString &path, bool ipv6, ListenerTally *tally)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QStringList lines = QString::fromUtf8(file.read(1024 * 1024)).split(QLatin1Char('\n'));
    for (int i = 1; i < lines.size(); ++i) {
        const QStringList f = lines.at(i).simplified().split(QLatin1Char(' '));
        if (f.size() < 10 || f.at(3) != QLatin1String("0A"))
            continue;
        const QStringList local = f.at(1).split(QLatin1Char(':'));
        if (local.size() != 2)
            continue;
        const QString addr = local.at(0);
        bool ok = false;
        const uint port = local.at(1).toUInt(&ok, 16);
        if (!ok)
            continue;
        const bool loopback = ipv6 ? (addr == QLatin1String("00000000000000000000000001000000"))
                                   : (addr.size() == 8 && addr.endsWith(QLatin1String("7F")));
        if (loopback)
            continue;
        ++tally->nonLoopback;
        const QString portText = QString::number(port);
        if (!tally->ports.contains(portText))
            tally->ports.append(portText);
        if (port != 53 && port != 5355 && !tally->unexpected.contains(portText))
            tally->unexpected.append(portText);
    }
}

// -------------------------------------------------------------------- checks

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

const QStringList &suidDirs()
{
    static const QStringList dirs = {QStringLiteral("/usr/bin"), QStringLiteral("/usr/sbin"),
                                     QStringLiteral("/usr/local/bin")};
    return dirs;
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

    const QList<PasswdEntry> passwd = readPasswd();
    QList<ShadowEntry> shadow;
    const bool shadowOk = readShadow(shadow);
    const InstallInfo install = readInstallInfo();

    // 1. root_password
    {
        QString hash;
        bool found = false;
        for (const ShadowEntry &e : shadow) {
            if (e.name == QLatin1String("root")) {
                hash = e.hash;
                found = true;
                break;
            }
        }
        const QString liveLabel = QStringLiteral("Root account has a password hash");
        if (!shadowOk) {
            add(QStringLiteral("root_password"), liveLabel,
                QStringLiteral("accounts"), false, QStringLiteral("cannot read /etc/shadow (run as root)"));
        } else if (!found) {
            add(QStringLiteral("root_password"), liveLabel,
                QStringLiteral("accounts"), false, QStringLiteral("no root entry"));
        } else if (hash.isEmpty()) {
            add(QStringLiteral("root_password"), liveLabel,
                QStringLiteral("accounts"), false, QStringLiteral("empty password"));
        } else if (isLockedHash(hash)) {
            if (install.installed && install.rootLocked && !install.user.isEmpty()) {
                add(QStringLiteral("root_password"), QStringLiteral("Root account is locked"),
                    QStringLiteral("accounts"), true,
                    QStringLiteral("locked (user %1)").arg(install.user));
            } else {
                add(QStringLiteral("root_password"), liveLabel,
                    QStringLiteral("accounts"), false, QStringLiteral("locked or unhashed"));
            }
        } else if (!hash.startsWith(QLatin1Char('$'))) {
            add(QStringLiteral("root_password"), liveLabel,
                QStringLiteral("accounts"), false, QStringLiteral("locked or unhashed"));
        } else {
            const QString algo = hash.startsWith(QLatin1String("$y$")) ? QStringLiteral("yescrypt")
                                 : hash.startsWith(QLatin1String("$6$")) ? QStringLiteral("sha512")
                                                                          : QStringLiteral("hash set");
            add(QStringLiteral("root_password"), install.installed ? QStringLiteral("Root account has a password hash") : liveLabel,
                QStringLiteral("accounts"), true, algo);
        }
    }

    // 2. empty_passwords
    {
        if (!shadowOk) {
            add(QStringLiteral("empty_passwords"), QStringLiteral("No account has an empty password"),
                QStringLiteral("accounts"), false, QStringLiteral("cannot read /etc/shadow (run as root)"));
        } else {
            int empty = 0;
            for (const ShadowEntry &e : shadow) {
                if (e.hash.isEmpty())
                    ++empty;
            }
            for (const PasswdEntry &e : passwd) {
                if (e.passwd.isEmpty())
                    ++empty;
            }
            add(QStringLiteral("empty_passwords"), QStringLiteral("No account has an empty password"),
                QStringLiteral("accounts"), empty == 0 && !shadow.isEmpty(),
                QStringLiteral("%1 empty of %2").arg(empty).arg(shadow.size()));
        }
    }

    // 3. uid0_accounts
    {
        QStringList uid0;
        for (const PasswdEntry &e : passwd) {
            if (e.uid == 0)
                uid0.append(e.name);
        }
        const bool ok = uid0.size() == 1 && uid0.at(0) == QLatin1String("root");
        add(QStringLiteral("uid0_accounts"), QStringLiteral("Only root has UID 0"), QStringLiteral("accounts"), ok,
            ok ? QStringLiteral("root only") : (uid0.isEmpty() ? QStringLiteral("no UID 0 account") : uid0.join(QLatin1Char(','))));
    }

    // 4. shadow_permissions
    {
        struct stat st;
        const bool have = ::stat("/etc/shadow", &st) == 0;
        const bool ok = have && S_ISREG(st.st_mode) && st.st_uid == 0 && (st.st_mode & 0077) == 0;
        add(QStringLiteral("shadow_permissions"), QStringLiteral("/etc/shadow is private to root"),
            QStringLiteral("accounts"), ok,
            have ? QStringLiteral("mode %1, %2").arg(modeOctal(st.st_mode), ownerName(st.st_uid))
                 : QStringLiteral("missing"));
    }

    // 5. xyldara_groups (name kept for report compatibility). Live: the
    // preview account xyldara must not be an admin. Installed: the chosen
    // user must be in wheel, and no other regular user may be an admin.
    {
        static const QStringList adminNames = {QStringLiteral("wheel"), QStringLiteral("sudo"),
                                               QStringLiteral("root"), QStringLiteral("admin"),
                                               QStringLiteral("adm"), QStringLiteral("staff")};
        if (install.installed) {
            const QString label = QStringLiteral("%1 is in the %2 admin group")
                                      .arg(install.user.isEmpty() ? QStringLiteral("installed user") : install.user,
                                           install.adminGroup);
            const PasswdEntry *user = install.user.isEmpty() ? nullptr : findPasswd(passwd, install.user);
            if (!user) {
                add(QStringLiteral("xyldara_groups"), label, QStringLiteral("accounts"), false,
                    QStringLiteral("account missing"));
            } else {
                QStringList admin;
                for (const QString &g : groupsOfUser(install.user, user->gid)) {
                    if (adminNames.contains(g))
                        admin.append(g);
                }
                QStringList otherAdmins;
                for (const PasswdEntry &e : passwd) {
                    if (e.name == install.user || e.uid < 1000 || e.uid == 65534)
                        continue;
                    for (const QString &g : groupsOfUser(e.name, e.gid)) {
                        if (adminNames.contains(g)) {
                            otherAdmins.append(e.name);
                            break;
                        }
                    }
                }
                if (!admin.contains(install.adminGroup)) {
                    add(QStringLiteral("xyldara_groups"), label, QStringLiteral("accounts"), false,
                        admin.isEmpty() ? QStringLiteral("not in %1").arg(install.adminGroup)
                                        : QStringLiteral("not in %1 (in %2)")
                                              .arg(install.adminGroup, admin.join(QLatin1Char(','))));
                } else if (!otherAdmins.isEmpty()) {
                    add(QStringLiteral("xyldara_groups"), label, QStringLiteral("accounts"), false,
                        QStringLiteral("other admin: %1").arg(otherAdmins.join(QLatin1Char(','))));
                } else {
                    add(QStringLiteral("xyldara_groups"), label, QStringLiteral("accounts"), true,
                        QStringLiteral("%1 in %2").arg(install.user, admin.join(QLatin1Char(','))));
                }
            }
        } else {
            const PasswdEntry *xy = findPasswd(passwd, QStringLiteral("xyldara"));
            if (!xy) {
                add(QStringLiteral("xyldara_groups"), QStringLiteral("xyldara is not in an admin group"),
                    QStringLiteral("accounts"), false, QStringLiteral("account missing"));
            } else {
                QStringList admin;
                for (const QString &g : groupsOfUser(QStringLiteral("xyldara"), xy->gid)) {
                    if (adminNames.contains(g))
                        admin.append(g);
                }
                add(QStringLiteral("xyldara_groups"), QStringLiteral("xyldara is not in an admin group"),
                    QStringLiteral("accounts"), admin.isEmpty(),
                    admin.isEmpty() ? QStringLiteral("not in wheel/sudo")
                                    : QStringLiteral("in %1").arg(admin.join(QLatin1Char(','))));
            }
        }
    }

    // 6. world_writable
    {
        WorldWritableTally tally;
        for (const QString &root : {QStringLiteral("/etc"), QStringLiteral("/usr/local/bin"),
                                    QStringLiteral("/usr/share/xyldara")})
            scanWorldWritable(root, &tally);
        add(QStringLiteral("world_writable"), QStringLiteral("No world-writable files in system paths"),
            QStringLiteral("files"), tally.count == 0,
            tally.count == 0 ? QStringLiteral("0 files")
                             : QStringLiteral("%1 files: %2").arg(tally.count).arg(tally.bad.join(QStringLiteral(", "))));
    }

    // 7. suid_safe
    {
        SuidTally tally;
        for (const QString &root : suidDirs())
            scanSuid(root, &tally);
        const bool ok = tally.count > 0 && tally.unsafe == 0;
        QString detail;
        if (ok)
            detail = QStringLiteral("%1 binaries").arg(tally.count);
        else if (tally.count == 0)
            detail = QStringLiteral("no SUID/SGID binaries found");
        else
            detail = QStringLiteral("%1 unsafe of %2: %3").arg(tally.unsafe).arg(tally.count).arg(tally.bad.join(QStringLiteral(", ")));
        add(QStringLiteral("suid_safe"), QStringLiteral("SUID/SGID binaries are safe"), QStringLiteral("files"), ok,
            detail);
    }

    // 8. home_permissions
    {
        if (install.installed) {
            const PasswdEntry *user = install.user.isEmpty() ? nullptr : findPasswd(passwd, install.user);
            const QString home = user && !user->dir.isEmpty() ? user->dir
                                                             : (install.user.isEmpty() ? QString()
                                                                                       : QStringLiteral("/home/%1").arg(install.user));
            const QString label = home.isEmpty() ? QStringLiteral("User home directory is private")
                                                 : QStringLiteral("%1 is private").arg(home);
            if (!user || home.isEmpty()) {
                add(QStringLiteral("home_permissions"), label, QStringLiteral("files"), false,
                    QStringLiteral("account missing"));
            } else {
                struct stat st;
                const bool have = ::lstat(QFile::encodeName(home).constData(), &st) == 0;
                const bool ok = have && S_ISDIR(st.st_mode) && st.st_uid == static_cast<uid_t>(user->uid)
                                && (st.st_mode & 0077) == 0;
                add(QStringLiteral("home_permissions"), label, QStringLiteral("files"), ok,
                    have ? QStringLiteral("mode %1, %2").arg(modeOctal(st.st_mode),
                                                             st.st_uid == static_cast<uid_t>(user->uid)
                                                                 ? install.user
                                                                 : QString::number(static_cast<uint>(st.st_uid)))
                         : QStringLiteral("missing"));
            }
        } else {
            struct stat st;
            const bool have = ::lstat("/home/xyldara", &st) == 0;
            const bool ok = have && S_ISDIR(st.st_mode) && st.st_uid == 1000 && (st.st_mode & 0077) == 0;
            add(QStringLiteral("home_permissions"), QStringLiteral("/home/xyldara is private"), QStringLiteral("files"),
                ok,
                have ? QStringLiteral("mode %1, %2").arg(modeOctal(st.st_mode),
                                                         st.st_uid == 1000 ? QStringLiteral("xyldara") : QString::number(static_cast<uint>(st.st_uid)))
                     : QStringLiteral("missing"));
        }
    }

    // 9. trusted_keys
    {
        KeyTally tally;
        scanTrustedKeys(&tally);
        const bool ok = tally.count >= 3 && tally.problems == 0;
        add(QStringLiteral("trusted_keys"), QStringLiteral("Trusted keys are root-owned and read-only"),
            QStringLiteral("keys"), ok,
            ok ? QStringLiteral("%1 public keys").arg(tally.count)
               : QStringLiteral("%1 keys, %2 problems").arg(tally.count).arg(tally.problems));
    }

    // 10. aslr
    {
        bool okRead = false;
        const int value = readIntFile(QStringLiteral("/proc/sys/kernel/randomize_va_space"), &okRead);
        add(QStringLiteral("aslr"), QStringLiteral("ASLR is enabled"), QStringLiteral("kernel"),
            okRead && value == 2,
            okRead ? QStringLiteral("value %1").arg(value) : QStringLiteral("unavailable"));
    }

    // 11. dmesg_restrict
    {
        bool okRead = false;
        const int value = readIntFile(QStringLiteral("/proc/sys/kernel/dmesg_restrict"), &okRead);
        add(QStringLiteral("dmesg_restrict"), QStringLiteral("Kernel logs are root-only"), QStringLiteral("kernel"),
            okRead && value == 1,
            okRead ? QStringLiteral("value %1").arg(value) : QStringLiteral("unavailable"));
    }

    // 12. kptr_restrict
    {
        bool okRead = false;
        const int value = readIntFile(QStringLiteral("/proc/sys/kernel/kptr_restrict"), &okRead);
        add(QStringLiteral("kptr_restrict"), QStringLiteral("Kernel pointers are hidden"), QStringLiteral("kernel"),
            okRead && value >= 1,
            okRead ? QStringLiteral("value %1").arg(value) : QStringLiteral("unavailable"));
    }

    // 13. listening_sockets
    {
        ListenerTally tally;
        scanTcpListeners(QStringLiteral("/proc/net/tcp"), false, &tally);
        scanTcpListeners(QStringLiteral("/proc/net/tcp6"), true, &tally);
        const bool ok = tally.unexpected.isEmpty();
        QString detail;
        if (!ok)
            detail = QStringLiteral("unexpected port %1").arg(tally.unexpected.join(QLatin1Char(',')));
        else if (tally.nonLoopback == 0)
            detail = QStringLiteral("0 non-loopback");
        else
            detail = QStringLiteral("%1 non-loopback (%2)").arg(tally.nonLoopback).arg(tally.ports.join(QLatin1Char(',')));
        add(QStringLiteral("listening_sockets"), QStringLiteral("No unexpected TCP listeners"),
            QStringLiteral("network"), ok, detail);
    }

    // 14. remote_login
    {
        bool sshd = !QStandardPaths::findExecutable(QStringLiteral("sshd")).isEmpty();
        for (const QString &path : {QStringLiteral("/usr/bin/sshd"), QStringLiteral("/usr/sbin/sshd"),
                                    QStringLiteral("/usr/local/bin/sshd"), QStringLiteral("/usr/local/sbin/sshd")}) {
            if (QFileInfo::exists(path))
                sshd = true;
        }
        add(QStringLiteral("remote_login"), QStringLiteral("No SSH server is installed"), QStringLiteral("network"),
            !sshd, sshd ? QStringLiteral("sshd present") : QStringLiteral("no sshd binary"));
    }

    return checks;
}

// -------------------------------------------------------------- system snapshot
QJsonObject systemInfo()
{
    const QList<PasswdEntry> passwd = readPasswd();
    int accounts = 0;
    int uid0 = 0;
    for (const PasswdEntry &e : passwd) {
        if (isLoginShell(e.shell))
            ++accounts;
        if (e.uid == 0)
            ++uid0;
    }
    SuidTally suid;
    for (const QString &root : suidDirs())
        scanSuid(root, &suid);
    KeyTally keys;
    scanTrustedKeys(&keys);

    QString hostname = readText(QStringLiteral("/proc/sys/kernel/hostname")).trimmed();
    if (hostname.isEmpty())
        hostname = QSysInfo::machineHostName();
    QString kernel = readText(QStringLiteral("/proc/sys/kernel/osrelease")).trimmed();
    if (kernel.isEmpty())
        kernel = QSysInfo::kernelVersion();

    QJsonObject system;
    system.insert(QStringLiteral("os"), osPrettyName());
    system.insert(QStringLiteral("hostname"), hostname);
    system.insert(QStringLiteral("kernel"), kernel);
    system.insert(QStringLiteral("architecture"), QSysInfo::currentCpuArchitecture());
    system.insert(QStringLiteral("accounts"), accounts);
    system.insert(QStringLiteral("uid0_accounts"), uid0);
    system.insert(QStringLiteral("suid_files"), suid.count);
    system.insert(QStringLiteral("trusted_keys"), keys.count);
    return system;
}

struct AuditRun {
    QList<CheckResult> checks;
    int passed = 0;
    int failed = 0;
    double durationMs = 0.0;
};

AuditRun runAudit()
{
    const auto start = Clock::now();
    AuditRun run;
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

QJsonObject auditJson(const AuditRun &run)
{
    QJsonObject o;
    o.insert(QStringLiteral("ok"), run.failed == 0 && run.passed == kCheckCount);
    o.insert(QStringLiteral("tool"), toolInfo());
    o.insert(QStringLiteral("checks"), checksJson(run.checks));
    o.insert(QStringLiteral("passed"), run.passed);
    o.insert(QStringLiteral("failed"), run.failed);
    o.insert(QStringLiteral("duration_ms"), run.durationMs);
    return o;
}

QJsonObject reportJson(const AuditRun &run)
{
    QJsonObject o = auditJson(run);
    o.insert(QStringLiteral("system"), systemInfo());
    return o;
}

// ------------------------------------------------------- history and schedule
QString historyPath()
{
    const QString env = qEnvironmentVariable("XYLDARA_SECURITY_HISTORY");
    return env.isEmpty() ? QString::fromLatin1(kHistoryDefault) : env;
}

QList<QJsonObject> historyLoad()
{
    QList<QJsonObject> entries;
    QFile file(historyPath());
    if (!file.open(QIODevice::ReadOnly))
        return entries;
    while (!file.atEnd()) {
        const QByteArray line = file.readLine().trimmed();
        if (line.isEmpty())
            continue;
        const QJsonDocument doc = QJsonDocument::fromJson(line);
        if (doc.isObject())
            entries.append(doc.object());
    }
    return entries;
}

QJsonObject historyEntry(const AuditRun &run, const QString &source)
{
    QJsonObject e;
    e.insert(QStringLiteral("time"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    e.insert(QStringLiteral("source"), source);
    e.insert(QStringLiteral("passed"), run.passed);
    e.insert(QStringLiteral("failed"), run.failed);
    e.insert(QStringLiteral("ok"), run.failed == 0 && run.passed == kCheckCount);
    e.insert(QStringLiteral("duration_ms"), run.durationMs);
    return e;
}

bool historyAppend(const AuditRun &run, const QString &source, int *totalOut)
{
    QList<QJsonObject> entries = historyLoad();
    entries.append(historyEntry(run, source));
    while (entries.size() > kHistoryMax)
        entries.removeFirst();
    const QString path = historyPath();
    const QFileInfo info(path);
    if (!info.absoluteDir().exists() && !QDir().mkpath(info.absolutePath()))
        return false;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    for (const QJsonObject &e : entries) {
        file.write(QJsonDocument(e).toJson(QJsonDocument::Compact));
        file.write("\n");
    }
    file.close();
    if (file.error() != QFileDevice::NoError)
        return false;
    if (totalOut)
        *totalOut = entries.size();
    return true;
}

QJsonObject historySummary()
{
    const QList<QJsonObject> entries = historyLoad();
    QJsonObject o;
    o.insert(QStringLiteral("path"), historyPath());
    o.insert(QStringLiteral("total"), entries.size());
    o.insert(QStringLiteral("last"), entries.isEmpty() ? QJsonValue(QJsonValue::Null)
                                                        : QJsonValue(entries.last()));
    return o;
}

QJsonObject scheduleInfo()
{
    QJsonObject o;
    o.insert(QStringLiteral("unit"), QStringLiteral("xyldara-security-audit.timer"));
    o.insert(QStringLiteral("service"), QStringLiteral("xyldara-security-audit.service"));
    o.insert(QStringLiteral("calendar"), QStringLiteral("daily"));
    o.insert(QStringLiteral("enabled"),
             QFileInfo::exists(QStringLiteral("/etc/systemd/system/timers.target.wants/xyldara-security-audit.timer")));
    bool active = false;
    QString next;
    QProcess proc;
    proc.start(QStringLiteral("systemctl"),
               {QStringLiteral("show"), QStringLiteral("xyldara-security-audit.timer"),
                QStringLiteral("-p"), QStringLiteral("ActiveState"),
                QStringLiteral("-p"), QStringLiteral("NextElapseUSecRealtime")});
    if (proc.waitForFinished(1500)) {
        const QString out = QString::fromUtf8(proc.readAllStandardOutput());
        for (const QString &line : out.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            if (line.startsWith(QLatin1String("ActiveState=")))
                active = line.mid(12).trimmed() == QLatin1String("active");
            else if (line.startsWith(QLatin1String("NextElapseUSecRealtime=")))
                next = line.mid(23).trimmed();
        }
    } else {
        proc.kill();
        proc.waitForFinished(300);
    }
    o.insert(QStringLiteral("active"), active);
    o.insert(QStringLiteral("next"), next);
    return o;
}

QJsonObject infoJson()
{
    QJsonObject o;
    o.insert(QStringLiteral("ok"), true);
    o.insert(QStringLiteral("tool"), toolInfo());
    o.insert(QStringLiteral("system"), systemInfo());
    o.insert(QStringLiteral("history"), historySummary());
    o.insert(QStringLiteral("schedule"), scheduleInfo());
    return o;
}

// ------------------------------------------------------------------ text output
QString systemTextLine(const QJsonObject &system)
{
    return QStringLiteral("XYLDARA_SECURITY_SYSTEM hostname=%1 kernel=%2 arch=%3 os=%4 accounts=%5 uid0=%6 "
                          "suid=%7 trusted_keys=%8")
        .arg(cleanText(system.value(QStringLiteral("hostname")).toString()),
             cleanText(system.value(QStringLiteral("kernel")).toString()),
             cleanText(system.value(QStringLiteral("architecture")).toString()),
             quoteText(system.value(QStringLiteral("os")).toString()))
        .arg(system.value(QStringLiteral("accounts")).toInt())
        .arg(system.value(QStringLiteral("uid0_accounts")).toInt())
        .arg(system.value(QStringLiteral("suid_files")).toInt())
        .arg(system.value(QStringLiteral("trusted_keys")).toInt());
}

QStringList checkTextLines(const AuditRun &run)
{
    QStringList lines;
    for (const CheckResult &c : run.checks) {
        lines.append(QStringLiteral("XYLDARA_SECURITY_CHECK name=%1 category=%2 state=%3 detail=%4")
                         .arg(c.name, c.category, c.ok ? QStringLiteral("pass") : QStringLiteral("fail"),
                              quoteText(c.detail)));
    }
    return lines;
}

// ------------------------------------------------------------------------ CLI
void printUsage(FILE *out)
{
    fprintf(out, "xyldara-security %s (Xyldara Security, XYLDARA OS)\n", kVersion);
    fprintf(out, "Usage:\n");
    fprintf(out, "  xyldara-security                     open the Xyldara Security window\n");
    fprintf(out, "  xyldara-security version\n");
    fprintf(out, "  xyldara-security info [--json]       system snapshot, schedule, history\n");
    fprintf(out, "  xyldara-security audit [--json] [--no-save] [--source cli|scheduled]\n");
    fprintf(out, "                                       14 local security checks; saves one history line\n");
    fprintf(out, "  xyldara-security report [--json]     system snapshot and 14 security checks\n");
    fprintf(out, "  xyldara-security history [--json] [--limit N] [--clear]\n");
    fprintf(out, "                                       audit history, newest first (default limit 10)\n");
}

int runCli(const QStringList &args)
{
    if (args.size() < 2) {
        printUsage(stderr);
        return Usage;
    }
    const QString cmd = args.at(1);
    if (cmd == QLatin1String("version") || cmd == QLatin1String("--version")) {
        printOut(QStringLiteral("xyldara-security %1 (Xyldara Security, XYLDARA OS)").arg(QString::fromLatin1(kVersion)));
        return Ok;
    }
    if (cmd == QLatin1String("help") || cmd == QLatin1String("--help") || cmd == QLatin1String("-h")) {
        printUsage(stdout);
        return Ok;
    }
    if (cmd == QLatin1String("info")) {
        bool json = false;
        for (int i = 2; i < args.size(); ++i) {
            if (args.at(i) == QLatin1String("--json"))
                json = true;
            else {
                printErr(QStringLiteral("unknown option: %1").arg(args.at(i)));
                return Usage;
            }
        }
        const QJsonObject info = infoJson();
        if (json) {
            printOut(QString::fromUtf8(QJsonDocument(info).toJson(QJsonDocument::Indented)).trimmed());
        } else {
            const QJsonObject tool = info.value(QStringLiteral("tool")).toObject();
            printOut(QStringLiteral("XYLDARA_SECURITY_INFO name=%1 version=%2")
                         .arg(quoteText(tool.value(QStringLiteral("name")).toString()),
                              tool.value(QStringLiteral("version")).toString()));
            printOut(systemTextLine(info.value(QStringLiteral("system")).toObject()));
        }
        return Ok;
    }
    if (cmd == QLatin1String("audit") || cmd == QLatin1String("report")) {
        const bool auditCmd = cmd == QLatin1String("audit");
        bool json = false;
        bool save = true;
        QString source = QStringLiteral("cli");
        for (int i = 2; i < args.size(); ++i) {
            const QString a = args.at(i);
            if (a == QLatin1String("--json")) {
                json = true;
            } else if (a == QLatin1String("--no-save") && auditCmd) {
                save = false;
            } else if (a == QLatin1String("--source") && auditCmd) {
                if (i + 1 >= args.size()) {
                    printErr(QStringLiteral("missing value for --source"));
                    return Usage;
                }
                source = args.at(++i);
                if (source != QLatin1String("cli") && source != QLatin1String("scheduled")) {
                    printErr(QStringLiteral("invalid source: %1").arg(source));
                    return Usage;
                }
            } else {
                printErr(QStringLiteral("unknown option: %1").arg(a));
                return Usage;
            }
        }
        const AuditRun run = runAudit();
        QJsonObject result = auditCmd ? auditJson(run) : reportJson(run);
        bool saved = false;
        int entries = 0;
        if (auditCmd) {
            entries = historyLoad().size();
            if (save)
                saved = historyAppend(run, source, &entries);
            QJsonObject h;
            h.insert(QStringLiteral("saved"), saved);
            h.insert(QStringLiteral("no_save"), !save);
            h.insert(QStringLiteral("entries"), entries);
            h.insert(QStringLiteral("source"), source);
            result.insert(QStringLiteral("history"), h);
        }
        if (json) {
            printOut(QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Indented)).trimmed());
        } else {
            const QJsonObject tool = result.value(QStringLiteral("tool")).toObject();
            printOut(QStringLiteral("XYLDARA_SECURITY_INFO name=%1 version=%2")
                         .arg(quoteText(tool.value(QStringLiteral("name")).toString()),
                              tool.value(QStringLiteral("version")).toString()));
            if (result.contains(QStringLiteral("system")))
                printOut(systemTextLine(result.value(QStringLiteral("system")).toObject()));
            for (const QString &line : checkTextLines(run))
                printOut(line);
            printOut(QStringLiteral("XYLDARA_SECURITY_REPORT ok=%1 passed=%2 failed=%3 duration_ms=%4")
                         .arg(run.failed == 0 && run.passed == kCheckCount ? QStringLiteral("1") : QStringLiteral("0"))
                         .arg(run.passed)
                         .arg(run.failed)
                         .arg(fmt1(run.durationMs)));
            if (auditCmd)
                printOut(QStringLiteral("XYLDARA_SECURITY_HISTORY_SAVED saved=%1 entries=%2 source=%3")
                             .arg(saved ? QStringLiteral("1") : QStringLiteral("0"))
                             .arg(entries)
                             .arg(source));
        }
        return run.failed == 0 && run.passed == kCheckCount ? Ok : CheckFailed;
    }
    if (cmd == QLatin1String("history")) {
        bool json = false;
        bool clear = false;
        int limit = 10;
        for (int i = 2; i < args.size(); ++i) {
            const QString a = args.at(i);
            if (a == QLatin1String("--json")) {
                json = true;
            } else if (a == QLatin1String("--clear")) {
                clear = true;
            } else if (a == QLatin1String("--limit")) {
                if (i + 1 >= args.size()) {
                    printErr(QStringLiteral("missing value for --limit"));
                    return Usage;
                }
                bool okNum = false;
                limit = args.at(++i).toInt(&okNum);
                if (!okNum || limit < 1 || limit > kHistoryMax) {
                    printErr(QStringLiteral("--limit must be 1..%1").arg(kHistoryMax));
                    return Usage;
                }
            } else {
                printErr(QStringLiteral("unknown option: %1").arg(a));
                return Usage;
            }
        }
        if (clear) {
            const QString path = historyPath();
            if (QFileInfo::exists(path) && !QFile::remove(path)) {
                printErr(QStringLiteral("cannot remove %1").arg(path));
                return OpFailed;
            }
            if (json) {
                QJsonObject o;
                o.insert(QStringLiteral("ok"), true);
                o.insert(QStringLiteral("tool"), toolInfo());
                o.insert(QStringLiteral("cleared"), true);
                o.insert(QStringLiteral("path"), path);
                o.insert(QStringLiteral("total"), 0);
                o.insert(QStringLiteral("count"), 0);
                o.insert(QStringLiteral("entries"), QJsonArray());
                printOut(QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Indented)).trimmed());
            } else {
                printOut(QStringLiteral("XYLDARA_SECURITY_HISTORY_CLEARED ok=1 path=%1").arg(quoteText(path)));
            }
            return Ok;
        }
        const QList<QJsonObject> all = historyLoad();
        QList<QJsonObject> shown;
        for (int i = all.size() - 1; i >= 0 && shown.size() < limit; --i)
            shown.append(all.at(i));
        if (json) {
            QJsonArray arr;
            for (const QJsonObject &e : shown)
                arr.append(e);
            QJsonObject o;
            o.insert(QStringLiteral("ok"), true);
            o.insert(QStringLiteral("tool"), toolInfo());
            o.insert(QStringLiteral("path"), historyPath());
            o.insert(QStringLiteral("total"), all.size());
            o.insert(QStringLiteral("count"), shown.size());
            o.insert(QStringLiteral("entries"), arr);
            printOut(QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Indented)).trimmed());
        } else {
            printOut(QStringLiteral("XYLDARA_SECURITY_HISTORY entries=%1 shown=%2")
                         .arg(all.size())
                         .arg(shown.size()));
            int idx = 0;
            for (const QJsonObject &e : shown) {
                ++idx;
                printOut(QStringLiteral("XYLDARA_SECURITY_HISTORY_ENTRY index=%1 time=%2 source=%3 "
                                        "passed=%4 failed=%5 ok=%6 duration_ms=%7")
                             .arg(idx)
                             .arg(e.value(QStringLiteral("time")).toString(),
                                  e.value(QStringLiteral("source")).toString())
                             .arg(e.value(QStringLiteral("passed")).toInt())
                             .arg(e.value(QStringLiteral("failed")).toInt())
                             .arg(e.value(QStringLiteral("ok")).toBool() ? QStringLiteral("1")
                                                                          : QStringLiteral("0"))
                             .arg(fmt1(e.value(QStringLiteral("duration_ms")).toDouble())));
            }
            printOut(QStringLiteral("XYLDARA_SECURITY_HISTORY_END entries=%1").arg(all.size()));
        }
        return Ok;
    }
    printErr(QStringLiteral("unknown command: %1").arg(cmd));
    printUsage(stderr);
    return Usage;
}

} // namespace

class SecurityBackend : public QObject
{
    Q_OBJECT
public:
    explicit SecurityBackend(QObject *parent = nullptr) : QObject(parent) {}

    Q_INVOKABLE QString refresh()
    {
        const QJsonObject system = systemInfo();
        const QJsonObject schedule = scheduleInfo();
        const QJsonObject history = historySummary();
        if (!m_readyPrinted) {
            printOut(QStringLiteral("XYLDARA_SECURITY_READY version=%1 checks=%2 accounts=%3 uid0=%4 suid=%5 trusted_keys=%6 history=%7 schedule=%8")
                         .arg(QString::fromLatin1(kVersion))
                         .arg(kCheckCount)
                         .arg(system.value(QStringLiteral("accounts")).toInt())
                         .arg(system.value(QStringLiteral("uid0_accounts")).toInt())
                         .arg(system.value(QStringLiteral("suid_files")).toInt())
                         .arg(system.value(QStringLiteral("trusted_keys")).toInt())
                         .arg(history.value(QStringLiteral("total")).toInt())
                         .arg(schedule.value(QStringLiteral("enabled")).toBool() ? QStringLiteral("enabled")
                                                                                    : QStringLiteral("disabled")));
            m_readyPrinted = true;
        }
        QJsonObject o;
        o.insert(QStringLiteral("ok"), true);
        o.insert(QStringLiteral("system"), system);
        o.insert(QStringLiteral("history"), history);
        o.insert(QStringLiteral("schedule"), schedule);
        o.insert(QStringLiteral("message"),
                 QStringLiteral("Ready. %1 security checks. Press Run audit.").arg(kCheckCount));
        return compactString(o);
    }

    Q_INVOKABLE QString run()
    {
        const AuditRun run = runAudit();
        const bool ok = run.failed == 0 && run.passed == kCheckCount;
        int entries = 0;
        const bool saved = historyAppend(run, QStringLiteral("window"), &entries);
        printOut(QStringLiteral("XYLDARA_SECURITY_RUN ok=%1 passed=%2 failed=%3 duration_ms=%4 history=%5")
                     .arg(ok ? QStringLiteral("1") : QStringLiteral("0"))
                     .arg(run.passed)
                     .arg(run.failed)
                     .arg(fmt1(run.durationMs))
                     .arg(entries));
        QString message;
        if (ok) {
            message = QStringLiteral("All %1 security checks passed.").arg(run.passed);
        } else {
            QStringList names;
            for (const CheckResult &c : run.checks) {
                if (!c.ok)
                    names.append(c.name);
            }
            message = QStringLiteral("%1 of %2 security checks failed: %3")
                          .arg(run.failed)
                          .arg(kCheckCount)
                          .arg(names.join(QStringLiteral(", ")));
        }
        QJsonObject o;
        o.insert(QStringLiteral("ok"), true);
        o.insert(QStringLiteral("statusOk"), ok);
        o.insert(QStringLiteral("reportOk"), ok);
        o.insert(QStringLiteral("system"), systemInfo());
        o.insert(QStringLiteral("checks"), checksJson(run.checks));
        o.insert(QStringLiteral("passed"), run.passed);
        o.insert(QStringLiteral("failed"), run.failed);
        o.insert(QStringLiteral("duration_ms"), run.durationMs);
        o.insert(QStringLiteral("saved"), saved);
        o.insert(QStringLiteral("history"), historySummary());
        o.insert(QStringLiteral("schedule"), scheduleInfo());
        o.insert(QStringLiteral("message"), message);
        return compactString(o);
    }

private:
    bool m_readyPrinted = false;
};

int main(int argc, char **argv)
{
    if (argc > 1) {
        QCoreApplication app(argc, argv);
        app.setApplicationName(QStringLiteral("xyldara-security"));
        app.setApplicationVersion(QString::fromLatin1(kVersion));
        return runCli(app.arguments());
    }

    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("xyldara-security"));
    app.setApplicationDisplayName(QStringLiteral("Xyldara Security"));
    app.setApplicationVersion(QString::fromLatin1(kVersion));
    app.setOrganizationName(QStringLiteral("YeeYeeDevelopment"));

    QFont font(QStringLiteral("DejaVu Sans"));
    font.setPointSize(10);
    app.setFont(font);

    QString qmlDir = qEnvironmentVariable("XYLDARA_SECURITY_QML");
    if (qmlDir.isEmpty())
        qmlDir = QString::fromLatin1(kQmlDefault);
    const QUrl url = QUrl::fromLocalFile(QDir(qmlDir).filePath(QStringLiteral("main.qml")));
    if (!QFileInfo::exists(url.toLocalFile())) {
        printErr(QStringLiteral("main.qml not found in %1").arg(qmlDir));
        return OpFailed;
    }

    SecurityBackend backend;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("security"), &backend);
    QObject::connect(&engine, &QQmlApplicationEngine::warnings, &app,
                     [](const QList<QQmlError> &warnings) {
                         for (const QQmlError &warning : warnings) {
                             printErr(QStringLiteral("QML: %1").arg(warning.toString()));
                             printOut(QStringLiteral("XYLDARA_SECURITY_ERROR qml"));
                         }
                     });
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreated, &app,
        [url](QObject *object, const QUrl &objectUrl) {
            if (!object && objectUrl == url) {
                qCritical() << "xyldara-security: failed to load" << url.toString();
                printOut(QStringLiteral("XYLDARA_SECURITY_ERROR qml load failed"));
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
