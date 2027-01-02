// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// Xyldara Updater 0.1.0: whole-OS updater for installed XYLDARA OS systems.
//
// The updater reads a signed update repository index (index.json +
// index.json.sig, Ed25519 over the exact index bytes) from the XYLDARA OS
// GitHub updates branch or from a local directory, checks it against the
// trusted public keys in /etc/xyldara/updater/trusted, downloads the release
// ISO, verifies its size and SHA-256 against the signed index, and applies the
// new root filesystem and boot files to the installed system while preserving
// accounts, hostname, fstab, machine-id, user data, and XYLDARA settings.
//
// CLI: version, help, status/info, check, download, install.
// Window: Qt 6/QML front end with Check for updates and Install update.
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
#include <QJsonParseError>
#include <QJsonValue>
#include <QObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlError>
#include <QRegularExpression>
#include <QSet>
#include <QStorageInfo>
#include <QStringList>
#include <QTemporaryDir>
#include <QThread>
#include <QUrl>
#include <QVector>

#include <atomic>
#include <cerrno>
#include <functional>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

namespace {

const char *kVersion = "0.1.0";
const char *kRepoDefault =
    "https://raw.githubusercontent.com/TTvDaggerFN/XyldaraOS-Official/updates/index.json";
const char *kTrustedDir = "/etc/xyldara/updater/trusted";
const char *kQmlDefault = "/usr/share/xyldara/updater";
const char *kInstallManifest = "/etc/xyldara/install.json";
const char *kLiveMarker = "/run/archiso";
const char *kWorkRoot = "/var/tmp/xyldara-updater";
const char *kStateDir = "/var/lib/xyldara/updater";

enum ExitCode {
    Ok = 0,
    Usage = 2,
    OpFailed = 3,
    Untrusted = 4,
};

void printOut(const QString &line)
{
    fprintf(stdout, "%s\n", line.toUtf8().constData());
    fflush(stdout);
}

void printErr(const QString &message)
{
    fprintf(stderr, "xyldara-updater: %s\n", message.toUtf8().constData());
    fflush(stderr);
}

QString readText(const QString &path, int maxBytes = 4 * 1024 * 1024)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return QString();
    const QByteArray data = f.read(maxBytes);
    return QString::fromUtf8(data);
}

QString readTrim(const QString &path)
{
    return readText(path, 4096).trimmed();
}

bool writeFileData(const QString &path, const QByteArray &data, mode_t mode = 0644)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    const QString tmp = path + QStringLiteral(".xyldara-new-") + QString::number(::getpid());
    {
        QFile f(tmp);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return false;
        if (f.write(data) != data.size()) {
            f.close();
            QFile::remove(tmp);
            return false;
        }
        f.flush();
        f.close();
    }
    ::chmod(tmp.toUtf8().constData(), mode);
    if (::rename(tmp.toUtf8().constData(), path.toUtf8().constData()) != 0) {
        ::unlink(path.toUtf8().constData());
        if (::rename(tmp.toUtf8().constData(), path.toUtf8().constData()) != 0) {
            QFile::remove(tmp);
            return false;
        }
    }
    return true;
}

QString compactJson(const QJsonObject &object)
{
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

QString indentedJson(const QJsonObject &object)
{
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Indented));
}

QJsonObject toolInfo()
{
    QJsonObject o;
    o.insert(QStringLiteral("name"), QStringLiteral("xyldara-updater"));
    o.insert(QStringLiteral("version"), QString::fromLatin1(kVersion));
    return o;
}

QString osField(const QString &path, const QString &key)
{
    const QStringList lines = readText(path, 65536).split(QLatin1Char('\n'));
    for (const QString &raw : lines) {
        const QString line = raw.trimmed();
        if (!line.startsWith(key + QLatin1Char('=')))
            continue;
        QString value = line.mid(key.size() + 1).trimmed();
        if (value.size() >= 2 && value.startsWith(QLatin1Char('"')) && value.endsWith(QLatin1Char('"')))
            value = value.mid(1, value.size() - 2);
        return value;
    }
    return QString();
}

QString osVersion()
{
    QString v = osField(QStringLiteral("/etc/os-release"), QStringLiteral("VERSION_ID"));
    if (v.isEmpty())
        v = osField(QStringLiteral("/usr/lib/os-release"), QStringLiteral("VERSION_ID"));
    return v.isEmpty() ? QStringLiteral("0.0.0") : v;
}

QString osPretty()
{
    QString v = osField(QStringLiteral("/etc/os-release"), QStringLiteral("PRETTY_NAME"));
    if (v.isEmpty())
        v = QStringLiteral("XYLDARA OS %1").arg(osVersion());
    return v;
}

QString kernelVersion()
{
    const QString v = readTrim(QStringLiteral("/proc/sys/kernel/osrelease"));
    return v.isEmpty() ? QStringLiteral("unknown") : v;
}

bool installedSystem()
{
    return QFileInfo::exists(QString::fromLatin1(kInstallManifest))
           && !QDir(QString::fromLatin1(kLiveMarker)).exists();
}

QJsonObject readInstallManifest()
{
    const QByteArray raw = readText(QString::fromLatin1(kInstallManifest)).toUtf8();
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject())
        return QJsonObject();
    return doc.object();
}

QString trustedDir()
{
    const QString env = qEnvironmentVariable("XYLDARA_UPDATER_TRUSTED");
    return env.isEmpty() ? QString::fromLatin1(kTrustedDir) : env;
}

QStringList trustedKeys()
{
    const QDir dir(trustedDir());
    QStringList paths;
    const QStringList names = dir.entryList({QStringLiteral("*.pem")}, QDir::Files, QDir::Name);
    for (const QString &name : names)
        paths.append(dir.filePath(name));
    return paths;
}

QString resolveRepo(const QString &arg)
{
    if (!arg.isEmpty())
        return arg;
    const QString env = qEnvironmentVariable("XYLDARA_UPDATER_REPO");
    if (!env.isEmpty())
        return env;
    return QString::fromLatin1(kRepoDefault);
}

bool validVersion(const QString &version)
{
    static const QRegularExpression re(QStringLiteral("^[0-9]+(\\.[0-9]+)*$"));
    return re.match(version).hasMatch();
}

QVector<qlonglong> versionParts(const QString &version)
{
    QVector<qlonglong> parts;
    const QStringList chunks = version.split(QLatin1Char('.'));
    for (const QString &chunk : chunks) {
        bool ok = false;
        const qlonglong n = chunk.toLongLong(&ok);
        if (!ok || n < 0)
            return QVector<qlonglong>();
        parts.append(n);
    }
    return parts;
}

int compareVersions(const QString &a, const QString &b)
{
    const QVector<qlonglong> pa = versionParts(a);
    const QVector<qlonglong> pb = versionParts(b);
    if (pa.isEmpty() || pb.isEmpty())
        return a.compare(b);
    const int n = qMax(pa.size(), pb.size());
    for (int i = 0; i < n; ++i) {
        const qlonglong x = i < pa.size() ? pa.at(i) : 0;
        const qlonglong y = i < pb.size() ? pb.at(i) : 0;
        if (x < y)
            return -1;
        if (x > y)
            return 1;
    }
    return 0;
}

struct ToolResult {
    bool ran = false;
    int exitCode = -1;
    QByteArray out;
    QByteArray err;
    bool ok() const { return ran && exitCode == 0; }
};

ToolResult runTool(const QString &program, const QStringList &args, int timeoutMs,
                   const QByteArray &input = QByteArray())
{
    ToolResult result;
    QProcess proc;
    proc.start(program, args);
    if (!proc.waitForStarted(5000)) {
        result.err = QStringLiteral("cannot start %1: %2").arg(program, proc.errorString()).toUtf8();
        return result;
    }
    if (!input.isEmpty())
        proc.write(input);
    proc.closeWriteChannel();
    if (!proc.waitForFinished(timeoutMs)) {
        proc.kill();
        proc.waitForFinished(2000);
        result.err = QStringLiteral("%1 timed out").arg(program).toUtf8();
        return result;
    }
    result.ran = proc.exitStatus() == QProcess::NormalExit;
    result.exitCode = proc.exitCode();
    result.out = proc.readAllStandardOutput();
    result.err = proc.readAllStandardError();
    return result;
}

QString toolError(const ToolResult &r, const QString &fallback)
{
    const QString err = QString::fromUtf8(r.err).trimmed();
    if (!err.isEmpty()) {
        const QStringList lines = err.split(QLatin1Char('\n'));
        return lines.last().trimmed();
    }
    if (!r.ran)
        return fallback;
    return QStringLiteral("%1 (exit %2)").arg(fallback).arg(r.exitCode);
}

bool sha256File(const QString &path, QString *hex, QString *error)
{
    const ToolResult t = runTool(QStringLiteral("sha256sum"), {path}, 180000);
    if (!t.ok()) {
        if (error)
            *error = toolError(t, QStringLiteral("sha256sum failed"));
        return false;
    }
    const QString first = QString::fromUtf8(t.out).trimmed().section(QLatin1Char(' '), 0, 0);
    static const QRegularExpression re(QStringLiteral("^[0-9a-f]{64}$"));
    if (!re.match(first).hasMatch()) {
        if (error)
            *error = QStringLiteral("sha256sum returned an invalid hash for %1").arg(path);
        return false;
    }
    *hex = first;
    return true;
}

struct Release {
    QString version;
    QString tag;
    QString iso;
    QString url;
    QString sha256;
    qint64 size = 0;
    QString releasedAt;
    QString releaseUrl;
    QString notes;

