// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// Xyldara Store 0.1.0: signed package store for .xyldara applications.
//
// The Store reads repository indexes from the directories listed in
// /etc/xyldara/store/sources.conf (default /usr/share/xyldara/store/repo).
// Every index.json must carry a detached Ed25519 signature (index.json.sig)
// that verifies against a public key in /etc/xyldara/store/trusted/*.pem.
// Installing a package checks its SHA-256 and size against the signed index,
// verifies the package itself with `xyldara-xyr verify` (trusted package
// signature), copies it to /var/lib/xyldara/store/apps/<id>.xyldara, and
// records the version in /var/lib/xyldara/store/installed.json. Update
// replaces installed packages when the signed catalog has a newer version;
// remove deletes the installed package. The GUI window lists the catalog and
// installs, updates, and removes rows with the mouse. Installs, updates, and
// removals need root; listing, inspecting, building indexes, and running
// installed packages work as a normal user. The live ISO runs from RAM, so
// installs last for the session.
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>

#include <unistd.h>

#include <algorithm>

namespace {

const char *kVersion = "0.1.0";
const char *kDefaultRepo = "/usr/share/xyldara/store/repo";
const char *kSourcesConf = "/etc/xyldara/store/sources.conf";
const char *kTrustedDir = "/etc/xyldara/store/trusted";
const char *kStateDir = "/var/lib/xyldara/store";
const char *kInstalledJson = "/var/lib/xyldara/store/installed.json";

enum ExitCode {
    Ok = 0,
    Usage = 2,
    InvalidRepo = 3,
    Untrusted = 4,
    OpFailed = 5,
};

struct ToolResult {
    bool ran = false;
    int exitCode = -1;
    QByteArray out;
    QByteArray err;
};

ToolResult runTool(const QString &program, const QStringList &args, int timeoutMs)
{
    ToolResult result;
    QProcess proc;
    proc.start(program, args);
    if (!proc.waitForStarted(5000))
        return result;
    if (!proc.waitForFinished(timeoutMs)) {
        proc.kill();
        proc.waitForFinished(1000);
        return result;
    }
    result.ran = proc.exitStatus() == QProcess::NormalExit;
    result.exitCode = proc.exitCode();
    result.out = proc.readAllStandardOutput();
    result.err = proc.readAllStandardError();
    return result;
}

void printOut(const QString &line)
{
    fprintf(stdout, "%s\n", line.toUtf8().constData());
    fflush(stdout);
}

void printErr(const QString &message)
{
    fprintf(stderr, "xyldara-store: %s\n", message.toUtf8().constData());
    fflush(stderr);
}

void printUsage(FILE *out)
{
    fprintf(out, "xyldara-store %s (Xyldara Store, XYLDARA OS)\n", kVersion);
    fprintf(out, "Usage:\n");
    fprintf(out, "  xyldara-store                         open the Store window\n");
    fprintf(out, "  xyldara-store version\n");
    fprintf(out, "  xyldara-store refresh\n");
    fprintf(out, "  xyldara-store list [--json]\n");
    fprintf(out, "  xyldara-store info <id> [--json]\n");
    fprintf(out, "  xyldara-store install <id>\n");
    fprintf(out, "  xyldara-store update [<id>]\n");
    fprintf(out, "  xyldara-store remove <id>\n");
    fprintf(out, "  xyldara-store run <id> [-- <app args>...]\n");
    fprintf(out, "  xyldara-store build-index [--sign KEY.pem] [--name NAME] <repo-dir>\n");
}

bool sha256File(const QString &path, QString *hex)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file))
        return false;
    *hex = QString::fromLatin1(hash.result().toHex());
    return true;
}

bool isPlainFile(const QString &path)
{
    const QFileInfo fi(path);
    return fi.exists() && fi.isFile() && !fi.isSymLink();
}

bool isPlainDir(const QString &path)
{
    const QFileInfo fi(path);
    return fi.exists() && fi.isDir() && !fi.isSymLink();
}

// A relative path with no absolute root, no "." or ".." segment, no
// backslashes, and no NUL bytes.
bool safeRelative(const QString &path)
{
    if (path.isEmpty() || path.startsWith('/') || path.contains('\\') || path.contains(QChar('\0')))
        return false;
    const QStringList parts = path.split('/');
    for (const QString &part : parts) {
        if (part.isEmpty() || part == QLatin1String(".") || part == QLatin1String(".."))
            return false;
    }
    return true;
}

int runProcess(const QString &program, const QStringList &args, QByteArray *out, QByteArray *err,
               int *exitCode, int timeoutMs)
{
    const ToolResult result = runTool(program, args, timeoutMs);
    if (out)
        *out = result.out;
    if (err)
        *err = result.err;
    if (exitCode)
        *exitCode = result.exitCode;
    return result.ran ? 0 : -1;
}

struct InstalledEntry {
    QString id;
    QString version;
    QString sha256;
};

struct StorePackage {
    QString id;
    QString name;
    QString version;
    QString description;
    QStringList permissions;
    QString file;
    QString sha256;
    QString repo;
    QString signature;
    QString status = QStringLiteral("available");
    QString installedVersion;
    qint64 size = 0;

    QString permissionsCsv() const
    {
        return permissions.isEmpty() ? QStringLiteral("none") : permissions.join(QLatin1Char(','));
    }
};

struct RepoInfo {
    QString repo;
    QString name;
    QString signature;
    int entries = 0;
};

struct CatalogResult {
    int code = Ok;
    QString error;
    QList<RepoInfo> repos;
    QList<StorePackage> packages;
};

// Dot-separated version comparison: numeric parts compare as numbers, other
// parts compare as text; missing parts count as "0".
bool versionGreater(const QString &a, const QString &b)
{
    static const QRegularExpression numeric(QStringLiteral("^[0-9]+$"));
    const QStringList pa = a.split(QRegularExpression(QStringLiteral("[._+-]")), Qt::SkipEmptyParts);
    const QStringList pb = b.split(QRegularExpression(QStringLiteral("[._+-]")), Qt::SkipEmptyParts);
    const int n = std::max(pa.size(), pb.size());
    for (int i = 0; i < n; ++i) {
        const QString x = i < pa.size() ? pa.at(i) : QStringLiteral("0");
        const QString y = i < pb.size() ? pb.at(i) : QStringLiteral("0");
        const bool xn = numeric.match(x).hasMatch();
        const bool yn = numeric.match(y).hasMatch();
        if (xn && yn) {
            const qlonglong xv = x.toLongLong();
            const qlonglong yv = y.toLongLong();
            if (xv != yv)
                return xv > yv;
        } else if (x != y) {
            return x > y;
        }
    }
    return false;
}

QString installedDir()
{
    return QDir(QString::fromLatin1(kStateDir)).filePath(QStringLiteral("apps"));
}

