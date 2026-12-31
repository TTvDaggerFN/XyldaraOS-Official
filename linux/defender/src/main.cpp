// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// Xyldara Defender 0.1.0: local integrity, signature scanning, quarantine,
// and audit log for XYLDARA OS.
//
// The signature database (/etc/xyldara/defender/signatures.json) and the
// integrity manifest (/usr/share/xyldara/defender/integrity.sha256) each
// carry a detached Ed25519 signature (.sig) that must verify against a
// public key in /etc/xyldara/defender/trusted/*.pem. The signature database
// holds SHA-256 file hashes and ASCII byte patterns. `scan` hashes regular
// files, matches the rules, and with --quarantine moves detected files into
// /var/lib/xyldara/defender/quarantine (mode 0600, metadata JSON next to the
// stored bytes). `integrity` recomputes the SHA-256 of every file in the
// signed baseline. All actions that find a problem and all quarantine
// changes are appended as JSON lines to /var/lib/xyldara/defender/defender.jsonl.
// Quarantine changes need root. The GUI window (Qt Quick) scans a folder with
// the mouse, quarantines and restores detected files, and runs the integrity
// check.
#include <QCoreApplication>
#include <QCryptographicHash>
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
#include <QJsonParseError>
#include <QObject>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlError>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QUrl>

#include <unistd.h>

#include <algorithm>

namespace {

const char *kVersion = "0.1.0";
const char *kSignatures = "/etc/xyldara/defender/signatures.json";
const char *kSignaturesSig = "/etc/xyldara/defender/signatures.json.sig";
const char *kTrustedDir = "/etc/xyldara/defender/trusted";
const char *kIntegrity = "/usr/share/xyldara/defender/integrity.sha256";
const char *kIntegritySig = "/usr/share/xyldara/defender/integrity.sha256.sig";
const char *kStateDir = "/var/lib/xyldara/defender";
const char *kQuarantineDir = "/var/lib/xyldara/defender/quarantine";
const char *kLog = "/var/lib/xyldara/defender/defender.jsonl";
const qint64 kPatternMaxBytes = 4 * 1024 * 1024;

enum ExitCode {
    Ok = 0,
    Usage = 2,
    OpFailed = 3,
    Found = 4,
};

struct ToolResult {
    bool ran = false;
    int exitCode = -1;
    QByteArray out;
    QByteArray err;
};

ToolResult runProcess(const QString &program, const QStringList &args, int timeoutMs)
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
    fprintf(stderr, "xyldara-defender: %s\n", message.toUtf8().constData());
    fflush(stderr);
}

void printUsage(FILE *out)
{
    fprintf(out, "xyldara-defender %s (Xyldara Defender, XYLDARA OS)\n", kVersion);
    fprintf(out, "Usage:\n");
    fprintf(out, "  xyldara-defender                         open the Defender window\n");
    fprintf(out, "  xyldara-defender version\n");
    fprintf(out, "  xyldara-defender info [--json]\n");
    fprintf(out, "  xyldara-defender signatures [--json]\n");
    fprintf(out, "  xyldara-defender integrity [--json]\n");
    fprintf(out, "  xyldara-defender scan [--json] [--quarantine] <path>...\n");
    fprintf(out, "  xyldara-defender quarantine list [--json]\n");
    fprintf(out, "  xyldara-defender quarantine restore <id>\n");
    fprintf(out, "  xyldara-defender quarantine delete <id>\n");
    fprintf(out, "  xyldara-defender log [--json] [count]\n");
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

// Verify a detached Ed25519 signature over the exact bytes of dataPath
// against every public key in the trusted directory.
bool verifyDetached(const QString &dataPath, const QString &sigPath, QString *keyName,
                    QString *error)
{
    if (!QFileInfo::exists(dataPath)) {
        *error = QStringLiteral("file not found: %1").arg(dataPath);
        return false;
    }
    if (!QFileInfo(sigPath).isFile()) {
        *error = QStringLiteral("signature file not found: %1").arg(sigPath);
        return false;
    }
    const QDir dir(QString::fromLatin1(kTrustedDir));
    if (!dir.exists()) {
        *error = QStringLiteral("trusted key directory not found: %1").arg(dir.path());
        return false;
    }
    const QStringList keys = dir.entryList({QStringLiteral("*.pem")}, QDir::Files, QDir::Name);
    if (keys.isEmpty()) {
        *error = QStringLiteral("no trusted keys in %1").arg(dir.path());
        return false;
    }
    for (const QString &key : keys) {
        const ToolResult r = runProcess(
            QStringLiteral("openssl"),
            {QStringLiteral("pkeyutl"), QStringLiteral("-verify"), QStringLiteral("-pubin"),
             QStringLiteral("-inkey"), dir.filePath(key), QStringLiteral("-rawin"),
             QStringLiteral("-in"), dataPath, QStringLiteral("-sigfile"), sigPath},
            10000);
        if (r.ran && r.exitCode == 0) {
            if (keyName)
                *keyName = key;
            return true;
        }
    }
    *error = QStringLiteral("signature is not valid for any trusted key");
    return false;
}

struct Rule {
    QString id;
    QString name;
    QString kind;  // "sha256" or "pattern"
    QString value; // lowercase hex hash or pattern text
};

struct SignatureDb {
    QString name;
    QString trustedKey;
    QVector<Rule> rules;
};

bool isHex64(const QString &value)
{
    static const QRegularExpression re(QStringLiteral("^[0-9a-f]{64}$"));
    return re.match(value).hasMatch();
}

bool loadSignatures(SignatureDb *db, QString *error)
{
    QString key;
    QString verifyError;
    if (!verifyDetached(QString::fromLatin1(kSignatures), QString::fromLatin1(kSignaturesSig),
                        &key, &verifyError)) {
        *error = QStringLiteral("signature database is not trusted: %1").arg(verifyError);
        return false;
    }
    QFile file(QString::fromLatin1(kSignatures));
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("cannot read signature database: %1").arg(file.errorString());
        return false;
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        *error = QStringLiteral("invalid signature database JSON");
        return false;
    }
    const QJsonObject root = doc.object();
    const QJsonValue rulesValue = root.value(QStringLiteral("rules"));
    if (!rulesValue.isArray()) {
        *error = QStringLiteral("signature database has no rules array");
        return false;
    }
    db->name = root.value(QStringLiteral("name")).toString();
    if (db->name.isEmpty())
        db->name = QStringLiteral("XYLDARA Defender Signatures");
    db->trustedKey = key;
    const QJsonArray rules = rulesValue.toArray();
    for (const QJsonValue &value : rules) {
        if (!value.isObject()) {
            *error = QStringLiteral("invalid rule in signature database");
            return false;
        }
        const QJsonObject o = value.toObject();
        Rule rule;
        rule.id = o.value(QStringLiteral("id")).toString();
        rule.name = o.value(QStringLiteral("name")).toString();
        rule.kind = o.value(QStringLiteral("kind")).toString();
        if (rule.id.isEmpty() || rule.name.isEmpty()) {
            *error = QStringLiteral("signature rule needs an id and a name");
            return false;
        }
        if (rule.kind == QLatin1String("sha256")) {
            rule.value = o.value(QStringLiteral("sha256")).toString().toLower();
            if (!isHex64(rule.value)) {
                *error = QStringLiteral("invalid sha256 rule: %1").arg(rule.id);
                return false;
            }
        } else if (rule.kind == QLatin1String("pattern")) {
            rule.value = o.value(QStringLiteral("pattern")).toString();
            if (rule.value.isEmpty()) {
                *error = QStringLiteral("invalid pattern rule: %1").arg(rule.id);
                return false;
            }
        } else {
            *error = QStringLiteral("unknown rule kind for %1").arg(rule.id);
            return false;
        }
        db->rules.append(rule);
    }
    if (db->rules.isEmpty()) {
        *error = QStringLiteral("signature database has no rules");
        return false;
    }
    return true;
}

