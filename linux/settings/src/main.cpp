// SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
// YeeYee Settings 0.7.0: unified system settings window. It reads the
// yee-hwd hardware report, runtime facts, NetworkManager state, and the
// WirePlumber default audio output and shows them in QML panes (System,
// Hardware, Network, Audio, Display). The Network pane can scan Wi-Fi, join a
// network, and disconnect or reconnect devices through nmcli (NetworkManager);
// the Audio pane lists the output devices, and changes the default output,
// volume, and mute through wpctl / pw-dump (WirePlumber and PipeWire).
// Results are reported back to QML.
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFont>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QRegularExpression>
#include <QScreen>
#include <QUrl>

#include <algorithm>

namespace {

struct ToolOutput {
    bool ok = false;
    QString out;
    QString err;
};

ToolOutput runTool(const QString &program, const QStringList &args, int timeoutMs,
                   const QString &missing, const QString &noAnswer)
{
    ToolOutput result;
    QProcess proc;
    proc.start(program, args);
    if (!proc.waitForStarted(3000)) {
        result.err = missing;
        return result;
    }
    if (!proc.waitForFinished(timeoutMs)) {
        proc.kill();
        proc.waitForFinished(700);
        result.err = noAnswer;
        return result;
    }
    result.out = QString::fromUtf8(proc.readAllStandardOutput());
    result.err = QString::fromUtf8(proc.readAllStandardError()).trimmed();
    result.ok = proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0;
    return result;
}

ToolOutput runNmcli(const QStringList &args, int timeoutMs = 15000)
{
    return runTool(QStringLiteral("nmcli"), args, timeoutMs,
                   QStringLiteral("nmcli is not installed or cannot start."),
                   QStringLiteral("NetworkManager did not answer in time."));
}

ToolOutput runWpctl(const QStringList &args, int timeoutMs = 5000)
{
    return runTool(QStringLiteral("wpctl"), args, timeoutMs,
                   QStringLiteral("wpctl is not installed or cannot start."),
                   QStringLiteral("WirePlumber did not answer in time."));
}

struct AudioOutput {
    int id = 0;
    QString name;
    QString description;
    bool isDefault = false;
};

// Split one line of `nmcli -t` output. Terse mode separates fields with ':'
// and escapes literal colons and backslashes with a backslash.
QStringList splitTerse(const QString &line)
{
    QStringList fields;
    QString current;
    for (int i = 0; i < line.size(); ++i) {
        const QChar ch = line.at(i);
        if (ch == QLatin1Char('\\') && i + 1 < line.size()) {
            current.append(line.at(++i));
        } else if (ch == QLatin1Char(':')) {
            fields.append(current);
            current.clear();
        } else {
            current.append(ch);
        }
    }
    fields.append(current);
    return fields;
}

QString cleanField(QString value)
{
    value = value.trimmed();
    if (value == QLatin1String("--"))
        return QString();
    return value;
}

// Build the nmcli argument list for one network action. Shared by the
// asynchronous QML path and the synchronous --network-action CLI path.
bool nmcliArguments(const QString &action, const QString &arg1, const QString &arg2,
                    QStringList *args, QString *error)
{
    if (action == QLatin1String("scan")) {
        *args = {QStringLiteral("-t"), QStringLiteral("-f"),
                 QStringLiteral("IN-USE,SSID,SIGNAL,SECURITY"), QStringLiteral("device"),
                 QStringLiteral("wifi"), QStringLiteral("list"), QStringLiteral("--rescan"),
                 QStringLiteral("yes")};
        return true;
    }
    if (action == QLatin1String("join")) {
        if (arg1.trimmed().isEmpty()) {
            *error = QStringLiteral("Select a Wi-Fi network first.");
            return false;
        }
        *args = {QStringLiteral("-w"), QStringLiteral("25"), QStringLiteral("device"),
                 QStringLiteral("wifi"), QStringLiteral("connect"), arg1};
        if (!arg2.isEmpty())
            *args << QStringLiteral("password") << arg2;
        return true;
    }
    if (action == QLatin1String("disconnect")) {
        if (arg1.isEmpty()) {
            *error = QStringLiteral("No device selected.");
            return false;
        }
        *args = {QStringLiteral("-w"), QStringLiteral("15"), QStringLiteral("device"),
                 QStringLiteral("disconnect"), arg1};
        return true;
    }
    if (action == QLatin1String("connect")) {
        if (arg1.isEmpty()) {
            *error = QStringLiteral("No device selected.");
            return false;
        }
        *args = {QStringLiteral("-w"), QStringLiteral("25"), QStringLiteral("device"),
                 QStringLiteral("connect"), arg1};
        return true;
    }
    if (action == QLatin1String("wifi-on")) {
        *args = {QStringLiteral("radio"), QStringLiteral("wifi"), QStringLiteral("on")};
        return true;
    }
    if (action == QLatin1String("wifi-off")) {
        *args = {QStringLiteral("radio"), QStringLiteral("wifi"), QStringLiteral("off")};
        return true;
    }
    *error = QStringLiteral("Unknown network action.");
    return false;
}

QString networkSuccessMessage(const QString &action, const QString &arg1)
{
    if (action == QLatin1String("scan"))
        return QStringLiteral("Wi-Fi scan complete.");
    if (action == QLatin1String("join"))
        return QStringLiteral("Joined Wi-Fi network \"%1\".").arg(arg1);
    if (action == QLatin1String("disconnect"))
        return QStringLiteral("Disconnected %1.").arg(arg1);
    if (action == QLatin1String("connect"))
        return QStringLiteral("Connected %1.").arg(arg1);
    if (action == QLatin1String("wifi-on"))
        return QStringLiteral("Wi-Fi radio turned on.");
    if (action == QLatin1String("wifi-off"))
        return QStringLiteral("Wi-Fi radio turned off.");
    return QStringLiteral("Done.");
}

// List output devices from one `pw-dump` snapshot. Each Audio/Sink node has
// an id, a node.name, and a node.description; the default flag comes from a
// comparison with the node.name of @DEFAULT_AUDIO_SINK@.
QList<AudioOutput> outputsFromPwDump(const QString &defaultSink)
{
    QList<AudioOutput> list;
    const ToolOutput dump = runTool(
        QStringLiteral("pw-dump"), {}, 6000,
        QStringLiteral("pw-dump is not installed or cannot start."),
        QStringLiteral("PipeWire did not answer in time."));
    if (!dump.ok)
        return list;
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(dump.out.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isArray())
        return list;
    const QJsonArray objects = doc.array();
    for (const QJsonValue &value : objects) {
        const QJsonObject object = value.toObject();
        if (!object.value(QStringLiteral("type")).toString().endsWith(QLatin1String("Node")))
            continue;
        const QJsonObject props =
            object.value(QStringLiteral("info")).toObject().value(QStringLiteral("props")).toObject();
        if (props.value(QStringLiteral("media.class")).toString() != QLatin1String("Audio/Sink"))
            continue;
        const QString name = props.value(QStringLiteral("node.name")).toString();
        if (name.isEmpty())
            continue;
        AudioOutput out;
        out.id = object.value(QStringLiteral("id")).toInt();
        out.name = name;
        out.description = props.value(QStringLiteral("node.description")).toString();
        if (out.description.isEmpty())
            out.description = name;
        out.isDefault = !defaultSink.isEmpty() && name == defaultSink;
        list.append(out);
    }
    return list;
}

// Fallback output list parsed from the Sinks section of `wpctl status`
// (lines like "  *   45. Built-in Audio Analog Stereo   [vol: 0.40]").
QList<AudioOutput> outputsFromWpctlStatus()
{
    QList<AudioOutput> list;
    const ToolOutput status = runWpctl({QStringLiteral("status")}, 5000);
    if (!status.ok)
        return list;
    static const QRegularExpression sinkRe(QStringLiteral(
        "^[^0-9*]*(\\*)?\\s*(\\d+)\\.\\s+(.+?)(?:\\s+\\[vol:[^\\]]*\\])?\\s*$"));
    bool inSinks = false;
    const QStringList lines = status.out.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        if (line.contains(QLatin1String("Sinks:"))) {
            inSinks = true;
            continue;
        }
        if (!inSinks)
            continue;
        if (line.contains(QLatin1String("Sources:")) || line.contains(QLatin1String("Streams:"))
            || line.contains(QLatin1String("Video")) || line.contains(QStringLiteral("├─"))
            || line.contains(QStringLiteral("└─")))
            break;
        const QRegularExpressionMatch match = sinkRe.match(line);
        if (!match.hasMatch())
            continue;
        AudioOutput out;
        out.id = match.captured(2).toInt();
        out.description = match.captured(3).trimmed();
        out.isDefault = match.captured(1) == QLatin1String("*");
        if (!out.description.isEmpty())
            list.append(out);
    }
    return list;
}