    QJsonObject toJson() const
    {
        QJsonObject o;
        o.insert(QStringLiteral("version"), version);
        o.insert(QStringLiteral("tag"), tag);
        o.insert(QStringLiteral("iso"), iso);
        o.insert(QStringLiteral("url"), url);
        o.insert(QStringLiteral("sha256"), sha256);
        o.insert(QStringLiteral("size"), static_cast<qint64>(size));
        o.insert(QStringLiteral("released_at"), releasedAt);
        o.insert(QStringLiteral("release_url"), releaseUrl);
        o.insert(QStringLiteral("notes"), notes);
        return o;
    }
};

bool parseRelease(const QJsonObject &o, Release *r, QString *error)
{
    static const QSet<QString> allowed = {
        QStringLiteral("version"), QStringLiteral("tag"), QStringLiteral("iso"),
        QStringLiteral("url"), QStringLiteral("sha256"), QStringLiteral("size"),
        QStringLiteral("released_at"), QStringLiteral("release_url"), QStringLiteral("notes"),
    };
    for (auto it = o.begin(); it != o.end(); ++it) {
        if (!allowed.contains(it.key())) {
            *error = QStringLiteral("unknown release field: %1").arg(it.key());
            return false;
        }
    }
    const QJsonValue versionV = o.value(QStringLiteral("version"));
    if (!versionV.isString() || !validVersion(versionV.toString())) {
        *error = QStringLiteral("release version is missing or invalid");
        return false;
    }
    r->version = versionV.toString();
    const QJsonValue isoV = o.value(QStringLiteral("iso"));
    static const QRegularExpression isoRe(QStringLiteral("^[A-Za-z0-9._-]+\\.iso$"));
    if (!isoV.isString() || !isoRe.match(isoV.toString()).hasMatch()) {
        *error = QStringLiteral("release %1: invalid ISO file name").arg(r->version);
        return false;
    }
    r->iso = isoV.toString();
    const QJsonValue urlV = o.value(QStringLiteral("url"));
    if (!urlV.isString()
        || !(urlV.toString().startsWith(QLatin1String("https://"))
             || urlV.toString().startsWith(QLatin1String("http://")))) {
        *error = QStringLiteral("release %1: invalid ISO URL").arg(r->version);
        return false;
    }
    r->url = urlV.toString();
    const QJsonValue shaV = o.value(QStringLiteral("sha256"));
    static const QRegularExpression shaRe(QStringLiteral("^[0-9a-f]{64}$"));
    if (!shaV.isString() || !shaRe.match(shaV.toString()).hasMatch()) {
        *error = QStringLiteral("release %1: invalid SHA-256").arg(r->version);
        return false;
    }
    r->sha256 = shaV.toString();
    const QJsonValue sizeV = o.value(QStringLiteral("size"));
    if (!sizeV.isDouble() || sizeV.toDouble() <= 0.0
        || std::floor(sizeV.toDouble()) != sizeV.toDouble()
        || sizeV.toDouble() > 1.0e13) {
        *error = QStringLiteral("release %1: invalid size").arg(r->version);
        return false;
    }
    r->size = static_cast<qint64>(sizeV.toDouble());
    const struct { const char *key; QString *dst; } strings[] = {
        {"tag", &r->tag}, {"released_at", &r->releasedAt},
        {"release_url", &r->releaseUrl}, {"notes", &r->notes},
    };
    for (const auto &s : strings) {
        const QJsonValue v = o.value(QString::fromLatin1(s.key));
        if (!v.isUndefined() && !v.isNull() && !v.isString()) {
            *error = QStringLiteral("release %1: field %2 must be a string").arg(r->version, QString::fromLatin1(s.key));
            return false;
        }
        *s.dst = v.toString();
    }
    return true;
}

struct RepoDoc {
    QString spec;
    QString indexUrl;
    QString signature;
    QByteArray raw;
    QJsonObject index;
    QVector<Release> releases;
    Release latest;
    bool hasLatest = false;
};

bool fetchToFile(const QString &url, const QString &dest, int timeoutMs, QString *error)
{
    QDir().mkpath(QFileInfo(dest).absolutePath());
    QFile::remove(dest);
    const int seconds = qMax(10, timeoutMs / 1000);
    const ToolResult t = runTool(QStringLiteral("curl"),
                                 {QStringLiteral("-fsSL"), QStringLiteral("--retry"), QStringLiteral("2"),
                                  QStringLiteral("--connect-timeout"), QStringLiteral("15"),
                                  QStringLiteral("--max-time"), QString::number(seconds),
                                  QStringLiteral("-o"), dest, url},
                                 timeoutMs + 15000);
    if (!t.ok()) {
        *error = QStringLiteral("download failed: %1: %2")
                     .arg(url, toolError(t, QStringLiteral("curl error")));
        return false;
    }
    if (!QFileInfo::exists(dest)) {
        *error = QStringLiteral("download produced no file: %1").arg(url);
        return false;
    }
    return true;
}

bool verifyIndexSignature(const QString &indexPath, const QString &sigPath,
                          QString *trustedKey, int *code, QString *error)
{
    const QFileInfo sig(sigPath);
    if (!sig.exists() || sig.size() == 0) {
        *code = Untrusted;
        *error = QStringLiteral("update repository index is not signed (missing %1)").arg(sigPath);
        return false;
    }
    const QStringList keys = trustedKeys();
    if (keys.isEmpty()) {
        *code = Untrusted;
        *error = QStringLiteral("no trusted update signing keys in %1").arg(trustedDir());
        return false;
    }
    for (const QString &key : keys) {
        const ToolResult t = runTool(QStringLiteral("openssl"),
                                     {QStringLiteral("pkeyutl"), QStringLiteral("-verify"),
                                      QStringLiteral("-pubin"), QStringLiteral("-inkey"), key,
                                      QStringLiteral("-rawin"), QStringLiteral("-in"), indexPath,
                                      QStringLiteral("-sigfile"), sigPath},
                                     20000);
        if (t.ok()) {
            *trustedKey = QStringLiteral("trusted:") + QFileInfo(key).fileName();
            return true;
        }
    }
    *code = Untrusted;
    *error = QStringLiteral("update repository index signature is not valid for any trusted key");
    return false;
}

bool fetchAndVerifyRepo(const QString &spec, const QString &workDir, RepoDoc *doc,
                        int *code, QString *error)
{
    *doc = RepoDoc();
    doc->spec = spec;
    QString indexPath;
    QString sigPath;
    const bool remote = spec.startsWith(QLatin1String("http://")) || spec.startsWith(QLatin1String("https://"));
    if (!remote) {
        const QFileInfo fi(spec);
        if (fi.isDir()) {
            indexPath = QDir(spec).filePath(QStringLiteral("index.json"));
            sigPath = indexPath + QStringLiteral(".sig");
        } else {
            indexPath = spec;
            sigPath = spec + QStringLiteral(".sig");
        }
        if (!QFileInfo::exists(indexPath)) {
            *code = OpFailed;
            *error = QStringLiteral("update repository index not found: %1").arg(indexPath);
            return false;
        }
    } else {
        QString base = spec;
        while (base.endsWith(QLatin1Char('/')))
            base.chop(1);
        if (base.endsWith(QLatin1String("/index.json")))
            base.chop(11);
        else if (base.endsWith(QLatin1String(".json")))
            base.chop(5);
        if (!QDir().mkpath(workDir)) {
            *code = OpFailed;
            *error = QStringLiteral("cannot create temporary directory %1").arg(workDir);
            return false;
        }
        indexPath = QDir(workDir).filePath(QStringLiteral("index.json"));
        sigPath = indexPath + QStringLiteral(".sig");
        doc->indexUrl = base + QStringLiteral("/index.json");
        if (!fetchToFile(base + QStringLiteral("/index.json"), indexPath, 45000, error)) {
            *code = OpFailed;
            return false;
        }
        if (!fetchToFile(base + QStringLiteral("/index.json.sig"), sigPath, 30000, error)) {
            *code = OpFailed;
            return false;
        }
    }
    {
        QFile f(indexPath);
        if (!f.open(QIODevice::ReadOnly)) {
            *code = OpFailed;
            *error = QStringLiteral("cannot read update repository index: %1").arg(indexPath);
            return false;
        }
        doc->raw = f.read(2 * 1024 * 1024);
    }
    if (!verifyIndexSignature(indexPath, sigPath, &doc->signature, code, error))
        return false;

    QJsonParseError pe;
    const QJsonDocument json = QJsonDocument::fromJson(doc->raw, &pe);
    if (pe.error != QJsonParseError::NoError || !json.isObject()) {
        *code = OpFailed;
        *error = QStringLiteral("update repository index is not valid JSON");
        return false;
    }
    doc->index = json.object();
    static const QSet<QString> allowedRoot = {
        QStringLiteral("format"), QStringLiteral("name"), QStringLiteral("channel"),
        QStringLiteral("updated_at"), QStringLiteral("releases"),
    };
    for (auto it = doc->index.begin(); it != doc->index.end(); ++it) {
        if (!allowedRoot.contains(it.key())) {
            *code = OpFailed;
            *error = QStringLiteral("unknown update index field: %1").arg(it.key());
            return false;
        }
    }
    const QJsonValue formatV = doc->index.value(QStringLiteral("format"));
    if (!formatV.isDouble() || formatV.toInt(-1) != 1) {
        *code = OpFailed;
        *error = QStringLiteral("unsupported update index format");
        return false;
    }
    if (!doc->index.value(QStringLiteral("releases")).isArray()) {
        *code = OpFailed;
        *error = QStringLiteral("update index has no release list");
        return false;
    }
    const QJsonArray arr = doc->index.value(QStringLiteral("releases")).toArray();
    QSet<QString> seen;
    for (const QJsonValue &v : arr) {
        if (!v.isObject()) {
            *code = OpFailed;
            *error = QStringLiteral("update index release entry is not an object");
            return false;
        }
        Release r;
        if (!parseRelease(v.toObject(), &r, error)) {
            *code = OpFailed;
            return false;
        }
        if (seen.contains(r.version)) {
            *code = OpFailed;
            *error = QStringLiteral("duplicate release version in update index: %1").arg(r.version);
            return false;
        }
        seen.insert(r.version);
        doc->releases.append(r);
        if (!doc->hasLatest || compareVersions(r.version, doc->latest.version) > 0) {
            doc->latest = r;
            doc->hasLatest = true;
        }
    }
    return true;
}

