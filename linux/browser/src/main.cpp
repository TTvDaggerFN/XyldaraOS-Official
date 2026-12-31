// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// Xyldara Browser 0.1.0: private Qt WebEngine (Chromium) browser for
// XYLDARA OS.
//
// The browser runs an off-the-record WebEngine profile: no history, cookies,
// or cache are written to disk. A built-in custom scheme (`xyldara://start`,
// `xyldara://privacy`, `xyldara://about`) serves the private start page, a
// privacy dashboard, and an about page. Every http/https/ws/wss request is
// checked by a tracker interceptor against the domain blocklist in
// /etc/xyldara/browser/blocklist.conf (override: XYLDARA_BROWSER_BLOCKLIST);
// listed domains and their subdomains are blocked and counted.
//
// CLI: `xyldara-browser [URL]` opens the window; `version`, `help`,
// `info [--json]` print facts; `check <url>` loads a page headlessly, runs
// JavaScript in it, reports blocked requests, and exits (0 ok, 3 load failed,
// 4 timeout/JavaScript failed). Exit code 2 is a usage error.
#include <QBuffer>
#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFont>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQuickWebEngineProfile>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QTimer>
#include <QUrl>
#include <QWebEngineCookieStore>
#include <QWebEnginePage>
#include <QWebEngineProfile>
#include <QWebEngineUrlRequestInterceptor>
#include <QWebEngineUrlRequestInfo>
#include <QWebEngineUrlRequestJob>
#include <QWebEngineUrlScheme>
#include <QWebEngineUrlSchemeHandler>
#include <QtWebEngineCore/qtwebenginecoreglobal.h>
#include <QtWebEngineQuick/qtwebenginequickglobal.h>

#include <unistd.h>

#include "pages.h"

#include <atomic>

namespace {

const char *kVersion = "0.1.0";
const char *kHomeUrl = "xyldara://start";
const char *kDefaultBlocklist = "/etc/xyldara/browser/blocklist.conf";

enum ExitCode {
    Ok = 0,
    Usage = 2,
    LoadFailed = 3,
    CheckFailed = 4,
};

void printOut(const QString &line)
{
    fprintf(stdout, "%s\n", line.toUtf8().constData());
    fflush(stdout);
}

void printErr(const QString &message)
{
    fprintf(stderr, "xyldara-browser: %s\n", message.toUtf8().constData());
    fflush(stderr);
}

void printUsage(FILE *out)
{
    fprintf(out, "xyldara-browser %s (Xyldara Browser, XYLDARA OS)\n", kVersion);
    fprintf(out, "Usage:\n");
    fprintf(out, "  xyldara-browser [URL]              open the private browser window\n");
    fprintf(out, "  xyldara-browser --url URL          open the window at URL\n");
    fprintf(out, "  xyldara-browser version\n");
    fprintf(out, "  xyldara-browser info [--json]\n");
    fprintf(out, "  xyldara-browser check <URL>        load a page headlessly and report it\n");
}

QString blocklistPath()
{
    const QString env = qEnvironmentVariable("XYLDARA_BROWSER_BLOCKLIST");
    return env.isEmpty() ? QString::fromLatin1(kDefaultBlocklist) : env;
}

// One domain per line; subdomains match too. '#' starts a comment line.
QStringList readBlocklist(const QString &path)
{
    QStringList domains;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return domains;
    while (!file.atEnd()) {
        QString line = QString::fromUtf8(file.readLine()).trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
            continue;
        line = line.toLower();
        while (line.startsWith(QLatin1Char('.')) || line.startsWith(QLatin1Char('*')))
            line.remove(0, 1);
        if (!line.isEmpty() && !domains.contains(line))
            domains << line;
    }
    return domains;
}

bool hostBlocked(const QString &host, const QStringList &domains)
{
    const QString h = host.toLower();
    for (const QString &domain : domains) {
        if (h == domain || h.endsWith(QLatin1Char('.') + domain))
            return true;
    }
    return false;
}

// Address bar and CLI input: a scheme-less value becomes https://; only
// http, https, xyldara, about, data, and file addresses are accepted.
bool resolveAddress(const QString &text, QString *outUrl, QString *outError)
{
    const QString t = text.trimmed();
    if (t.isEmpty()) {
        *outError = QStringLiteral("Enter a web address.");
        return false;
    }
    QString candidate = t;
    if (!t.contains(QLatin1String("://")) && !t.startsWith(QLatin1String("about:"))
        && !t.startsWith(QLatin1String("data:"))) {
        candidate = QStringLiteral("https://") + t;
    }
    const QUrl url(candidate);
    static const QStringList allowed = {
        QStringLiteral("http"), QStringLiteral("https"), QStringLiteral("xyldara"),
        QStringLiteral("about"), QStringLiteral("data"), QStringLiteral("file"),
    };
    if (!url.isValid() || !allowed.contains(url.scheme().toLower())) {
        *outError = QStringLiteral("Only http, https, and xyldara:// addresses are allowed.");
        return false;
    }
    if (url.scheme().compare(QLatin1String("xyldara"), Qt::CaseInsensitive) == 0
        && url.host().isEmpty()) {
        *outError = QStringLiteral("Unknown xyldara page. Use xyldara://start.");
        return false;
    }
    if ((url.scheme().compare(QLatin1String("http"), Qt::CaseInsensitive) == 0
         || url.scheme().compare(QLatin1String("https"), Qt::CaseInsensitive) == 0)
        && url.host().isEmpty()) {
        *outError = QStringLiteral("Enter a web address with a host name.");
        return false;
    }
    *outUrl = url.toString();
    return true;
}

} // namespace

