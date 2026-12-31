// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// xyldara-xyr 0.1.0: Xyldara Runtime (XYR) for .xyldara application packages.
//
// XYR reads a .xyldara tar package, validates its layout and manifest, checks
// the SHA-256 list of every payload file, verifies the detached Ed25519
// signature of xyldara.json against trusted keys in /etc/xyldara/xyr/trusted
// (unless --allow-unsigned is given for a local development package), and runs
// the entry point inside a bubblewrap sandbox with only the permissions the
// manifest declares: graphics (Wayland socket), network (host network
// namespace), and storage (a per-app data directory as $HOME). See
// docs/XYR.md for the format and the sandbox design.
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QUuid>

#include <cstdio>

namespace {

const char *kVersion = "0.1.0";
const char *kTrustedDir = "/etc/xyldara/xyr/trusted";

enum ExitCode {
    Ok = 0,
    Usage = 2,
    InvalidPackage = 3,
    Untrusted = 4,
    SandboxFailed = 5,
};

struct XyrError {
    int code = Ok;
    QString message;
};

struct Package {
    QString file;
    QString staging;
    QString id;
    QString name;
    QString version;
    QString description;
    QString entry; // path inside the package, starts with "app/"
    QStringList permissions;
    QString signature; // "trusted:<key>", "unsigned"
    bool hasGraphics = false;
    bool hasNetwork = false;
    bool hasStorage = false;
};

void printOut(const QString &line)
{
    fprintf(stdout, "%s\n", line.toUtf8().constData());
    fflush(stdout);
}

void printErr(const QString &message)
{
    fprintf(stderr, "xyldara-xyr: %s\n", message.toUtf8().constData());
    fflush(stderr);
}

void printUsage()
{
    printOut(QStringLiteral("xyldara-xyr %1 (Xyldara Runtime, XYLDARA OS)").arg(QString::fromLatin1(kVersion)));
    printOut(QStringLiteral("Usage:"));
    printOut(QStringLiteral("  xyldara-xyr version"));
    printOut(QStringLiteral("  xyldara-xyr info [--allow-unsigned] <package.xyldara>"));
    printOut(QStringLiteral("  xyldara-xyr verify [--allow-unsigned] <package.xyldara>"));
    printOut(QStringLiteral("  xyldara-xyr run [--allow-unsigned] <package.xyldara> [-- <app args>...]"));
}

// Runs a helper program (tar, openssl, ...) and collects its output. Returns
// false when the program did not start, timed out, or ended by a signal.
bool runProcess(const QString &program, const QStringList &args, QByteArray *out, QByteArray *err,
                int *exitCode, int timeoutMs)
{
    QProcess proc;
    proc.start(program, args);
    if (!proc.waitForStarted(5000))
        return false;
    if (!proc.waitForFinished(timeoutMs)) {
        proc.kill();
        proc.waitForFinished(1000);
        return false;
    }
    if (out)
        *out = proc.readAllStandardOutput();
    if (err)
        *err = proc.readAllStandardError();
    if (proc.exitStatus() != QProcess::NormalExit)
        return false;
    if (exitCode)
        *exitCode = proc.exitCode();
    return true;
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

// A relative path with no absolute root, no "." or ".." segment, and no
// backslashes or NUL bytes.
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

void cleanupStaging(Package &pkg)
{
    if (!pkg.staging.isEmpty())
        QDir(pkg.staging).removeRecursively();
    pkg.staging.clear();
}

// Checks the tar member list before extraction: only regular files and
// directories may exist, only the known top-level entries are allowed, every
// path is relative and normalized, and xyldara.json + files.sha256 exist.
bool validateArchiveEntries(const QString &file, XyrError *err)
{
    QByteArray namesRaw;
    QByteArray verboseRaw;
    int rc = 0;
    if (!runProcess(QStringLiteral("tar"), {QStringLiteral("-tf"), file}, &namesRaw, nullptr, &rc, 15000)
        || rc != 0) {
        err->code = InvalidPackage;
        err->message = QStringLiteral("cannot read package archive");
        return false;
    }
    if (!runProcess(QStringLiteral("tar"), {QStringLiteral("-tvf"), file}, &verboseRaw, nullptr, &rc, 15000)
        || rc != 0) {
        err->code = InvalidPackage;
        err->message = QStringLiteral("cannot list package archive");
        return false;
    }
    const QStringList names = QString::fromUtf8(namesRaw).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    const QStringList verbose = QString::fromUtf8(verboseRaw).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    if (names.isEmpty() || names.size() != verbose.size()) {
        err->code = InvalidPackage;
        err->message = QStringLiteral("unexpected package archive listing");
        return false;
    }
    bool hasManifest = false;
    bool hasFileList = false;
    QSet<QString> seen;
    for (int i = 0; i < names.size(); ++i) {
        const QString rawName = names.at(i);
        const QChar type = verbose.at(i).at(0);
        if (type != QLatin1Char('-') && type != QLatin1Char('d')) {
            err->code = InvalidPackage;
            err->message = QStringLiteral("unsupported entry type in package: %1").arg(rawName);
            return false;
        }
        QString name = rawName;
        const bool isDirEntry = name.endsWith('/');
        if (isDirEntry)
            name.chop(1);
        if (name.isEmpty() || !safeRelative(name)) {
            err->code = InvalidPackage;
            err->message = QStringLiteral("unsafe path in package: %1").arg(rawName);
            return false;
        }
        if (seen.contains(name)) {
            err->code = InvalidPackage;
            err->message = QStringLiteral("duplicate entry in package: %1").arg(name);
            return false;
        }
        seen.insert(name);
        if (name == QLatin1String("xyldara.json") || name == QLatin1String("files.sha256")
            || name == QLatin1String("manifest.sig")) {
            if (type != QLatin1Char('-') || isDirEntry) {
                err->code = InvalidPackage;
                err->message = QStringLiteral("%1 must be a regular file").arg(name);
                return false;
            }
            if (name == QLatin1String("xyldara.json"))
                hasManifest = true;
            if (name == QLatin1String("files.sha256"))
                hasFileList = true;
        } else if (name == QLatin1String("app") || name.startsWith(QLatin1String("app/"))) {
            // Payload entries; verified by checksum and type after extraction.
        } else {
            err->code = InvalidPackage;
            err->message = QStringLiteral("unexpected top-level entry in package: %1").arg(name);
            return false;
        }
    }
    if (!hasManifest || !hasFileList) {
        err->code = InvalidPackage;
        err->message = QStringLiteral("package is missing xyldara.json or files.sha256");
        return false;
    }
    return true;
}

bool extractPackage(const QString &file, const QString &staging, XyrError *err)
{
    if (!QDir().mkpath(staging)) {
        err->code = InvalidPackage;
        err->message = QStringLiteral("cannot create the staging directory");
        return false;
    }
    QFile::setPermissions(staging, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    int rc = 0;
    if (!runProcess(QStringLiteral("tar"),
                    {QStringLiteral("-xf"), file, QStringLiteral("-C"), staging,
                     QStringLiteral("--no-same-owner"), QStringLiteral("--no-same-permissions")},
                    nullptr, nullptr, &rc, 30000)
        || rc != 0) {
        err->code = InvalidPackage;
        err->message = QStringLiteral("cannot extract package archive");
        return false;
    }
    return true;
}

bool readManifest(const QString &staging, Package *pkg, XyrError *err)
{
    const QString manifestPath = staging + QStringLiteral("/xyldara.json");
    if (!isPlainFile(manifestPath)) {
        err->code = InvalidPackage;
        err->message = QStringLiteral("xyldara.json is not a regular file");
        return false;
    }
    QFile file(manifestPath);
    if (!file.open(QIODevice::ReadOnly)) {
        err->code = InvalidPackage;
        err->message = QStringLiteral("cannot read xyldara.json");
        return false;
    }
    const QByteArray data = file.readAll();
    if (data.size() > 64 * 1024) {
        err->code = InvalidPackage;
        err->message = QStringLiteral("xyldara.json is too large");
        return false;
    }
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        err->code = InvalidPackage;
        err->message = QStringLiteral("xyldara.json is not a valid JSON object");
        return false;
    }
    const QJsonObject obj = doc.object();
    static const QSet<QString> allowedFields = {
        QStringLiteral("format"), QStringLiteral("id"), QStringLiteral("name"), QStringLiteral("version"),
        QStringLiteral("description"), QStringLiteral("entry"), QStringLiteral("permissions")};
    for (auto it = obj.constBegin(); it != obj.constEnd(); ++it) {
        if (!allowedFields.contains(it.key())) {
            err->code = InvalidPackage;
            err->message = QStringLiteral("unknown manifest field: %1").arg(it.key());
            return false;
        }
    }
    if (!obj.value(QStringLiteral("format")).isDouble() || obj.value(QStringLiteral("format")).toDouble() != 1.0) {
        err->code = InvalidPackage;
        err->message = QStringLiteral("unsupported package format (expected 1)");
        return false;
    }
    static const QRegularExpression idRe(QStringLiteral("^[a-z0-9][a-z0-9._-]{2,63}$"));
    pkg->id = obj.value(QStringLiteral("id")).toString();
    if (!obj.value(QStringLiteral("id")).isString() || !idRe.match(pkg->id).hasMatch()) {
        err->code = InvalidPackage;
        err->message = QStringLiteral("invalid package id");
        return false;
    }
    if (!obj.value(QStringLiteral("name")).isString()) {
        err->code = InvalidPackage;
        err->message = QStringLiteral("invalid package name");
        return false;
    }
    pkg->name = obj.value(QStringLiteral("name")).toString().trimmed();
    if (pkg->name.isEmpty() || pkg->name.size() > 80) {
        err->code = InvalidPackage;
        err->message = QStringLiteral("invalid package name");
        return false;
    }
    static const QRegularExpression versionRe(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9.+_-]{0,31}$"));
    pkg->version = obj.value(QStringLiteral("version")).toString();
    if (!obj.value(QStringLiteral("version")).isString() || !versionRe.match(pkg->version).hasMatch()) {
        err->code = InvalidPackage;
        err->message = QStringLiteral("invalid package version");
        return false;
    }
    if (obj.contains(QStringLiteral("description"))) {
        if (!obj.value(QStringLiteral("description")).isString()
            || obj.value(QStringLiteral("description")).toString().size() > 240) {
            err->code = InvalidPackage;
            err->message = QStringLiteral("invalid package description");
            return false;
        }
        pkg->description = obj.value(QStringLiteral("description")).toString();
    }
    pkg->entry = obj.value(QStringLiteral("entry")).toString();
    if (!obj.value(QStringLiteral("entry")).isString() || !pkg->entry.startsWith(QLatin1String("app/"))
        || !safeRelative(pkg->entry)) {
        err->code = InvalidPackage;
        err->message = QStringLiteral("invalid entry path");
        return false;
    }
    const QString entryPath = staging + QLatin1Char('/') + pkg->entry;
    if (!isPlainFile(entryPath)) {
        err->code = InvalidPackage;
        err->message = QStringLiteral("entry point is missing or not a regular file");
        return false;
    }
    if (!QFileInfo(entryPath).isExecutable()) {
        err->code = InvalidPackage;
        err->message = QStringLiteral("entry point is not executable");
        return false;
    }
    pkg->permissions.clear();
    if (obj.contains(QStringLiteral("permissions"))) {
        if (!obj.value(QStringLiteral("permissions")).isArray()) {
            err->code = InvalidPackage;
            err->message = QStringLiteral("permissions must be an array");
            return false;
        }
        const QJsonArray perms = obj.value(QStringLiteral("permissions")).toArray();
        for (const QJsonValue &value : perms) {
            const QString perm = value.toString();
            if (!value.isString()
                || (perm != QLatin1String("graphics") && perm != QLatin1String("network")
                    && perm != QLatin1String("storage"))) {
                err->code = InvalidPackage;
                err->message = QStringLiteral("unknown permission in manifest: %1").arg(perm);
                return false;
            }
            if (pkg->permissions.contains(perm)) {
                err->code = InvalidPackage;
                err->message = QStringLiteral("duplicate permission in manifest: %1").arg(perm);
                return false;
            }
            pkg->permissions.append(perm);
        }
    }
    pkg->hasGraphics = pkg->permissions.contains(QStringLiteral("graphics"));
    pkg->hasNetwork = pkg->permissions.contains(QStringLiteral("network"));
    pkg->hasStorage = pkg->permissions.contains(QStringLiteral("storage"));
    return true;
}

// Every payload file under app/ must be a regular file listed in
// files.sha256 with a matching SHA-256 hash, and every listed file must exist.
bool verifyPayload(const QString &staging, XyrError *err)
{
    const QString listPath = staging + QStringLiteral("/files.sha256");
    if (!isPlainFile(listPath)) {
        err->code = InvalidPackage;
        err->message = QStringLiteral("files.sha256 is not a regular file");
        return false;
    }
    QFile file(listPath);
    if (!file.open(QIODevice::ReadOnly)) {
        err->code = InvalidPackage;
        err->message = QStringLiteral("cannot read files.sha256");
        return false;
    }
    const QByteArray data = file.readAll();
    if (data.size() > 1024 * 1024) {
        err->code = InvalidPackage;
        err->message = QStringLiteral("files.sha256 is too large");
        return false;
    }
    QSet<QString> listed;
    static const QRegularExpression lineRe(QStringLiteral("^([0-9a-f]{64}) [ *](.+)$"));
    const QStringList lines = QString::fromUtf8(data).split(QLatin1Char('\n'));
    for (QString line : lines) {
        if (line.endsWith(QLatin1Char('\r')))
            line.chop(1);
        if (line.isEmpty())
            continue;
        const QRegularExpressionMatch match = lineRe.match(line);
        if (!match.hasMatch()) {
            err->code = InvalidPackage;
            err->message = QStringLiteral("invalid line in files.sha256");
            return false;
        }
        const QString expectedHash = match.captured(1);
        const QString rel = match.captured(2);
        if (!rel.startsWith(QLatin1String("app/")) || !safeRelative(rel)) {
            err->code = InvalidPackage;
            err->message = QStringLiteral("unsafe path in files.sha256: %1").arg(rel);
            return false;
        }
        if (listed.contains(rel)) {
            err->code = InvalidPackage;
            err->message = QStringLiteral("duplicate path in files.sha256: %1").arg(rel);
            return false;
        }
        const QString fullPath = staging + QLatin1Char('/') + rel;
        if (!isPlainFile(fullPath)) {
            err->code = InvalidPackage;
            err->message = QStringLiteral("listed payload file is missing or not a regular file: %1").arg(rel);
            return false;
        }
        QString actualHash;
        if (!sha256File(fullPath, &actualHash)) {
            err->code = InvalidPackage;
            err->message = QStringLiteral("cannot read payload file: %1").arg(rel);
            return false;
        }
        if (actualHash != expectedHash) {
            err->code = InvalidPackage;
            err->message = QStringLiteral("checksum mismatch for %1").arg(rel);
            return false;
        }
        listed.insert(rel);
    }
    bool sawFile = false;
    const QDir stagingDir(staging);
    QDirIterator it(staging + QStringLiteral("/app"),
                    QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QFileInfo fi = it.fileInfo();
        const QString rel = stagingDir.relativeFilePath(fi.absoluteFilePath());
        if (fi.isSymLink()) {
            err->code = InvalidPackage;
            err->message = QStringLiteral("symbolic links are not allowed in packages: %1").arg(rel);
            return false;
        }
        if (fi.isDir())
            continue;
        if (!fi.isFile()) {
            err->code = InvalidPackage;
            err->message = QStringLiteral("unsupported file type in package: %1").arg(rel);
            return false;
        }
        if (!listed.contains(rel)) {
            err->code = InvalidPackage;
            err->message = QStringLiteral("payload file is not listed in files.sha256: %1").arg(rel);
            return false;
        }
        sawFile = true;
    }
    if (!sawFile) {
        err->code = InvalidPackage;
        err->message = QStringLiteral("package has no payload files");
        return false;
    }
    return true;
}

// A present signature must verify with a trusted key, even with
// --allow-unsigned. Only a missing signature can be accepted with
// --allow-unsigned (local development packages).
bool verifySignature(const QString &staging, bool allowUnsigned, Package *pkg, XyrError *err)
{
    const QString sigPath = staging + QStringLiteral("/manifest.sig");
    if (!QFileInfo::exists(sigPath)) {
        pkg->signature = QStringLiteral("unsigned");
        if (!allowUnsigned) {
            err->code = Untrusted;
            err->message = QStringLiteral("package %1 is unsigned; pass --allow-unsigned for a local development package").arg(pkg->id);
            return false;
        }
        return true;
    }
    if (!isPlainFile(sigPath)) {
        err->code = Untrusted;
        err->message = QStringLiteral("manifest.sig is not a regular file");
        return false;
    }
    const QDir trustDir(QString::fromLatin1(kTrustedDir));
    const QStringList keys = trustDir.entryList({QStringLiteral("*.pem")}, QDir::Files, QDir::Name);
    const QString manifestPath = staging + QStringLiteral("/xyldara.json");
    for (const QString &key : keys) {
        const QString keyPath = trustDir.filePath(key);
        if (!isPlainFile(keyPath))
            continue;
        int rc = 0;
        const bool ran = runProcess(QStringLiteral("openssl"),
                                    {QStringLiteral("pkeyutl"), QStringLiteral("-verify"), QStringLiteral("-pubin"),
                                     QStringLiteral("-inkey"), keyPath, QStringLiteral("-rawin"), QStringLiteral("-in"),
                                     manifestPath, QStringLiteral("-sigfile"), sigPath},
                                    nullptr, nullptr, &rc, 10000);
        if (ran && rc == 0) {
            pkg->signature = QStringLiteral("trusted:") + key;
            return true;
        }
    }
    err->code = Untrusted;
    err->message = keys.isEmpty()
        ? QStringLiteral("no trusted keys in /etc/xyldara/xyr/trusted; the package signature cannot be verified")
        : QStringLiteral("package signature is not valid for any trusted key");
    return false;
}

bool verifyPackage(const QString &file, bool allowUnsigned, Package *pkg, XyrError *err)
{
    pkg->file = QFileInfo(file).absoluteFilePath();
    const QFileInfo fi(pkg->file);
    if (!fi.exists() || !fi.isFile()) {
        err->code = InvalidPackage;
        err->message = QStringLiteral("package not found: %1").arg(file);
        return false;
    }
    if (!validateArchiveEntries(pkg->file, err))
        return false;
    pkg->staging = QDir::tempPath() + QStringLiteral("/xyr-")
        + QString::number(QCoreApplication::applicationPid()) + QLatin1Char('-')
        + QUuid::createUuid().toString(QUuid::Id128).left(8);
    if (!extractPackage(pkg->file, pkg->staging, err))
        return false;
    if (!isPlainDir(pkg->staging + QStringLiteral("/app"))) {
        err->code = InvalidPackage;
        err->message = QStringLiteral("package has no app/ directory");
        return false;
    }
    if (!readManifest(pkg->staging, pkg, err))
        return false;
    if (!verifyPayload(pkg->staging, err))
        return false;
    if (!verifySignature(pkg->staging, allowUnsigned, pkg, err))
        return false;
    return true;
}

QString permissionsText(const Package &pkg)
{
    return pkg.permissions.isEmpty() ? QStringLiteral("none") : pkg.permissions.join(QLatin1Char(','));
}

int runPackage(const QString &file, bool allowUnsigned, const QStringList &appArgs)
{
    Package pkg;
    XyrError err;
    if (!verifyPackage(file, allowUnsigned, &pkg, &err)) {
        cleanupStaging(pkg);
        printErr(err.message);
        return err.code;
    }
    const QString bwrap = QStandardPaths::findExecutable(QStringLiteral("bwrap"));
    if (bwrap.isEmpty()) {
        cleanupStaging(pkg);
        printErr(QStringLiteral("bubblewrap (bwrap) is not installed; the XYR sandbox cannot start"));
        return SandboxFailed;
    }

    QStringList args;
    args << QStringLiteral("--unshare-all");
    if (pkg.hasNetwork)
        args << QStringLiteral("--share-net");
    args << QStringLiteral("--die-with-parent") << QStringLiteral("--new-session");
    // Read-only host system: libraries, plugins, fonts, and certificates.
    args << QStringLiteral("--ro-bind") << QStringLiteral("/usr") << QStringLiteral("/usr");
    args << QStringLiteral("--symlink") << QStringLiteral("usr/bin") << QStringLiteral("/bin");
    args << QStringLiteral("--symlink") << QStringLiteral("usr/lib") << QStringLiteral("/lib");
    args << QStringLiteral("--symlink") << QStringLiteral("usr/lib") << QStringLiteral("/lib64");
    args << QStringLiteral("--dir") << QStringLiteral("/etc");
    args << QStringLiteral("--dir") << QStringLiteral("/run");
    args << QStringLiteral("--dir") << QStringLiteral("/home");
    const QStringList readOnlyEtc = {
        QStringLiteral("/etc/ld.so.cache"), QStringLiteral("/etc/fonts"),
        QStringLiteral("/etc/ssl"), QStringLiteral("/etc/ca-certificates")};
    for (const QString &path : readOnlyEtc) {
        if (QFileInfo::exists(path))
            args << QStringLiteral("--ro-bind") << path << path;
    }
    if (pkg.hasNetwork) {
        const QStringList netEtc = {
            QStringLiteral("/etc/resolv.conf"), QStringLiteral("/etc/hosts"),
            QStringLiteral("/etc/nsswitch.conf")};
        for (const QString &path : netEtc) {
            if (QFileInfo::exists(path))
                args << QStringLiteral("--ro-bind") << path << path;
        }
    }
    args << QStringLiteral("--proc") << QStringLiteral("/proc");
    args << QStringLiteral("--dev") << QStringLiteral("/dev");
    args << QStringLiteral("--tmpfs") << QStringLiteral("/dev/shm");
    args << QStringLiteral("--tmpfs") << QStringLiteral("/tmp");
    // The package payload is mounted read-only at /app.
    args << QStringLiteral("--ro-bind") << pkg.staging + QStringLiteral("/app") << QStringLiteral("/app");
    if (pkg.hasGraphics) {
        const QString runtimeDir = qEnvironmentVariable("XDG_RUNTIME_DIR");
        QString display = qEnvironmentVariable("WAYLAND_DISPLAY");
        if (display.isEmpty())
            display = QStringLiteral("wayland-0");
        const QString socketPath = display.startsWith(QLatin1Char('/')) ? display : runtimeDir + QLatin1Char('/') + display;
        if (runtimeDir.isEmpty() || !QFileInfo::exists(socketPath)) {
            cleanupStaging(pkg);
            printErr(QStringLiteral("graphics permission needs a Wayland session socket (XDG_RUNTIME_DIR=%1, WAYLAND_DISPLAY=%2)")
                         .arg(runtimeDir, display));
            return SandboxFailed;
        }
        // Only the Wayland socket is passed into the sandbox, under /run/xyr.
        args << QStringLiteral("--bind") << socketPath << QStringLiteral("/run/xyr/wayland-0");
    }
    if (pkg.hasStorage) {
        QString dataHome = qEnvironmentVariable("XDG_DATA_HOME");
        if (dataHome.isEmpty())
            dataHome = qEnvironmentVariable("HOME") + QStringLiteral("/.local/share");
        const QString dataDir = dataHome + QStringLiteral("/xyldara/data/") + pkg.id;
        if (!QDir().mkpath(dataDir)) {
            cleanupStaging(pkg);
            printErr(QStringLiteral("cannot create the per-app data directory: %1").arg(dataDir));
            return SandboxFailed;
        }
        QFile::setPermissions(dataDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        args << QStringLiteral("--bind") << dataDir << QStringLiteral("/home/app");
    } else {
        args << QStringLiteral("--tmpfs") << QStringLiteral("/home/app");
    }

    // Clean environment: no host variables (API keys, proxy settings, ...) leak in.
    args << QStringLiteral("--clearenv");
    args << QStringLiteral("--setenv") << QStringLiteral("PATH") << QStringLiteral("/usr/bin:/bin");
    args << QStringLiteral("--setenv") << QStringLiteral("HOME") << QStringLiteral("/home/app");
    args << QStringLiteral("--setenv") << QStringLiteral("LANG") << QStringLiteral("C.UTF-8");
    args << QStringLiteral("--setenv") << QStringLiteral("XYR_SANDBOX") << QStringLiteral("1");
    args << QStringLiteral("--setenv") << QStringLiteral("XYR_APP_ID") << pkg.id;
    args << QStringLiteral("--setenv") << QStringLiteral("XYR_APP_NAME") << pkg.name;
    args << QStringLiteral("--setenv") << QStringLiteral("XYR_APP_VERSION") << pkg.version;
    args << QStringLiteral("--setenv") << QStringLiteral("XYR_PERMISSIONS")
         << (pkg.permissions.isEmpty() ? QString() : pkg.permissions.join(QLatin1Char(',')));
    args << QStringLiteral("--setenv") << QStringLiteral("XYR_SIGNED")
         << (pkg.signature.startsWith(QLatin1String("trusted:")) ? QStringLiteral("trusted") : QStringLiteral("unsigned"));
    if (pkg.hasGraphics) {
        args << QStringLiteral("--setenv") << QStringLiteral("XDG_RUNTIME_DIR") << QStringLiteral("/run/xyr");
        args << QStringLiteral("--setenv") << QStringLiteral("WAYLAND_DISPLAY") << QStringLiteral("/run/xyr/wayland-0");
        args << QStringLiteral("--setenv") << QStringLiteral("QT_QPA_PLATFORM") << QStringLiteral("wayland");
        args << QStringLiteral("--setenv") << QStringLiteral("XDG_SESSION_TYPE") << QStringLiteral("wayland");
        if (qEnvironmentVariableIsSet("QT_QUICK_BACKEND"))
            args << QStringLiteral("--setenv") << QStringLiteral("QT_QUICK_BACKEND") << qEnvironmentVariable("QT_QUICK_BACKEND");
    }
    args << QStringLiteral("--chdir") << QStringLiteral("/home/app");
    args << QStringLiteral("--") << QLatin1Char('/') + pkg.entry;
    args << appArgs;

    QProcess proc;
    proc.setProcessChannelMode(QProcess::ForwardedChannels);
    proc.start(bwrap, args);
    if (!proc.waitForStarted(5000)) {
        cleanupStaging(pkg);
        printErr(QStringLiteral("failed to start bubblewrap: %1").arg(proc.errorString()));
        return SandboxFailed;
    }
    printOut(QStringLiteral("XYR_RUN_READY id=%1 version=%2 permissions=%3 signature=%4 sandbox=bwrap pid=%5")
                 .arg(pkg.id, pkg.version, permissionsText(pkg), pkg.signature)
                 .arg(qint64(proc.processId())));
    proc.waitForFinished(-1);
    const bool normalExit = proc.exitStatus() == QProcess::NormalExit;
    const int exitCode = proc.exitCode();
    cleanupStaging(pkg);
    if (!normalExit)
        return 1;
    return exitCode;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("xyldara-xyr"));
    app.setApplicationVersion(QString::fromLatin1(kVersion));

    const QStringList args = app.arguments();
    if (args.size() < 2) {
        printUsage();
        return Usage;
    }
    const QString cmd = args.at(1);
    if (cmd == QLatin1String("version") || cmd == QLatin1String("--version")) {
        printOut(QStringLiteral("xyldara-xyr %1 (Xyldara Runtime, XYLDARA OS)").arg(QString::fromLatin1(kVersion)));
        return Ok;
    }
    if (cmd == QLatin1String("help") || cmd == QLatin1String("-h") || cmd == QLatin1String("--help")) {
        printUsage();
        return Ok;
    }
    if (cmd == QLatin1String("info") || cmd == QLatin1String("verify")) {
        QString file;
        bool allowUnsigned = cmd == QLatin1String("info");
        for (int i = 2; i < args.size(); ++i) {
            if (args.at(i) == QLatin1String("--allow-unsigned"))
                allowUnsigned = true;
            else if (file.isEmpty())
                file = args.at(i);
            else {
                printErr(QStringLiteral("unexpected argument: %1").arg(args.at(i)));
                return Usage;
            }
        }
        if (file.isEmpty()) {
            printUsage();
            return Usage;
        }
        Package pkg;
        XyrError err;
        if (!verifyPackage(file, allowUnsigned, &pkg, &err)) {
            cleanupStaging(pkg);
            printErr(err.message);
            return err.code;
        }
        cleanupStaging(pkg);
        if (cmd == QLatin1String("verify")) {
            printOut(QStringLiteral("XYR_VERIFY_OK id=%1 version=%2 permissions=%3 signature=%4")
                         .arg(pkg.id, pkg.version, permissionsText(pkg), pkg.signature));
        } else {
            printOut(QStringLiteral("XYR_INFO id=%1").arg(pkg.id));
            printOut(QStringLiteral("XYR_INFO name=%1").arg(pkg.name));
            printOut(QStringLiteral("XYR_INFO version=%1").arg(pkg.version));
            if (!pkg.description.isEmpty())
                printOut(QStringLiteral("XYR_INFO description=%1").arg(pkg.description));
            printOut(QStringLiteral("XYR_INFO entry=%1").arg(pkg.entry));
            printOut(QStringLiteral("XYR_INFO permissions=%1").arg(permissionsText(pkg)));
            printOut(QStringLiteral("XYR_INFO signature=%1").arg(pkg.signature));
        }
        return Ok;
    }
    if (cmd == QLatin1String("run")) {
        bool allowUnsigned = false;
        bool inAppArgs = false;
        QString file;
        QStringList appArgs;
        for (int i = 2; i < args.size(); ++i) {
            const QString arg = args.at(i);
            if (inAppArgs) {
                appArgs << arg;
                continue;
            }
            if (file.isEmpty()) {
                if (arg == QLatin1String("--allow-unsigned")) {
                    allowUnsigned = true;
                    continue;
                }
                if (arg == QLatin1String("--")) {
                    printErr(QStringLiteral("missing package path before --"));
                    return Usage;
                }
                if (arg.startsWith(QLatin1String("--"))) {
                    printErr(QStringLiteral("unknown option: %1").arg(arg));
                    return Usage;
                }
                file = arg;
            } else if (arg == QLatin1String("--")) {
                inAppArgs = true;
            } else {
                appArgs << arg;
            }
        }
        if (file.isEmpty()) {
            printUsage();
            return Usage;
        }
        return runPackage(file, allowUnsigned, appArgs);
    }
    printErr(QStringLiteral("unknown command: %1").arg(cmd));
    printUsage();
    return Usage;
}