bool verifyIsoFile(const QString &path, const Release &rel, QString *actualSha,
                   int *code, QString *error)
{
    const QFileInfo fi(path);
    if (!fi.exists() || !fi.isFile()) {
        *code = OpFailed;
        *error = QStringLiteral("update ISO not found: %1").arg(path);
        return false;
    }
    if (fi.size() != rel.size) {
        *code = OpFailed;
        *error = QStringLiteral("ISO size does not match the signed update index (expected %1 bytes, got %2)")
                     .arg(rel.size).arg(fi.size());
        return false;
    }
    QString sha;
    if (!sha256File(path, &sha, error)) {
        *code = OpFailed;
        return false;
    }
    if (sha != rel.sha256) {
        *code = OpFailed;
        *error = QStringLiteral("ISO SHA-256 does not match the signed update index (expected %1, got %2)")
                     .arg(rel.sha256, sha);
        return false;
    }
    if (actualSha)
        *actualSha = sha;
    return true;
}

bool obtainIso(const Release &rel, const QString &localIso, const QString &downloadDir,
               QString *isoFile, bool *downloaded, int *code, QString *error)
{
    if (!localIso.isEmpty()) {
        const QFileInfo fi(localIso);
        if (!fi.exists() || !fi.isFile()) {
            *code = OpFailed;
            *error = QStringLiteral("ISO file not found: %1").arg(localIso);
            return false;
        }
        *isoFile = fi.absoluteFilePath();
        *downloaded = false;
        return true;
    }
    if (!QDir().mkpath(downloadDir)) {
        *code = OpFailed;
        *error = QStringLiteral("cannot create download directory %1").arg(downloadDir);
        return false;
    }
    const QString dest = QDir(downloadDir).filePath(rel.iso);
    if (QFileInfo::exists(dest) && QFileInfo(dest).size() == rel.size) {
        QString sha;
        QString err;
        if (sha256File(dest, &sha, &err) && sha == rel.sha256) {
            *isoFile = dest;
            *downloaded = true;
            return true;
        }
    }
    const QString part = dest + QStringLiteral(".part");
    QFile::remove(part);
    QDir().mkpath(downloadDir);
    printOut(QStringLiteral("XYLDARA_UPDATER_STEP name=download ok=1 detail=\"downloading %1\"").arg(rel.iso));
    const ToolResult t = runTool(QStringLiteral("curl"),
                                 {QStringLiteral("-fL"), QStringLiteral("--retry"), QStringLiteral("3"),
                                  QStringLiteral("--connect-timeout"), QStringLiteral("20"),
                                  QStringLiteral("--max-time"), QStringLiteral("3600"),
                                  QStringLiteral("-o"), part, rel.url},
                                 3630000);
    if (!t.ok()) {
        QFile::remove(part);
        *code = OpFailed;
        *error = QStringLiteral("ISO download failed: %1").arg(toolError(t, QStringLiteral("curl error")));
        return false;
    }
    QFile::remove(dest);
    if (::rename(part.toUtf8().constData(), dest.toUtf8().constData()) != 0) {
        QFile::remove(part);
        *code = OpFailed;
        *error = QStringLiteral("could not move downloaded ISO to %1").arg(dest);
        return false;
    }
    *isoFile = dest;
    *downloaded = true;
    return true;
}

// ---- Applying an OS update ------------------------------------------------

const QStringList &protectedPaths()
{
    static const QStringList paths = {
        QStringLiteral("/proc"), QStringLiteral("/sys"), QStringLiteral("/dev"),
        QStringLiteral("/run"), QStringLiteral("/tmp"), QStringLiteral("/mnt"),
        QStringLiteral("/media"), QStringLiteral("/lost+found"), QStringLiteral("/efi"),
        QStringLiteral("/home"), QStringLiteral("/root"),
        QStringLiteral("/var/tmp"), QStringLiteral("/var/log"),
        QStringLiteral("/var/lib/xyldara"), QStringLiteral("/var/lib/NetworkManager"),
        QStringLiteral("/etc/passwd"), QStringLiteral("/etc/shadow"),
        QStringLiteral("/etc/group"), QStringLiteral("/etc/gshadow"),
        QStringLiteral("/etc/subuid"), QStringLiteral("/etc/subgid"),
        QStringLiteral("/etc/sudoers"), QStringLiteral("/etc/sudoers.d"),
        QStringLiteral("/etc/hostname"), QStringLiteral("/etc/fstab"),
        QStringLiteral("/etc/machine-id"), QStringLiteral("/etc/adjtime"),
        QStringLiteral("/etc/NetworkManager/system-connections"),
        QStringLiteral("/etc/vconsole.conf"), QStringLiteral("/etc/locale.conf"),
        QStringLiteral("/etc/ssh"), QStringLiteral("/etc/xyldara/install.json"),
        QStringLiteral("/etc/xyldara/updater"),
    };
    return paths;
}

bool isProtectedPath(const QString &absPath)
{
    const QStringList &paths = protectedPaths();
    for (const QString &p : paths) {
        if (absPath == p || absPath.startsWith(p + QLatin1Char('/')))
            return true;
    }
    return false;
}

bool removeAny(const QString &path)
{
    const QFileInfo fi(path);
    if (!fi.exists() && !fi.isSymLink())
        return true;
    if (fi.isDir() && !fi.isSymLink())
        return QDir(path).removeRecursively();
    return ::unlink(path.toUtf8().constData()) == 0;
}

QString readLinkTarget(const QString &path)
{
    QByteArray buf(4096, '\0');
    const ssize_t n = ::readlink(path.toUtf8().constData(), buf.data(), static_cast<size_t>(buf.size()));
    if (n <= 0)
        return QString();
    return QString::fromUtf8(buf.constData(), static_cast<int>(n));
}

// Copy a regular file to a temporary sibling and rename it over the target, so
// running binaries and libraries are replaced atomically and never opened for
// writing while in use.
bool installFile(const QString &src, const QString &dst, QString *error)
{
    struct stat st;
    const QByteArray srcBytes = src.toUtf8();
    if (::stat(srcBytes.constData(), &st) != 0) {
        *error = QStringLiteral("cannot read %1: %2").arg(src, QString::fromLocal8Bit(strerror(errno)));
        return false;
    }
    const QFileInfo di(dst);
    if (di.exists() && di.isDir() && !di.isSymLink()) {
        if (!QDir(dst).removeRecursively()) {
            *error = QStringLiteral("could not replace directory %1").arg(dst);
            return false;
        }
    }
    const QByteArray dstBytes = dst.toUtf8();
    const QByteArray tmpBytes = dstBytes + ".xyldara-upd-" + QByteArray::number(::getpid());
    const QString tmp = QString::fromUtf8(tmpBytes);
    QFile::remove(tmp);
    if (!QFile::copy(src, tmp)) {
        *error = QStringLiteral("could not copy %1 to %2").arg(src, dst);
        return false;
    }
    ::chmod(tmpBytes.constData(), st.st_mode & 07777);
    if (::geteuid() == 0)
        ::chown(tmpBytes.constData(), st.st_uid, st.st_gid);
    if (::rename(tmpBytes.constData(), dstBytes.constData()) != 0) {
        // Some filesystems (for example vfat on the ESP) do not replace an
        // existing target with rename; remove the target and retry.
        ::unlink(dstBytes.constData());
        if (::rename(tmpBytes.constData(), dstBytes.constData()) != 0) {
            const QString why = QString::fromLocal8Bit(strerror(errno));
            QFile::remove(tmp);
            *error = QStringLiteral("could not replace %1: %2").arg(dst, why);
            return false;
        }
    }
    return true;
}

bool installSymlink(const QString &target, const QString &dst, QString *error)
{
    if (!removeAny(dst)) {
        *error = QStringLiteral("could not remove existing %1").arg(dst);
        return false;
    }
    const QByteArray targetBytes = target.toUtf8();
    const QByteArray dstBytes = dst.toUtf8();
    if (::symlink(targetBytes.constData(), dstBytes.constData()) != 0) {
        *error = QStringLiteral("could not create symlink %1: %2")
                     .arg(dst, QString::fromLocal8Bit(strerror(errno)));
        return false;
    }
    return true;
}

struct DirMeta {
    QString path;
    mode_t mode = 0755;
    uid_t uid = 0;
    gid_t gid = 0;
};