QString installedPath(const QString &id)
{
    return QDir(installedDir()).filePath(id + QStringLiteral(".xyldara"));
}

QStringList readSources(QString *error)
{
    const QString path = QString::fromLatin1(kSourcesConf);
    QStringList repos;
    const QFileInfo fi(path);
    if (fi.exists()) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            *error = QStringLiteral("cannot read %1").arg(path);
            return {};
        }
        const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
        for (QString line : lines) {
            line = line.trimmed();
            if (line.isEmpty() || line.startsWith('#') || line.startsWith(';'))
                continue;
            repos << line;
        }
    }
    if (repos.isEmpty())
        repos << QString::fromLatin1(kDefaultRepo);
    return repos;
}

bool verifyIndexSignature(const QString &repo, const QString &indexPath, QString *signature,
                          int *code, QString *error)
{
    const QString sigPath = indexPath + QStringLiteral(".sig");
    if (!QFileInfo::exists(sigPath)) {
        *code = Untrusted;
        *error = QStringLiteral("repository index is unsigned (repo: %1)").arg(repo);
        return false;
    }
    if (!isPlainFile(sigPath)) {
        *code = Untrusted;
        *error = QStringLiteral("repository index signature is not a regular file (repo: %1)").arg(repo);
        return false;
    }
    const QDir trustDir(QString::fromLatin1(kTrustedDir));
    const QStringList keys = trustDir.entryList({QStringLiteral("*.pem")}, QDir::Files, QDir::Name);
    for (const QString &key : keys) {
        const QString keyPath = trustDir.filePath(key);
        if (!isPlainFile(keyPath))
            continue;
        int rc = 0;
        if (runProcess(QStringLiteral("openssl"),
                       {QStringLiteral("pkeyutl"), QStringLiteral("-verify"), QStringLiteral("-pubin"),
                        QStringLiteral("-inkey"), keyPath, QStringLiteral("-rawin"),
                        QStringLiteral("-in"), indexPath, QStringLiteral("-sigfile"), sigPath},
                       nullptr, nullptr, &rc, 10000) == 0 && rc == 0) {
            *signature = QStringLiteral("trusted:") + key;
            return true;
        }
    }
    *code = Untrusted;
    *error = keys.isEmpty()
        ? QStringLiteral("no trusted store keys in %1; the repository index cannot be verified (repo: %2)")
              .arg(QString::fromLatin1(kTrustedDir), repo)
        : QStringLiteral("repository index signature is not valid for any trusted key (repo: %1)").arg(repo);
    return false;
}

bool readIndex(const QString &sourceRepo, RepoInfo *info, QList<StorePackage> *packages,
               int *code, QString *error)
{
    const QString repo = QFileInfo(sourceRepo).absoluteFilePath();
    if (!isPlainDir(repo)) {
        *code = InvalidRepo;
        *error = QStringLiteral("repository not found: %1").arg(sourceRepo);
        return false;
    }
    const QString indexPath = QDir(repo).filePath(QStringLiteral("index.json"));
    if (!isPlainFile(indexPath)) {
        *code = InvalidRepo;
        *error = QStringLiteral("repository has no index.json (repo: %1)").arg(repo);
        return false;
    }
    const QString sigPath = indexPath + QStringLiteral(".sig");
    QString signature;
    if (!verifyIndexSignature(repo, indexPath, &signature, code, error))
        return false;
    QFile file(indexPath);
    if (!file.open(QIODevice::ReadOnly)) {
        *code = InvalidRepo;
        *error = QStringLiteral("cannot read repository index: %1").arg(indexPath);
        return false;
    }
    const QByteArray data = file.readAll();
    if (data.size() > 1024 * 1024) {
        *code = InvalidRepo;
        *error = QStringLiteral("repository index is too large: %1").arg(indexPath);
        return false;
    }
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        *code = InvalidRepo;
        *error = QStringLiteral("repository index is not a valid JSON object (repo: %1)").arg(repo);
        return false;
    }
    const QJsonObject obj = doc.object();
    static const QSet<QString> allowedTop = {QStringLiteral("format"), QStringLiteral("name"),
                                             QStringLiteral("packages")};
    for (auto it = obj.constBegin(); it != obj.constEnd(); ++it) {
        if (!allowedTop.contains(it.key())) {
            *code = InvalidRepo;
            *error = QStringLiteral("unknown repository index field: %1").arg(it.key());
            return false;
        }
    }
    if (!obj.value(QStringLiteral("format")).isDouble() || obj.value(QStringLiteral("format")).toDouble() != 1.0) {
        *code = InvalidRepo;
        *error = QStringLiteral("unsupported repository index format (expected 1)");
        return false;
    }
    QString repoName = QFileInfo(repo).fileName();
    if (obj.contains(QStringLiteral("name"))) {
        if (!obj.value(QStringLiteral("name")).isString() || obj.value(QStringLiteral("name")).toString().size() > 120) {
            *code = InvalidRepo;
            *error = QStringLiteral("invalid repository name (repo: %1)").arg(repo);
            return false;
        }
        const QString n = obj.value(QStringLiteral("name")).toString().trimmed();
        if (!n.isEmpty())
            repoName = n;
    }
    if (!obj.value(QStringLiteral("packages")).isArray()) {
        *code = InvalidRepo;
        *error = QStringLiteral("repository index has no packages array (repo: %1)").arg(repo);
        return false;
    }
    static const QRegularExpression idRe(QStringLiteral("^[a-z0-9][a-z0-9._-]{2,63}$"));
    static const QRegularExpression versionRe(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9.+_-]{0,31}$"));
    static const QRegularExpression shaRe(QStringLiteral("^[0-9a-f]{64}$"));
    static const QSet<QString> allowedPkg = {
        QStringLiteral("id"), QStringLiteral("name"), QStringLiteral("version"), QStringLiteral("description"),
        QStringLiteral("permissions"), QStringLiteral("file"), QStringLiteral("sha256"), QStringLiteral("size")};
    QSet<QString> seenIds;
    const QJsonArray arr = obj.value(QStringLiteral("packages")).toArray();
    for (const QJsonValue &value : arr) {
        if (!value.isObject()) {
            *code = InvalidRepo;
            *error = QStringLiteral("invalid package entry in repository index (repo: %1)").arg(repo);
            return false;
        }
        const QJsonObject entry = value.toObject();
        for (auto it = entry.constBegin(); it != entry.constEnd(); ++it) {
            if (!allowedPkg.contains(it.key())) {
                *code = InvalidRepo;
                *error = QStringLiteral("unknown package field in repository index: %1").arg(it.key());
                return false;
            }
        }
        StorePackage p;
        p.repo = repo;
        p.signature = signature;
        p.id = entry.value(QStringLiteral("id")).toString();
        if (!entry.value(QStringLiteral("id")).isString() || !idRe.match(p.id).hasMatch()) {
            *code = InvalidRepo;
            *error = QStringLiteral("invalid package id in repository index: %1").arg(p.id);
            return false;
        }
        if (seenIds.contains(p.id)) {
            *code = InvalidRepo;
            *error = QStringLiteral("duplicate package id in repository index: %1").arg(p.id);
            return false;
        }
        seenIds.insert(p.id);
        p.name = entry.value(QStringLiteral("name")).toString().trimmed();
        if (!entry.value(QStringLiteral("name")).isString() || p.name.isEmpty() || p.name.size() > 80) {
            *code = InvalidRepo;
            *error = QStringLiteral("invalid package name in repository index (%1)").arg(p.id);
            return false;
        }
        p.version = entry.value(QStringLiteral("version")).toString();
        if (!entry.value(QStringLiteral("version")).isString() || !versionRe.match(p.version).hasMatch()) {
            *code = InvalidRepo;
            *error = QStringLiteral("invalid package version in repository index (%1)").arg(p.id);
            return false;
        }
        if (entry.contains(QStringLiteral("description"))) {
            if (!entry.value(QStringLiteral("description")).isString()
                || entry.value(QStringLiteral("description")).toString().size() > 240) {
                *code = InvalidRepo;
                *error = QStringLiteral("invalid package description in repository index (%1)").arg(p.id);
                return false;
            }
            p.description = entry.value(QStringLiteral("description")).toString();
        }
        if (entry.contains(QStringLiteral("permissions"))) {
            if (!entry.value(QStringLiteral("permissions")).isArray()) {
                *code = InvalidRepo;
                *error = QStringLiteral("permissions must be an array in repository index (%1)").arg(p.id);
                return false;
            }
            for (const QJsonValue &pv : entry.value(QStringLiteral("permissions")).toArray()) {
                const QString perm = pv.toString();
                if (!pv.isString()
                    || (perm != QLatin1String("graphics") && perm != QLatin1String("network")
                        && perm != QLatin1String("storage"))) {
                    *code = InvalidRepo;
                    *error = QStringLiteral("unknown permission in repository index (%1): %2").arg(p.id, perm);
                    return false;
                }
                if (p.permissions.contains(perm)) {
                    *code = InvalidRepo;
                    *error = QStringLiteral("duplicate permission in repository index (%1): %2").arg(p.id, perm);
                    return false;
                }
                p.permissions.append(perm);
            }
        }
        p.file = entry.value(QStringLiteral("file")).toString();
        if (!entry.value(QStringLiteral("file")).isString() || !safeRelative(p.file)
            || !p.file.startsWith(QLatin1String("packages/"))) {
            *code = InvalidRepo;
            *error = QStringLiteral("unsafe package file in repository index (%1)").arg(p.id);
            return false;
        }
        p.sha256 = entry.value(QStringLiteral("sha256")).toString();
        if (!entry.value(QStringLiteral("sha256")).isString() || !shaRe.match(p.sha256).hasMatch()) {
            *code = InvalidRepo;
            *error = QStringLiteral("invalid package checksum in repository index (%1)").arg(p.id);
            return false;
        }
        if (!entry.value(QStringLiteral("size")).isDouble()) {
            *code = InvalidRepo;
            *error = QStringLiteral("invalid package size in repository index (%1)").arg(p.id);
            return false;
        }
        const double sizeNum = entry.value(QStringLiteral("size")).toDouble();
        if (sizeNum < 0 || sizeNum != double(qint64(sizeNum))) {
            *code = InvalidRepo;
            *error = QStringLiteral("invalid package size in repository index (%1)").arg(p.id);
            return false;
        }
        p.size = qint64(sizeNum);
        packages->append(p);
    }
    info->repo = repo;
    info->name = repoName;
    info->signature = signature;
    info->entries = packages->size();
    return true;
}