// Build the output-device array for the Audio pane. Devices are sorted by
// description (then node name) so rows keep their place when the default
// changes. Falls back to the wpctl status parse when pw-dump is unavailable.
QJsonArray audioOutputList(const QString &defaultSink)
{
    QList<AudioOutput> list = outputsFromPwDump(defaultSink);
    if (list.isEmpty())
        list = outputsFromWpctlStatus();
    std::sort(list.begin(), list.end(), [](const AudioOutput &a, const AudioOutput &b) {
        const int byDescription =
            QString::compare(a.description, b.description, Qt::CaseInsensitive);
        if (byDescription != 0)
            return byDescription < 0;
        return QString::compare(a.name, b.name) < 0;
    });
    QJsonArray array;
    for (const AudioOutput &out : list) {
        QJsonObject item;
        item.insert(QStringLiteral("id"), out.id);
        item.insert(QStringLiteral("name"), out.name);
        item.insert(QStringLiteral("description"), out.description);
        item.insert(QStringLiteral("is_default"), out.isDefault);
        array.append(item);
    }
    return array;
}

// Build the wpctl argument list for one Audio pane action. Volume and mute
// actions target @DEFAULT_AUDIO_SINK@ so they follow the default output
// device; set-default takes a sink id from the output list.
bool wpctlArguments(const QString &action, const QString &arg, QStringList *args, QString *error)
{
    if (action == QLatin1String("set-default")) {
        const QString id = arg.trimmed();
        bool numeric = !id.isEmpty();
        for (const QChar ch : id) {
            if (!ch.isDigit()) {
                numeric = false;
                break;
            }
        }
        if (!numeric) {
            *error = QStringLiteral("Select an output device first.");
            return false;
        }
        *args = {QStringLiteral("set-default"), id};
        return true;
    }
    if (action == QLatin1String("volume-up")) {
        *args = {QStringLiteral("set-volume"), QStringLiteral("@DEFAULT_AUDIO_SINK@"),
                 QStringLiteral("5%+")};
        return true;
    }
    if (action == QLatin1String("volume-down")) {
        *args = {QStringLiteral("set-volume"), QStringLiteral("@DEFAULT_AUDIO_SINK@"),
                 QStringLiteral("5%-")};
        return true;
    }
    if (action == QLatin1String("toggle-mute")) {
        *args = {QStringLiteral("set-mute"), QStringLiteral("@DEFAULT_AUDIO_SINK@"),
                 QStringLiteral("toggle")};
        return true;
    }
    *error = QStringLiteral("Unknown audio action.");
    return false;
}