bool syncTree(const QString &srcDir, const QString &relDir, QVector<DirMeta> *dirs,
              int *copied, QString *error)
{
    const QDir dir(srcDir);
    const QFileInfoList entries = dir.entryInfoList(
        QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::Name);
    for (const QFileInfo &info : entries) {
        const QString rel = relDir.isEmpty() ? info.fileName() : relDir + QLatin1Char('/') + info.fileName();
        const QString dst = QLatin1Char('/') + rel;
        if (isProtectedPath(dst))
            continue;
        const QByteArray srcBytes = info.absoluteFilePath().toUtf8();
        struct stat st;
        if (::lstat(srcBytes.constData(), &st) != 0) {
            *error = QStringLiteral("cannot stat %1: %2")
                         .arg(info.absoluteFilePath(), QString::fromLocal8Bit(strerror(errno)));
            return false;
        }
        if (S_ISLNK(st.st_mode)) {
            const QString target = readLinkTarget(info.absoluteFilePath());
            if (target.isEmpty()) {
                *error = QStringLiteral("could not read symlink %1").arg(info.absoluteFilePath());
                return false;
            }
            if (!installSymlink(target, dst, error))
                return false;
            ++(*copied);
        } else if (S_ISDIR(st.st_mode)) {
            const QFileInfo di(dst);
            if ((di.exists() || di.isSymLink()) && (!di.isDir() || di.isSymLink())) {
                if (!removeAny(dst)) {
                    *error = QStringLiteral("could not replace %1 with a directory").arg(dst);
                    return false;
                }
            }
            if (!QDir().mkpath(dst)) {
                *error = QStringLiteral("could not create directory %1").arg(dst);
                return false;
            }
            DirMeta m;
            m.path = dst;
            m.mode = st.st_mode & 07777;
            m.uid = st.st_uid;
            m.gid = st.st_gid;
            dirs->append(m);
            if (!syncTree(info.absoluteFilePath(), rel, dirs, copied, error))
                return false;
        } else if (S_ISREG(st.st_mode)) {
            if (!installFile(info.absoluteFilePath(), dst, error))
                return false;
            ++(*copied);
        }
        // Sockets, FIFOs, and device nodes are not expected in the OS rootfs.
    }
    return true;
}

bool syncRootfs(const QString &stageRoot, int *copied, QString *error)
{
    QVector<DirMeta> dirs;
    *copied = 0;
    if (!syncTree(stageRoot, QString(), &dirs, copied, error))
        return false;
    for (int i = dirs.size() - 1; i >= 0; --i) {
        const DirMeta &m = dirs.at(i);
        const QByteArray p = m.path.toUtf8();
        ::chmod(p.constData(), m.mode);
        if (::geteuid() == 0)
            ::chown(p.constData(), m.uid, m.gid);
    }
    const QString etcOsRelease = QStringLiteral("/etc/os-release");
    if (!QFileInfo::exists(etcOsRelease) && !QFileInfo(etcOsRelease).isSymLink()) {
        if (QFileInfo::exists(QStringLiteral("/usr/lib/os-release")))
            QFile::link(QStringLiteral("../usr/lib/os-release"), etcOsRelease);
    }
    QFile::remove(QStringLiteral("/etc/mkinitcpio.conf.d/archiso.conf"));
    return true;
}

QStringList kernelVersionsIn(const QString &root)
{
    QStringList versions;
    const QDir mods(root + QStringLiteral("/usr/lib/modules"));
    const QStringList dirs = mods.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &d : dirs) {
        if (QFileInfo::exists(mods.filePath(d + QStringLiteral("/vmlinuz"))))
            versions.append(d);
    }
    return versions;
}

QString newestKernel(const QStringList &versions)
{
    QString best;
    for (const QString &v : versions) {
        if (best.isEmpty() || compareVersions(v, best) > 0)
            best = v;
    }
    return best;
}

struct StepResult {
    QString name;
    bool ok = false;
    QString detail;
    qint64 ms = 0;
};

struct UpdateResult {
    bool ok = false;
    bool uptodate = false;
    QString error;
    QString failedStep;
    QString previousVersion;
    QString version;
    QString kernel;
    QString sha256;
    QString signature;
    QString isoFile;
    QString message;
    qint64 durationMs = 0;
    QList<StepResult> steps;

    QJsonObject toJson() const
    {
        QJsonObject o;
        o.insert(QStringLiteral("ok"), ok);
        o.insert(QStringLiteral("uptodate"), uptodate);
        o.insert(QStringLiteral("tool"), toolInfo());
        if (!error.isEmpty())
            o.insert(QStringLiteral("error"), error);
        if (!failedStep.isEmpty())
            o.insert(QStringLiteral("failed_step"), failedStep);
        o.insert(QStringLiteral("previous_version"), previousVersion);
        o.insert(QStringLiteral("version"), version);
        o.insert(QStringLiteral("kernel"), kernel);
        o.insert(QStringLiteral("iso_sha256"), sha256);
        o.insert(QStringLiteral("signature"), signature);
        o.insert(QStringLiteral("duration_ms"), durationMs);
        if (!message.isEmpty())
            o.insert(QStringLiteral("message"), message);
        QJsonArray stepsArr;
        for (const StepResult &s : steps) {
            QJsonObject so;
            so.insert(QStringLiteral("name"), s.name);
            so.insert(QStringLiteral("ok"), s.ok);
            so.insert(QStringLiteral("detail"), s.detail);
            so.insert(QStringLiteral("ms"), s.ms);
            stepsArr.append(so);
        }
        o.insert(QStringLiteral("steps"), stepsArr);
        return o;
    }
};