bool loadCatalog(CatalogResult *result)
{
    result->code = Ok;
    result->error.clear();
    result->repos.clear();
    result->packages.clear();
    QString sourcesError;
    const QStringList sources = readSources(&sourcesError);
    if (!sourcesError.isEmpty()) {
        result->code = OpFailed;
        result->error = sourcesError;
        return false;
    }
    if (sources.isEmpty()) {
        result->code = InvalidRepo;
        result->error = QStringLiteral("no repositories configured in %1").arg(QString::fromLatin1(kSourcesConf));
        return false;
    }
    QMap<QString, StorePackage> byId;
    for (const QString &source : sources) {
        RepoInfo info;
        QList<StorePackage> packages;
        int code = Ok;
        QString error;
        if (!readIndex(source, &info, &packages, &code, &error)) {
            result->code = code;
            result->error = error;
            result->repos.clear();
            result->packages.clear();
            return false;
        }
        result->repos.append(info);
        for (const StorePackage &p : packages) {
            if (!byId.contains(p.id))
                byId.insert(p.id, p);
        }
    }
    result->packages = byId.values();
    return true;
}

bool readInstalled(QMap<QString, InstalledEntry> *installed, QString *error, int *code)
{
    installed->clear();
    const QString path = QString::fromLatin1(kInstalledJson);
    if (!QFileInfo::exists(path))
        return true;
    if (!isPlainFile(path)) {
        *code = OpFailed;
        *error = QStringLiteral("installed state is not a regular file: %1").arg(path);
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *code = OpFailed;
        *error = QStringLiteral("cannot read installed state: %1").arg(path);
        return false;
    }
    const QByteArray data = file.readAll();
    if (data.size() > 1024 * 1024) {
        *code = OpFailed;
        *error = QStringLiteral("installed state is too large: %1").arg(path);
        return false;
    }
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        *code = OpFailed;
        *error = QStringLiteral("installed state is not a valid JSON object: %1").arg(path);
        return false;
    }
    const QJsonObject obj = doc.object();
    if (!obj.value(QStringLiteral("format")).isDouble() || obj.value(QStringLiteral("format")).toDouble() != 1.0
        || !obj.value(QStringLiteral("installed")).isArray()) {
        *code = OpFailed;
        *error = QStringLiteral("installed state has an unsupported format: %1").arg(path);
        return false;
    }
    for (const QJsonValue &value : obj.value(QStringLiteral("installed")).toArray()) {
        if (!value.isObject()) {
            *code = OpFailed;
            *error = QStringLiteral("invalid entry in installed state");
            return false;
        }
        const QJsonObject entry = value.toObject();
        InstalledEntry e;
        e.id = entry.value(QStringLiteral("id")).toString();
        e.version = entry.value(QStringLiteral("version")).toString();
        e.sha256 = entry.value(QStringLiteral("sha256")).toString();
        if (e.id.isEmpty() || e.version.isEmpty()) {
            *code = OpFailed;
            *error = QStringLiteral("invalid entry in installed state");
            return false;
        }
        installed->insert(e.id, e);
    }
    return true;
}