struct ManifestEntry {
    QString hash;
    QString path;
};

bool loadManifest(QVector<ManifestEntry> *entries, QString *error, QString *trustedKey)
{
    QString key;
    QString verifyError;
    if (!verifyDetached(QString::fromLatin1(kIntegrity), QString::fromLatin1(kIntegritySig), &key,
                        &verifyError)) {
        *error = QStringLiteral("integrity manifest is not trusted: %1").arg(verifyError);
        return false;
    }
    QFile file(QString::fromLatin1(kIntegrity));
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("cannot read integrity manifest: %1").arg(file.errorString());
        return false;
    }
    static const QRegularExpression re(QStringLiteral("^([0-9a-f]{64})  (/\\S.*)$"));
    const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        if (line.trimmed().isEmpty())
            continue;
        const QRegularExpressionMatch m = re.match(line);
        if (!m.hasMatch()) {
            *error = QStringLiteral("invalid integrity manifest line: %1").arg(line.left(80));
            return false;
        }
        entries->append({m.captured(1), m.captured(2)});
    }
    if (entries->isEmpty()) {
        *error = QStringLiteral("integrity manifest is empty");
        return false;
    }
    if (trustedKey)
        *trustedKey = key;
    return true;
}

struct IntegrityResult {
    int checked = 0;
    QVector<QPair<QString, QString>> mismatches; // path, actual hash
    QStringList missing;
    QStringList expected; // parallel to mismatches
};

IntegrityResult runIntegrity(const QVector<ManifestEntry> &entries)
{
    IntegrityResult result;
    for (const ManifestEntry &entry : entries) {
        QString actual;
        if (!QFileInfo(entry.path).isFile() || !sha256File(entry.path, &actual)) {
            result.missing.append(entry.path);
            continue;
        }
        result.checked++;
        if (actual != entry.hash) {
            result.mismatches.append(qMakePair(entry.path, actual));
            result.expected.append(entry.hash);
        }
    }
    return result;
}

void logEvent(QJsonObject object)
{
    QDir().mkpath(QString::fromLatin1(kStateDir));
    QFile file(QString::fromLatin1(kLog));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append))
        return;
    object.insert(QStringLiteral("time"),
                  QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    file.write(QJsonDocument(object).toJson(QJsonDocument::Compact));
    file.write("\n");
}

struct Threat {
    QString path;
    QString rule;
    QString kind;
    QString name;
    QString sha256;
};

struct QuarantineEntry {
    QString id;
    QString original;
    QString rule;
    QString name;
    QString sha256;
    QString time;
};

QString readSmallFile(const QString &path, qint64 maxBytes)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    return QString::fromLatin1(file.read(maxBytes));
}

struct ScanResult {
    QString root;
    int files = 0;
    QVector<Threat> threats;
};

bool scanRoot(const QString &root, const QVector<Rule> &rules, ScanResult *result, QString *error)
{
    const QFileInfo info(root);
    if (!info.exists()) {
        *error = QStringLiteral("path not found: %1").arg(root);
        return false;
    }
    result->root = root;
    QStringList files;
    if (info.isFile()) {
        files.append(info.absoluteFilePath());
    } else if (info.isDir()) {
        QDirIterator it(info.absoluteFilePath(), QDir::Files | QDir::Hidden | QDir::NoSymLinks,
                        QDirIterator::Subdirectories);
        while (it.hasNext())
            files.append(it.next());
    } else {
        *error = QStringLiteral("not a regular file or directory: %1").arg(root);
        return false;
    }
    std::sort(files.begin(), files.end());
    bool hasPattern = false;
    for (const Rule &rule : rules) {
        if (rule.kind == QLatin1String("pattern")) {
            hasPattern = true;
            break;
        }
    }
    for (const QString &path : files) {
        QString hash;
        if (!sha256File(path, &hash))
            continue; // unreadable files are skipped
        result->files++;
        bool hashMatched = false;
        for (const Rule &rule : rules) {
            if (rule.kind == QLatin1String("sha256") && rule.value == hash) {
                result->threats.append({path, rule.id, rule.kind, rule.name, hash});
                hashMatched = true;
                break;
            }
        }
        if (hasPattern && !hashMatched && QFileInfo(path).size() <= kPatternMaxBytes) {
            const QString content = readSmallFile(path, kPatternMaxBytes);
            if (!content.isEmpty()) {
                for (const Rule &rule : rules) {
                    if (rule.kind == QLatin1String("pattern") && content.contains(rule.value)) {
                        result->threats.append({path, rule.id, rule.kind, rule.name, hash});
                    }
                }
            }
        }
    }
    return true;
}