UpdateResult performUpdate(const QString &repoSpecArg, const QString &localIso,
                           bool reinstall, bool keepIso, const QString &mode,
                           const std::function<void(const StepResult &)> &onStep = {})
{
    Q_UNUSED(mode);
    UpdateResult res;
    res.previousVersion = osVersion();
    const qint64 started = QDateTime::currentMSecsSinceEpoch();
    const QString repoSpec = resolveRepo(repoSpecArg);
    const QString workRoot = QString::fromLatin1(kWorkRoot);
    const QString workDir = workRoot + QStringLiteral("/work");
    const QString isoMnt = workDir + QStringLiteral("/iso");
    const QString rootStage = workDir + QStringLiteral("/rootfs");
    const QString downloads = workRoot + QStringLiteral("/downloads");
    bool mounted = false;
    QString downloadedIso;
    bool didDownload = false;

    auto record = [&res, &onStep](const QString &name, bool ok, const QString &detail, qint64 startMs) {
        StepResult s;
        s.name = name;
        s.ok = ok;
        s.detail = detail;
        s.ms = QDateTime::currentMSecsSinceEpoch() - startMs;
        res.steps.append(s);
        if (onStep)
            onStep(s);
    };
    auto cleanup = [&]() {
        if (mounted) {
            ToolResult u = runTool(QStringLiteral("umount"), {isoMnt}, 30000);
            if (!u.ok())
                runTool(QStringLiteral("umount"), {QStringLiteral("-l"), isoMnt}, 20000);
            mounted = false;
        }
        if (QDir(workDir).exists())
            QDir(workDir).removeRecursively();
        if (didDownload && !keepIso && !downloadedIso.isEmpty())
            QFile::remove(downloadedIso);
    };
    auto fail = [&](const QString &step, const QString &msg) {
        res.ok = false;
        res.failedStep = step;
        res.error = msg;
        res.durationMs = QDateTime::currentMSecsSinceEpoch() - started;
        cleanup();
        return res;
    };

    // 1. validate
    {
        const qint64 s = QDateTime::currentMSecsSinceEpoch();
        if (::geteuid() != 0)
            return fail(QStringLiteral("validate"),
                        QStringLiteral("installing an OS update needs the root account"));
        if (!installedSystem())
            return fail(QStringLiteral("validate"),
                        QStringLiteral("updates can only be installed on an installed XYLDARA OS, not the live ISO"));
        const QJsonObject manifest = readInstallManifest();
        if (manifest.value(QStringLiteral("root_uuid")).toString().isEmpty()
            && manifest.value(QStringLiteral("disk")).toString().isEmpty())
            return fail(QStringLiteral("validate"),
                        QStringLiteral("installed system manifest %1 is incomplete").arg(QString::fromLatin1(kInstallManifest)));
        record(QStringLiteral("validate"), true,
               QStringLiteral("installed XYLDARA OS %1, root").arg(res.previousVersion), s);
    }

    // 2. check repository and pick the release
    Release rel;
    {
        const qint64 s = QDateTime::currentMSecsSinceEpoch();
        QTemporaryDir temp;
        RepoDoc doc;
        int code = Ok;
        QString error;
        if (!fetchAndVerifyRepo(repoSpec, temp.path(), &doc, &code, &error))
            return fail(QStringLiteral("check"), error);
        if (!doc.hasLatest)
            return fail(QStringLiteral("check"), QStringLiteral("update repository has no releases"));
        rel = doc.latest;
        res.signature = doc.signature;
        res.version = rel.version;
        const int cmp = compareVersions(rel.version, res.previousVersion);
        if (cmp < 0)
            return fail(QStringLiteral("check"),
                        QStringLiteral("installed OS version %1 is newer than repository release %2")
                            .arg(res.previousVersion, rel.version));
        if (cmp == 0 && !reinstall) {
            record(QStringLiteral("check"), true,
                   QStringLiteral("XYLDARA OS %1 is already up to date").arg(res.previousVersion), s);
            res.ok = true;
            res.uptodate = true;
            res.version = res.previousVersion;
            res.message = QStringLiteral("XYLDARA OS %1 is already up to date.").arg(res.previousVersion);
            res.durationMs = QDateTime::currentMSecsSinceEpoch() - started;
            cleanup();
            return res;
        }
        record(QStringLiteral("check"), true,
               QStringLiteral("release %1, signature %2, %3 repository")
                   .arg(rel.version, doc.signature, reinstall && cmp == 0 ? QStringLiteral("reinstall") : QStringLiteral("update")),
               s);
    }

    // 3. enough disk space in /var/tmp
    {
        const qint64 s = QDateTime::currentMSecsSinceEpoch();
        QDir().mkpath(workRoot);
        const QStorageInfo st(workRoot);
        const qint64 need = rel.size * 3;
        if (!st.isValid() || st.bytesAvailable() < need)
            return fail(QStringLiteral("space"),
                        QStringLiteral("not enough free disk space in %1: need about %2 GiB, have %3 GiB")
                            .arg(workRoot).arg(QString::number(need / 1073741824.0, 'f', 1))
                            .arg(QString::number(qMax<qint64>(0, st.bytesAvailable()) / 1073741824.0, 'f', 1)));
        record(QStringLiteral("space"), true,
               QStringLiteral("%1 GiB free in %2").arg(QString::number(st.bytesAvailable() / 1073741824.0, 'f', 1), workRoot), s);
    }

    // 4. obtain and verify the ISO
    QString isoPath;
    {
        const qint64 s = QDateTime::currentMSecsSinceEpoch();
        int code = Ok;
        QString error;
        if (!obtainIso(rel, localIso, downloads, &isoPath, &didDownload, &code, &error))
            return fail(QStringLiteral("download"), error);
        downloadedIso = didDownload ? isoPath : QString();
        QString actualSha;
        if (!verifyIsoFile(isoPath, rel, &actualSha, &code, &error))
            return fail(QStringLiteral("verify"), error);
        res.sha256 = actualSha;
        res.isoFile = isoPath;
        record(QStringLiteral("verify"), true,
               QStringLiteral("%1 bytes, SHA-256 %2").arg(rel.size).arg(actualSha), s);
    }

    // 5. mount ISO and unpack the new root filesystem
    QString stageKernel;
    {
        const qint64 s = QDateTime::currentMSecsSinceEpoch();
        if (QDir(workDir).exists())
            QDir(workDir).removeRecursively();
        if (!QDir().mkpath(isoMnt))
            return fail(QStringLiteral("unpack"), QStringLiteral("cannot create %1").arg(isoMnt));
        const ToolResult m = runTool(QStringLiteral("mount"),
                                     {QStringLiteral("-o"), QStringLiteral("loop,ro"), isoPath, isoMnt}, 60000);
        if (!m.ok())
            return fail(QStringLiteral("unpack"), QStringLiteral("could not mount the update ISO: %1")
                                                      .arg(toolError(m, QStringLiteral("mount failed"))));
        mounted = true;
        const QString sfs = isoMnt + QStringLiteral("/xyldara/x86_64/airootfs.sfs");
        if (!QFileInfo::exists(sfs))
            return fail(QStringLiteral("unpack"), QStringLiteral("update ISO has no /xyldara/x86_64/airootfs.sfs"));
        const ToolResult u = runTool(QStringLiteral("unsquashfs"),
                                     {QStringLiteral("-f"), QStringLiteral("-no-progress"),
                                      QStringLiteral("-d"), rootStage, sfs}, 1200000);
        if (!u.ok())
            return fail(QStringLiteral("unpack"), QStringLiteral("could not unpack the new root filesystem: %1")
                                                      .arg(toolError(u, QStringLiteral("unsquashfs failed"))));
        const QString stagedRelease = osField(rootStage + QStringLiteral("/usr/lib/os-release"), QStringLiteral("VERSION_ID"));
        if (stagedRelease != rel.version)
            return fail(QStringLiteral("unpack"),
                        QStringLiteral("update ISO contains XYLDARA OS '%1', but the signed index says '%2'")
                            .arg(stagedRelease, rel.version));
        const QStringList kernels = kernelVersionsIn(rootStage);
        stageKernel = newestKernel(kernels);
        if (stageKernel.isEmpty() || !QRegularExpression(QStringLiteral("^[A-Za-z0-9._-]+$")).match(stageKernel).hasMatch())
            return fail(QStringLiteral("unpack"), QStringLiteral("update ISO has no kernel image under /usr/lib/modules"));
        record(QStringLiteral("unpack"), true,
               QStringLiteral("root filesystem %1, kernel %2").arg(rel.version, stageKernel), s);
    }

    // 6. copy the new root filesystem over / while keeping user data
    {
        const qint64 s = QDateTime::currentMSecsSinceEpoch();
        int copied = 0;
        QString error;
        if (!syncRootfs(rootStage, &copied, &error))
            return fail(QStringLiteral("apply"), error);
        if (copied < 100)
            return fail(QStringLiteral("apply"),
                        QStringLiteral("new root filesystem looks empty (%1 files copied)").arg(copied));
        record(QStringLiteral("apply"), true,
               QStringLiteral("%1 files and symlinks copied; accounts, home, fstab, machine-id, and user data kept")
                   .arg(copied), s);
    }

    // 7. regenerate the installed initramfs for the new kernel
    {
        const qint64 s = QDateTime::currentMSecsSinceEpoch();
        const ToolResult m = runTool(QStringLiteral("chroot"),
                                     {QStringLiteral("/"), QStringLiteral("/bin/bash"), QStringLiteral("-c"),
                                      QStringLiteral("mkinitcpio -k %1 -S autodetect -g /boot/initramfs-linux.img").arg(stageKernel)},
                                     600000);
        const QFileInfo initrd(QStringLiteral("/boot/initramfs-linux.img"));
        if (!m.ok())
            return fail(QStringLiteral("initramfs"),
                        QStringLiteral("mkinitcpio failed: %1").arg(toolError(m, QStringLiteral("mkinitcpio failed"))));
        if (!initrd.exists() || initrd.size() < 1024 * 1024)
            return fail(QStringLiteral("initramfs"),
                        QStringLiteral("new initramfs-linux.img is missing or too small"));
        record(QStringLiteral("initramfs"), true,
               QStringLiteral("initramfs-linux.img %1 MB for kernel %2")
                   .arg(QString::number(initrd.size() / 1048576.0, 'f', 1), stageKernel), s);
    }

    // 8. update systemd-boot, kernel, initramfs, and the loader entry on the ESP
    {
        const qint64 s = QDateTime::currentMSecsSinceEpoch();
        const ToolResult mp = runTool(QStringLiteral("mountpoint"), {QStringLiteral("-q"), QStringLiteral("/efi")}, 10000);
        if (!mp.ok()) {
            const ToolResult m = runTool(QStringLiteral("mount"), {QStringLiteral("/efi")}, 30000);
            if (!m.ok())
                return fail(QStringLiteral("boot"), QStringLiteral("ESP is not mounted at /efi: %1")
                                                         .arg(toolError(m, QStringLiteral("mount /efi failed"))));
        }
        const QJsonObject manifest = readInstallManifest();
        QString rootUuid = manifest.value(QStringLiteral("root_uuid")).toString();
        if (rootUuid.isEmpty()) {
            const QString cmdline = readTrim(QStringLiteral("/proc/cmdline"));
            const QRegularExpression re(QStringLiteral("root=UUID=([0-9a-fA-F-]{36})"));
            const auto match = re.match(cmdline);
            if (match.hasMatch())
                rootUuid = match.captured(1);
        }
        if (rootUuid.isEmpty())
            return fail(QStringLiteral("boot"), QStringLiteral("root filesystem UUID not found in install.json or /proc/cmdline"));
        const QString esp = QStringLiteral("/efi");
        const QString efiSrc = QStringLiteral("/usr/lib/systemd/boot/efi/systemd-bootx64.efi");
        const QString kernelSrc = QStringLiteral("/usr/lib/modules/%1/vmlinuz").arg(stageKernel);
        const QString initrdSrc = QStringLiteral("/boot/initramfs-linux.img");
        if (!QFileInfo::exists(efiSrc) || !QFileInfo::exists(kernelSrc) || !QFileInfo::exists(initrdSrc))
            return fail(QStringLiteral("boot"), QStringLiteral("new systemd-boot, kernel, or initramfs file is missing"));
        for (const QString &d : {esp + QStringLiteral("/EFI/BOOT"), esp + QStringLiteral("/EFI/systemd"),
                                 esp + QStringLiteral("/loader/entries"), esp + QStringLiteral("/xyldara")}) {
            if (!QDir().mkpath(d))
                return fail(QStringLiteral("boot"), QStringLiteral("could not create %1").arg(d));
        }
        QString error;
        if (!installFile(efiSrc, esp + QStringLiteral("/EFI/BOOT/BOOTX64.EFI"), &error)
            || !installFile(efiSrc, esp + QStringLiteral("/EFI/systemd/systemd-bootx64.efi"), &error)
            || !installFile(kernelSrc, esp + QStringLiteral("/xyldara/vmlinuz-linux"), &error)
            || !installFile(initrdSrc, esp + QStringLiteral("/xyldara/initramfs-linux.img"), &error))
            return fail(QStringLiteral("boot"), error);
        const QByteArray loaderConf = QStringLiteral("default xyldara.conf\ntimeout 2\n").toUtf8();
        if (!writeFileData(esp + QStringLiteral("/loader/loader.conf"), loaderConf, 0644))
            return fail(QStringLiteral("boot"), QStringLiteral("could not write loader.conf"));
        const QByteArray entry = QStringLiteral("title XYLDARA OS %1 (installed)\n"
                                                "linux /xyldara/vmlinuz-linux\n"
                                                "initrd /xyldara/initramfs-linux.img\n"
                                                "options root=UUID=%2 rw console=tty0 console=ttyS0,115200 quiet loglevel=3\n")
                                     .arg(rel.version, rootUuid).toUtf8();
        if (!writeFileData(esp + QStringLiteral("/loader/entries/xyldara.conf"), entry, 0644))
            return fail(QStringLiteral("boot"), QStringLiteral("could not write loader/entries/xyldara.conf"));
        ::sync();
        record(QStringLiteral("boot"), true,
               QStringLiteral("systemd-boot, kernel %1, initramfs, and loader entry xyldara.conf updated on /efi")
                   .arg(stageKernel), s);
    }

    // 9. record the update in /etc/xyldara/install.json and updater state
    {
        const qint64 s = QDateTime::currentMSecsSinceEpoch();
        QJsonObject manifest = readInstallManifest();
        manifest.insert(QStringLiteral("os_version"), rel.version);
        manifest.insert(QStringLiteral("updater"), QStringLiteral("xyldara-updater"));
        manifest.insert(QStringLiteral("updater_version"), QString::fromLatin1(kVersion));
        manifest.insert(QStringLiteral("updated_at"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
        manifest.insert(QStringLiteral("updated_from"), res.previousVersion);
        manifest.insert(QStringLiteral("kernel"), stageKernel);
        if (!writeFileData(QString::fromLatin1(kInstallManifest),
                           QJsonDocument(manifest).toJson(QJsonDocument::Indented) + '\n', 0644))
            return fail(QStringLiteral("record"), QStringLiteral("could not write %1").arg(QString::fromLatin1(kInstallManifest)));
        QJsonObject state;
        state.insert(QStringLiteral("version"), rel.version);
        state.insert(QStringLiteral("previous_version"), res.previousVersion);
        state.insert(QStringLiteral("kernel"), stageKernel);
        state.insert(QStringLiteral("iso_sha256"), res.sha256);
        state.insert(QStringLiteral("signature"), res.signature);
        state.insert(QStringLiteral("updated_at"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
        writeFileData(QString::fromLatin1(kStateDir) + QStringLiteral("/last-update.json"),
                      QJsonDocument(state).toJson(QJsonDocument::Indented) + '\n', 0644);
        record(QStringLiteral("record"), true,
               QStringLiteral("install manifest and /var/lib/xyldara/updater/last-update.json written"), s);
    }

    res.ok = true;
    res.kernel = stageKernel;
    res.message = QStringLiteral("Updated to XYLDARA OS %1. Restart to use the new kernel.").arg(rel.version);
    res.durationMs = QDateTime::currentMSecsSinceEpoch() - started;
    cleanup();
    ::sync();
    return res;
}

// ---- CLI ------------------------------------------------------------------

void printUsage(FILE *out)
{
    fprintf(out,
            "xyldara-updater %s - Xyldara Updater (XYLDARA OS)\n"
            "\n"
            "Usage:\n"
            "  xyldara-updater [help | version]\n"
            "  xyldara-updater status [--json]\n"
            "  xyldara-updater check [--repo PATH|URL] [--json]\n"
            "  xyldara-updater download [--repo PATH|URL] [--iso FILE] [--out DIR] [--json]\n"
            "  xyldara-updater install [--repo PATH|URL] [--iso FILE] [--reinstall] [--keep-iso] [--confirm] [--json]\n"
            "  xyldara-updater                  (no arguments: open the Xyldara Updater window)\n"
            "\n"
            "check and download work as a normal user. install needs root, an installed\n"
            "XYLDARA OS system (not the live ISO), and --confirm. install downloads the\n"
            "new release ISO from the signed update repository (or uses --iso FILE),\n"
            "checks the Ed25519 index signature, ISO size, and SHA-256, replaces the\n"
            "installed root filesystem while keeping accounts, home, fstab, machine-id,\n"
            "and user settings, regenerates the initramfs, and updates systemd-boot,\n"
            "the kernel, and the initramfs on the ESP. --reinstall applies the release\n"
            "even when its version equals the installed version.\n"
            "Exit codes: 0 ok, 2 usage error, 3 operation failed, 4 untrusted signature.\n",
            kVersion);
    fflush(out);
}

QJsonObject statusJson(const QString &repo)
{
    QJsonObject o;
    o.insert(QStringLiteral("ok"), true);
    o.insert(QStringLiteral("tool"), toolInfo());
    const QString ver = osVersion();
    o.insert(QStringLiteral("os_version"), ver);
    o.insert(QStringLiteral("os_pretty"), osPretty());
    o.insert(QStringLiteral("kernel"), kernelVersion());
    const bool inst = installedSystem();
    o.insert(QStringLiteral("installed"), inst);
    o.insert(QStringLiteral("is_root"), ::geteuid() == 0);
    const QJsonObject manifest = readInstallManifest();
    QString host = manifest.value(QStringLiteral("hostname")).toString();
    if (host.isEmpty())
        host = readTrim(QStringLiteral("/etc/hostname"));
    o.insert(QStringLiteral("hostname"), host);
    o.insert(QStringLiteral("user"), manifest.value(QStringLiteral("user")).toString());
    o.insert(QStringLiteral("repo"), repo);
    o.insert(QStringLiteral("trusted_dir"), trustedDir());
    QStringList names;
    for (const QString &k : trustedKeys())
        names.append(QFileInfo(k).fileName());
    o.insert(QStringLiteral("trusted_keys"), QJsonArray::fromStringList(names));
    return o;
}

QJsonObject checkJson(const RepoDoc &doc, const Release &latest)
{
    const QString current = osVersion();
    const bool update = compareVersions(latest.version, current) > 0;
    QJsonObject release = latest.toJson();
    release.insert(QStringLiteral("signature"), doc.signature);
    QJsonObject o;
    o.insert(QStringLiteral("ok"), true);
    o.insert(QStringLiteral("tool"), toolInfo());
    o.insert(QStringLiteral("current_version"), current);
    o.insert(QStringLiteral("os_pretty"), osPretty());
    o.insert(QStringLiteral("installed"), installedSystem());
    o.insert(QStringLiteral("repo"), doc.spec);
    o.insert(QStringLiteral("repo_name"), doc.index.value(QStringLiteral("name")).toString());
    o.insert(QStringLiteral("signature"), doc.signature);
    o.insert(QStringLiteral("releases"), doc.releases.size());
    o.insert(QStringLiteral("latest"), release);
    o.insert(QStringLiteral("update_available"), update);
    o.insert(QStringLiteral("message"), update
        ? QStringLiteral("Update available: XYLDARA OS %1.").arg(latest.version)
        : QStringLiteral("XYLDARA OS %1 is up to date.").arg(current));
    return o;
}

int runCli(const QStringList &args)
{
    const QString cmd = args.value(1);
    const bool json = args.contains(QStringLiteral("--json"));

    if (cmd == QLatin1String("help") || cmd == QLatin1String("--help") || cmd == QLatin1String("-h")) {
        printUsage(stdout);
        return Ok;
    }
    if (cmd == QLatin1String("version") || cmd == QLatin1String("--version")) {
        printOut(QStringLiteral("xyldara-updater %1 (Xyldara Updater, XYLDARA OS)").arg(QString::fromLatin1(kVersion)));
        return Ok;
    }

    QString repoArg;
    QString isoArg;
    QString outArg;
    bool confirm = false;
    bool reinstall = false;
    bool keepIso = false;
    for (int i = 2; i < args.size(); ++i) {
        const QString a = args.at(i);
        if (a == QLatin1String("--json")) {
            continue;
        } else if (a == QLatin1String("--repo") || a == QLatin1String("--iso") || a == QLatin1String("--out")) {
            if (i + 1 >= args.size()) {
                printErr(QStringLiteral("%1 needs a value").arg(a));
                return Usage;
            }
            const QString v = args.at(++i);
            if (a == QLatin1String("--repo"))
                repoArg = v;
            else if (a == QLatin1String("--iso"))
                isoArg = v;
            else
                outArg = v;
        } else if (a == QLatin1String("--confirm")) {
            confirm = true;
        } else if (a == QLatin1String("--reinstall")) {
            reinstall = true;
        } else if (a == QLatin1String("--keep-iso")) {
            keepIso = true;
        } else {
            printErr(QStringLiteral("unknown option: %1").arg(a));
            return Usage;
        }
    }
    const QString repoSpec = resolveRepo(repoArg);

    if (cmd == QLatin1String("status") || cmd == QLatin1String("info")) {
        if (!isoArg.isEmpty() || !outArg.isEmpty() || confirm || reinstall || keepIso) {
            printErr(QStringLiteral("status accepts only --json"));
            return Usage;
        }
        const QJsonObject o = statusJson(repoSpec);
        if (json) {
            printOut(indentedJson(o));
        } else {
            const QStringList keys = trustedKeys();
            printOut(QStringLiteral("XYLDARA_UPDATER_INFO version=%1 os_version=%2 pretty=\"%3\" kernel=%4 "
                                    "installed=%5 hostname=%6 user=%7 repo=\"%8\" trusted_keys=%9")
                         .arg(QString::fromLatin1(kVersion), o.value(QStringLiteral("os_version")).toString(),
                              o.value(QStringLiteral("os_pretty")).toString(), o.value(QStringLiteral("kernel")).toString(),
                              o.value(QStringLiteral("installed")).toBool() ? QStringLiteral("1") : QStringLiteral("0"),
                              o.value(QStringLiteral("hostname")).toString(), o.value(QStringLiteral("user")).toString(),
                              repoSpec)
                         .arg(keys.size()));
        }
        return Ok;
    }

    if (cmd == QLatin1String("check")) {
        if (!isoArg.isEmpty() || !outArg.isEmpty() || confirm || reinstall || keepIso) {
            printErr(QStringLiteral("check accepts only --repo and --json"));
            return Usage;
        }
        QTemporaryDir temp;
        RepoDoc doc;
        int code = Ok;
        QString error;
        if (!fetchAndVerifyRepo(repoSpec, temp.path(), &doc, &code, &error)) {
            printErr(error);
            return code == Untrusted ? Untrusted : OpFailed;
        }
        if (!doc.hasLatest) {
            QJsonObject o;
            o.insert(QStringLiteral("ok"), true);
            o.insert(QStringLiteral("tool"), toolInfo());
            o.insert(QStringLiteral("current_version"), osVersion());
            o.insert(QStringLiteral("repo"), repoSpec);
            o.insert(QStringLiteral("signature"), doc.signature);
            o.insert(QStringLiteral("releases"), 0);
            o.insert(QStringLiteral("latest"), QJsonValue());
            o.insert(QStringLiteral("update_available"), false);
            o.insert(QStringLiteral("message"), QStringLiteral("The update repository has no releases."));
            if (json)
                printOut(indentedJson(o));
            else
                printOut(QStringLiteral("XYLDARA_UPDATER_CHECK current=%1 latest=none update=0 releases=0 signature=%2")
                             .arg(osVersion(), doc.signature));
            return Ok;
        }
        const QJsonObject o = checkJson(doc, doc.latest);
        if (json) {
            printOut(indentedJson(o));
        } else {
            printOut(QStringLiteral("XYLDARA_UPDATER_CHECK current=%1 latest=%2 update=%3 releases=%4 signature=%5 "
                                    "iso=\"%6\" sha256=%7 size=%8")
                         .arg(osVersion(), doc.latest.version,
                              o.value(QStringLiteral("update_available")).toBool() ? QStringLiteral("1") : QStringLiteral("0"))
                         .arg(doc.releases.size())
                         .arg(doc.signature, doc.latest.iso, doc.latest.sha256)
                         .arg(doc.latest.size));
        }
        return Ok;
    }

    if (cmd == QLatin1String("download")) {
        if (confirm || reinstall || keepIso) {
            printErr(QStringLiteral("download accepts --repo, --iso, --out, and --json"));
            return Usage;
        }
        QTemporaryDir temp;
        RepoDoc doc;
        int code = Ok;
        QString error;
        if (!fetchAndVerifyRepo(repoSpec, temp.path(), &doc, &code, &error)) {
            printErr(error);
            return code == Untrusted ? Untrusted : OpFailed;
        }
        if (!doc.hasLatest) {
            printErr(QStringLiteral("update repository has no releases"));
            return OpFailed;
        }
        const QString outDir = outArg.isEmpty() ? QString::fromLatin1(kWorkRoot) + QStringLiteral("/downloads") : outArg;
        QString isoFile;
        bool wasDownloaded = false;
        if (!obtainIso(doc.latest, isoArg, outDir, &isoFile, &wasDownloaded, &code, &error)) {
            printErr(error);
            return OpFailed;
        }
        QString actualSha;
        if (!verifyIsoFile(isoFile, doc.latest, &actualSha, &code, &error)) {
            printErr(error);
            return OpFailed;
        }
        QJsonObject o;
        o.insert(QStringLiteral("ok"), true);
        o.insert(QStringLiteral("tool"), toolInfo());
        o.insert(QStringLiteral("version"), doc.latest.version);
        o.insert(QStringLiteral("file"), isoFile);
        o.insert(QStringLiteral("size"), doc.latest.size);
        o.insert(QStringLiteral("sha256"), actualSha);
        o.insert(QStringLiteral("signature"), doc.signature);
        o.insert(QStringLiteral("downloaded"), wasDownloaded);
        if (json)
            printOut(indentedJson(o));
        else
            printOut(QStringLiteral("XYLDARA_UPDATER_DOWNLOAD ok=1 version=%1 file=\"%2\" size=%3 sha256=%4 signature=%5 downloaded=%6")
                         .arg(doc.latest.version, isoFile).arg(doc.latest.size)
                         .arg(actualSha, doc.signature)
                         .arg(wasDownloaded ? 1 : 0));
        return Ok;
    }

    if (cmd == QLatin1String("install")) {
        if (!confirm) {
            printErr(QStringLiteral("install needs --confirm (it replaces the installed OS files)"));
            return Usage;
        }
        const UpdateResult r = performUpdate(repoSpec, isoArg, reinstall, keepIso, QStringLiteral("cli"));
        const QJsonObject o = r.toJson();
        if (r.uptodate) {
            if (json)
                printOut(indentedJson(o));
            else
                printOut(QStringLiteral("XYLDARA_UPDATER_UPTODATE current=%1 latest=%2").arg(r.previousVersion, r.version));
            return Ok;
        }
        if (!r.ok) {
            printErr(r.error);
            return OpFailed;
        }
        if (json) {
            printOut(indentedJson(o));
        } else {
            for (const StepResult &s : r.steps)
                printOut(QStringLiteral("XYLDARA_UPDATER_STEP name=%1 ok=%2 detail=\"%3\"").arg(s.name, s.ok ? QStringLiteral("1") : QStringLiteral("0"), s.detail));
            printOut(QStringLiteral("XYLDARA_UPDATER_DONE ok=1 version=%1 previous=%2 kernel=%3 iso_sha256=%4 signature=%5 duration_ms=%6")
                         .arg(r.version, r.previousVersion, r.kernel, r.sha256, r.signature).arg(r.durationMs));
        }
        return Ok;
    }

    if (cmd == QLatin1String("__install_root")) {
        if (::geteuid() != 0) {
            printErr(QStringLiteral("__install_root needs root"));
            return OpFailed;
        }
        auto onStep = [](const StepResult &s) {
            printOut(QStringLiteral("XYLDARA_UPDATER_STEP name=%1 ok=%2 detail=\"%3\"")
                         .arg(s.name, s.ok ? QStringLiteral("1") : QStringLiteral("0"), s.detail));
        };
        const UpdateResult r = performUpdate(repoSpec, isoArg, reinstall, keepIso,
                                             QStringLiteral("elevated"), onStep);
        printOut(QStringLiteral("XYLDARA_UPDATER_RESULT %1").arg(compactJson(r.toJson())));
        if (r.uptodate)
            return Ok;
        if (!r.ok) {
            printErr(r.error);
            return OpFailed;
        }
        return Ok;
    }

    printErr(QStringLiteral("unknown command: %1").arg(cmd));
    printUsage(stderr);
    return Usage;
}

} // namespace

class UpdaterBackend : public QObject
{
    Q_OBJECT
public:
    explicit UpdaterBackend(QObject *parent = nullptr) : QObject(parent) {}

    Q_INVOKABLE QString refresh()
    {
        const QString repo = resolveRepo(QString());
        const QJsonObject status = statusJson(repo);
        printOut(QStringLiteral("XYLDARA_UPDATER_READY version=%1 os=\"%2\" installed=%3 kernel=%4 repo=\"%5\"")
                     .arg(QString::fromLatin1(kVersion), status.value(QStringLiteral("os_pretty")).toString(),
                          status.value(QStringLiteral("installed")).toBool() ? QStringLiteral("1") : QStringLiteral("0"),
                          status.value(QStringLiteral("kernel")).toString(), repo));
        QJsonObject o;
        o.insert(QStringLiteral("ok"), true);
        o.insert(QStringLiteral("statusOk"), true);
        o.insert(QStringLiteral("status"), status);
        o.insert(QStringLiteral("message"), status.value(QStringLiteral("installed")).toBool()
                     ? QStringLiteral("Ready. Signed OS updates for this installed system.")
                     : QStringLiteral("Live ISO session. Install XYLDARA OS to a disk to enable updates."));
        return compactJson(o);
    }

    Q_INVOKABLE void startCheck()
    {
        if (m_busy.exchange(true)) {
            QJsonObject o;
            o.insert(QStringLiteral("ok"), false);
            o.insert(QStringLiteral("statusOk"), false);
            o.insert(QStringLiteral("message"), QStringLiteral("Xyldara Updater is busy."));
            emit checkFinished(compactJson(o));
            return;
        }
        QThread *t = QThread::create([this]() {
            const QString out = runCheck();
            m_busy.store(false);
            emit checkFinished(out);
        });
        connect(t, &QThread::finished, t, &QObject::deleteLater);
        t->start();
    }

    // Runs the update in a worker thread. When the window runs as root, the
    // update runs here. A normal desktop user gets the update through sudo,
    // using the administrator password from the password dialog.
    Q_INVOKABLE void startInstall(const QString &password)
    {
        if (m_busy.exchange(true)) {
            QJsonObject o;
            o.insert(QStringLiteral("ok"), false);
            o.insert(QStringLiteral("statusOk"), false);
            o.insert(QStringLiteral("message"), QStringLiteral("Xyldara Updater is busy."));
            emit installFinished(compactJson(o));
            return;
        }
        QThread *t = QThread::create([this, password]() {
            QString out;
            if (::geteuid() == 0)
                out = runInstallDirect();
            else
                out = runInstallElevated(password);
            m_busy.store(false);
            emit installFinished(out);
        });
        connect(t, &QThread::finished, t, &QObject::deleteLater);
        t->start();
    }

signals:
    void checkFinished(const QString &result);
    void installFinished(const QString &result);
    void stepFinished(const QString &name, bool ok, const QString &detail);

private:
    std::atomic<bool> m_busy{false};

    static QJsonObject outerFromResult(const UpdateResult &r)
    {
        QJsonObject o;
        if (r.ok) {
            o.insert(QStringLiteral("ok"), true);
            o.insert(QStringLiteral("statusOk"), true);
            o.insert(QStringLiteral("message"), r.uptodate
                         ? r.message
                         : QStringLiteral("Updated to XYLDARA OS %1. Restart to use the new kernel.").arg(r.version));
        } else {
            o.insert(QStringLiteral("ok"), false);
            o.insert(QStringLiteral("statusOk"), false);
            o.insert(QStringLiteral("message"), QStringLiteral("Update failed: %1").arg(r.error));
        }
        o.insert(QStringLiteral("result"), r.toJson());
        return o;
    }

    QString runCheck()
    {
        const QString repo = resolveRepo(QString());
        QTemporaryDir temp;
        RepoDoc doc;
        int code = Ok;
        QString error;
        QJsonObject o;
        if (!fetchAndVerifyRepo(repo, temp.path(), &doc, &code, &error) || !doc.hasLatest) {
            if (error.isEmpty())
                error = QStringLiteral("the update repository has no releases");
            printOut(QStringLiteral("XYLDARA_UPDATER_ERROR check %1").arg(error));
            o.insert(QStringLiteral("ok"), false);
            o.insert(QStringLiteral("statusOk"), false);
            o.insert(QStringLiteral("message"), QStringLiteral("Check failed: %1").arg(error));
            return compactJson(o);
        }
        const QJsonObject c = checkJson(doc, doc.latest);
        QJsonObject release = c.value(QStringLiteral("latest")).toObject();
        release.insert(QStringLiteral("update_available"), c.value(QStringLiteral("update_available")).toBool());
        printOut(QStringLiteral("XYLDARA_UPDATER_RELEASE %1").arg(compactJson(release)));
        o.insert(QStringLiteral("ok"), true);
        o.insert(QStringLiteral("statusOk"), true);
        o.insert(QStringLiteral("release"), release);
        o.insert(QStringLiteral("message"), c.value(QStringLiteral("message")).toString());
        return compactJson(o);
    }

    QString runInstallDirect()
    {
        const QString repo = resolveRepo(QString());
        auto onStep = [this](const StepResult &s) {
            emit stepFinished(s.name, s.ok, s.detail);
        };
        const UpdateResult r = performUpdate(repo, QString(), false, false, QStringLiteral("gui"), onStep);
        printOut(QStringLiteral("XYLDARA_UPDATER_RESULT %1").arg(compactJson(r.toJson())));
        return compactJson(outerFromResult(r));
    }

    QString runInstallElevated(const QString &password)
    {
        auto failed = [](const QString &msg) {
            QJsonObject o;
            o.insert(QStringLiteral("ok"), false);
            o.insert(QStringLiteral("statusOk"), false);
            o.insert(QStringLiteral("message"), msg);
            return compactJson(o);
        };
        const QString repo = resolveRepo(QString());
        QProcess proc;
        proc.setProgram(QStringLiteral("sudo"));
        proc.setArguments({QStringLiteral("-S"), QStringLiteral("-p"), QString(),
                           QStringLiteral("--"), QCoreApplication::applicationFilePath(),
                           QStringLiteral("__install_root"), QStringLiteral("--repo"), repo});
        proc.start();
        if (!proc.waitForStarted(10000))
            return failed(QStringLiteral("Update failed: could not start sudo: %1").arg(proc.errorString()));
        proc.write(password.toUtf8() + '\n');
        proc.closeWriteChannel();

        QByteArray outBuf;
        QByteArray errBuf;
        QString resultLine;
        const QRegularExpression stepRe(QStringLiteral("^XYLDARA_UPDATER_STEP name=(\\S+) ok=([01]) detail=\"(.*)\"$"));
        auto handleLine = [&](const QString &raw) {
            const QString line = raw.trimmed();
            if (line.startsWith(QStringLiteral("XYLDARA_UPDATER_STEP "))) {
                const QRegularExpressionMatch m = stepRe.match(line);
                if (m.hasMatch())
                    emit stepFinished(m.captured(1), m.captured(2) == QStringLiteral("1"), m.captured(3));
            } else if (line.startsWith(QStringLiteral("XYLDARA_UPDATER_RESULT "))) {
                resultLine = line.mid(int(qstrlen("XYLDARA_UPDATER_RESULT ")));
            }
        };
        auto consumeOut = [&]() {
            while (true) {
                const int idx = outBuf.indexOf('\n');
                if (idx < 0)
                    break;
                const QString line = QString::fromUtf8(outBuf.left(idx));
                outBuf.remove(0, idx + 1);
                handleLine(line);
            }
        };
        const qint64 deadline = QDateTime::currentMSecsSinceEpoch() + 4LL * 3600 * 1000;
        while (proc.state() != QProcess::NotRunning) {
            if (QDateTime::currentMSecsSinceEpoch() > deadline) {
                proc.kill();
                proc.waitForFinished(3000);
                return failed(QStringLiteral("Update failed: timed out waiting for the update."));
            }
            proc.waitForReadyRead(300);
            outBuf += proc.readAllStandardOutput();
            errBuf += proc.readAllStandardError();
            consumeOut();
        }
        outBuf += proc.readAllStandardOutput();
        errBuf += proc.readAllStandardError();
        consumeOut();
        if (!outBuf.trimmed().isEmpty())
            handleLine(QString::fromUtf8(outBuf));

        if (!resultLine.isEmpty()) {
            QJsonParseError pe;
            const QJsonDocument jd = QJsonDocument::fromJson(resultLine.toUtf8(), &pe);
            if (pe.error == QJsonParseError::NoError && jd.isObject()) {
                const QJsonObject child = jd.object();
                const bool ok = child.value(QStringLiteral("ok")).toBool();
                const bool uptodate = child.value(QStringLiteral("uptodate")).toBool();
                QJsonObject o;
                o.insert(QStringLiteral("ok"), ok);
                o.insert(QStringLiteral("statusOk"), ok);
                if (ok) {
                    o.insert(QStringLiteral("message"), uptodate
                                 ? child.value(QStringLiteral("message")).toString()
                                 : QStringLiteral("Updated to XYLDARA OS %1. Restart to use the new kernel.")
                                       .arg(child.value(QStringLiteral("version")).toString()));
                } else {
                    QString err = child.value(QStringLiteral("error")).toString();
                    if (err.isEmpty())
                        err = QStringLiteral("unknown error");
                    o.insert(QStringLiteral("message"), QStringLiteral("Update failed: %1").arg(err));
                }
                o.insert(QStringLiteral("result"), child);
                return compactJson(o);
            }
        }
        QString err = QString::fromUtf8(errBuf).trimmed();
        err.replace(QStringLiteral("\r"), QString());
        const QStringList lines = err.split('\n', Qt::SkipEmptyParts);
        if (!lines.isEmpty())
            err = lines.last().trimmed();
        if (err.isEmpty())
            err = QStringLiteral("the privileged updater exited with code %1").arg(proc.exitCode());
        if (err.contains(QStringLiteral("Sorry")) || err.contains(QStringLiteral("password"))
            || err.contains(QStringLiteral("sudoers")))
            return failed(QStringLiteral("Administrator password failed: %1").arg(err));
        return failed(QStringLiteral("Update failed: %1").arg(err));
    }
};

int main(int argc, char **argv)
{
    if (argc > 1) {
        QCoreApplication app(argc, argv);
        app.setApplicationName(QStringLiteral("xyldara-updater"));
        app.setApplicationVersion(QString::fromLatin1(kVersion));
        return runCli(app.arguments());
    }

    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("xyldara-updater"));
    app.setApplicationDisplayName(QStringLiteral("Xyldara Updater"));
    app.setApplicationVersion(QString::fromLatin1(kVersion));
    app.setOrganizationName(QStringLiteral("YeeYeeDevelopment"));

    QFont font(QStringLiteral("DejaVu Sans"));
    font.setPointSize(10);
    app.setFont(font);

    QString qmlDir = qEnvironmentVariable("XYLDARA_UPDATER_QML");
    if (qmlDir.isEmpty())
        qmlDir = QString::fromLatin1(kQmlDefault);
    const QUrl url = QUrl::fromLocalFile(QDir(qmlDir).filePath(QStringLiteral("main.qml")));
    if (!QFileInfo::exists(url.toLocalFile())) {
        printErr(QStringLiteral("main.qml not found in %1").arg(qmlDir));
        return OpFailed;
    }

    UpdaterBackend backend;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("updater"), &backend);
    QObject::connect(&engine, &QQmlApplicationEngine::warnings, &app,
                     [](const QList<QQmlError> &warnings) {
                         for (const QQmlError &warning : warnings)
                             printErr(QStringLiteral("QML: %1").arg(warning.toString()));
                     });
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreated, &app,
        [url](QObject *object, const QUrl &objectUrl) {
            if (!object && objectUrl == url) {
                qCritical() << "xyldara-updater: failed to load" << url.toString();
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