// Blocks requests to the tracker blocklist and counts them. Blocked requests
// print an XYLDARA_BROWSER_BLOCKED marker line; the counter is atomic so the
// interceptor is safe if Qt calls interceptRequest from the IO thread.
class TrackerInterceptor final : public QWebEngineUrlRequestInterceptor {
    Q_OBJECT
public:
    explicit TrackerInterceptor(QStringList domains, QObject *parent = nullptr)
        : QWebEngineUrlRequestInterceptor(parent), m_domains(std::move(domains)) {}

    int blockedCount() const { return m_blocked.load(); }

    void interceptRequest(QWebEngineUrlRequestInfo &info) override
    {
        const QUrl url = info.requestUrl();
        const QString scheme = url.scheme().toLower();
        if (scheme != QLatin1String("http") && scheme != QLatin1String("https")
            && scheme != QLatin1String("ws") && scheme != QLatin1String("wss"))
            return;
        const QString host = url.host().toLower();
        if (host.isEmpty() || !hostBlocked(host, m_domains))
            return;
        info.block(true);
        const int count = ++m_blocked;
        fprintf(stderr, "XYLDARA_BROWSER_BLOCKED host=%s url=%s count=%d\n",
                host.toUtf8().constData(), url.toString().toUtf8().constData(), count);
        fflush(stderr);
        QMetaObject::invokeMethod(this, [this, count]() { emit blockedChanged(count); },
                                  Qt::QueuedConnection);
    }

signals:
    void blockedChanged(int count);

private:
    QStringList m_domains;
    std::atomic<int> m_blocked{0};
};

// Serves the built-in xyldara:// pages with the current blocked count.
class XyldaraSchemeHandler final : public QWebEngineUrlSchemeHandler {
    Q_OBJECT
public:
    XyldaraSchemeHandler(TrackerInterceptor *interceptor, QString listPath,
                         QStringList domains, QObject *parent = nullptr)
        : QWebEngineUrlSchemeHandler(parent), m_interceptor(interceptor),
          m_listPath(std::move(listPath)), m_domains(std::move(domains)) {}

    void requestStarted(QWebEngineUrlRequestJob *job) override
    {
        const QString host = job->requestUrl().host().toLower();
        const int blocked = m_interceptor ? m_interceptor->blockedCount() : 0;
        const QByteArray body = pageHtml(host, blocked, m_listPath, m_domains);
        auto *buffer = new QBuffer(job);
        buffer->setData(body);
        buffer->open(QIODevice::ReadOnly);
        job->reply(QByteArrayLiteral("text/html; charset=utf-8"), buffer);
    }

private:
    TrackerInterceptor *m_interceptor;
    QString m_listPath;
    QStringList m_domains;
};

namespace {

QString compactJson(const QJsonObject &object)
{
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

} // namespace

class XyldaraBrowserBackend final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QQuickWebEngineProfile *profile READ profile CONSTANT)
    Q_PROPERTY(int blockedCount READ blockedCount NOTIFY blockedCountChanged)