bool writePrivateFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    if (file.write(data) != data.size())
        return false;
    file.close();
    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
}

bool ensureStateDir(QString *error)
{
    QDir dir;
    if ((!dir.exists(QString::fromLatin1(kStateDir)) &&
         !dir.mkpath(QString::fromLatin1(kStateDir))) ||
        (!dir.exists(QString::fromLatin1(kQuarantineDir)) &&
         !dir.mkpath(QString::fromLatin1(kQuarantineDir)))) {
        *error = QStringLiteral("cannot create defender state directory (permission denied? run as root)");
        return false;
    }
    QFile::setPermissions(QString::fromLatin1(kStateDir),
                          QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    QFile::setPermissions(QString::fromLatin1(kQuarantineDir),
                          QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    return true;
}

QJsonObject entryToJson(const QuarantineEntry &entry)
{
    QJsonObject o;
    o.insert(QStringLiteral("id"), entry.id);
    o.insert(QStringLiteral("original"), entry.original);
    o.insert(QStringLiteral("rule"), entry.rule);
    o.insert(QStringLiteral("name"), entry.name);
    o.insert(QStringLiteral("sha256"), entry.sha256);
    o.insert(QStringLiteral("time"), entry.time);
    return o;
}

const QString kQuarantineIdRe = QStringLiteral("^[A-Za-z0-9._-]+$");

bool validQuarantineId(const QString &id)
{
    return QRegularExpression(kQuarantineIdRe).match(id).hasMatch();
}

QString metaPath(const QString &id)
{
    return QStringLiteral("%1/%2.json").arg(QString::fromLatin1(kQuarantineDir), id);
}

QString binPath(const QString &id)
{
    return QStringLiteral("%1/%2.bin").arg(QString::fromLatin1(kQuarantineDir), id);
}

bool readEntry(const QString &id, QuarantineEntry *entry, QString *error)
{
    if (!validQuarantineId(id)) {
        *error = QStringLiteral("invalid quarantine id: %1").arg(id);
        return false;
    }
    QFile file(metaPath(id));
    if (!file.exists()) {
        *error = QStringLiteral("quarantine entry not found: %1").arg(id);
        return false;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("cannot read quarantine entry: %1").arg(id);
        return false;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject()) {
        *error = QStringLiteral("invalid quarantine metadata: %1").arg(id);
        return false;
    }
    const QJsonObject o = doc.object();
    entry->id = id;
    entry->original = o.value(QStringLiteral("original")).toString();
    entry->rule = o.value(QStringLiteral("rule")).toString();
    entry->name = o.value(QStringLiteral("name")).toString();
    entry->sha256 = o.value(QStringLiteral("sha256")).toString();
    entry->time = o.value(QStringLiteral("time")).toString();
    if (entry->original.isEmpty()) {
        *error = QStringLiteral("invalid quarantine metadata: %1").arg(id);
        return false;
    }
    return true;
}

QVector<QuarantineEntry> listQuarantine()
{
    QVector<QuarantineEntry> entries;
    const QDir dir(QString::fromLatin1(kQuarantineDir));
    if (!dir.exists())
        return entries;
    const QStringList files = dir.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
    for (const QString &file : files) {
        const QString id = file.left(file.size() - 5);
        QuarantineEntry entry;
        QString error;
        if (readEntry(id, &entry, &error))
            entries.append(entry);
    }
    return entries;
}

bool quarantineOne(const QString &path, const QString &rule, const QString &ruleName,
                   const QString &sha256, QuarantineEntry *out, QString *error)
{
    if (!ensureStateDir(error))
        return false;
    const QFileInfo info(path);
    if (info.isSymLink() || !info.isFile()) {
        *error = QStringLiteral("not a regular file: %1").arg(path);
        return false;
    }
    QuarantineEntry entry;
    entry.id = QStringLiteral("q%1-%2")
                   .arg(QDateTime::currentSecsSinceEpoch())
                   .arg(QRandomGenerator::global()->bounded(0x10000), 4, 16, QLatin1Char('0'));
    entry.original = info.absoluteFilePath();
    entry.rule = rule;
    entry.name = ruleName;
    entry.sha256 = sha256;
    entry.time = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    const QString dest = binPath(entry.id);
    if (!QFile::copy(entry.original, dest)) {
        *error = QStringLiteral("cannot copy to quarantine (permission denied? run as root): %1").arg(path);
        return false;
    }
    QFile::setPermissions(dest, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    if (!QFile::remove(entry.original)) {
        QFile::remove(dest);
        *error = QStringLiteral("cannot remove detected file: %1").arg(path);
        return false;
    }
    const QJsonObject meta = entryToJson(entry);
    if (!writePrivateFile(metaPath(entry.id), QJsonDocument(meta).toJson(QJsonDocument::Compact))) {
        QFile::remove(dest);
        *error = QStringLiteral("cannot write quarantine metadata: %1").arg(entry.id);
        return false;
    }
    QJsonObject log;
    log.insert(QStringLiteral("action"), QStringLiteral("quarantine"));
    log.insert(QStringLiteral("id"), entry.id);
    log.insert(QStringLiteral("original"), entry.original);
    log.insert(QStringLiteral("rule"), entry.rule);
    log.insert(QStringLiteral("sha256"), entry.sha256);
    logEvent(log);
    if (out)
        *out = entry;
    return true;
}

bool restoreOne(const QString &id, QString *restoredPath, QString *error)
{
    QuarantineEntry entry;
    if (!readEntry(id, &entry, error))
        return false;
    if (!ensureStateDir(error))
        return false;
    if (QFileInfo::exists(entry.original)) {
        *error = QStringLiteral("restore target already exists: %1").arg(entry.original);
        return false;
    }
    QDir().mkpath(QFileInfo(entry.original).absolutePath());
    const QString source = binPath(id);
    if (!QFile::copy(source, entry.original)) {
        *error = QStringLiteral("cannot restore file to %1").arg(entry.original);
        return false;
    }
    QFile::setPermissions(entry.original, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                               QFileDevice::ReadGroup | QFileDevice::ReadOther);
    QFile::remove(source);
    QFile::remove(metaPath(id));
    QJsonObject log;
    log.insert(QStringLiteral("action"), QStringLiteral("restore"));
    log.insert(QStringLiteral("id"), id);
    log.insert(QStringLiteral("original"), entry.original);
    logEvent(log);
    if (restoredPath)
        *restoredPath = entry.original;
    return true;
}

bool deleteOne(const QString &id, QString *original, QString *error)
{
    QuarantineEntry entry;
    if (!readEntry(id, &entry, error))
        return false;
    if (!ensureStateDir(error))
        return false;
    QFile::remove(binPath(id));
    if (!QFile::remove(metaPath(id))) {
        *error = QStringLiteral("cannot delete quarantine entry: %1").arg(id);
        return false;
    }
    QJsonObject log;
    log.insert(QStringLiteral("action"), QStringLiteral("delete"));
    log.insert(QStringLiteral("id"), id);
    log.insert(QStringLiteral("original"), entry.original);
    logEvent(log);
    if (original)
        *original = entry.original;
    return true;
}

QJsonObject threatToJson(const Threat &threat)
{
    QJsonObject o;
    o.insert(QStringLiteral("path"), threat.path);
    o.insert(QStringLiteral("rule"), threat.rule);
    o.insert(QStringLiteral("kind"), threat.kind);
    o.insert(QStringLiteral("name"), threat.name);
    o.insert(QStringLiteral("sha256"), threat.sha256);
    return o;
}

QJsonArray quarantineJson()
{
    QJsonArray array;
    for (const QuarantineEntry &entry : listQuarantine())
        array.append(entryToJson(entry));
    return array;
}

int cmdInfo(bool json)
{
    SignatureDb db;
    QString error;
    if (!loadSignatures(&db, &error)) {
        printErr(error);
        return OpFailed;
    }
    QVector<ManifestEntry> entries;
    QString manifestKey;
    if (!loadManifest(&entries, &error, &manifestKey)) {
        printErr(error);
        return OpFailed;
    }
    const int quarantineCount = listQuarantine().size();
    if (json) {
        QJsonObject sig;
        sig.insert(QStringLiteral("file"), QString::fromLatin1(kSignatures));
        sig.insert(QStringLiteral("name"), db.name);
        sig.insert(QStringLiteral("rules"), db.rules.size());
        sig.insert(QStringLiteral("trustedKey"), db.trustedKey);
        QJsonObject integrity;
        integrity.insert(QStringLiteral("file"), QString::fromLatin1(kIntegrity));
        integrity.insert(QStringLiteral("files"), entries.size());
        integrity.insert(QStringLiteral("trustedKey"), manifestKey);
        QJsonObject quarantine;
        quarantine.insert(QStringLiteral("dir"), QString::fromLatin1(kQuarantineDir));
        quarantine.insert(QStringLiteral("entries"), quarantineCount);
        QJsonObject root;
        root.insert(QStringLiteral("name"), QStringLiteral("Xyldara Defender"));
        root.insert(QStringLiteral("version"), QString::fromLatin1(kVersion));
        root.insert(QStringLiteral("signatures"), sig);
        root.insert(QStringLiteral("integrity"), integrity);
        root.insert(QStringLiteral("quarantine"), quarantine);
        root.insert(QStringLiteral("log"), QString::fromLatin1(kLog));
        printOut(QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact)));
        return Ok;
    }
    printOut(QStringLiteral("XYLDARA_DEFENDER_INFO name=Xyldara Defender version=%1")
                 .arg(QString::fromLatin1(kVersion)));
    printOut(QStringLiteral("XYLDARA_DEFENDER_INFO signatures=%1 name=\"%2\" rules=%3 key=%4")
                 .arg(QString::fromLatin1(kSignatures), db.name)
                 .arg(db.rules.size())
                 .arg(db.trustedKey));
    printOut(QStringLiteral("XYLDARA_DEFENDER_INFO integrity=%1 files=%2 key=%3")
                 .arg(QString::fromLatin1(kIntegrity))
                 .arg(entries.size())
                 .arg(manifestKey));
    printOut(QStringLiteral("XYLDARA_DEFENDER_INFO quarantine=%1 entries=%2")
                 .arg(QString::fromLatin1(kQuarantineDir))
                 .arg(quarantineCount));
    return Ok;
}

int cmdSignatures(bool json)
{
    SignatureDb db;
    QString error;
    if (!loadSignatures(&db, &error)) {
        printErr(error);
        return OpFailed;
    }
    if (json) {
        QJsonArray rules;
        for (const Rule &rule : db.rules) {
            QJsonObject o;
            o.insert(QStringLiteral("id"), rule.id);
            o.insert(QStringLiteral("name"), rule.name);
            o.insert(QStringLiteral("kind"), rule.kind);
            if (rule.kind == QLatin1String("sha256"))
                o.insert(QStringLiteral("sha256"), rule.value);
            else
                o.insert(QStringLiteral("pattern"), rule.value);
            rules.append(o);
        }
        QJsonObject root;
        root.insert(QStringLiteral("file"), QString::fromLatin1(kSignatures));
        root.insert(QStringLiteral("name"), db.name);
        root.insert(QStringLiteral("trustedKey"), db.trustedKey);
        root.insert(QStringLiteral("rules"), rules);
        printOut(QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact)));
        return Ok;
    }
    printOut(QStringLiteral("XYLDARA_DEFENDER_SIGNATURES file=%1 name=\"%2\" rules=%3 key=%4")
                 .arg(QString::fromLatin1(kSignatures), db.name)
                 .arg(db.rules.size())
                 .arg(db.trustedKey));
    for (const Rule &rule : db.rules) {
        printOut(QStringLiteral("XYLDARA_DEFENDER_RULE id=%1 kind=%2 name=\"%3\"")
                     .arg(rule.id, rule.kind, rule.name));
    }
    return Ok;
}