QString audioSuccessMessage(const QString &action)
{
    if (action == QLatin1String("volume-up"))
        return QStringLiteral("Volume raised by 5%.");
    if (action == QLatin1String("volume-down"))
        return QStringLiteral("Volume lowered by 5%.");
    if (action == QLatin1String("toggle-mute"))
        return QStringLiteral("Output mute toggled.");
    if (action == QLatin1String("set-default"))
        return QStringLiteral("Default output changed.");
    return QStringLiteral("Done.");
}

} // namespace

class YeeSettingsBackend final : public QObject {
    Q_OBJECT
public:
    explicit YeeSettingsBackend(QObject *parent = nullptr) : QObject(parent) {}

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

    // Snapshot of NetworkManager state for the Network pane. Uses only
    // non-interactive, non-rescanning nmcli calls so it returns quickly.
    Q_INVOKABLE QString networkJson()
    {
        QJsonObject obj;
        QJsonArray devices;
        QJsonArray wifi;
        obj.insert(QStringLiteral("running"), false);
        obj.insert(QStringLiteral("state"), QStringLiteral("unavailable"));
        obj.insert(QStringLiteral("connectivity"), QStringLiteral("unknown"));
        obj.insert(QStringLiteral("nm_version"), QString());
        obj.insert(QStringLiteral("wifi_radio"), false);
        obj.insert(QStringLiteral("has_wifi"), false);
        obj.insert(QStringLiteral("devices"), devices);
        obj.insert(QStringLiteral("wifi"), wifi);

        const ToolOutput state = runNmcli(
            {QStringLiteral("-t"), QStringLiteral("-f"), QStringLiteral("STATE"),
             QStringLiteral("general")}, 5000);
        if (!state.ok) {
            obj.insert(QStringLiteral("error"),
                       state.err.isEmpty() ? QStringLiteral("NetworkManager is not available.")
                                           : state.err);
            return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
        }
        obj.insert(QStringLiteral("running"), true);
        obj.insert(QStringLiteral("state"), state.out.trimmed());

        const ToolOutput connectivity = runNmcli(
            {QStringLiteral("-t"), QStringLiteral("-f"), QStringLiteral("CONNECTIVITY"),
             QStringLiteral("general")}, 5000);
        if (connectivity.ok && !connectivity.out.trimmed().isEmpty())
            obj.insert(QStringLiteral("connectivity"), connectivity.out.trimmed());

        const ToolOutput version = runNmcli({QStringLiteral("--version")}, 5000);
        if (version.ok) {
            const QStringList parts = version.out.trimmed().split(QLatin1Char(' '),
                                                                  Qt::SkipEmptyParts);
            if (!parts.isEmpty())
                obj.insert(QStringLiteral("nm_version"), parts.constLast());
        }

        const ToolOutput radio = runNmcli({QStringLiteral("radio"), QStringLiteral("wifi")}, 5000);
        if (radio.ok)
            obj.insert(QStringLiteral("wifi_radio"),
                       radio.out.trimmed() == QLatin1String("enabled"));

        bool hasWifi = false;
        const ToolOutput devOut = runNmcli(
            {QStringLiteral("-t"), QStringLiteral("-f"),
             QStringLiteral("DEVICE,TYPE,STATE,CONNECTION"), QStringLiteral("device"),
             QStringLiteral("status")}, 6000);
        if (devOut.ok) {
            const QStringList lines = devOut.out.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
            for (const QString &line : lines) {
                const QStringList fields = splitTerse(line);
                if (fields.size() < 3)
                    continue;
                const QString device = cleanField(fields.at(0));
                const QString type = cleanField(fields.at(1));
                if (device.isEmpty())
                    continue;
                const QString devState = cleanField(fields.at(2));
                const QString connection = fields.size() > 3 ? cleanField(fields.at(3)) : QString();
                // Only managed Ethernet and Wi-Fi devices belong in the pane:
                // skip loopback, unmanaged interfaces (for example an access
                // point on a second radio), Wi-Fi P2P companions, and other
                // virtual devices.
                if (devState == QLatin1String("unmanaged"))
                    continue;
                if (type != QLatin1String("ethernet") && type != QLatin1String("wifi"))
                    continue;
                if (type == QLatin1String("wifi"))
                    hasWifi = true;

                QJsonObject dev;
                dev.insert(QStringLiteral("device"), device);
                dev.insert(QStringLiteral("type"), type);
                dev.insert(QStringLiteral("state"), devState);
                dev.insert(QStringLiteral("connection"), connection);
                dev.insert(QStringLiteral("managed"), devState != QLatin1String("unmanaged"));

                QJsonArray ip4;
                const ToolOutput addrOut = runNmcli(
                    {QStringLiteral("-t"), QStringLiteral("-f"), QStringLiteral("IP4.ADDRESS"),
                     QStringLiteral("device"), QStringLiteral("show"), device}, 5000);
                if (addrOut.ok) {
                    const QStringList addrLines = addrOut.out.split(QLatin1Char('\n'),
                                                                     Qt::SkipEmptyParts);
                    for (const QString &addrLine : addrLines) {
                        const QStringList kv = splitTerse(addrLine);
                        const QString value = kv.size() > 1 ? cleanField(kv.at(1))
                                                            : cleanField(kv.at(0));
                        if (!value.isEmpty())
                            ip4.append(value);
                    }
                }
                dev.insert(QStringLiteral("ip4"), ip4);

                QString mac;
                const ToolOutput macOut = runNmcli(
                    {QStringLiteral("-t"), QStringLiteral("-f"), QStringLiteral("GENERAL.HWADDR"),
                     QStringLiteral("device"), QStringLiteral("show"), device}, 5000);
                if (macOut.ok) {
                    const QStringList macLines = macOut.out.split(QLatin1Char('\n'),
                                                                   Qt::SkipEmptyParts);
                    for (const QString &macLine : macLines) {
                        // `device show` does not escape colons in the value even
                        // in terse mode, so keep everything after the first ':'.
                        const int sep = macLine.indexOf(QLatin1Char(':'));
                        if (sep > 0) {
                            mac = macLine.mid(sep + 1).trimmed();
                            mac.replace(QStringLiteral("\\:"), QStringLiteral(":"));
                        }
                    }
                }
                dev.insert(QStringLiteral("mac"), mac);
                devices.append(dev);
            }
        }
        obj.insert(QStringLiteral("has_wifi"), hasWifi);
        obj.insert(QStringLiteral("devices"), devices);

        if (hasWifi) {
            const ToolOutput wifiOut = runNmcli(
                {QStringLiteral("-t"), QStringLiteral("-f"),
                 QStringLiteral("IN-USE,SSID,SIGNAL,SECURITY"), QStringLiteral("device"),
                 QStringLiteral("wifi"), QStringLiteral("list"), QStringLiteral("--rescan"),
                 QStringLiteral("no")}, 8000);
            if (wifiOut.ok) {
                struct Entry {
                    QString ssid;
                    int signal = 0;
                    QString security;
                    bool inUse = false;
                };
                QList<Entry> entries;
                const QStringList lines = wifiOut.out.split(QLatin1Char('\n'),
                                                             Qt::SkipEmptyParts);
                for (const QString &line : lines) {
                    const QStringList fields = splitTerse(line);
                    if (fields.size() < 4)
                        continue;
                    const QString ssid = fields.at(1);
                    if (ssid.isEmpty())
                        continue; // hidden network
                    const int signal = cleanField(fields.at(2)).toInt();
                    const QString security = cleanField(fields.at(3));
                    const bool inUse = cleanField(fields.at(0)) == QLatin1String("*");
                    bool merged = false;
                    for (Entry &e : entries) {
                        if (e.ssid != ssid)
                            continue;
                        if (signal > e.signal) {
                            e.signal = signal;
                            e.security = security;
                        }
                        e.inUse = e.inUse || inUse;
                        merged = true;
                        break;
                    }
                    if (!merged)
                        entries.append({ssid, signal, security, inUse});
                }
                std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
                    if (a.inUse != b.inUse)
                        return a.inUse;
                    return a.signal > b.signal;
                });
                for (const Entry &e : entries) {
                    QJsonObject net;
                    net.insert(QStringLiteral("ssid"), e.ssid);
                    net.insert(QStringLiteral("signal"), e.signal);
                    net.insert(QStringLiteral("security"), e.security);
                    net.insert(QStringLiteral("in_use"), e.inUse);
                    wifi.append(net);
                }
            }
        }
        obj.insert(QStringLiteral("wifi"), wifi);
        return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    }

    // Snapshot of the default audio output and every output device for the
    // Audio pane, read from WirePlumber/PipeWire through wpctl and pw-dump.
    Q_INVOKABLE QString audioJson()
    {
        QJsonObject obj;
        obj.insert(QStringLiteral("available"), false);
        obj.insert(QStringLiteral("volume"), 0);
        obj.insert(QStringLiteral("muted"), false);
        obj.insert(QStringLiteral("sink"), QString());
        obj.insert(QStringLiteral("description"), QString());
        obj.insert(QStringLiteral("outputs"), QJsonArray());

        const ToolOutput vol = runWpctl(
            {QStringLiteral("get-volume"), QStringLiteral("@DEFAULT_AUDIO_SINK@")}, 4000);
        if (!vol.ok) {
            obj.insert(QStringLiteral("error"),
                       vol.err.isEmpty()
                           ? QStringLiteral("No default audio output is available.")
                           : vol.err);
            return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
        }
        // Output looks like "Volume: 0.40" or "Volume: 0.40 [MUTED]".
        static const QRegularExpression volumeRe(
            QStringLiteral("Volume:\\s*([0-9]+(?:\\.[0-9]+)?)"));
        const QRegularExpressionMatch volumeMatch = volumeRe.match(vol.out);
        if (!volumeMatch.hasMatch()) {
            obj.insert(QStringLiteral("error"),
                       QStringLiteral("wpctl did not report an output volume."));
            return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
        }
        const double volume = volumeMatch.captured(1).toDouble();
        obj.insert(QStringLiteral("available"), true);
        obj.insert(QStringLiteral("volume"), qBound(0, qRound(volume * 100.0), 100));
        obj.insert(QStringLiteral("muted"), vol.out.contains(QLatin1String("[MUTED]")));

        // Node properties give a human-readable name for the default sink.
        const ToolOutput info = runWpctl(
            {QStringLiteral("inspect"), QStringLiteral("@DEFAULT_AUDIO_SINK@")}, 4000);
        if (info.ok) {
            static const QRegularExpression nameRe(
                QStringLiteral("node\\.name\\s*=\\s*\"([^\"]*)\""));
            static const QRegularExpression descRe(
                QStringLiteral("node\\.description\\s*=\\s*\"([^\"]*)\""));
            const QRegularExpressionMatch nameMatch = nameRe.match(info.out);
            const QRegularExpressionMatch descMatch = descRe.match(info.out);
            if (nameMatch.hasMatch())
                obj.insert(QStringLiteral("sink"), nameMatch.captured(1));
            if (descMatch.hasMatch())
                obj.insert(QStringLiteral("description"), descMatch.captured(1));
        }
        obj.insert(QStringLiteral("outputs"), audioOutputList(obj.value(QStringLiteral("sink")).toString()));
        return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    }

    // Runs one NetworkManager action asynchronously (scan, join, connect,
    // disconnect, wifi-on, wifi-off) and emits networkFinished when done.
    Q_INVOKABLE void networkAction(const QString &action, const QString &arg1, const QString &arg2)
    {
        if (m_networkProcess) {
            emit networkFinished(false, QStringLiteral("A network task is already running."));
            return;
        }
        QStringList args;
        QString error;
        if (!nmcliArguments(action, arg1, arg2, &args, &error)) {
            emit networkFinished(false, error);
            return;
        }
        auto *proc = new QProcess(this);
        m_networkProcess = proc;
        connect(proc, &QProcess::errorOccurred, this, [this, proc](QProcess::ProcessError err) {
            if (err != QProcess::FailedToStart || m_networkProcess != proc)
                return;
            m_networkProcess = nullptr;
            proc->deleteLater();
            emit networkFinished(false, QStringLiteral("nmcli is not installed or cannot start."));
        });
        connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
                [this, proc, action, arg1](int code, QProcess::ExitStatus status) {
                    if (m_networkProcess != proc)
                        return;
                    m_networkProcess = nullptr;
                    const QString err = QString::fromUtf8(proc->readAllStandardError()).trimmed();
                    proc->deleteLater();
                    const bool ok = status == QProcess::NormalExit && code == 0;
                    const QString message = ok ? networkSuccessMessage(action, arg1)
                                               : (err.isEmpty()
                                                      ? QStringLiteral("NetworkManager command failed.")
                                                      : err);
                    emit networkFinished(ok, message);
                });
        proc->start(QStringLiteral("nmcli"), args);
    }

    // Synchronous variant used by `yee-settings --network-action ...`.
    bool networkActionSync(const QString &action, const QString &arg1, const QString &arg2,
                           QString *message)
    {
        QStringList args;
        QString error;
        if (!nmcliArguments(action, arg1, arg2, &args, &error)) {
            *message = error;
            return false;
        }
        const ToolOutput result = runNmcli(args, 30000);
        if (result.ok) {
            *message = networkSuccessMessage(action, arg1);
            return true;
        }
        *message = result.err.isEmpty() ? QStringLiteral("NetworkManager command failed.")
                                        : result.err;
        return false;
    }

    // Runs one WirePlumber action asynchronously (volume-up, volume-down,
    // toggle-mute, set-default) and emits audioFinished when done.
    Q_INVOKABLE void audioAction(const QString &action, const QString &arg)
    {
        if (m_audioProcess) {
            emit audioFinished(false, QStringLiteral("An audio task is already running."));
            return;
        }
        QStringList args;
        QString error;
        if (!wpctlArguments(action, arg, &args, &error)) {
            emit audioFinished(false, error);
            return;
        }
        auto *proc = new QProcess(this);
        m_audioProcess = proc;
        connect(proc, &QProcess::errorOccurred, this, [this, proc](QProcess::ProcessError err) {
            if (err != QProcess::FailedToStart || m_audioProcess != proc)
                return;
            m_audioProcess = nullptr;
            proc->deleteLater();
            emit audioFinished(false, QStringLiteral("wpctl is not installed or cannot start."));
        });
        connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
                [this, proc, action](int code, QProcess::ExitStatus status) {
                    if (m_audioProcess != proc)
                        return;
                    m_audioProcess = nullptr;
                    const QString err = QString::fromUtf8(proc->readAllStandardError()).trimmed();
                    proc->deleteLater();
                    const bool ok = status == QProcess::NormalExit && code == 0;
                    const QString message = ok ? audioSuccessMessage(action)
                                               : (err.isEmpty()
                                                      ? QStringLiteral("WirePlumber command failed.")
                                                      : err);
                    emit audioFinished(ok, message);
                });
        proc->start(QStringLiteral("wpctl"), args);
    }

    // Synchronous variant used by `yee-settings --audio-action ...`.
    bool audioActionSync(const QString &action, const QString &arg, QString *message)
    {
        QStringList args;
        QString error;
        if (!wpctlArguments(action, arg, &args, &error)) {
            *message = error;
            return false;
        }
        const ToolOutput result = runWpctl(args, 8000);
        if (result.ok) {
            *message = audioSuccessMessage(action);
            return true;
        }
        *message = result.err.isEmpty() ? QStringLiteral("WirePlumber command failed.")
                                        : result.err;
        return false;
    }