public:
    explicit XyldaraBrowserBackend(QObject *parent = nullptr)
        : QObject(parent)
    {
        m_listPath = blocklistPath();
        m_domains = readBlocklist(m_listPath);
        m_interceptor = new TrackerInterceptor(m_domains, this);
        m_handler = new XyldaraSchemeHandler(m_interceptor, m_listPath, m_domains, this);
        m_profile = new QQuickWebEngineProfile(this);
        m_profile->setOffTheRecord(true);
        m_profile->setUrlRequestInterceptor(m_interceptor);
        m_profile->installUrlSchemeHandler(QByteArrayLiteral("xyldara"), m_handler);
        connect(m_interceptor, &TrackerInterceptor::blockedChanged, this,
                [this](int) { emit blockedCountChanged(); });
    }

    QQuickWebEngineProfile *profile() const { return m_profile; }
    int blockedCount() const { return m_interceptor->blockedCount(); }

    Q_INVOKABLE QString resolveUrl(const QString &text) const
    {
        QJsonObject root;
        QString url;
        QString error;
        const bool ok = resolveAddress(text, &url, &error);
        root.insert(QStringLiteral("ok"), ok);
        if (ok)
            root.insert(QStringLiteral("url"), url);
        else
            root.insert(QStringLiteral("message"), error);
        return compactJson(root);
    }

    Q_INVOKABLE void reportReady(const QString &url)
    {
        fprintf(stderr, "XYLDARA_BROWSER_READY version=%s engine=QtWebEngine webengine=%s chromium=%s profile=private url=%s blockedDomains=%d\n",
                kVersion, qWebEngineVersion(), qWebEngineChromiumVersion(),
                url.toUtf8().constData(), int(m_domains.size()));
        fflush(stderr);
    }

    Q_INVOKABLE void reportLoad(const QString &url, const QString &title, bool ok)
    {
        QString clean = title;
        clean.replace(QLatin1Char('\n'), QLatin1Char(' '));
        clean.replace(QLatin1Char('\r'), QLatin1Char(' '));
        fprintf(stderr, "XYLDARA_BROWSER_LOAD ok=%d url=%s title=%s blocked=%d\n",
                ok ? 1 : 0, url.toUtf8().constData(), clean.toUtf8().constData(), blockedCount());
        fflush(stderr);
    }

    Q_INVOKABLE QString clearData()
    {
        m_profile->clearHttpCache();
        if (QWebEngineCookieStore *store = m_profile->cookieStore())
            store->deleteAllCookies();
        fprintf(stderr, "XYLDARA_BROWSER_CLEAR ok=1\n");
        fflush(stderr);
        QJsonObject root;
        root.insert(QStringLiteral("ok"), true);
        root.insert(QStringLiteral("message"), QStringLiteral("Browsing data cleared. The profile stays private."));
        return compactJson(root);
    }

signals:
    void blockedCountChanged();

private:
    QQuickWebEngineProfile *m_profile = nullptr;
    TrackerInterceptor *m_interceptor = nullptr;
    XyldaraSchemeHandler *m_handler = nullptr;
    QString m_listPath;
    QStringList m_domains;
};

