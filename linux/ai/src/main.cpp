// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// Xyldara AI OS Integration 0.1.0: Qt 6/QML front end for the local Xyldara AI
// Python backend (XyldaraAI 0.2.0, installed at /usr/share/xyldara/ai).
//
// The backend is the single source of answers: this binary forwards CLI
// commands to `xyai os status` / `xyai os ask` (local only, read-only tools,
// no cloud) and the window asks the same backend. The window shows read-only
// OS facts and an assistant conversation; results and errors are printed as
// XYLDARA_AI_* marker lines for the QEMU boot test.
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlError>
#include <QUrl>

namespace {

const char *kVersion = "0.1.0";
const char *kBackendDefault = "/usr/share/xyldara/ai/xyai";
const char *kPythonDefault = "/usr/bin/python3";
const char *kQmlDefault = "/usr/share/xyldara/ai";
const char *kCacheDefault = "/var/lib/xyldara/ai";

enum ExitCode {
    Ok = 0,
    Usage = 2,
    OpFailed = 3,
};

void printOut(const QString &line)
{
    fprintf(stdout, "%s\n", line.toUtf8().constData());
    fflush(stdout);
}

void printErr(const QString &message)
{
    fprintf(stderr, "xyldara-ai: %s\n", message.toUtf8().constData());
    fflush(stderr);
}

void printUsage(FILE *out)
{
    fprintf(out, "xyldara-ai %s (Xyldara AI OS Integration, XYLDARA OS)\n", kVersion);
    fprintf(out, "Usage:\n");
    fprintf(out, "  xyldara-ai                         open the Xyldara AI window\n");
    fprintf(out, "  xyldara-ai version\n");
    fprintf(out, "  xyldara-ai info [--json]           read-only OS facts and assistant status\n");
    fprintf(out, "  xyldara-ai status [--json]         same as info\n");
    fprintf(out, "  xyldara-ai ask [--json] <question> offline answer, or local model when installed\n");
}

QString backendPath()
{
    return qEnvironmentVariable("XYLDARA_AI_BACKEND", QString::fromLatin1(kBackendDefault));
}

QString pythonPath()
{
    return qEnvironmentVariable("XYLDARA_AI_PYTHON", QString::fromLatin1(kPythonDefault));
}

struct RunResult {
    bool started = false;
    bool finished = false;
    int exitCode = -1;
    QByteArray out;
    QByteArray err;
};

RunResult runBackend(const QStringList &args, int timeoutMs)
{
    RunResult result;
    const QString backend = backendPath();
    if (!QFileInfo::exists(backend)) {
        result.err = QStringLiteral("backend not found: %1").arg(backend).toUtf8();
        return result;
    }
    QProcess proc;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    if (!env.contains(QStringLiteral("XYLDARA_AI_CACHE_DIR")))
        env.insert(QStringLiteral("XYLDARA_AI_CACHE_DIR"), QString::fromLatin1(kCacheDefault));
    if (!env.contains(QStringLiteral("XYLDARA_AI_MODE")))
        env.insert(QStringLiteral("XYLDARA_AI_MODE"), QStringLiteral("local-only"));
    proc.setProcessEnvironment(env);
    proc.start(pythonPath(), QStringList{backend} + args);
    if (!proc.waitForStarted(5000)) {
        result.err = QStringLiteral("cannot start python: %1").arg(proc.errorString()).toUtf8();
        return result;
    }
    result.started = true;
    if (!proc.waitForFinished(timeoutMs)) {
        proc.kill();
        proc.waitForFinished(2000);
        result.err = QStringLiteral("Xyldara AI backend timed out").toUtf8();
        return result;
    }
    result.finished = proc.exitStatus() == QProcess::NormalExit;
    result.exitCode = proc.exitCode();
    result.out = proc.readAllStandardOutput();
    result.err = proc.readAllStandardError();
    return result;
}

QJsonObject parseObject(const QByteArray &raw, QString *error)
{
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error)
            *error = QStringLiteral("invalid JSON from the Xyldara AI backend");
        return QJsonObject();
    }
    return doc.object();
}