signals:
    void networkFinished(bool ok, const QString &message);
    void audioFinished(bool ok, const QString &message);

private:
    static bool processRunning(const QString &name)
    {
        QProcess proc;
        proc.start(QStringLiteral("pgrep"), {QStringLiteral("-x"), name});
        return proc.waitForFinished(1500) && proc.exitStatus() == QProcess::NormalExit
            && proc.exitCode() == 0;
    }

    QProcess *m_networkProcess = nullptr;
    QProcess *m_audioProcess = nullptr;
};

// Headless CLI for the boot test and scripts:
//   yee-settings --network-json
//   yee-settings --network-action <scan|join|connect|disconnect|wifi-on|wifi-off> [arg1] [arg2]
//   yee-settings --audio-json
//   yee-settings --audio-action <volume-up|volume-down|toggle-mute|set-default> [arg]
static int runCli(int argc, char **argv)
{
    const QString mode = QString::fromLocal8Bit(argv[1]);
    if (mode != QLatin1String("--network-json") && mode != QLatin1String("--network-action")
        && mode != QLatin1String("--audio-json") && mode != QLatin1String("--audio-action"))
        return -1;
    QCoreApplication app(argc, argv);
    YeeSettingsBackend backend;
    if (mode == QLatin1String("--network-json")) {
        const QByteArray out = backend.networkJson().toUtf8();
        fwrite(out.constData(), 1, size_t(out.size()), stdout);
        fputc('\n', stdout);
        return 0;
    }
    if (mode == QLatin1String("--audio-json")) {
        const QByteArray out = backend.audioJson().toUtf8();
        fwrite(out.constData(), 1, size_t(out.size()), stdout);
        fputc('\n', stdout);
        return 0;
    }
    if (mode == QLatin1String("--audio-action")) {
        if (argc < 3) {
            fprintf(stderr, "usage: yee-settings --audio-action <volume-up|volume-down|toggle-mute|set-default> [arg]\n");
            return 64;
        }
        const QString action = QString::fromLocal8Bit(argv[2]);
        const QString arg = argc > 3 ? QString::fromLocal8Bit(argv[3]) : QString();
        QString message;
        const bool ok = backend.audioActionSync(action, arg, &message);
        fprintf(stdout, "%s\n", message.toUtf8().constData());
        return ok ? 0 : 1;
    }
    if (argc < 3) {
        fprintf(stderr, "usage: yee-settings --network-action <scan|join|connect|disconnect|wifi-on|wifi-off> [arg1] [arg2]\n");
        return 64;
    }
    const QString action = QString::fromLocal8Bit(argv[2]);
    const QString arg1 = argc > 3 ? QString::fromLocal8Bit(argv[3]) : QString();
    const QString arg2 = argc > 4 ? QString::fromLocal8Bit(argv[4]) : QString();
    QString message;
    const bool ok = backend.networkActionSync(action, arg1, arg2, &message);
    fprintf(stdout, "%s\n", message.toUtf8().constData());
    return ok ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc > 1) {
        const int rc = runCli(argc, argv);
        if (rc >= 0)
            return rc;
    }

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