bool writeInstalled(const QMap<QString, InstalledEntry> &installed, QString *error, int *code)
{
    if (!QDir().mkpath(QString::fromLatin1(kStateDir))) {
        *code = OpFailed;
        *error = QStringLiteral("cannot create %1").arg(QString::fromLatin1(kStateDir));
        return false;
    }
    QJsonArray arr;
    for (const InstalledEntry &e : installed) {
        QJsonObject o;
        o.insert(QStringLiteral("id"), e.id);
        o.insert(QStringLiteral("version"), e.version);
        o.insert(QStringLiteral("sha256"), e.sha256);
        arr.append(o);
    }
    QJsonObject root;
    root.insert(QStringLiteral("format"), 1);
    root.insert(QStringLiteral("installed"), arr);
    const QByteArray data = QJsonDocument(root).toJson(QJsonDocument::Indented);
    const QString path = QString::fromLatin1(kInstalledJson);
    const QString tmp = path + QStringLiteral(".tmp-") + QString::number(QCoreApplication::applicationPid());
    QFile file(tmp);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(data) != data.size()) {
        file.close();
        QFile::remove(tmp);
        *code = OpFailed;
        *error = QStringLiteral("cannot write installed state: %1").arg(path);
        return false;
    }
    file.close();
    QFile::setPermissions(tmp, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                    | QFileDevice::ReadGroup | QFileDevice::ReadOther);
    QFile::remove(path);
    if (!QFile::rename(tmp, path)) {
        QFile::remove(tmp);
        *code = OpFailed;
        *error = QStringLiteral("cannot write installed state: %1").arg(path);
        return false;
    }
    return true;
}

void applyInstalledStatus(QList<StorePackage> &packages, const QMap<QString, InstalledEntry> &installed)
{
    for (StorePackage &p : packages) {
        if (installed.contains(p.id)) {
            const InstalledEntry e = installed.value(p.id);
            p.installedVersion = e.version;
            p.status = versionGreater(p.version, e.version) ? QStringLiteral("update") : QStringLiteral("installed");
        } else {
            p.installedVersion.clear();
            p.status = QStringLiteral("available");
        }
    }
}

// Verifies the package named by a signed catalog entry before install/update:
// the file must exist in the repository, match the index SHA-256 and size, and
// pass `xyldara-xyr verify` with a trusted signature.
bool verifyCatalogPackage(const StorePackage &p, QString *pkgPath, QString *signature,
                          int *code, QString *error)
{
    const QString path = QDir(p.repo).filePath(p.file);
    const QFileInfo fi(path);
    if (!fi.exists() || !fi.isFile() || fi.isSymLink()) {
        *code = InvalidRepo;
        *error = QStringLiteral("package file is missing in the repository: %1").arg(p.file);
        return false;
    }
    if (fi.size() != p.size) {
        *code = InvalidRepo;
        *error = QStringLiteral("package size does not match the repository index: %1").arg(p.id);
        return false;
    }
    QString hash;
    if (!sha256File(path, &hash) || hash != p.sha256) {
        *code = InvalidRepo;
        *error = QStringLiteral("package checksum does not match the repository index: %1").arg(p.id);
        return false;
    }
    const ToolResult verify = runTool(QStringLiteral("xyldara-xyr"), {QStringLiteral("verify"), path}, 20000);
    if (!verify.ran) {
        *code = OpFailed;
        *error = QStringLiteral("cannot run xyldara-xyr verify: %1").arg(p.id);
        return false;
    }
    if (verify.exitCode == 4) {
        *code = Untrusted;
        *error = QStringLiteral("package signature is not trusted: %1").arg(p.id);
        return false;
    }
    const QString verifyOut = QString::fromUtf8(verify.out);
    static const QRegularExpression okRe(
        QStringLiteral("^XYR_VERIFY_OK id=(\\S+) version=(\\S+) permissions=(\\S+) signature=trusted:(\\S+)\\r?$"));
    QString matchedId;
    QString matchedVersion;
    QString matchedSignature;
    for (const QString &line : verifyOut.split(QLatin1Char('\n'))) {
        const QRegularExpressionMatch m = okRe.match(line);
        if (m.hasMatch()) {
            matchedId = m.captured(1);
            matchedVersion = m.captured(2);
            matchedSignature = QStringLiteral("trusted:") + m.captured(4);
            break;
        }
    }
    if (verify.exitCode != 0 || matchedId.isEmpty() || matchedId != p.id || matchedVersion != p.version) {
        *code = InvalidRepo;
        *error = QStringLiteral("package failed XYR verification: %1").arg(p.id);
        return false;
    }
    *pkgPath = path;
    if (signature)
        *signature = matchedSignature;
    return true;
}

bool copyInstalledPackage(const QString &pkgPath, const QString &id, QString *targetOut,
                          QString *error, int *code)
{
    if (!QDir().mkpath(installedDir())) {
        *code = OpFailed;
        *error = QStringLiteral("cannot create %1").arg(installedDir());
        return false;
    }
    const QString target = installedPath(id);
    const QString tmp = target + QStringLiteral(".tmp-") + QString::number(QCoreApplication::applicationPid());
    QFile::remove(tmp);
    if (!QFile::copy(pkgPath, tmp)) {
        *code = OpFailed;
        *error = QStringLiteral("cannot copy package to %1").arg(target);
        return false;
    }
    QFile::setPermissions(tmp, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                   | QFileDevice::ReadGroup | QFileDevice::ReadOther);
    QFile::remove(target);
    if (!QFile::rename(tmp, target)) {
        QFile::remove(tmp);
        *code = OpFailed;
        *error = QStringLiteral("cannot write package to %1").arg(target);
        return false;
    }
    *targetOut = target;
    return true;
}

bool installCore(const QString &id, QString *signatureOut, QString *versionOut, QString *targetOut,
                 QString *error, int *code)
{
    if (geteuid() != 0) {
        *code = OpFailed;
        *error = QStringLiteral("installing packages needs the root account");
        return false;
    }
    CatalogResult catalog;
    if (!loadCatalog(&catalog)) {
        *code = catalog.code;
        *error = catalog.error;
        return false;
    }
    StorePackage pkg;
    bool found = false;
    for (const StorePackage &p : catalog.packages) {
        if (p.id == id) {
            pkg = p;
            found = true;
            break;
        }
    }
    if (!found) {
        *code = OpFailed;
        *error = QStringLiteral("package not found in the catalog: %1").arg(id);
        return false;
    }
    QMap<QString, InstalledEntry> installed;
    int icode = Ok;
    QString ierr;
    if (!readInstalled(&installed, &ierr, &icode)) {
        *code = icode;
        *error = ierr;
        return false;
    }
    QString pkgPath;
    QString packageSignature;
    if (!verifyCatalogPackage(pkg, &pkgPath, &packageSignature, code, error))
        return false;
    QString target;
    if (!copyInstalledPackage(pkgPath, pkg.id, &target, error, code))
        return false;
    InstalledEntry entry;
    entry.id = pkg.id;
    entry.version = pkg.version;
    entry.sha256 = pkg.sha256;
    installed.insert(pkg.id, entry);
    if (!writeInstalled(installed, error, code))
        return false;
    if (signatureOut)
        *signatureOut = pkg.signature;
    if (versionOut)
        *versionOut = pkg.version;
    if (targetOut)
        *targetOut = target;
    return true;
}