QString compact(const QJsonObject &object)
{
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

int forwardToBackend(const QStringList &backendArgs)
{
    const RunResult r = runBackend(backendArgs, 130000);
    if (!r.started) {
        printErr(QString::fromUtf8(r.err).trimmed());
        return OpFailed;
    }
    if (!r.out.isEmpty())
        fwrite(r.out.constData(), 1, static_cast<size_t>(r.out.size()), stdout);
    if (!r.err.isEmpty())
        fwrite(r.err.constData(), 1, static_cast<size_t>(r.err.size()), stderr);
    fflush(stdout);
    fflush(stderr);
    if (!r.finished) {
        printErr(QStringLiteral("Xyldara AI backend exited abnormally"));
        return OpFailed;
    }
    return r.exitCode;
}

int runCli(const QStringList &args)
{
    if (args.size() < 2) {
        printUsage(stderr);
        return Usage;
    }
    const QString cmd = args.at(1);
    if (cmd == QLatin1String("version") || cmd == QLatin1String("--version")) {
        printOut(QStringLiteral("xyldara-ai %1 (Xyldara AI OS Integration, XYLDARA OS)")
                     .arg(QString::fromLatin1(kVersion)));
        return Ok;
    }
    if (cmd == QLatin1String("help") || cmd == QLatin1String("--help") || cmd == QLatin1String("-h")) {
        printUsage(stdout);
        return Ok;
    }
    if (cmd == QLatin1String("info") || cmd == QLatin1String("status")) {
        bool json = false;
        for (int i = 2; i < args.size(); ++i) {
            if (args.at(i) == QLatin1String("--json"))
                json = true;
            else {
                printErr(QStringLiteral("unknown option: %1").arg(args.at(i)));
                return Usage;
            }
        }
        QStringList pass{QStringLiteral("os"), QStringLiteral("status")};
        if (json)
            pass << QStringLiteral("--json");
        return forwardToBackend(pass);
    }
    if (cmd == QLatin1String("ask")) {
        bool json = false;
        QStringList words;
        for (int i = 2; i < args.size(); ++i) {
            const QString arg = args.at(i);
            if (arg == QLatin1String("--json"))
                json = true;
            else if (arg.startsWith(QLatin1String("--"))) {
                printErr(QStringLiteral("unknown option: %1").arg(arg));
                return Usage;
            } else
                words.append(arg);
        }
        const QString prompt = words.join(QLatin1Char(' ')).trimmed();
        if (prompt.isEmpty()) {
            printUsage(stderr);
            return Usage;
        }
        QStringList pass{QStringLiteral("os"), QStringLiteral("ask")};
        if (json)
            pass << QStringLiteral("--json");
        pass << prompt;
        return forwardToBackend(pass);
    }
    printErr(QStringLiteral("unknown command: %1").arg(cmd));
    printUsage(stderr);
    return Usage;
}

} // namespace

class AiBackend : public QObject
{
    Q_OBJECT
public:
    explicit AiBackend(QObject *parent = nullptr) : QObject(parent) {}

    Q_INVOKABLE QString refresh()
    {
        const RunResult r = runBackend({QStringLiteral("os"), QStringLiteral("status"), QStringLiteral("--json")},
                                       25000);
        QString error;
        QJsonObject data;
        if (r.finished && r.exitCode == 0)
            data = parseObject(r.out, &error);
        else if (!r.started)
            error = QString::fromUtf8(r.err).trimmed();
        else if (r.err.trimmed().size() > 0)
            error = QString::fromUtf8(r.err).trimmed();
        QJsonObject o;
        if (data.isEmpty() || !data.contains(QStringLiteral("os"))) {
            if (error.isEmpty())
                error = QStringLiteral("the local backend did not return status");
            printOut(QStringLiteral("XYLDARA_AI_ERROR status %1").arg(error));
            o.insert(QStringLiteral("ok"), false);
            o.insert(QStringLiteral("statusOk"), false);
            o.insert(QStringLiteral("message"),
                     QStringLiteral("Xyldara AI backend is not ready: %1").arg(error));
            return compact(o);
        }
        const QJsonObject assistant = data.value(QStringLiteral("assistant")).toObject();
        const QJsonObject os = data.value(QStringLiteral("os")).toObject();
        if (!m_readyPrinted) {
            printOut(QStringLiteral("XYLDARA_AI_READY version=%1 assistant=%2 provider=%3 model=%4 tools=%5 "
                                    "os=\"%6 %7\" kernel=%8 user=%9 session=%10")
                         .arg(QString::fromLatin1(kVersion), assistant.value(QStringLiteral("version")).toString(),
                              assistant.value(QStringLiteral("provider")).toString(),
                              assistant.value(QStringLiteral("model")).toString())
                         .arg(assistant.value(QStringLiteral("tools")).toArray().size())
                         .arg(os.value(QStringLiteral("name")).toString(), os.value(QStringLiteral("version")).toString(),
                              os.value(QStringLiteral("kernel")).toString(), os.value(QStringLiteral("user")).toString(),
                              os.value(QStringLiteral("session")).toString()));
            m_readyPrinted = true;
        }
        o.insert(QStringLiteral("ok"), true);
        o.insert(QStringLiteral("statusOk"), true);
        o.insert(QStringLiteral("os"), os);
        o.insert(QStringLiteral("assistant"), assistant);
        o.insert(QStringLiteral("message"),
                 assistant.value(QStringLiteral("model_installed")).toBool()
                     ? QStringLiteral("Ready. Local model: %1")
                           .arg(assistant.value(QStringLiteral("model")).toString())
                     : QStringLiteral("Ready. Offline OS assistant. No local model installed."));
        return compact(o);
    }

