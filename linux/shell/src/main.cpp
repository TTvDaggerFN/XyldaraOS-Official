// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// XYLDARA OS Shell 0.7.0: Qt 6 / QML desktop shell for the XYLDARA OS
// desktop. The desktop, top bar, and dock/launcher are wlr-layer-shell
// surfaces on top of the labwc Wayland compositor; applications open as
// normal windows managed by labwc.
#include <LayerShellQt/Window>

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFont>
#include <QGuiApplication>
#include <QHash>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QSocketNotifier>
#include <QTimer>
#include <QUrl>

#include <csignal>
#include <sys/socket.h>
#include <unistd.h>

static const char *kVersion = "1.0.0";

class XyldaraSystem final : public QObject {
    Q_OBJECT
public:
    explicit XyldaraSystem(QObject *parent = nullptr) : QObject(parent) {}

    Q_INVOKABLE void powerOff()
    {
        QProcess::startDetached(QStringLiteral("systemctl"), {QStringLiteral("poweroff")});
    }

    Q_INVOKABLE void reboot()
    {
        QProcess::startDetached(QStringLiteral("systemctl"), {QStringLiteral("reboot")});
    }

    // Lock the running session with the XYLDARA OS lock screen
    // (ext-session-lock-v1). The lock screen checks the password with PAM.
    Q_INVOKABLE void lockScreen()
    {
        if (!QProcess::startDetached(QStringLiteral("/usr/local/bin/xyldara-lockscreen"), {}))
            qWarning() << "xyldara-shell: failed to launch xyldara-lockscreen";
    }

    Q_INVOKABLE void launchApp(const QString &app)
    {
        static const QHash<QString, QString> binaries = {
            {QStringLiteral("settings"), QStringLiteral("/usr/local/bin/xyldara-control")},
            {QStringLiteral("files"), QStringLiteral("/usr/local/bin/xyldara-files")},
            {QStringLiteral("installer"), QStringLiteral("/usr/local/bin/xyldara-installer")},
            {QStringLiteral("browser"), QStringLiteral("/usr/local/bin/xyldara-browser")},
            {QStringLiteral("terminal"), QStringLiteral("/usr/bin/foot")},
            {QStringLiteral("updater"), QStringLiteral("/usr/local/bin/xyldara-updater")},
        };
        const QString binary = binaries.value(app);
        if (binary.isEmpty()) {
            qWarning() << "xyldara-shell: unknown application" << app;
            return;
        }
        if (!QProcess::startDetached(binary, {}))
            qWarning() << "xyldara-shell: failed to launch" << binary;
    }

    // Display settings written by the Xyldara Control Display pane: lines
    // "clock24=1|0" and "clock_seconds=1|0". Returns the file text, or an
    // empty string when the file is missing or unreadable.
    // XYLDARA_DISPLAY_CONF overrides the path (used by tests and harnesses).
    // A per-user file ($XDG_CONFIG_HOME/xyldara/display.conf, default
    // ~/.config/xyldara/display.conf) overrides /etc/xyldara/display.conf.
    Q_INVOKABLE QString readDisplayConf() const
    {
        QString overridePath = qEnvironmentVariable("XYLDARA_DISPLAY_CONF");
        if (overridePath.isEmpty())
            overridePath = qEnvironmentVariable("YEE_DISPLAY_CONF"); // legacy name
        if (!overridePath.isEmpty()) {
            QFile file(overridePath);
            if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
                return QString();
            return QString::fromUtf8(file.read(4096));
        }
        QString configBase = qEnvironmentVariable("XDG_CONFIG_HOME");
        if (configBase.isEmpty()) {
            const QString home = qEnvironmentVariable("HOME");
            configBase = (home.isEmpty() ? QDir::homePath() : home) + QStringLiteral("/.config");
        }
        const QStringList paths = {
            configBase + QStringLiteral("/xyldara/display.conf"),
            configBase + QStringLiteral("/yeeyee/display.conf"), // legacy config dir
            QStringLiteral("/etc/xyldara/display.conf"),
            QStringLiteral("/etc/yeeyee/display.conf")}; // legacy system path
        for (const QString &path : paths) {
            QFile file(path);
            if (file.open(QIODevice::ReadOnly | QIODevice::Text))
                return QString::fromUtf8(file.read(4096));
        }
        return QString();
    }

    void setDockWindow(QQuickWindow *dock) { m_dock = dock; }

    // Open panels take the keyboard (Esc, arrow keys, Enter). When the
    // panels close, the dock goes back to on-demand focus.
    Q_INVOKABLE void setPanelOpen(bool open)
    {
        if (!m_dock)
            return;
        if (auto *layer = LayerShellQt::Window::get(m_dock)) {
            // Closed dock takes no keyboard focus, so labwc keeps focus on the
            // application windows (Alt+F4, typing). Open panels take it all.
            layer->setKeyboardInteractivity(
                open ? LayerShellQt::Window::KeyboardInteractivityExclusive
                     : LayerShellQt::Window::KeyboardInteractivityNone);
        }
        if (open)
            m_dock->requestActivate();
    }

private:
    QQuickWindow *m_dock = nullptr;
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

// Configure one QML window as a layer-shell surface. The QML window declares
// its role in the `layerRole` property ("desktop", "topbar", "dock").
static void applyLayerShell(QQuickWindow *window, const QString &role)
{
    auto *layer = LayerShellQt::Window::get(window);
    if (!layer)
        return;
    layer->setScope(QStringLiteral("xyldara-") + role);
    layer->setActivateOnShow(false);

    if (role == QLatin1String("desktop")) {
        layer->setLayer(LayerShellQt::Window::LayerBackground);
        layer->setAnchors(LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop
                                                        | LayerShellQt::Window::AnchorBottom
                                                        | LayerShellQt::Window::AnchorLeft
                                                        | LayerShellQt::Window::AnchorRight));
        layer->setExclusiveZone(-1);
        layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);
    } else if (role == QLatin1String("topbar")) {
        layer->setLayer(LayerShellQt::Window::LayerTop);
        layer->setAnchors(LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop
                                                        | LayerShellQt::Window::AnchorLeft
                                                        | LayerShellQt::Window::AnchorRight));
        layer->setExclusiveZone(52);
        layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);
    } else if (role == QLatin1String("dock")) {
        layer->setLayer(LayerShellQt::Window::LayerTop);
        layer->setAnchors(LayerShellQt::Window::AnchorBottom);
        layer->setExclusiveZone(102);
        layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);
    }
}

