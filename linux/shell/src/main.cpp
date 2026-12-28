// SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
// YeeYeeOS Shell: first Qt 6 / QML shell screen for the YeeYeeOS Linux desktop.
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFont>
#include <QGuiApplication>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QTimer>
#include <QUrl>

class YeeSystem final : public QObject {
    Q_OBJECT
public:
    explicit YeeSystem(QObject *parent = nullptr) : QObject(parent) {}

    Q_INVOKABLE void powerOff()
    {
        QProcess::startDetached(QStringLiteral("systemctl"), {QStringLiteral("poweroff")});
    }

    Q_INVOKABLE void reboot()
    {
        QProcess::startDetached(QStringLiteral("systemctl"), {QStringLiteral("reboot")});
    }
};

static void writeKernelLog(const QByteArray &line)
{
    QFile kmsg(QStringLiteral("/dev/kmsg"));
    if (kmsg.open(QIODevice::WriteOnly | QIODevice::Append)) {
        // Level 4 (warning) so the marker is also printed on the serial console.
        kmsg.write("<4>");
        kmsg.write(line);
        kmsg.write("\n");
        kmsg.close();
    }
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("yee-shell"));
    app.setApplicationVersion(QStringLiteral("0.6.0"));
    app.setOrganizationName(QStringLiteral("YeeYeeDevelopment"));

    QFont font(QStringLiteral("DejaVu Sans"));
    font.setPointSize(10);
    app.setFont(font);

    const QString qmlDir = qEnvironmentVariable(
        "YEE_SHELL_QML", QStringLiteral("/usr/share/yeeyee/shell"));
    const QUrl url = QUrl::fromLocalFile(QDir(qmlDir).filePath(QStringLiteral("main.qml")));

    QQmlApplicationEngine engine;
    YeeSystem system;
    engine.rootContext()->setContextProperty(QStringLiteral("systemActions"), &system);
    engine.rootContext()->setContextProperty(QStringLiteral("shellPlatform"), app.platformName());

    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreated, &app,
        [url](QObject *object, const QUrl &objectUrl) {
            if (!object && objectUrl == url) {
                qCritical() << "yee-shell: failed to load" << url.toString();
                QCoreApplication::exit(2);
            }
        },
        Qt::QueuedConnection);

    engine.load(url);
    if (engine.rootObjects().isEmpty()) {
        qCritical() << "yee-shell: no root window for" << url.toString();
        return 2;
    }

    // Announce the ready shell on stdout and in the kernel log so the boot test
    // and serial console can see that the QML window came up over Wayland.
    QTimer::singleShot(1200, &app, [&app]() {
        const QByteArray line =
            "YEEYEEOS_SHELL_READY version=0.6.0 compositor=wayland shell=yee-shell qml=loaded platform="
            + app.platformName().toUtf8();
        fprintf(stderr, "%s\n", line.constData());
        fflush(stderr);
        writeKernelLog(line);
    });

    return app.exec();
}

#include "main.moc"
