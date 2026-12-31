// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// xyldara-xyr-sample 0.1.0: sample .xyldara application for the Xyldara
// Runtime (XYR). Runs inside the XYR bubblewrap sandbox and shows the manifest
// identity, permissions, and signature state that the runtime passes to it.
#include <QFont>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QUrl>

#include <cstdio>

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("xyldara-xyr-sample"));
    app.setApplicationVersion(QStringLiteral("0.1.0"));
    app.setOrganizationName(QStringLiteral("YeeYeeDevelopment"));

    QFont font(QStringLiteral("DejaVu Sans"));
    font.setPointSize(10);
    app.setFont(font);

    const QString appId = qEnvironmentVariable("XYR_APP_ID", QStringLiteral("unknown"));
    const QString appName = qEnvironmentVariable("XYR_APP_NAME", QStringLiteral("XYR Sample"));
    const QString appVersion = qEnvironmentVariable("XYR_APP_VERSION", QStringLiteral("0.1.0"));
    const QString permissions = qEnvironmentVariable("XYR_PERMISSIONS", QStringLiteral("none"));
    const QString signedState = qEnvironmentVariable("XYR_SIGNED", QStringLiteral("unsigned"));

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("xyrAppId"), appId);
    engine.rootContext()->setContextProperty(QStringLiteral("xyrAppName"), appName);
    engine.rootContext()->setContextProperty(QStringLiteral("xyrAppVersion"), appVersion);
    engine.rootContext()->setContextProperty(QStringLiteral("xyrPermissions"),
                                             permissions.isEmpty() ? QStringLiteral("none") : permissions);
    engine.rootContext()->setContextProperty(QStringLiteral("xyrSigned"), signedState);
    engine.rootContext()->setContextProperty(QStringLiteral("xyrPlatform"), app.platformName());
    engine.load(QUrl(QStringLiteral("qrc:/qml/main.qml")));
    if (engine.rootObjects().isEmpty()) {
        fprintf(stderr, "xyldara-xyr-sample: failed to load the QML interface\n");
        return 2;
    }

    const QByteArray line = "XYR_SAMPLE_READY id=" + appId.toUtf8() + " version=0.1.0 platform="
        + app.platformName().toUtf8();
    fprintf(stderr, "%s\n", line.constData());
    fflush(stderr);
    return app.exec();
}