// labwc keybinds (F10) run `pkill -USR1 -x xyldara-shell`. The handler turns
// that signal into a QML call that toggles the Start launcher.
static int g_signalFds[2] = {-1, -1};

static void usr1Handler(int)
{
    if (g_signalFds[1] >= 0) {
        const char byte = 't';
        const ssize_t ignored = ::write(g_signalFds[1], &byte, 1);
        Q_UNUSED(ignored);
    }
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("xyldara-shell"));
    app.setApplicationVersion(QString::fromLatin1(kVersion));
    app.setOrganizationName(QStringLiteral("YeeYeeDevelopment"));

    QFont font(QStringLiteral("DejaVu Sans"));
    font.setPointSize(10);
    app.setFont(font);

    QString qmlDir = qEnvironmentVariable("XYLDARA_SHELL_QML");
    if (qmlDir.isEmpty())
        qmlDir = qEnvironmentVariable("YEE_SHELL_QML"); // legacy name
    if (qmlDir.isEmpty())
        qmlDir = QStringLiteral("/usr/share/xyldara/shell");
    const QUrl url = QUrl::fromLocalFile(QDir(qmlDir).filePath(QStringLiteral("main.qml")));

    QQmlApplicationEngine engine;
    XyldaraSystem system;
    engine.rootContext()->setContextProperty(QStringLiteral("systemActions"), &system);
    engine.rootContext()->setContextProperty(QStringLiteral("shellPlatform"), app.platformName());

    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreated, &app,
        [url](QObject *object, const QUrl &objectUrl) {
            if (!object && objectUrl == url) {
                qCritical() << "xyldara-shell: failed to load" << url.toString();
                QCoreApplication::exit(2);
            }
        },
        Qt::QueuedConnection);

    engine.load(url);
    if (engine.rootObjects().isEmpty()) {
        qCritical() << "xyldara-shell: no root objects for" << url.toString();
        return 2;
    }

    // The QML document has one root Window (the desktop background). It owns
    // the shell state object ("shellState") and the top bar and dock windows.
    auto *rootWindow = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    if (!rootWindow) {
        qCritical() << "xyldara-shell: root object is not a window in" << url.toString();
        return 2;
    }
    QObject *shellState = rootWindow->findChild<QObject *>(QStringLiteral("shellState"));
    if (!shellState)
        shellState = rootWindow;
    QList<QQuickWindow *> windowList{rootWindow};
    for (QQuickWindow *child : rootWindow->findChildren<QQuickWindow *>()) {
        if (!windowList.contains(child))
            windowList.append(child);
    }
    const QVariantList declared = shellState->property("layerWindows").toList();
    for (const QVariant &entry : declared) {
        if (auto *window = qobject_cast<QQuickWindow *>(entry.value<QObject *>()); window && !windowList.contains(window))
            windowList.append(window);
    }
    int windows = 0;
    for (QQuickWindow *window : windowList) {
        const QString role = window->property("layerRole").toString();
        if (!role.isEmpty())
            applyLayerShell(window, role);
        window->show();
        ++windows;
        if (role == QLatin1String("dock"))
            system.setDockWindow(window);
    }
    if (windows == 0) {
        qCritical() << "xyldara-shell: no QML windows in" << url.toString();
        return 2;
    }

    // SOCK_DGRAM keeps each signal as one message, so a single read never
    // blocks the event loop waiting for more bytes.
    if (::socketpair(AF_UNIX, SOCK_DGRAM, 0, g_signalFds) == 0) {
        auto *notifier = new QSocketNotifier(g_signalFds[0], QSocketNotifier::Read, &app);
        QObject::connect(notifier, &QSocketNotifier::activated, &app, [shellState]() {
            char buffer[16];
            const ssize_t ignored = ::read(g_signalFds[0], buffer, sizeof(buffer));
            Q_UNUSED(ignored);
            if (shellState)
                QMetaObject::invokeMethod(shellState, "toggleStart");
        });
        struct sigaction sa{};
        sa.sa_handler = usr1Handler;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = SA_RESTART;
        sigaction(SIGUSR1, &sa, nullptr);
    }

    // Announce the ready shell on stderr and in the kernel log so the boot
    // test and serial console can see that the QML shell came up over Wayland.
    QTimer::singleShot(1200, &app, [&app, windows]() {
        const QByteArray line = QByteArray("XYLDARA_SHELL_READY version=") + kVersion
            + " compositor=labwc shell=xyldara-shell qml=loaded platform=" + app.platformName().toUtf8()
            + " windows=" + QByteArray::number(windows);
        fprintf(stderr, "%s\n", line.constData());
        fflush(stderr);
        writeKernelLog(line);
    });

    return app.exec();
}

#include "main.moc"