    Q_INVOKABLE QString ask(const QString &text)
    {
        const QString prompt = text.trimmed();
        QJsonObject o;
        if (prompt.isEmpty()) {
            o.insert(QStringLiteral("ok"), false);
            o.insert(QStringLiteral("statusOk"), false);
            o.insert(QStringLiteral("message"), QStringLiteral("Type a question first."));
            return compact(o);
        }
        const RunResult r = runBackend(
            {QStringLiteral("os"), QStringLiteral("ask"), QStringLiteral("--json"), prompt}, 180000);
        QString error;
        QJsonObject reply;
        if (r.finished && r.exitCode == 0)
            reply = parseObject(r.out, &error);
        else if (!r.started)
            error = QString::fromUtf8(r.err).trimmed();
        else if (r.err.trimmed().size() > 0) {
            const QStringList lines = QString::fromUtf8(r.err).trimmed().split(QLatin1Char('\n'));
            error = lines.last();
        }
        if (reply.isEmpty() || !reply.contains(QStringLiteral("text"))) {
            if (error.isEmpty())
                error = QStringLiteral("the local backend did not answer");
            printOut(QStringLiteral("XYLDARA_AI_ERROR ask %1").arg(error));
            o.insert(QStringLiteral("ok"), false);
            o.insert(QStringLiteral("statusOk"), false);
            o.insert(QStringLiteral("message"), QStringLiteral("Answer failed: %1").arg(error));
            return compact(o);
        }
        printOut(QStringLiteral("XYLDARA_AI_REPLY %1").arg(compact(reply)));
        const bool ok = reply.value(QStringLiteral("ok")).toBool(true);
        const QString route = reply.value(QStringLiteral("route")).toString();
        const QString kind = reply.value(QStringLiteral("kind")).toString();
        const QString tool = reply.value(QStringLiteral("tool")).toString();
        QString message;
        if (route == QLatin1String("model"))
            message = QStringLiteral("Local model answer.");
        else if (route == QLatin1String("fallback"))
            message = QStringLiteral("Offline answer · no local model");
        else
            message = QStringLiteral("Offline answer · %1%2")
                          .arg(kind, tool.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(tool));
        o.insert(QStringLiteral("ok"), ok);
        o.insert(QStringLiteral("statusOk"), ok);
        o.insert(QStringLiteral("reply"), reply);
        o.insert(QStringLiteral("message"), message);
        return compact(o);
    }

private:
    bool m_readyPrinted = false;
};

int main(int argc, char **argv)
{
    if (argc > 1) {
        QCoreApplication app(argc, argv);
        app.setApplicationName(QStringLiteral("xyldara-ai"));
        app.setApplicationVersion(QString::fromLatin1(kVersion));
        return runCli(app.arguments());
    }

    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("xyldara-ai"));
    app.setApplicationDisplayName(QStringLiteral("Xyldara AI"));
    app.setApplicationVersion(QString::fromLatin1(kVersion));
    app.setOrganizationName(QStringLiteral("YeeYeeDevelopment"));

    QFont font(QStringLiteral("DejaVu Sans"));
    font.setPointSize(10);
    app.setFont(font);

    QString qmlDir = qEnvironmentVariable("XYLDARA_AI_QML");
    if (qmlDir.isEmpty())
        qmlDir = QString::fromLatin1(kQmlDefault);
    const QUrl url = QUrl::fromLocalFile(QDir(qmlDir).filePath(QStringLiteral("main.qml")));
    if (!QFileInfo::exists(url.toLocalFile())) {
        printErr(QStringLiteral("main.qml not found in %1").arg(qmlDir));
        return OpFailed;
    }

    AiBackend backend;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("ai"), &backend);
    QObject::connect(&engine, &QQmlApplicationEngine::warnings, &app,
                     [](const QList<QQmlError> &warnings) {
                         for (const QQmlError &warning : warnings)
                             printErr(QStringLiteral("QML: %1").arg(warning.toString()));
                     });
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreated, &app,
        [url](QObject *object, const QUrl &objectUrl) {
            if (!object && objectUrl == url) {
                qCritical() << "xyldara-ai: failed to load" << url.toString();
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