int cmdIntegrity(bool json)
{
    QVector<ManifestEntry> entries;
    QString error;
    QString key;
    if (!loadManifest(&entries, &error, &key)) {
        printErr(error);
        return OpFailed;
    }
    const IntegrityResult result = runIntegrity(entries);
    const bool ok = result.mismatches.isEmpty() && result.missing.isEmpty();
    if (json) {
        QJsonArray mismatches;
        for (int i = 0; i < result.mismatches.size(); ++i) {
            QJsonObject o;
            o.insert(QStringLiteral("path"), result.mismatches.at(i).first);
            o.insert(QStringLiteral("expected"), result.expected.at(i));
            o.insert(QStringLiteral("actual"), result.mismatches.at(i).second);
            mismatches.append(o);
        }
        QJsonArray missing;
        for (const QString &path : result.missing)
            missing.append(path);
        QJsonObject root;
        root.insert(QStringLiteral("ok"), ok);
        root.insert(QStringLiteral("checked"), result.checked);
        root.insert(QStringLiteral("mismatches"), mismatches);
        root.insert(QStringLiteral("missing"), missing);
        root.insert(QStringLiteral("key"), key);
        printOut(QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact)));
    } else {
        for (int i = 0; i < result.mismatches.size(); ++i) {
            printOut(QStringLiteral("XYLDARA_DEFENDER_MISMATCH path=%1 expected=%2 actual=%3")
                         .arg(result.mismatches.at(i).first, result.expected.at(i),
                              result.mismatches.at(i).second));
        }
        for (const QString &path : result.missing)
            printOut(QStringLiteral("XYLDARA_DEFENDER_MISSING path=%1").arg(path));
        printOut(QStringLiteral("XYLDARA_DEFENDER_INTEGRITY ok=%1 checked=%2 mismatches=%3 missing=%4")
                     .arg(ok ? 1 : 0)
                     .arg(result.checked)
                     .arg(result.mismatches.size())
                     .arg(result.missing.size()));
    }
    if (!ok) {
        QJsonArray paths;
        for (const auto &m : result.mismatches)
            paths.append(m.first);
        for (const QString &path : result.missing)
            paths.append(path);
        QJsonObject log;
        log.insert(QStringLiteral("action"), QStringLiteral("integrity"));
        log.insert(QStringLiteral("ok"), false);
        log.insert(QStringLiteral("changed"), paths);
        logEvent(log);
    }
    return ok ? Ok : Found;
}