bool removeCore(const QString &id, QString *error, int *code)
{
    if (geteuid() != 0) {
        *code = OpFailed;
        *error = QStringLiteral("removing packages needs the root account");
        return false;
    }
    QMap<QString, InstalledEntry> installed;
    int icode = Ok;
    QString ierr;
    if (!readInstalled(&installed, &ierr, &icode)) {
        *code = icode;
        *error = ierr;
        return false;
    }
    if (!installed.contains(id)) {
        *code = OpFailed;
        *error = QStringLiteral("package is not installed: %1").arg(id);
        return false;
    }
    QFile::remove(installedPath(id));
    installed.remove(id);
    if (!writeInstalled(installed, error, code))
        return false;
    return true;
}

bool updateCore(const QString &onlyId, QStringList *lines, int *updated, int *uptodate,
                QString *error, int *code)
{
    *updated = 0;
    *uptodate = 0;
    if (geteuid() != 0) {
        *code = OpFailed;
        *error = QStringLiteral("updating packages needs the root account");
        return false;
    }
    CatalogResult catalog;
    if (!loadCatalog(&catalog)) {
        *code = catalog.code;
        *error = catalog.error;
        return false;
    }
    QMap<QString, InstalledEntry> installed;
    int icode = Ok;
    QString ierr;
    if (!readInstalled(&installed, &ierr, &icode)) {
        *code = icode;
        *error = ierr;
        return false;
    }
    if (!onlyId.isEmpty()) {
        if (!installed.contains(onlyId)) {
            *code = OpFailed;
            *error = QStringLiteral("package is not installed: %1").arg(onlyId);
            return false;
        }
        bool inCatalog = false;
        for (const StorePackage &p : catalog.packages) {
            if (p.id == onlyId)
                inCatalog = true;
        }
        if (!inCatalog) {
            *code = OpFailed;
            *error = QStringLiteral("package is not in the catalog: %1").arg(onlyId);
            return false;
        }
    }
    bool changed = false;
    for (auto it = installed.begin(); it != installed.end(); ++it) {
        const QString id = it.key();
        if (!onlyId.isEmpty() && id != onlyId)
            continue;
        const InstalledEntry inst = it.value();
        const StorePackage *pkg = nullptr;
        for (const StorePackage &p : catalog.packages) {
            if (p.id == id) {
                pkg = &p;
                break;
            }
        }
        if (!pkg || !versionGreater(pkg->version, inst.version)) {
            lines->append(QStringLiteral("XYR_STORE_UPTODATE id=%1 version=%2").arg(id, inst.version));
            ++(*uptodate);
            continue;
        }
        QString pkgPath;
        if (!verifyCatalogPackage(*pkg, &pkgPath, nullptr, code, error))
            return false;
        QString target;
        if (!copyInstalledPackage(pkgPath, id, &target, error, code))
            return false;
        it.value().version = pkg->version;
        it.value().sha256 = pkg->sha256;
        changed = true;
        lines->append(QStringLiteral("XYR_STORE_UPDATED id=%1 from=%2 to=%3 file=%4")
                          .arg(id, inst.version, pkg->version, target));
        ++(*updated);
    }
    if (changed && !writeInstalled(installed, error, code))
        return false;
    return true;
}

QJsonObject packageObject(const StorePackage &p)
{
    QJsonObject o;
    o.insert(QStringLiteral("id"), p.id);
    o.insert(QStringLiteral("name"), p.name);
    o.insert(QStringLiteral("version"), p.version);
    o.insert(QStringLiteral("description"), p.description);
    o.insert(QStringLiteral("permissions"), QJsonArray::fromStringList(p.permissions));
    o.insert(QStringLiteral("size"), double(p.size));
    o.insert(QStringLiteral("sha256"), p.sha256);
    o.insert(QStringLiteral("status"), p.status);
    o.insert(QStringLiteral("installedVersion"), p.installedVersion);
    o.insert(QStringLiteral("signature"), p.signature);
    o.insert(QStringLiteral("repo"), p.repo);
    return o;
}

QJsonObject repoObject(const RepoInfo &r)
{
    QJsonObject o;
    o.insert(QStringLiteral("repo"), r.repo);
    o.insert(QStringLiteral("name"), r.name);
    o.insert(QStringLiteral("signature"), r.signature);
    o.insert(QStringLiteral("entries"), r.entries);
    return o;
}

QString statusSummary(int repos, int packages)
{
    return QStringLiteral("%1 signed %2 · %3 %4")
        .arg(repos)
        .arg(repos == 1 ? QStringLiteral("repository") : QStringLiteral("repositories"))
        .arg(packages)
        .arg(packages == 1 ? QStringLiteral("package") : QStringLiteral("packages"));
}

int cmdRefresh()
{
    CatalogResult catalog;
    if (!loadCatalog(&catalog)) {
        printErr(catalog.error);
        return catalog.code;
    }
    for (const RepoInfo &r : catalog.repos) {
        printOut(QStringLiteral("XYR_STORE_REPO repo=%1 name=%2 entries=%3 signature=%4")
                     .arg(r.repo, r.name).arg(r.entries).arg(r.signature));
    }
    printOut(QStringLiteral("XYR_STORE_REFRESH repos=%1 packages=%2")
                 .arg(catalog.repos.size()).arg(catalog.packages.size()));
    return Ok;
}

int cmdList(bool json)
{
    CatalogResult catalog;
    if (!loadCatalog(&catalog)) {
        printErr(catalog.error);
        return catalog.code;
    }
    QMap<QString, InstalledEntry> installed;
    int icode = Ok;
    QString ierr;
    if (!readInstalled(&installed, &ierr, &icode)) {
        printErr(ierr);
        return icode;
    }
    applyInstalledStatus(catalog.packages, installed);
    if (json) {
        QJsonObject root;
        QJsonArray repos;
        for (const RepoInfo &r : catalog.repos)
            repos.append(repoObject(r));
        QJsonArray packages;
        for (const StorePackage &p : catalog.packages)
            packages.append(packageObject(p));
        root.insert(QStringLiteral("repos"), repos);
        root.insert(QStringLiteral("packages"), packages);
        const QByteArray out = QJsonDocument(root).toJson(QJsonDocument::Compact);
        fwrite(out.constData(), 1, size_t(out.size()), stdout);
        fputc('\n', stdout);
        return Ok;
    }
    printOut(QStringLiteral("XYR_STORE_CATALOG repos=%1 packages=%2")
                 .arg(catalog.repos.size()).arg(catalog.packages.size()));
    for (const StorePackage &p : catalog.packages) {
        printOut(QStringLiteral("XYR_STORE_PACKAGE id=%1 name=%2 version=%3 permissions=%4 status=%5 installed_version=%6 signature=%7")
                     .arg(p.id, p.name, p.version, p.permissionsCsv(), p.status,
                          p.installedVersion.isEmpty() ? QStringLiteral("none") : p.installedVersion, p.signature));
    }
    return Ok;
}