namespace {

void prepareChromiumEnv()
{
    // The live root session runs as root; Chromium refuses to start with its
    // setuid sandbox as root. Normal accounts keep the default sandbox.
    if (geteuid() == 0)
        qputenv("QTWEBENGINE_DISABLE_SANDBOX", "1");
    if (!qEnvironmentVariableIsSet("QTWEBENGINE_CHROMIUM_FLAGS"))
        qputenv("QTWEBENGINE_CHROMIUM_FLAGS", "--disable-gpu --disable-dev-shm-usage");
}

// The labwc session exports QT_QUICK_BACKEND=software for the Qt Quick apps.
// A WebEngineView needs an OpenGL scene graph, so use the Wayland EGL
// software renderer (Mesa llvmpipe) for this window.
void prepareWindowEnv()
{
    prepareChromiumEnv();
    if (qEnvironmentVariable("QT_QUICK_BACKEND") == QLatin1String("software"))
        qunsetenv("QT_QUICK_BACKEND");
    qputenv("QSG_RHI_BACKEND", "opengl");
    if (!qEnvironmentVariableIsSet("LIBGL_ALWAYS_SOFTWARE"))
        qputenv("LIBGL_ALWAYS_SOFTWARE", "1");
}

void registerXyldaraScheme()
{
    QWebEngineUrlScheme scheme(QByteArrayLiteral("xyldara"));
    scheme.setSyntax(QWebEngineUrlScheme::Syntax::HostAndPort);
    scheme.setDefaultPort(QWebEngineUrlScheme::PortUnspecified);
    scheme.setFlags(QWebEngineUrlScheme::SecureScheme | QWebEngineUrlScheme::LocalScheme
                    | QWebEngineUrlScheme::LocalAccessAllowed);
    QWebEngineUrlScheme::registerScheme(scheme);
}

int runInfo(bool json)
{
    const QString listPath = blocklistPath();
    const QStringList domains = readBlocklist(listPath);
    if (json) {
        QJsonObject root;
        root.insert(QStringLiteral("name"), QStringLiteral("Xyldara Browser"));
        root.insert(QStringLiteral("version"), QString::fromLatin1(kVersion));
        root.insert(QStringLiteral("engine"), QStringLiteral("QtWebEngine"));
        root.insert(QStringLiteral("webengine"), QString::fromLatin1(qWebEngineVersion()));
        root.insert(QStringLiteral("chromium"), QString::fromLatin1(qWebEngineChromiumVersion()));
        root.insert(QStringLiteral("profile"), QStringLiteral("private"));
        root.insert(QStringLiteral("home"), QString::fromLatin1(kHomeUrl));
        root.insert(QStringLiteral("blocklist"), listPath);
        root.insert(QStringLiteral("blockedDomains"), domains.size());
        printOut(compactJson(root));
        return Ok;
    }
    printOut(QStringLiteral("XYLDARA_BROWSER_INFO name=Xyldara Browser version=%1").arg(QString::fromLatin1(kVersion)));
    printOut(QStringLiteral("XYLDARA_BROWSER_INFO engine=QtWebEngine webengine=%1 chromium=%2")
                 .arg(QString::fromLatin1(qWebEngineVersion()), QString::fromLatin1(qWebEngineChromiumVersion())));
    printOut(QStringLiteral("XYLDARA_BROWSER_INFO profile=private home=%1").arg(QString::fromLatin1(kHomeUrl)));
    printOut(QStringLiteral("XYLDARA_BROWSER_INFO blocklist=%1 domains=%2").arg(listPath).arg(domains.size()));
    return Ok;
}

int runCheck(const QString &input)
{
    QString urlString;
    QString error;
    if (!resolveAddress(input, &urlString, &error)) {
        printErr(error);
        return Usage;
    }
    const QUrl url(urlString);
    const QString listPath = blocklistPath();
    const QStringList domains = readBlocklist(listPath);

    QWebEngineProfile profile;
    auto *interceptor = new TrackerInterceptor(domains, &profile);
    auto *handler = new XyldaraSchemeHandler(interceptor, listPath, domains, &profile);
    profile.setUrlRequestInterceptor(interceptor);
    profile.installUrlSchemeHandler(QByteArrayLiteral("xyldara"), handler);

    QWebEnginePage page(&profile);
    bool finished = false;
    auto finish = [&](bool ok, const QString &title, const QString &text, const QString &why) {
        if (finished)
            return;
        finished = true;
        QString cleanTitle = title;
        cleanTitle.replace(QLatin1Char('\n'), QLatin1Char(' '));
        cleanTitle.replace(QLatin1Char('\r'), QLatin1Char(' '));
        cleanTitle = cleanTitle.simplified();
        QString cleanText = text;
        cleanText.replace(QLatin1Char('\n'), QLatin1Char(' '));
        cleanText.replace(QLatin1Char('\r'), QLatin1Char(' '));
        cleanText = cleanText.simplified();
        if (cleanText.size() > 200)
            cleanText = cleanText.left(200);
        if (ok) {
            printOut(QStringLiteral("XYLDARA_BROWSER_CHECK ok=1 url=%1 title=%2 blocked=%3 text=%4")
                         .arg(url.toString(), cleanTitle, QString::number(interceptor->blockedCount()), cleanText));
            QCoreApplication::exit(Ok);
        } else {
            printOut(QStringLiteral("XYLDARA_BROWSER_CHECK ok=0 url=%1 error=%2 blocked=%3")
                         .arg(url.toString(), why, QString::number(interceptor->blockedCount())));
            QCoreApplication::exit(LoadFailed);
        }
    };

    QObject::connect(&page, &QWebEnginePage::loadFinished, &page, [&](bool ok) {
        if (!ok) {
            finish(false, QString(), QString(), QStringLiteral("load_failed"));
            return;
        }
        // Give blocked subresource requests a moment to reach the interceptor.
        QTimer::singleShot(600, &page, [&, ok]() {
            page.runJavaScript(
                QStringLiteral("(function(){var t=document.title||'';var b=document.body?document.body.innerText:'';return t+String.fromCharCode(10)+b;})()"),
                [&, ok](const QVariant &value) {
                    if (finished)
                        return;
                    const QString all = value.toString();
                    const int nl = all.indexOf(QLatin1Char('\n'));
                    const QString title = nl >= 0 ? all.left(nl) : all;
                    const QString body = nl >= 0 ? all.mid(nl + 1) : QString();
                    finish(true, title, body, QString());
                });
        });
    });

    QTimer::singleShot(25000, &page, [&]() {
        finish(false, QString(), QString(), QStringLiteral("timeout"));
    });

    page.load(url);
    return QCoreApplication::exec();
}

} // namespace