int cmdScan(const QStringList &roots, bool json, bool quarantine)
{
    SignatureDb db;
    QString error;
    if (!loadSignatures(&db, &error)) {
        printErr(error);
        return OpFailed;
    }
    QVector<ScanResult> results;
    int totalFiles = 0;
    QVector<Threat> threats;
    for (const QString &root : roots) {
        ScanResult result;
        if (!scanRoot(root, db.rules, &result, &error)) {
            printErr(error);
            return OpFailed;
        }
        totalFiles += result.files;
        threats += result.threats;
        results.append(result);
    }
    std::sort(threats.begin(), threats.end(), [](const Threat &a, const Threat &b) {
        if (a.path != b.path)
            return a.path < b.path;
        return a.rule < b.rule;
    });

    QVector<QuarantineEntry> quarantined;
    if (quarantine) {
        for (const Threat &threat : threats) {
            QuarantineEntry entry;
            if (!quarantineOne(threat.path, threat.rule, threat.name, threat.sha256, &entry, &error)) {
                printErr(error);
                return OpFailed;
            }
            quarantined.append(entry);
            printOut(QStringLiteral("XYLDARA_DEFENDER_QUARANTINE id=%1 original=%2 rule=%3")
                         .arg(entry.id, entry.original, entry.rule));
        }
    }

    QJsonObject log;
    log.insert(QStringLiteral("action"), QStringLiteral("scan"));
    log.insert(QStringLiteral("files"), totalFiles);
    log.insert(QStringLiteral("threats"), threats.size());
    QJsonArray threatPaths;
    for (const Threat &threat : threats)
        threatPaths.append(threat.path);
    log.insert(QStringLiteral("paths"), threatPaths);
    if (quarantine)
        log.insert(QStringLiteral("quarantined"), quarantined.size());
    if (!threats.isEmpty() || quarantine)
        logEvent(log);

    if (json) {
        QJsonArray threatArray;
        for (const Threat &threat : threats)
            threatArray.append(threatToJson(threat));
        QJsonArray quarantinedArray;
        for (const QuarantineEntry &entry : quarantined)
            quarantinedArray.append(entryToJson(entry));
        QJsonArray rootArray;
        for (const QString &root : roots)
            rootArray.append(root);
        QJsonObject root;
        root.insert(QStringLiteral("ok"), true);
        root.insert(QStringLiteral("files"), totalFiles);
        root.insert(QStringLiteral("threats"), threatArray);
        root.insert(QStringLiteral("quarantined"), quarantinedArray);
        root.insert(QStringLiteral("clean"), threats.isEmpty());
        root.insert(QStringLiteral("roots"), rootArray);
        printOut(QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact)));
    } else {
        for (const Threat &threat : threats) {
            printOut(QStringLiteral("XYLDARA_DEFENDER_THREAT path=%1 rule=%2 kind=%3 name=\"%4\" sha256=%5")
                         .arg(threat.path, threat.rule, threat.kind, threat.name, threat.sha256));
        }
        for (const ScanResult &result : results) {
            printOut(QStringLiteral("XYLDARA_DEFENDER_SCAN files=%1 threats=%2 clean=%3 path=%4")
                         .arg(result.files)
                         .arg(result.threats.size())
                         .arg(result.threats.isEmpty() ? 1 : 0)
                         .arg(result.root));
        }
    }
    return threats.isEmpty() ? Ok : Found;
}

