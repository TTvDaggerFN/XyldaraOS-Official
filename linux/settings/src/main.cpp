// SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
// YeeYee Settings 0.7.0: unified system settings window. It reads the
// yee-hwd hardware report and runtime facts and shows them in QML panes
// (System, Hardware, Network, Audio, Display).
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFont>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QScreen>
#include <QUrl>

class YeeSettingsBackend final : public QObject {
    Q_OBJECT
public:
    Q_INVOKABLE QString hardwareJson()
    {
        QProcess proc;
        proc.start(QStringLiteral("/usr/local/bin/yee-hwd"), {QStringLiteral("--json")});
        if (proc.waitForFinished(8000) && proc.exitStatus() == QProcess::NormalExit
            && proc.exitCode() == 0) {
            const QByteArray out = proc.readAllStandardOutput();
            if (!out.trimmed().isEmpty())
                return QString::fromUtf8(out);
        }
        QFile cached(QStringLiteral("/run/yeeyee/hardware.json"));
        if (cached.open(QIODevice::ReadOnly))
            return QString::fromUtf8(cached.readAll());
        return QStringLiteral("{}");
    }

    Q_INVOKABLE QString runtimeJson()
    {
        QJsonObject obj;
        obj.insert(QStringLiteral("pipewire"), processRunning(QStringLiteral("pipewire")));
        obj.insert(QStringLiteral("wireplumber"), processRunning(QStringLiteral("wireplumber")));
        obj.insert(QStringLiteral("pipewire_pulse"), processRunning(QStringLiteral("pipewire-pulse")));

        QJsonObject display;
        const QScreen *screen = QGuiApplication::primaryScreen();
        display.insert(QStringLiteral("width"), screen ? screen->geometry().width() : 0);
        display.insert(QStringLiteral("height"), screen ? screen->geometry().height() : 0);
        display.insert(QStringLiteral("platform"), QGuiApplication::platformName());
        display.insert(QStringLiteral("quick_backend"),
                       qEnvironmentVariable("QT_QUICK_BACKEND", QStringLiteral("default")));
        obj.insert(QStringLiteral("display"), display);
        obj.insert(QStringLiteral("app_version"), QStringLiteral("0.7.0"));
        return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    }

private:
    static bool processRunning(const QString &name)
    {
        QProcess proc;
        proc.start(QStringLiteral("pgrep"), {QStringLiteral("-x"), name});
        return proc.waitForFinished(1500) && proc.exitStatus() == QProcess::NormalExit
            && proc.exitCode() == 0;
    }
};

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("yee-settings"));
    app.setApplicationDisplayName(QStringLiteral("YeeYee Settings"));
    app.setApplicationVersion(QStringLiteral("0.7.0"));
    app.setOrganizationName(QStringLiteral("YeeYeeDevelopment"));

    QFont font(QStringLiteral("DejaVu Sans"));
    font.setPointSize(10);
    app.setFont(font);

    const QString qmlDir = qEnvironmentVariable(
        "YEE_SETTINGS_QML", QStringLiteral("/usr/share/yeeyee/settings"));
    const QUrl url = QUrl::fromLocalFile(QDir(qmlDir).filePath(QStringLiteral("main.qml")));

    QQmlApplicationEngine engine;
    YeeSettingsBackend backend;
    engine.rootContext()->setContextProperty(QStringLiteral("backend"), &backend);

    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreated, &app,
        [url](QObject *object, const QUrl &objectUrl) {
            if (!object && objectUrl == url) {
                qCritical() << "yee-settings: failed to load" << url.toString();
                QCoreApplication::exit(2);
            }
        },
        Qt::QueuedConnection);

    engine.load(url);
    if (engine.rootObjects().isEmpty()) {
        qCritical() << "yee-settings: no root window for" << url.toString();
        return 2;
    }
    return app.exec();
}

#include "main.moc"