int cmdInfo(const QString &id, bool json)
{
    CatalogResult catalog;
    if (!loadCatalog(&catalog)) {
        printErr(catalog.error);
        return catalog.code;
    }
    QMap<QString, InstalledEntry> installed;
    int icode = Ok;
    QString ierr;
    if (!readInstalled(&installed, &ierr, &icode)) {
        printErr(ierr);
        return icode;
    }
    applyInstalledStatus(catalog.packages, installed);
    const StorePackage *found = nullptr;
    for (const StorePackage &p : catalog.packages) {
        if (p.id == id) {
            found = &p;
            break;
        }
    }
    if (!found) {
        printErr(QStringLiteral("package not found in the catalog: %1").arg(id));
        return OpFailed;
    }
    if (json) {
        const QByteArray out = QJsonDocument(packageObject(*found)).toJson(QJsonDocument::Compact);
        fwrite(out.constData(), 1, size_t(out.size()), stdout);
        fputc('\n', stdout);
        return Ok;
    }
    printOut(QStringLiteral("XYR_STORE_INFO id=%1").arg(found->id));
    printOut(QStringLiteral("XYR_STORE_INFO name=%1").arg(found->name));
    printOut(QStringLiteral("XYR_STORE_INFO version=%1").arg(found->version));
    if (!found->description.isEmpty())
        printOut(QStringLiteral("XYR_STORE_INFO description=%1").arg(found->description));
    printOut(QStringLiteral("XYR_STORE_INFO permissions=%1").arg(found->permissionsCsv()));
    printOut(QStringLiteral("XYR_STORE_INFO size=%1").arg(found->size));
    printOut(QStringLiteral("XYR_STORE_INFO sha256=%1").arg(found->sha256));
    printOut(QStringLiteral("XYR_STORE_INFO status=%1").arg(found->status));
    printOut(QStringLiteral("XYR_STORE_INFO installed_version=%1")
                 .arg(found->installedVersion.isEmpty() ? QStringLiteral("none") : found->installedVersion));
    printOut(QStringLiteral("XYR_STORE_INFO signature=%1").arg(found->signature));
    printOut(QStringLiteral("XYR_STORE_INFO repo=%1").arg(found->repo));
    return Ok;
}

int cmdInstall(const QString &id)
{
    QString signature;
    QString version;
    QString target;
    QString error;
    int code = Ok;
    if (!installCore(id, &signature, &version, &target, &error, &code)) {
        printErr(error);
        return code;
    }
    printOut(QStringLiteral("XYR_STORE_INSTALLED id=%1 version=%2 signature=%3 file=%4")
                 .arg(id, version, signature, target));
    return Ok;
}

int cmdUpdate(const QString &onlyId)
{
    QStringList lines;
    int updated = 0;
    int uptodate = 0;
    QString error;
    int code = Ok;
    if (!updateCore(onlyId, &lines, &updated, &uptodate, &error, &code)) {
        printErr(error);
        return code;
    }
    for (const QString &line : lines)
        printOut(line);
    printOut(QStringLiteral("XYR_STORE_UPDATE updated=%1 uptodate=%2").arg(updated).arg(uptodate));
    return Ok;
}

int cmdRemove(const QString &id)
{
    QString error;
    int code = Ok;
    if (!removeCore(id, &error, &code)) {
        printErr(error);
        return code;
    }
    printOut(QStringLiteral("XYR_STORE_REMOVED id=%1").arg(id));
    return Ok;
}

int cmdRun(const QString &id, const QStringList &appArgs)
{
    QMap<QString, InstalledEntry> installed;
    int code = Ok;
    QString error;
    if (!readInstalled(&installed, &error, &code)) {
        printErr(error);
        return code;
    }
    if (!installed.contains(id)) {
        printErr(QStringLiteral("package is not installed: %1").arg(id));
        return OpFailed;
    }
    QStringList args = {QStringLiteral("run"), installedPath(id)};
    if (!appArgs.isEmpty())
        args << QStringLiteral("--") << appArgs;
    QProcess proc;
    proc.setProcessChannelMode(QProcess::ForwardedChannels);
    proc.start(QStringLiteral("xyldara-xyr"), args);
    if (!proc.waitForStarted(5000)) {
        printErr(QStringLiteral("cannot start xyldara-xyr: %1").arg(proc.errorString()));
        return OpFailed;
    }
    proc.waitForFinished(-1);
    if (proc.exitStatus() != QProcess::NormalExit)
        return OpFailed;
    return proc.exitCode();
}