int cmdQuarantine(const QStringList &args)
{
    if (args.size() < 3) {
        printUsage(stderr);
        return Usage;
    }
    const QString sub = args.at(2);
    if (sub == QLatin1String("list")) {
        bool json = false;
        for (int i = 3; i < args.size(); ++i) {
            if (args.at(i) == QLatin1String("--json"))
                json = true;
            else {
                printErr(QStringLiteral("unknown option: %1").arg(args.at(i)));
                return Usage;
            }
        }
        const QVector<QuarantineEntry> entries = listQuarantine();
        if (json) {
            QJsonObject root;
            root.insert(QStringLiteral("dir"), QString::fromLatin1(kQuarantineDir));
            root.insert(QStringLiteral("entries"), quarantineJson());
            printOut(QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact)));
            return Ok;
        }
        for (const QuarantineEntry &entry : entries) {
            printOut(QStringLiteral("XYLDARA_DEFENDER_QUARANTINE id=%1 original=%2 rule=%3 sha256=%4")
                         .arg(entry.id, entry.original, entry.rule, entry.sha256));
        }
        printOut(QStringLiteral("XYLDARA_DEFENDER_QUARANTINE_LIST entries=%1").arg(entries.size()));
        return Ok;
    }
    if (sub == QLatin1String("restore") || sub == QLatin1String("delete")) {
        if (args.size() != 4 || args.at(3).startsWith(QLatin1String("--"))) {
            printUsage(stderr);
            return Usage;
        }
        const QString id = args.at(3);
        QString error;
        if (sub == QLatin1String("restore")) {
            QString path;
            if (!restoreOne(id, &path, &error)) {
                printErr(error);
                return OpFailed;
            }
            printOut(QStringLiteral("XYLDARA_DEFENDER_RESTORE ok=1 id=%1 path=%2").arg(id, path));
            return Ok;
        }
        QString original;
        if (!deleteOne(id, &original, &error)) {
            printErr(error);
            return OpFailed;
        }
        printOut(QStringLiteral("XYLDARA_DEFENDER_DELETE ok=1 id=%1 path=%2").arg(id, original));
        return Ok;
    }
    printErr(QStringLiteral("unknown quarantine command: %1").arg(sub));
    printUsage(stderr);
    return Usage;
}

int cmdLog(bool json, int count)
{
    QFile file(QString::fromLatin1(kLog));
    QStringList lines;
    if (file.open(QIODevice::ReadOnly)) {
        const QStringList all = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
        for (const QString &line : all) {
            if (!line.trimmed().isEmpty())
                lines.append(line);
        }
    }
    if (lines.size() > count)
        lines = lines.mid(lines.size() - count);
    if (json) {
        QJsonArray entries;
        for (const QString &line : lines) {
            const QJsonDocument doc = QJsonDocument::fromJson(line.toUtf8());
            if (doc.isObject())
                entries.append(doc.object());
        }
        QJsonObject root;
        root.insert(QStringLiteral("entries"), entries);
        printOut(QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact)));
        return Ok;
    }
    for (const QString &line : lines)
        printOut(QStringLiteral("XYLDARA_DEFENDER_LOG %1").arg(line));
    return Ok;
}

int runCli(const QStringList &args)
{
    if (args.size() < 2) {
        printUsage(stderr);
        return Usage;
    }
    const QString cmd = args.at(1);
    if (cmd == QLatin1String("version") || cmd == QLatin1String("--version")) {
        printOut(QStringLiteral("xyldara-defender %1 (Xyldara Defender, XYLDARA OS)")
                     .arg(QString::fromLatin1(kVersion)));
        return Ok;
    }
    if (cmd == QLatin1String("help") || cmd == QLatin1String("--help") ||
        cmd == QLatin1String("-h")) {
        printUsage(stdout);
        return Ok;
    }
    if (cmd == QLatin1String("info") || cmd == QLatin1String("signatures") ||
        cmd == QLatin1String("integrity")) {
        bool json = false;
        for (int i = 2; i < args.size(); ++i) {
            if (args.at(i) == QLatin1String("--json"))
                json = true;
            else {
                printErr(QStringLiteral("unknown option: %1").arg(args.at(i)));
                return Usage;
            }
        }
        if (cmd == QLatin1String("info"))
            return cmdInfo(json);
        if (cmd == QLatin1String("signatures"))
            return cmdSignatures(json);
        return cmdIntegrity(json);
    }
    if (cmd == QLatin1String("scan")) {
        bool json = false;
        bool quarantine = false;
        QStringList roots;
        for (int i = 2; i < args.size(); ++i) {
            const QString arg = args.at(i);
            if (arg == QLatin1String("--json"))
                json = true;
            else if (arg == QLatin1String("--quarantine"))
                quarantine = true;
            else if (arg.startsWith(QLatin1String("--"))) {
                printErr(QStringLiteral("unknown option: %1").arg(arg));
                return Usage;
            } else {
                roots.append(arg);
            }
        }
        if (roots.isEmpty()) {
            printUsage(stderr);
            return Usage;
        }
        return cmdScan(roots, json, quarantine);
    }
    if (cmd == QLatin1String("quarantine"))
        return cmdQuarantine(args);
    if (cmd == QLatin1String("log")) {
        bool json = false;
        int count = 20;
        for (int i = 2; i < args.size(); ++i) {
            const QString arg = args.at(i);
            if (arg == QLatin1String("--json")) {
                json = true;
            } else {
                bool ok = false;
                const int value = arg.toInt(&ok);
                if (!ok || value <= 0 || value > 1000) {
                    printErr(QStringLiteral("unknown option: %1").arg(arg));
                    return Usage;
                }
                count = value;
            }
        }
        return cmdLog(json, count);
    }
    printErr(QStringLiteral("unknown command: %1").arg(cmd));
    printUsage(stderr);
    return Usage;
}

} // namespace