int main(int argc, char **argv)
{
    registerXyldaraScheme();

    const QString first = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString();

    // Command line modes that do not open a window.
    if (first == QLatin1String("version") || first == QLatin1String("--version")) {
        QCoreApplication app(argc, argv);
        printOut(QStringLiteral("xyldara-browser %1 (Xyldara Browser, XYLDARA OS)").arg(QString::fromLatin1(kVersion)));
        return Ok;
    }
    if (first == QLatin1String("help") || first == QLatin1String("-h") || first == QLatin1String("--help")) {
        QCoreApplication app(argc, argv);
        printUsage(stdout);
        return Ok;
    }
    if (first == QLatin1String("info")) {
        QCoreApplication app(argc, argv);
        bool json = false;
        for (int i = 2; i < argc; ++i) {
            const QString arg = QString::fromLocal8Bit(argv[i]);
            if (arg == QLatin1String("--json"))
                json = true;
            else {
                printErr(QStringLiteral("unexpected argument: %1").arg(arg));
                return Usage;
            }
        }
        return runInfo(json);
    }
    if (first == QLatin1String("check")) {
        if (argc != 3) {
            printUsage(stderr);
            return Usage;
        }
        prepareChromiumEnv();
        if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM"))
            qputenv("QT_QPA_PLATFORM", "offscreen");
        QGuiApplication app(argc, argv);
        app.setApplicationName(QStringLiteral("xyldara-browser"));
        app.setApplicationVersion(QString::fromLatin1(kVersion));
        return runCheck(QString::fromLocal8Bit(argv[2]));
    }

    // Window mode: `xyldara-browser [URL]` or `xyldara-browser --url URL`.
    QString startInput = QString::fromLatin1(kHomeUrl);
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg == QLatin1String("--url")) {
            if (++i >= argc) {
                printUsage(stderr);
                return Usage;
            }
            startInput = QString::fromLocal8Bit(argv[i]);
        } else if (arg.startsWith(QLatin1String("--"))) {
            printErr(QStringLiteral("unknown option: %1").arg(arg));
            printUsage(stderr);
            return Usage;
        } else {
            startInput = arg;
        }
    }
    QString startUrl;
    QString startError;
    if (!resolveAddress(startInput, &startUrl, &startError)) {
        printErr(startError);
        return Usage;
    }

    prepareWindowEnv();
#if QT_DEPRECATED_SINCE(6, 12)
    QT_WARNING_PUSH
    QT_WARNING_DISABLE_DEPRECATED
    QtWebEngineQuick::initialize();
    QT_WARNING_POP
#endif

    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("xyldara-browser"));
    app.setApplicationDisplayName(QStringLiteral("Xyldara Browser"));
    app.setApplicationVersion(QString::fromLatin1(kVersion));
    app.setOrganizationName(QStringLiteral("YeeYeeDevelopment"));

    QFont font(QStringLiteral("DejaVu Sans"));
    font.setPointSize(10);
    app.setFont(font);

    QString qmlDir = qEnvironmentVariable("XYLDARA_BROWSER_QML");
    if (qmlDir.isEmpty())
        qmlDir = QStringLiteral("/usr/share/xyldara/browser");
    const QUrl url = QUrl::fromLocalFile(QDir(qmlDir).filePath(QStringLiteral("main.qml")));

    QQmlApplicationEngine engine;
    XyldaraBrowserBackend backend;
    engine.rootContext()->setContextProperty(QStringLiteral("browser"), &backend);
    engine.rootContext()->setContextProperty(QStringLiteral("initialUrl"), QUrl(startUrl));

    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreated, &app,
        [url](QObject *object, const QUrl &objectUrl) {
            if (!object && objectUrl == url) {
                qCritical() << "xyldara-browser: failed to load" << url.toString();
                QCoreApplication::exit(Usage);
            }
        },
        Qt::QueuedConnection);

    engine.load(url);
    if (engine.rootObjects().isEmpty()) {
        qCritical() << "xyldara-browser: no root window for" << url.toString();
        return Usage;
    }
    return app.exec();
}

#include "main.moc"