int cmdBuildIndex(const QString &repoDirArg, const QString &signKey, const QString &repoName)
{
    const QString repoDir = QFileInfo(repoDirArg).absoluteFilePath();
    if (!isPlainDir(repoDir)) {
        printErr(QStringLiteral("repository directory not found: %1").arg(repoDirArg));
        return InvalidRepo;
    }
    const QString packagesDir = QDir(repoDir).filePath(QStringLiteral("packages"));
    if (!isPlainDir(packagesDir)) {
        printErr(QStringLiteral("repository has no packages/ directory: %1").arg(repoDir));
        return InvalidRepo;
    }
    const QStringList files = QDir(packagesDir).entryList({QStringLiteral("*.xyldara")}, QDir::Files | QDir::NoSymLinks, QDir::Name);
    if (files.isEmpty()) {
        printErr(QStringLiteral("no .xyldara packages in %1").arg(packagesDir));
        return InvalidRepo;
    }
    QMap<QString, StorePackage> byId;
    for (const QString &fileName : files) {
        const QString path = QDir(packagesDir).filePath(fileName);
        const ToolResult verify = runTool(QStringLiteral("xyldara-xyr"), {QStringLiteral("verify"), path}, 20000);
        if (!verify.ran) {
            printErr(QStringLiteral("cannot run xyldara-xyr verify: %1").arg(fileName));
            return OpFailed;
        }
        if (verify.exitCode == 4) {
            printErr(QStringLiteral("package is not signed or not trusted: %1").arg(fileName));
            return Untrusted;
        }
        static const QRegularExpression okRe(
            QStringLiteral("^XYR_VERIFY_OK id=(\\S+) version=(\\S+) permissions=(\\S+) signature=trusted:(\\S+)\\r?$"));
        QString id;
        QString version;
        QStringList perms;
        for (const QString &line : QString::fromUtf8(verify.out).split(QLatin1Char('\n'))) {
            const QRegularExpressionMatch m = okRe.match(line);
            if (m.hasMatch()) {
                id = m.captured(1);
                version = m.captured(2);
                if (m.captured(3) != QLatin1String("none"))
                    perms = m.captured(3).split(QLatin1Char(','));
                break;
            }
        }
        if (verify.exitCode != 0 || id.isEmpty()) {
            printErr(QStringLiteral("package failed XYR verification: %1").arg(fileName));
            return InvalidRepo;
        }
        const ToolResult info = runTool(QStringLiteral("xyldara-xyr"),
                                        {QStringLiteral("info"), path}, 20000);
        if (!info.ran || info.exitCode != 0) {
            printErr(QStringLiteral("cannot read package manifest: %1").arg(fileName));
            return InvalidRepo;
        }
        QString name;
        QString description;
        for (QString line : QString::fromUtf8(info.out).split(QLatin1Char('\n'))) {
            if (line.endsWith(QLatin1Char('\r')))
                line.chop(1);
            if (line.startsWith(QLatin1String("XYR_INFO name=")))
                name = line.mid(14);
            else if (line.startsWith(QLatin1String("XYR_INFO description=")))
                description = line.mid(21);
        }
        if (name.isEmpty()) {
            printErr(QStringLiteral("package manifest has no name: %1").arg(fileName));
            return InvalidRepo;
        }
        StorePackage p;
        p.id = id;
        p.name = name;
        p.version = version;
        p.description = description;
        p.permissions = perms;
        p.file = QStringLiteral("packages/") + fileName;
        if (!sha256File(path, &p.sha256)) {
            printErr(QStringLiteral("cannot hash package: %1").arg(fileName));
            return OpFailed;
        }
        p.size = QFileInfo(path).size();
        if (byId.contains(id)) {
            const StorePackage old = byId.value(id);
            if (versionGreater(version, old.version)) {
                byId.insert(id, p);
            } else if (versionGreater(old.version, version)) {
                // Keep the newer package that was already selected.
            } else {
                printErr(QStringLiteral("duplicate package id and version: %1 %2").arg(id, version));
                return InvalidRepo;
            }
        } else {
            byId.insert(id, p);
        }
    }
    QJsonObject root;
    root.insert(QStringLiteral("format"), 1);
    root.insert(QStringLiteral("name"), repoName.trimmed().isEmpty()
                                           ? QStringLiteral("Xyldara Store Repository")
                                           : repoName.trimmed());
    QJsonArray arr;
    for (const StorePackage &p : byId) {
        QJsonObject o;
        o.insert(QStringLiteral("id"), p.id);
        o.insert(QStringLiteral("name"), p.name);
        o.insert(QStringLiteral("version"), p.version);
        if (!p.description.isEmpty())
            o.insert(QStringLiteral("description"), p.description);
        o.insert(QStringLiteral("permissions"), QJsonArray::fromStringList(p.permissions));
        o.insert(QStringLiteral("file"), p.file);
        o.insert(QStringLiteral("sha256"), p.sha256);
        o.insert(QStringLiteral("size"), double(p.size));
        arr.append(o);
    }
    root.insert(QStringLiteral("packages"), arr);
    const QString indexPath = QDir(repoDir).filePath(QStringLiteral("index.json"));
    const QByteArray bytes = QJsonDocument(root).toJson(QJsonDocument::Indented);
    {
        QFile file(indexPath);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(bytes) != bytes.size()) {
            printErr(QStringLiteral("cannot write %1").arg(indexPath));
            return OpFailed;
        }
    }
    QFile::setPermissions(indexPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                         | QFileDevice::ReadGroup | QFileDevice::ReadOther);
    const QString sigPath = indexPath + QStringLiteral(".sig");
    QString sigLabel = QStringLiteral("unsigned");
    if (!signKey.isEmpty()) {
        const QFileInfo keyInfo(signKey);
        if (!keyInfo.exists() || !keyInfo.isFile()) {
            printErr(QStringLiteral("signing key not found: %1").arg(signKey));
            return Usage;
        }
        QByteArray errOut;
        int rc = 0;
        const ToolResult sign = runTool(QStringLiteral("openssl"),
                                        {QStringLiteral("pkeyutl"), QStringLiteral("-sign"),
                                         QStringLiteral("-inkey"), keyInfo.absoluteFilePath(),
                                         QStringLiteral("-rawin"), QStringLiteral("-in"), indexPath,
                                         QStringLiteral("-out"), sigPath}, 15000);
        if (!sign.ran || sign.exitCode != 0) {
            printErr(QStringLiteral("cannot sign the repository index: %1")
                         .arg(QString::fromUtf8(sign.err).trimmed().isEmpty()
                                  ? QStringLiteral("openssl failed")
                                  : QString::fromUtf8(sign.err).trimmed()));
            return OpFailed;
        }
        QFile::setPermissions(sigPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                             | QFileDevice::ReadGroup | QFileDevice::ReadOther);
        sigLabel = QStringLiteral("signed:") + keyInfo.fileName();
    } else {
        QFile::remove(sigPath);
    }
    QString indexHash;
    if (!sha256File(indexPath, &indexHash)) {
        printErr(QStringLiteral("cannot hash %1").arg(indexPath));
        return OpFailed;
    }
    printOut(QStringLiteral("XYR_STORE_INDEX entries=%1 signature=%2 file=%3 sha256=%4")
                 .arg(byId.size()).arg(sigLabel, indexPath, indexHash));
    return Ok;
}

class XyldaraStoreBackend final : public QObject {
    Q_OBJECT
public:
    Q_INVOKABLE QString refresh()
    {
        QJsonObject root;
        CatalogResult catalog;
        if (!loadCatalog(&catalog)) {
            root.insert(QStringLiteral("ok"), false);
            root.insert(QStringLiteral("message"), catalog.error);
            root.insert(QStringLiteral("summary"), QStringLiteral("Catalog unavailable"));
            root.insert(QStringLiteral("updated"), QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")));
            root.insert(QStringLiteral("packages"), QJsonArray());
            return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact));
        }
        QMap<QString, InstalledEntry> installed;
        int code = Ok;
        QString error;
        if (!readInstalled(&installed, &error, &code)) {
            root.insert(QStringLiteral("ok"), false);
            root.insert(QStringLiteral("message"), error);
            root.insert(QStringLiteral("summary"), statusSummary(catalog.repos.size(), catalog.packages.size()));
            root.insert(QStringLiteral("updated"), QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")));
            root.insert(QStringLiteral("packages"), QJsonArray());
            return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact));
        }
        applyInstalledStatus(catalog.packages, installed);
        QJsonArray packages;
        for (const StorePackage &p : catalog.packages)
            packages.append(packageObject(p));
        root.insert(QStringLiteral("ok"), true);
        root.insert(QStringLiteral("message"), QString());
        root.insert(QStringLiteral("summary"), statusSummary(catalog.repos.size(), catalog.packages.size()));
        root.insert(QStringLiteral("updated"), QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")));
        root.insert(QStringLiteral("packages"), packages);
        return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact));
    }

    Q_INVOKABLE QString act(const QString &id, const QString &action)
    {
        QJsonObject root;
        bool ok = false;
        QString message;
        if (action == QLatin1String("install") || action == QLatin1String("update")) {
            QString signature;
            QString version;
            QString target;
            QString error;
            int code = Ok;
            ok = installCore(id, &signature, &version, &target, &error, &code);
            if (ok)
                message = QStringLiteral("Installed %1 %2.").arg(id, version);
            else
                message = error;
        } else if (action == QLatin1String("remove")) {
            QString error;
            int code = Ok;
            ok = removeCore(id, &error, &code);
            if (ok)
                message = QStringLiteral("Removed %1.").arg(id);
            else
                message = error;
        } else {
            message = QStringLiteral("Unknown store action.");
        }
        root.insert(QStringLiteral("ok"), ok);
        root.insert(QStringLiteral("message"), message);
        return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact));
    }
};