class DefenderBackend : public QObject
{
    Q_OBJECT
public:
    explicit DefenderBackend(QObject *parent = nullptr) : QObject(parent)
    {
        m_scanPath = qEnvironmentVariable("XYLDARA_DEFENDER_SCAN_PATH",
                                          QStringLiteral("/home/xyldara"));
        QString error;
        if (!loadSignatures(&m_db, &error)) {
            m_error = error;
            m_rulesOk = false;
        } else {
            m_rulesOk = true;
        }
        if (!loadManifest(&m_manifest, &error, &m_manifestKey)) {
            if (m_error.isEmpty())
                m_error = error;
            m_manifestOk = false;
        } else {
            m_manifestOk = true;
        }
    }

    bool ready() const { return m_rulesOk && m_manifestOk; }
    QString error() const { return m_error; }

    Q_INVOKABLE QString refresh()
    {
        if (!m_readyPrinted) {
            printOut(QStringLiteral("XYLDARA_DEFENDER_READY version=%1 signatureRules=%2 "
                                    "integrityFiles=%3 scanPath=%4")
                         .arg(QString::fromLatin1(kVersion))
                         .arg(m_db.rules.size())
                         .arg(m_manifest.size())
                         .arg(m_scanPath));
            m_readyPrinted = true;
        }
        QJsonObject o;
        o.insert(QStringLiteral("ok"), true);
        o.insert(QStringLiteral("statusOk"), true);
        o.insert(QStringLiteral("scanPath"), m_scanPath);
        o.insert(QStringLiteral("rules"), m_db.rules.size());
        o.insert(QStringLiteral("integrityFiles"), m_manifest.size());
        o.insert(QStringLiteral("quarantine"), quarantineJson());
        o.insert(QStringLiteral("message"),
                 QStringLiteral("Ready. Signatures verified: %1 rules.").arg(m_db.rules.size()));
        return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
    }

    Q_INVOKABLE QString scan()
    {
        ScanResult result;
        QString error;
        if (!scanRoot(m_scanPath, m_db.rules, &result, &error)) {
            QJsonObject o;
            o.insert(QStringLiteral("ok"), false);
            o.insert(QStringLiteral("statusOk"), false);
            o.insert(QStringLiteral("message"), error);
            return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
        }
        m_detections = result.threats;
        std::sort(m_detections.begin(), m_detections.end(), [](const Threat &a, const Threat &b) {
            if (a.path != b.path)
                return a.path < b.path;
            return a.rule < b.rule;
        });
        printOut(QStringLiteral("XYLDARA_DEFENDER_SCAN files=%1 threats=%2 clean=%3 path=%4")
                     .arg(result.files)
                     .arg(m_detections.size())
                     .arg(m_detections.isEmpty() ? 1 : 0)
                     .arg(m_scanPath));
        QJsonObject log;
        log.insert(QStringLiteral("action"), QStringLiteral("scan"));
        log.insert(QStringLiteral("files"), result.files);
        log.insert(QStringLiteral("threats"), m_detections.size());
        if (!m_detections.isEmpty())
            logEvent(log);
        QJsonArray detections;
        for (const Threat &threat : m_detections)
            detections.append(threatToJson(threat));
        QJsonObject o;
        o.insert(QStringLiteral("ok"), true);
        o.insert(QStringLiteral("statusOk"), m_detections.isEmpty());
        o.insert(QStringLiteral("files"), result.files);
        o.insert(QStringLiteral("detections"), detections);
        o.insert(QStringLiteral("quarantine"), quarantineJson());
        o.insert(QStringLiteral("message"),
                 m_detections.isEmpty()
                     ? QStringLiteral("Scan complete: %1 files checked, no threats found.")
                           .arg(result.files)
                     : QStringLiteral("Scan complete: %1 files checked, %2 detections found.")
                           .arg(result.files)
                           .arg(m_detections.size()));
        return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
    }

    Q_INVOKABLE QString quarantineFile(const QString &path, const QString &rule)
    {
        int index = -1;
        for (int i = 0; i < m_detections.size(); ++i) {
            if (m_detections.at(i).path == path && m_detections.at(i).rule == rule) {
                index = i;
                break;
            }
        }
        QJsonObject o;
        if (index < 0) {
            o.insert(QStringLiteral("ok"), false);
            o.insert(QStringLiteral("statusOk"), false);
            o.insert(QStringLiteral("message"), QStringLiteral("file is not in the detection list"));
            return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
        }
        const Threat threat = m_detections.at(index);
        QuarantineEntry entry;
        QString error;
        if (!quarantineOne(threat.path, threat.rule, threat.name, threat.sha256, &entry, &error)) {
            o.insert(QStringLiteral("ok"), false);
            o.insert(QStringLiteral("statusOk"), false);
            o.insert(QStringLiteral("message"), error);
            return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
        }
        m_detections.removeAt(index);
        printOut(QStringLiteral("XYLDARA_DEFENDER_QUARANTINE id=%1 original=%2 rule=%3")
                     .arg(entry.id, entry.original, entry.rule));
        QJsonArray detections;
        for (const Threat &t : m_detections)
            detections.append(threatToJson(t));
        o.insert(QStringLiteral("ok"), true);
        o.insert(QStringLiteral("statusOk"), true);
        o.insert(QStringLiteral("detections"), detections);
        o.insert(QStringLiteral("quarantine"), quarantineJson());
        o.insert(QStringLiteral("message"),
                 QStringLiteral("Quarantined %1.").arg(QFileInfo(entry.original).fileName()));
        return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
    }