int runCli(const QStringList &args)
{
    const QString cmd = args.at(1);
    if (cmd == QLatin1String("version") || cmd == QLatin1String("--version")) {
        printOut(QStringLiteral("xyldara-store %1 (Xyldara Store, XYLDARA OS)").arg(QString::fromLatin1(kVersion)));
        return Ok;
    }
    if (cmd == QLatin1String("help") || cmd == QLatin1String("-h") || cmd == QLatin1String("--help")) {
        printUsage(stdout);
        return Ok;
    }
    if (cmd == QLatin1String("refresh"))
        return cmdRefresh();
    if (cmd == QLatin1String("list")) {
        bool json = false;
        for (int i = 2; i < args.size(); ++i) {
            if (args.at(i) == QLatin1String("--json"))
                json = true;
            else {
                printErr(QStringLiteral("unexpected argument: %1").arg(args.at(i)));
                return Usage;
            }
        }
        return cmdList(json);
    }
    if (cmd == QLatin1String("info")) {
        QString id;
        bool json = false;
        for (int i = 2; i < args.size(); ++i) {
            const QString arg = args.at(i);
            if (arg == QLatin1String("--json"))
                json = true;
            else if (id.isEmpty() && !arg.startsWith(QLatin1String("--")))
                id = arg;
            else {
                printErr(QStringLiteral("unexpected argument: %1").arg(arg));
                return Usage;
            }
        }
        if (id.isEmpty()) {
            printUsage(stderr);
            return Usage;
        }
        return cmdInfo(id, json);
    }
    if (cmd == QLatin1String("install") || cmd == QLatin1String("remove")) {
        if (args.size() != 3 || args.at(2).startsWith(QLatin1String("--"))) {
            printUsage(stderr);
            return Usage;
        }
        return cmd == QLatin1String("install") ? cmdInstall(args.at(2)) : cmdRemove(args.at(2));
    }
    if (cmd == QLatin1String("update")) {
        QString id;
        for (int i = 2; i < args.size(); ++i) {
            const QString arg = args.at(i);
            if (arg.startsWith(QLatin1String("--")) || !id.isEmpty()) {
                printErr(QStringLiteral("unexpected argument: %1").arg(arg));
                return Usage;
            }
            id = arg;
        }
        return cmdUpdate(id);
    }
    if (cmd == QLatin1String("run")) {
        if (args.size() < 3 || args.at(2).startsWith(QLatin1String("--"))) {
            printUsage(stderr);
            return Usage;
        }
        const QString id = args.at(2);
        QStringList appArgs;
        for (int i = 3; i < args.size(); ++i) {
            if (args.at(i) == QLatin1String("--")) {
                appArgs = args.mid(i + 1);
                break;
            }
            appArgs << args.at(i);
        }
        return cmdRun(id, appArgs);
    }
    if (cmd == QLatin1String("build-index")) {
        QString signKey;
        QString repoName;
        QString repoDir;
        for (int i = 2; i < args.size(); ++i) {
            const QString arg = args.at(i);
            if (arg == QLatin1String("--sign") || arg == QLatin1String("--name")) {
                if (i + 1 >= args.size()) {
                    printErr(QStringLiteral("%1 needs a value").arg(arg));
                    return Usage;
                }
                const QString value = args.at(++i);
                if (arg == QLatin1String("--sign"))
                    signKey = value;
                else
                    repoName = value;
            } else if (arg.startsWith(QLatin1String("--"))) {
                printErr(QStringLiteral("unknown option: %1").arg(arg));
                return Usage;
            } else if (repoDir.isEmpty()) {
                repoDir = arg;
            } else {
                printErr(QStringLiteral("unexpected argument: %1").arg(arg));
                return Usage;
            }
        }
        if (repoDir.isEmpty()) {
            printUsage(stderr);
            return Usage;
        }
        return cmdBuildIndex(repoDir, signKey, repoName);
    }
    printErr(QStringLiteral("unknown command: %1").arg(cmd));
    printUsage(stderr);
    return Usage;
}

} // namespace

int main(int argc, char **argv)
{
    if (argc > 1) {
        QCoreApplication app(argc, argv);
        app.setApplicationName(QStringLiteral("xyldara-store"));
        app.setApplicationVersion(QString::fromLatin1(kVersion));
        return runCli(app.arguments());
    }

    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("xyldara-store"));
    app.setApplicationDisplayName(QStringLiteral("Xyldara Store"));
    app.setApplicationVersion(QString::fromLatin1(kVersion));
    app.setOrganizationName(QStringLiteral("YeeYeeDevelopment"));

    QFont font(QStringLiteral("DejaVu Sans"));
    font.setPointSize(10);
    app.setFont(font);

    QString qmlDir = qEnvironmentVariable("XYLDARA_STORE_QML");
    if (qmlDir.isEmpty())
        qmlDir = QStringLiteral("/usr/share/xyldara/store");
    const QUrl url = QUrl::fromLocalFile(QDir(qmlDir).filePath(QStringLiteral("main.qml")));

    QQmlApplicationEngine engine;
    XyldaraStoreBackend backend;
    engine.rootContext()->setContextProperty(QStringLiteral("store"), &backend);

    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreated, &app,
        [url](QObject *object, const QUrl &objectUrl) {
            if (!object && objectUrl == url) {
                qCritical() << "xyldara-store: failed to load" << url.toString();
                QCoreApplication::exit(2);
            }
        },
        Qt::QueuedConnection);

    engine.load(url);
    if (engine.rootObjects().isEmpty()) {
        qCritical() << "xyldara-store: no root window for" << url.toString();
        return 2;
    }
    return app.exec();
}

#include "main.moc"