    Q_INVOKABLE QString checkIntegrity()
    {
        QVector<ManifestEntry> entries;
        QString error;
        QString key;
        QJsonObject o;
        if (!loadManifest(&entries, &error, &key)) {
            o.insert(QStringLiteral("ok"), false);
            o.insert(QStringLiteral("statusOk"), false);
            o.insert(QStringLiteral("message"), error);
            return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
        }
        const IntegrityResult result = runIntegrity(entries);
        const bool ok = result.mismatches.isEmpty() && result.missing.isEmpty();
        for (int i = 0; i < result.mismatches.size(); ++i) {
            printOut(QStringLiteral("XYLDARA_DEFENDER_MISMATCH path=%1 expected=%2 actual=%3")
                         .arg(result.mismatches.at(i).first, result.expected.at(i),
                              result.mismatches.at(i).second));
        }
        for (const QString &path : result.missing)
            printOut(QStringLiteral("XYLDARA_DEFENDER_MISSING path=%1").arg(path));
        printOut(QStringLiteral("XYLDARA_DEFENDER_INTEGRITY ok=%1 checked=%2 mismatches=%3 missing=%4")
                     .arg(ok ? 1 : 0)
                     .arg(result.checked)
                     .arg(result.mismatches.size())
                     .arg(result.missing.size()));
        if (!ok) {
            QJsonObject log;
            log.insert(QStringLiteral("action"), QStringLiteral("integrity"));
            log.insert(QStringLiteral("ok"), false);
            logEvent(log);
        }
        o.insert(QStringLiteral("ok"), true);
        o.insert(QStringLiteral("statusOk"), ok);
        o.insert(QStringLiteral("checked"), result.checked);
        o.insert(QStringLiteral("mismatches"), result.mismatches.size());
        o.insert(QStringLiteral("missing"), result.missing.size());
        o.insert(QStringLiteral("integrityOk"), ok);
        o.insert(QStringLiteral("message"),
                 ok ? QStringLiteral("Integrity check passed: %1 files verified.")
                          .arg(result.checked)
                    : QStringLiteral("Integrity check failed: %1 changed, %2 missing.")
                          .arg(result.mismatches.size())
                          .arg(result.missing.size()));
        return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
    }

    Q_INVOKABLE QString restoreEntry(const QString &id)
    {
        QString path;
        QString error;
        QJsonObject o;
        if (!restoreOne(id, &path, &error)) {
            o.insert(QStringLiteral("ok"), false);
            o.insert(QStringLiteral("statusOk"), false);
            o.insert(QStringLiteral("message"), error);
            return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
        }
        printOut(QStringLiteral("XYLDARA_DEFENDER_RESTORE ok=1 id=%1 path=%2").arg(id, path));
        o.insert(QStringLiteral("ok"), true);
        o.insert(QStringLiteral("statusOk"), true);
        o.insert(QStringLiteral("quarantine"), quarantineJson());
        o.insert(QStringLiteral("message"),
                 QStringLiteral("Restored %1.").arg(QFileInfo(path).fileName()));
        return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
    }

private:
    QString m_scanPath;
    SignatureDb m_db;
    QVector<ManifestEntry> m_manifest;
    QString m_manifestKey;
    QVector<Threat> m_detections;
    QString m_error;
    bool m_rulesOk = false;
    bool m_manifestOk = false;
    bool m_readyPrinted = false;
};

int main(int argc, char **argv)
{
    if (argc > 1) {
        QCoreApplication app(argc, argv);
        app.setApplicationName(QStringLiteral("xyldara-defender"));
        app.setApplicationVersion(QString::fromLatin1(kVersion));
        return runCli(app.arguments());
    }

    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("xyldara-defender"));
    app.setApplicationDisplayName(QStringLiteral("Xyldara Defender"));
    app.setApplicationVersion(QString::fromLatin1(kVersion));
    app.setOrganizationName(QStringLiteral("YeeYeeDevelopment"));

    QFont font(QStringLiteral("DejaVu Sans"));
    font.setPointSize(10);
    app.setFont(font);

    DefenderBackend backend;
    if (!backend.ready()) {
        printErr(backend.error());
        return OpFailed;
    }

    QString qmlDir = qEnvironmentVariable("XYLDARA_DEFENDER_QML");
    if (qmlDir.isEmpty())
        qmlDir = QStringLiteral("/usr/share/xyldara/defender");
    const QUrl url = QUrl::fromLocalFile(QDir(qmlDir).filePath(QStringLiteral("main.qml")));

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("defender"), &backend);
    QObject::connect(&engine, &QQmlApplicationEngine::warnings, &app,
                     [](const QList<QQmlError> &warnings) {
                         for (const QQmlError &warning : warnings)
                             printErr(QStringLiteral("QML: %1").arg(warning.toString()));
                     });

    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreated, &app,
        [url](QObject *object, const QUrl &objectUrl) {
            if (!object && objectUrl == url) {
                qCritical() << "xyldara-defender: failed to load" << url.toString();
                QCoreApplication::exit(2);
            }
        },
        Qt::QueuedConnection);

    engine.load(url);
    if (engine.rootObjects().isEmpty()) {
        qCritical() << "xyldara-defender: no root window for" << url.toString();
        return 2;
    }
    return app.exec();
}

#include "main.moc"
