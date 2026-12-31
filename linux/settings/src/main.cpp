// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// Xyldara Control 0.7.0: unified system settings window. It reads the
// xyldara-hwd hardware report, runtime facts, NetworkManager state, and the
// PipeWire/WirePlumber audio state and shows them in QML panes (System,
// Hardware, Network, Audio, Display). The Network pane can scan Wi-Fi, join a
// network, and disconnect or reconnect devices through nmcli (NetworkManager);
// the Audio pane lists the output devices, the input source, and playback
// streams, and changes the default output, output/input volume and mute, and
// per-application volume and mute through wpctl / pw-dump. The System pane
// sets the computer name with hostnamectl and the time zone and language with
// timedatectl / localectl; the Display pane writes top-bar clock options to
// /etc/xyldara/display.conf for the Xyldara shell and reads and changes the
// labwc output mode and scale with wlr-randr. When the app runs as a normal
// user (not root), the personal settings (top-bar clock, keyboard layout,
// network proxy) are saved under $XDG_CONFIG_HOME/xyldara (default
// ~/.config/xyldara) and apply to that user only; system-wide changes
// (computer name, time zone, language) need the root account. Results are
// reported back to QML.
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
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

#include <unistd.h>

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

struct AudioStream {
    int id = 0;
    QString name;
    QString app;
};

struct PwSnapshot {
    bool ok = false;
    QList<AudioOutput> outputs;
    QList<AudioStream> streams;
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

// List output devices and playback streams from one `pw-dump` snapshot. Each
// Audio/Sink node has an id, a node.name, and a node.description; the default
// flag comes from a comparison with the node.name of @DEFAULT_AUDIO_SINK@.
// Each Stream/Output/Audio node is an application playing audio.
PwSnapshot pwSnapshot(const QString &defaultSink)
{
    PwSnapshot snap;
    const ToolOutput dump = runTool(
        QStringLiteral("pw-dump"), {}, 6000,
        QStringLiteral("pw-dump is not installed or cannot start."),
        QStringLiteral("PipeWire did not answer in time."));
    if (!dump.ok)
        return snap;
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(dump.out.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isArray())
        return snap;
    snap.ok = true;
    const QJsonArray objects = doc.array();
    for (const QJsonValue &value : objects) {
        const QJsonObject object = value.toObject();
        if (!object.value(QStringLiteral("type")).toString().endsWith(QLatin1String("Node")))
            continue;
        const QJsonObject props =
            object.value(QStringLiteral("info")).toObject().value(QStringLiteral("props")).toObject();
        const QString mediaClass = props.value(QStringLiteral("media.class")).toString();
        if (mediaClass == QLatin1String("Audio/Sink")) {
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
            snap.outputs.append(out);
        } else if (mediaClass == QLatin1String("Stream/Output/Audio")) {
            AudioStream stream;
            stream.id = object.value(QStringLiteral("id")).toInt();
            stream.name = props.value(QStringLiteral("node.name")).toString();
            stream.app = props.value(QStringLiteral("application.name")).toString();
            if (stream.app.isEmpty())
                stream.app = props.value(QStringLiteral("node.description")).toString();
            if (stream.app.isEmpty())
                stream.app = stream.name;
            if (stream.app.isEmpty())
                stream.app = QStringLiteral("Application %1").arg(stream.id);
            snap.streams.append(stream);
        }
    }
    return snap;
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

// Volume and mute of one wpctl target ("Volume: 0.40" or "Volume: 0.40
// [MUTED]"). Used for the default input source and playback streams.
struct VolumeState {
    bool ok = false;
    int volume = 0;
    bool muted = false;
};

VolumeState readVolume(const QString &target, int timeoutMs)
{
    VolumeState state;
    const ToolOutput vol = runWpctl({QStringLiteral("get-volume"), target}, timeoutMs);
    if (!vol.ok)
        return state;
    static const QRegularExpression volumeRe(
        QStringLiteral("Volume:\\s*([0-9]+(?:\\.[0-9]+)?)"));
    const QRegularExpressionMatch match = volumeRe.match(vol.out);
    if (!match.hasMatch())
        return state;
    state.ok = true;
    state.volume = qBound(0, qRound(match.captured(1).toDouble() * 100.0), 100);
    state.muted = vol.out.contains(QLatin1String("[MUTED]"));
    return state;
}

// Build the output-device array for the Audio pane. Devices are sorted by
// description (then node name) so rows keep their place when the default
// changes.
QJsonArray audioOutputArray(QList<AudioOutput> list)
{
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

// Build the playback-stream array for the Audio pane mixer. Each stream is
// one application playing audio; volume and mute come from wpctl on the
// stream node id.
QJsonArray audioStreamArray(QList<AudioStream> list)
{
    std::sort(list.begin(), list.end(), [](const AudioStream &a, const AudioStream &b) {
        const int byApp = QString::compare(a.app, b.app, Qt::CaseInsensitive);
        if (byApp != 0)
            return byApp < 0;
        return a.id < b.id;
    });
    QJsonArray array;
    for (const AudioStream &stream : list) {
        QJsonObject item;
        item.insert(QStringLiteral("id"), stream.id);
        item.insert(QStringLiteral("name"), stream.name);
        item.insert(QStringLiteral("app"), stream.app);
        const VolumeState state = readVolume(QString::number(stream.id), 2500);
        item.insert(QStringLiteral("volume"), state.ok ? state.volume : 0);
        item.insert(QStringLiteral("muted"), state.ok && state.muted);
        array.append(item);
    }
    return array;
}

// Build the wpctl argument list for one Audio pane action. Output volume and
// mute target @DEFAULT_AUDIO_SINK@, input volume and mute target
// @DEFAULT_AUDIO_SOURCE@, set-default takes a sink id from the output list,
// and the stream actions take a playback-stream id from the mixer.
bool wpctlArguments(const QString &action, const QString &arg, QStringList *args, QString *error)
{
    auto numericId = [](const QString &value) {
        if (value.isEmpty())
            return false;
        for (const QChar ch : value) {
            if (!ch.isDigit())
                return false;
        }
        return true;
    };
    if (action == QLatin1String("set-default")) {
        const QString id = arg.trimmed();
        if (!numericId(id)) {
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
    if (action == QLatin1String("input-volume-up")) {
        *args = {QStringLiteral("set-volume"), QStringLiteral("@DEFAULT_AUDIO_SOURCE@"),
                 QStringLiteral("5%+")};
        return true;
    }
    if (action == QLatin1String("input-volume-down")) {
        *args = {QStringLiteral("set-volume"), QStringLiteral("@DEFAULT_AUDIO_SOURCE@"),
                 QStringLiteral("5%-")};
        return true;
    }
    if (action == QLatin1String("toggle-input-mute")) {
        *args = {QStringLiteral("set-mute"), QStringLiteral("@DEFAULT_AUDIO_SOURCE@"),
                 QStringLiteral("toggle")};
        return true;
    }
    if (action == QLatin1String("stream-volume-up") || action == QLatin1String("stream-volume-down")
        || action == QLatin1String("toggle-stream-mute")) {
        const QString id = arg.trimmed();
        if (!numericId(id)) {
            *error = QStringLiteral("Select an application first.");
            return false;
        }
        if (action == QLatin1String("stream-volume-up"))
            *args = {QStringLiteral("set-volume"), id, QStringLiteral("5%+")};
        else if (action == QLatin1String("stream-volume-down"))
            *args = {QStringLiteral("set-volume"), id, QStringLiteral("5%-")};
        else
            *args = {QStringLiteral("set-mute"), id, QStringLiteral("toggle")};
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
    if (action == QLatin1String("input-volume-up") || action == QLatin1String("input-volume-down"))
        return QStringLiteral("Input volume changed.");
    if (action == QLatin1String("toggle-input-mute"))
        return QStringLiteral("Input mute toggled.");
    if (action == QLatin1String("stream-volume-up") || action == QLatin1String("stream-volume-down"))
        return QStringLiteral("Application volume changed.");
    if (action == QLatin1String("toggle-stream-mute"))
        return QStringLiteral("Application mute toggled.");
    return QStringLiteral("Done.");
}

// Computer-name validation for the System pane: 1-63 letters, digits, or '-'.
bool validHostname(const QString &raw, QString *name, QString *error)
{
    const QString trimmed = raw.trimmed();
    bool valid = !trimmed.isEmpty() && trimmed.size() <= 63;
    for (int i = 0; valid && i < trimmed.size(); ++i) {
        const QChar ch = trimmed.at(i);
        const bool letter = (ch >= QLatin1Char('a') && ch <= QLatin1Char('z'))
            || (ch >= QLatin1Char('A') && ch <= QLatin1Char('Z'));
        const bool digit = ch >= QLatin1Char('0') && ch <= QLatin1Char('9');
        if (!letter && !digit && ch != QLatin1Char('-'))
            valid = false;
    }
    if (valid && (trimmed.startsWith(QLatin1Char('-')) || trimmed.endsWith(QLatin1Char('-'))))
        valid = false;
    if (!valid) {
        *error = QStringLiteral("Type a valid computer name (letters, digits, '-').");
        return false;
    }
    *name = trimmed;
    return true;
}

// Regional settings for the System pane: a short list of time zones and
// locales. timedatectl/localectl make the change; if the systemd D-Bus
// services do not answer, the same files they write (/etc/localtime and the
// LANG line of /etc/locale.conf) are written directly.
const QStringList &timezoneIds()
{
    static const QStringList ids = {
        QStringLiteral("UTC"), QStringLiteral("Europe/Berlin"),
        QStringLiteral("America/New_York"), QStringLiteral("America/Chicago"),
        QStringLiteral("Asia/Tokyo")};
    return ids;
}

const QStringList &localeIds()
{
    static const QStringList ids = {
        QStringLiteral("C.UTF-8"), QStringLiteral("en_US.UTF-8"),
        QStringLiteral("de_DE.UTF-8")};
    return ids;
}

QString localeLabel(const QString &id)
{
    if (id == QLatin1String("C.UTF-8"))
        return QStringLiteral("C.UTF-8 (default)");
    if (id == QLatin1String("en_US.UTF-8"))
        return QStringLiteral("English (US)");
    if (id == QLatin1String("de_DE.UTF-8"))
        return QStringLiteral("Deutsch");
    return id;
}

QString readTimezone()
{
    const QFileInfo link(QStringLiteral("/etc/localtime"));
    if (link.isSymLink()) {
        const QString target = link.symLinkTarget();
        const int idx = target.indexOf(QLatin1String("zoneinfo/"));
        if (idx >= 0) {
            const QString zone = target.mid(idx + 9);
            if (!zone.isEmpty())
                return zone;
        }
    }
    QFile file(QStringLiteral("/etc/timezone"));
    if (file.open(QIODevice::ReadOnly)) {
        const QString zone = QString::fromUtf8(file.readAll()).trimmed();
        if (!zone.isEmpty())
            return zone;
    }
    const ToolOutput out = runTool(
        QStringLiteral("timedatectl"),
        {QStringLiteral("show"), QStringLiteral("-p"), QStringLiteral("Timezone"),
         QStringLiteral("--value")}, 4000, QString(), QString());
    if (out.ok) {
        const QString zone = out.out.trimmed();
        // A live image without /etc/localtime reports Etc/UTC; the pane
        // lists UTC as the default zone.
        if (zone == QLatin1String("Etc/UTC") || zone == QLatin1String("Etc/GMT"))
            return QStringLiteral("UTC");
        if (!zone.isEmpty() && zone != QLatin1String("n/a"))
            return zone;
    }
    return QStringLiteral("UTC");
}

QString readLocale()
{
    QFile file(QStringLiteral("/etc/locale.conf"));
    if (file.open(QIODevice::ReadOnly)) {
        const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
        for (const QString &raw : lines) {
            const QString line = raw.trimmed();
            if (line.startsWith(QLatin1String("LANG="))) {
                QString value = line.mid(5).trimmed();
                if (value.size() >= 2 && value.startsWith(QLatin1Char('"'))
                    && value.endsWith(QLatin1Char('"')))
                    value = value.mid(1, value.size() - 2);
                if (!value.isEmpty())
                    return value;
            }
        }
    }
    return QStringLiteral("C.UTF-8");
}

// Fallback writer for /etc/locale.conf: keeps every line except LANG.
bool writeLocaleConf(const QString &locale)
{
    QStringList kept;
    QFile file(QStringLiteral("/etc/locale.conf"));
    if (file.open(QIODevice::ReadOnly)) {
        const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
        for (const QString &raw : lines) {
            const QString line = raw.trimmed();
            if (line.isEmpty() || line.startsWith(QLatin1String("LANG=")))
                continue;
            kept.append(line);
        }
        file.close();
    }
    kept.prepend(QStringLiteral("LANG=%1").arg(locale));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        return false;
    const QByteArray data = (kept.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8();
    const bool ok = file.write(data) == data.size();
    file.close();
    return ok;
}

bool requireRoot(QString *message);

bool setTimezone(const QString &raw, QString *message)
{
    if (!requireRoot(message))
        return false;
    const QString zone = raw.trimmed();
    static const QRegularExpression zoneRe(
        QStringLiteral("^[A-Za-z0-9_+\\-]+(/[A-Za-z0-9_+\\-]+)*$"));
    if (!timezoneIds().contains(zone) || !zoneRe.match(zone).hasMatch()
        || !QFileInfo::exists(QStringLiteral("/usr/share/zoneinfo/") + zone)) {
        *message = QStringLiteral("Unknown time zone. Pick one of the listed zones.");
        return false;
    }
    const ToolOutput result = runTool(
        QStringLiteral("timedatectl"), {QStringLiteral("set-timezone"), zone}, 8000,
        QStringLiteral("timedatectl is not installed or cannot start."),
        QStringLiteral("timedated did not answer in time."));
    if (result.ok) {
        *message = QStringLiteral("Time zone changed to %1.").arg(zone);
        return true;
    }
    // Fallback without systemd-timedated: point /etc/localtime at the zone
    // file (glibc and timedatectl both read that link).
    const QString source = QStringLiteral("/usr/share/zoneinfo/") + zone;
    QFile::remove(QStringLiteral("/etc/localtime"));
    if (!QFile::link(source, QStringLiteral("/etc/localtime"))) {
        *message = result.err.isEmpty() ? QStringLiteral("Could not change the time zone.")
                                        : result.err;
        return false;
    }
    QFile tz(QStringLiteral("/etc/timezone"));
    if (tz.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        tz.write((zone + QLatin1Char('\n')).toUtf8());
        tz.close();
    }
    *message = QStringLiteral("Time zone changed to %1.").arg(zone);
    return true;
}

bool setLocale(const QString &raw, QString *message)
{
    if (!requireRoot(message))
        return false;
    const QString locale = raw.trimmed();
    if (!localeIds().contains(locale)) {
        *message = QStringLiteral("Unknown language. Pick one of the listed languages.");
        return false;
    }
    const ToolOutput result = runTool(
        QStringLiteral("localectl"),
        {QStringLiteral("set-locale"), QStringLiteral("LANG=") + locale}, 8000,
        QStringLiteral("localectl is not installed or cannot start."),
        QStringLiteral("localed did not answer in time."));
    bool ok = result.ok;
    if (!ok)
        ok = writeLocaleConf(locale);
    if (!ok) {
        *message = result.err.isEmpty() ? QStringLiteral("Could not change the language.")
                                        : result.err;
        return false;
    }
    *message = QStringLiteral("Language set to %1. It applies to new sessions.")
                   .arg(localeLabel(locale));
    return true;
}

// Per-user settings (multi-user login): when Xyldara Control runs as a normal
// user, personal settings are saved under $XDG_CONFIG_HOME/xyldara (default
// ~/.config/xyldara) and override the system defaults under /etc for that user
// only. root keeps writing the system-wide files under /etc.
bool isRootUser()
{
    return geteuid() == 0;
}

bool requireRoot(QString *message)
{
    if (isRootUser())
        return true;
    *message = QStringLiteral("System-wide changes need the root account.");
    return false;
}

QString userConfigBase()
{
    QString base = qEnvironmentVariable("XDG_CONFIG_HOME");
    if (base.isEmpty()) {
        const QString home = qEnvironmentVariable("HOME");
        base = (home.isEmpty() ? QDir::homePath() : home) + QStringLiteral("/.config");
    }
    return base;
}

QString userConfigDir()
{
    return userConfigBase() + QStringLiteral("/xyldara");
}

// Legacy YeeYeeOS configuration directory: read-only fallback until the
// session migration has copied it to ~/.config/xyldara.
QString legacyUserConfigDir()
{
    return userConfigBase() + QStringLiteral("/yeeyee");
}

QString userKeyboardConfPath()
{
    return userConfigDir() + QStringLiteral("/keyboard.conf");
}

QString readUserKeyboard()
{
    const QStringList files = {userKeyboardConfPath(),
                               legacyUserConfigDir() + QStringLiteral("/keyboard.conf")};
    for (const QString &path : files) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
        for (const QString &raw : lines) {
            const QString line = raw.trimmed();
            if (line.startsWith(QLatin1String("layout="))) {
                const QString value = line.mid(7).trimmed();
                if (!value.isEmpty())
                    return value;
            }
        }
    }
    return QString();
}

bool writeUserKeyboard(const QString &layout)
{
    const QString path = userKeyboardConfPath();
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        return false;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        return false;
    const QByteArray data = QStringLiteral("layout=%1\n").arg(layout).toUtf8();
    const bool ok = file.write(data) == data.size();
    file.close();
    return ok;
}

// Keyboard layout for the System pane: console keymap through localectl
// (/etc/vconsole.conf) and the labwc desktop layout for new sessions
// (/etc/xdg/labwc/environment, XKB_DEFAULT_LAYOUT). A normal user sets a
// per-user desktop layout in ~/.config/xyldara/keyboard.conf (xyldara-session
// passes it to labwc on the next sign-in); the console keymap needs root.
const QStringList &keyboardIds()
{
    static const QStringList ids = {QStringLiteral("us"), QStringLiteral("de")};
    return ids;
}

QString keyboardLabel(const QString &id)
{
    if (id == QLatin1String("de"))
        return QStringLiteral("Deutsch");
    return QStringLiteral("English (US)");
}

QString readKeyboard()
{
    if (!isRootUser()) {
        const QString user = readUserKeyboard();
        if (!user.isEmpty())
            return user;
    }
    QFile file(QStringLiteral("/etc/vconsole.conf"));
    if (file.open(QIODevice::ReadOnly)) {
        const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
        for (const QString &raw : lines) {
            const QString line = raw.trimmed();
            if (line.startsWith(QLatin1String("KEYMAP="))) {
                QString value = line.mid(7).trimmed();
                if (value.size() >= 2 && value.startsWith(QLatin1Char('"'))
                    && value.endsWith(QLatin1Char('"')))
                    value = value.mid(1, value.size() - 2);
                if (!value.isEmpty())
                    return value;
            }
        }
    }
    return QStringLiteral("us");
}

// Fallback writer for /etc/vconsole.conf: keeps every line except KEYMAP.
bool writeVconsoleConf(const QString &layout)
{
    QStringList kept;
    QFile file(QStringLiteral("/etc/vconsole.conf"));
    if (file.open(QIODevice::ReadOnly)) {
        const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
        for (const QString &raw : lines) {
            const QString line = raw.trimmed();
            if (line.isEmpty() || line.startsWith(QLatin1String("KEYMAP=")))
                continue;
            kept.append(line);
        }
        file.close();
    }
    kept.prepend(QStringLiteral("KEYMAP=%1").arg(layout));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        return false;
    const QByteArray data = (kept.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8();
    const bool ok = file.write(data) == data.size();
    file.close();
    return ok;
}

// Writes XKB_DEFAULT_LAYOUT into the labwc environment file (labwc reads
// this file at start, so the desktop layout changes on the next sign-in).
bool writeKeyboardEnv(const QString &layout)
{
    const QString path = QStringLiteral("/etc/xdg/labwc/environment");
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        return false;
    QStringList kept;
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) {
        const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
        for (const QString &raw : lines) {
            const QString line = raw.trimmed();
            if (line.isEmpty() || line.startsWith(QLatin1String("XKB_DEFAULT_LAYOUT=")))
                continue;
            kept.append(line);
        }
        file.close();
    }
    kept.append(QStringLiteral("XKB_DEFAULT_LAYOUT=%1").arg(layout));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        return false;
    const QByteArray data = (kept.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8();
    const bool ok = file.write(data) == data.size();
    file.close();
    return ok;
}

bool setKeyboard(const QString &raw, QString *message)
{
    const QString layout = raw.trimmed();
    if (!keyboardIds().contains(layout)) {
        *message = QStringLiteral("Unknown keyboard layout. Pick one of the listed layouts.");
        return false;
    }
    if (!isRootUser()) {
        if (!writeUserKeyboard(layout)) {
            *message = QStringLiteral("Could not save the keyboard layout for this user.");
            return false;
        }
        *message = QStringLiteral("Keyboard layout set to %1. It applies to new sessions of this user.")
                       .arg(keyboardLabel(layout));
        return true;
    }
    const ToolOutput result = runTool(
        QStringLiteral("localectl"), {QStringLiteral("set-keymap"), layout}, 8000,
        QStringLiteral("localectl is not installed or cannot start."),
        QStringLiteral("localed did not answer in time."));
    bool ok = result.ok;
    if (!ok)
        ok = writeVconsoleConf(layout);
    if (ok)
        ok = writeKeyboardEnv(layout);
    if (!ok) {
        *message = result.err.isEmpty() ? QStringLiteral("Could not change the keyboard layout.")
                                        : result.err;
        return false;
    }
    *message = QStringLiteral("Keyboard layout set to %1. It applies to new sessions.")
                   .arg(keyboardLabel(layout));
    return true;
}

// Network proxy for the System pane: root saves the system proxy in
// /etc/xyldara/proxy.conf and exports it to new login shells through
// /etc/profile.d/xyldara-proxy.sh. A normal user saves a per-user proxy in
// ~/.config/xyldara/proxy.conf; xyldara-session exports it to new sessions of
// that user.
QString proxyConfPath()
{
    if (!isRootUser())
        return userConfigDir() + QStringLiteral("/proxy.conf");
    return QStringLiteral("/etc/xyldara/proxy.conf");
}

QString proxyProfilePath()
{
    return QStringLiteral("/etc/profile.d/xyldara-proxy.sh");
}

bool normalizeProxy(const QString &raw, QString *url, QString *error)
{
    QString s = raw.trimmed();
    if (s.isEmpty()) {
        *error = QStringLiteral("Type a proxy like http://host:port.");
        return false;
    }
    if (!s.contains(QLatin1String("://")))
        s.prepend(QStringLiteral("http://"));
    static const QRegularExpression proxyRe(QStringLiteral(
        "^(https?)://([A-Za-z0-9]([A-Za-z0-9.\\-]*[A-Za-z0-9])?)(?::([0-9]{1,5}))?/?$"));
    const QRegularExpressionMatch m = proxyRe.match(s);
    if (!m.hasMatch()) {
        *error = QStringLiteral("Type a proxy like http://host:port.");
        return false;
    }
    const QString scheme = m.captured(1);
    const QString host = m.captured(2);
    const QString port = m.captured(4);
    if (!port.isEmpty()) {
        const int number = port.toInt();
        if (number < 1 || number > 65535) {
            *error = QStringLiteral("The proxy port must be between 1 and 65535.");
            return false;
        }
    }
    *url = scheme + QStringLiteral("://") + host
        + (port.isEmpty() ? QString() : QStringLiteral(":") + port);
    return true;
}

QString readProxy()
{
    // A normal user's own proxy overrides the system proxy in /etc. The
    // legacy /etc/yeeyee and ~/.config/yeeyee files are read as fallbacks.
    QStringList files;
    if (isRootUser()) {
        files << QStringLiteral("/etc/xyldara/proxy.conf")
              << QStringLiteral("/etc/yeeyee/proxy.conf");
    } else {
        files << proxyConfPath()
              << legacyUserConfigDir() + QStringLiteral("/proxy.conf")
              << QStringLiteral("/etc/xyldara/proxy.conf")
              << QStringLiteral("/etc/yeeyee/proxy.conf");
    }
    for (const QString &path : files) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
        for (const QString &raw : lines) {
            const QString line = raw.trimmed();
            if (line.startsWith(QLatin1String("http_proxy=")))
                return line.mid(11).trimmed();
        }
    }
    return QString();
}

bool setProxy(const QString &raw, QString *message)
{
    QString url;
    QString error;
    if (!normalizeProxy(raw, &url, &error)) {
        *message = error;
        return false;
    }
    const bool root = isRootUser();
    const QString conf = proxyConfPath();
    if (!QDir().mkpath(QFileInfo(conf).absolutePath())) {
        *message = QStringLiteral("Could not save the proxy.");
        return false;
    }
    QFile file(conf);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        *message = QStringLiteral("Could not save the proxy.");
        return false;
    }
    const QByteArray data = QStringLiteral("http_proxy=%1\nhttps_proxy=%1\n").arg(url).toUtf8();
    const bool confOk = file.write(data) == data.size();
    file.close();
    bool scriptOk = true;
    if (root) {
        QFile script(proxyProfilePath());
        scriptOk = script.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text);
        if (scriptOk) {
            const QByteArray body = QStringLiteral(
                "#!/bin/sh\n"
                "# XYLDARA OS system network proxy (Settings > System).\n"
                "export http_proxy='%1'\n"
                "export https_proxy='%1'\n"
                "export HTTP_PROXY='%1'\n"
                "export HTTPS_PROXY='%1'\n"
                "export no_proxy='localhost,127.0.0.1,::1'\n"
                "export NO_PROXY='localhost,127.0.0.1,::1'\n").arg(url).toUtf8();
            scriptOk = script.write(body) == body.size();
            script.close();
            script.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                  | QFileDevice::ReadGroup | QFileDevice::ReadOther);
        }
    }
    if (!confOk || !scriptOk) {
        *message = QStringLiteral("Could not save the proxy.");
        return false;
    }
    *message = root
        ? QStringLiteral("Proxy set to %1. It applies to new login shells.").arg(url)
        : QStringLiteral("Proxy set to %1. It applies to new sessions of this user.").arg(url);
    return true;
}

bool clearProxy(QString *message)
{
    const bool root = isRootUser();
    if (root) {
        QFile::remove(proxyProfilePath());
        QFile::remove(QStringLiteral("/etc/profile.d/yee-proxy.sh")); // legacy
        QFile::remove(QStringLiteral("/etc/yeeyee/proxy.conf"));      // legacy
    }
    QFile::remove(proxyConfPath());
    QFile::remove(legacyUserConfigDir() + QStringLiteral("/proxy.conf"));
    *message = root
        ? QStringLiteral("Proxy cleared. New login shells go direct.")
        : QStringLiteral("Proxy cleared for this user. New sessions use the system setting.");
    return true;
}

// Shared top-bar clock options: the Xyldara shell reads the same file. root
// writes the system default /etc/xyldara/display.conf; a normal user writes
// ~/.config/xyldara/display.conf, which overrides the system default for that
// user (the shell reads the user file first).
QString userDisplayConfPath()
{
    return userConfigDir() + QStringLiteral("/display.conf");
}

QString displayConfOverride()
{
    QString override = qEnvironmentVariable("XYLDARA_DISPLAY_CONF");
    if (override.isEmpty())
        override = qEnvironmentVariable("YEE_DISPLAY_CONF"); // legacy name
    return override;
}

QString displayConfPath()
{
    const QString override = displayConfOverride();
    if (!override.isEmpty())
        return override;
    if (!isRootUser())
        return userDisplayConfPath();
    return QStringLiteral("/etc/xyldara/display.conf");
}

void parseDisplayConfFile(const QString &path, bool *clock24, bool *seconds)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
    for (const QString &raw : lines) {
        const QString line = raw.trimmed();
        if (line.startsWith(QLatin1String("clock24=")))
            *clock24 = line.mid(8).trimmed() != QLatin1String("0");
        else if (line.startsWith(QLatin1String("clock_seconds=")))
            *seconds = line.mid(14).trimmed() == QLatin1String("1");
    }
}

void readDisplayConf(bool *clock24, bool *seconds)
{
    *clock24 = true;
    *seconds = false;
    const QString override = displayConfOverride();
    if (!override.isEmpty()) {
        parseDisplayConfFile(override, clock24, seconds);
        return;
    }
    parseDisplayConfFile(QStringLiteral("/etc/xyldara/display.conf"), clock24, seconds);
    parseDisplayConfFile(QStringLiteral("/etc/yeeyee/display.conf"), clock24, seconds); // legacy
    if (!isRootUser()) {
        parseDisplayConfFile(legacyUserConfigDir() + QStringLiteral("/display.conf"), clock24, seconds);
        parseDisplayConfFile(userDisplayConfPath(), clock24, seconds);
    }
}

bool writeDisplayConf(bool clock24, bool seconds)
{
    const QString path = displayConfPath();
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        return false;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        return false;
    const QByteArray data = QStringLiteral("clock24=%1\nclock_seconds=%2\n")
                                .arg(clock24 ? 1 : 0)
                                .arg(seconds ? 1 : 0)
                                .toUtf8();
    const bool ok = file.write(data) == data.size();
    file.close();
    return ok;
}

// Active Wayland output from `wlr-randr` (labwc): current mode, scale, and the
// modes the output reports. Needs the session environment (WAYLAND_DISPLAY and
// XDG_RUNTIME_DIR); without it wlr-randr fails and error says why.
struct ScreenOutput {
    bool ok = false;
    QString name;
    int width = 0;
    int height = 0;
    double scale = 1.0;
    QString preferred;
    QList<QPair<int, int>> modes;
    QString error;
};

ScreenOutput readScreenOutput()
{
    ScreenOutput info;
    const ToolOutput result = runTool(
        QStringLiteral("wlr-randr"), {}, 5000,
        QStringLiteral("wlr-randr is not installed or cannot start."),
        QStringLiteral("The Wayland compositor did not answer in time."));
    if (!result.ok) {
        info.error = result.err.isEmpty() ? QStringLiteral("Cannot read the display output.")
                                          : result.err;
        return info;
    }
    struct ParsedOutput {
        QString name;
        bool enabled = false;
        int width = 0;
        int height = 0;
        double scale = 1.0;
        QString preferred;
        QList<QPair<int, int>> modes;
    };
    QList<ParsedOutput> outputs;
    bool inModes = false;
    const QRegularExpression modeRe(QStringLiteral("^(\\d+)x(\\d+)\\s+px\\b(.*)$"));
    const QStringList lines = result.out.split(QLatin1Char('\n'));
    for (const QString &raw : lines) {
        if (raw.trimmed().isEmpty())
            continue;
        const bool indented = raw.startsWith(QLatin1Char(' ')) || raw.startsWith(QLatin1Char('\t'));
        const QString line = raw.trimmed();
        if (!indented) {
            ParsedOutput parsed;
            parsed.name = line.section(QLatin1Char(' '), 0, 0);
            outputs.append(parsed);
            inModes = false;
            continue;
        }
        if (outputs.isEmpty())
            continue;
        ParsedOutput &cur = outputs.last();
        if (inModes) {
            const QRegularExpressionMatch m = modeRe.match(line);
            if (m.hasMatch()) {
                const int w = m.captured(1).toInt();
                const int h = m.captured(2).toInt();
                const QString flags = m.captured(3);
                const QPair<int, int> size(w, h);
                if (!cur.modes.contains(size))
                    cur.modes.append(size);
                if (flags.contains(QLatin1String("current"))) {
                    cur.width = w;
                    cur.height = h;
                }
                if (flags.contains(QLatin1String("preferred")))
                    cur.preferred = QStringLiteral("%1x%2").arg(w).arg(h);
                continue;
            }
            inModes = false;
        }
        if (line == QLatin1String("Modes:")) {
            inModes = true;
        } else if (line.startsWith(QLatin1String("Enabled:"))) {
            cur.enabled = line.mid(8).trimmed() == QLatin1String("yes");
        } else if (line.startsWith(QLatin1String("Scale:"))) {
            bool ok = false;
            const double value = line.mid(6).trimmed().toDouble(&ok);
            if (ok && value > 0.0)
                cur.scale = value;
        }
    }
    for (const ParsedOutput &parsed : outputs) {
        if (parsed.enabled && parsed.width > 0) {
            info.ok = true;
            info.name = parsed.name;
            info.width = parsed.width;
            info.height = parsed.height;
            info.scale = parsed.scale;
            info.preferred = parsed.preferred;
            info.modes = parsed.modes;
            std::sort(info.modes.begin(), info.modes.end());
            return info;
        }
    }
    info.error = QStringLiteral("No enabled Wayland output found.");
    return info;
}

bool parseSwitch(const QString &arg, bool *value)
{
    const QString v = arg.trimmed().toLower();
    if (v == QLatin1String("1") || v == QLatin1String("true") || v == QLatin1String("on")) {
        *value = true;
        return true;
    }
    if (v == QLatin1String("0") || v == QLatin1String("false") || v == QLatin1String("off")) {
        *value = false;
        return true;
    }
    return false;
}

} // namespace

class XyldaraSettingsBackend final : public QObject {
    Q_OBJECT
public:
    explicit XyldaraSettingsBackend(QObject *parent = nullptr) : QObject(parent) {}

    Q_INVOKABLE QString hardwareJson()
    {
        QProcess proc;
        proc.start(QStringLiteral("/usr/local/bin/xyldara-hwd"), {QStringLiteral("--json")});
        if (proc.waitForFinished(8000) && proc.exitStatus() == QProcess::NormalExit
            && proc.exitCode() == 0) {
            const QByteArray out = proc.readAllStandardOutput();
            if (!out.trimmed().isEmpty())
                return QString::fromUtf8(out);
        }
        const QStringList cachedPaths = {QStringLiteral("/run/xyldara/hardware.json"),
                                         QStringLiteral("/run/yeeyee/hardware.json")}; // legacy
        for (const QString &path : cachedPaths) {
            QFile cached(path);
            if (cached.open(QIODevice::ReadOnly))
                return QString::fromUtf8(cached.readAll());
        }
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

    // Snapshot of the default audio output, every output device, the default
    // audio input, and the application playback streams for the Audio pane,
    // read from WirePlumber/PipeWire through wpctl and pw-dump.
    Q_INVOKABLE QString audioJson()
    {
        QJsonObject obj;
        obj.insert(QStringLiteral("available"), false);
        obj.insert(QStringLiteral("volume"), 0);
        obj.insert(QStringLiteral("muted"), false);
        obj.insert(QStringLiteral("sink"), QString());
        obj.insert(QStringLiteral("description"), QString());
        obj.insert(QStringLiteral("outputs"), QJsonArray());
        obj.insert(QStringLiteral("streams"), QJsonArray());
        QJsonObject input;
        input.insert(QStringLiteral("available"), false);
        input.insert(QStringLiteral("name"), QString());
        input.insert(QStringLiteral("description"), QString());
        input.insert(QStringLiteral("volume"), 0);
        input.insert(QStringLiteral("muted"), false);
        obj.insert(QStringLiteral("input"), input);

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

        // Node properties give a human-readable name for the default sink
        // and the default input source.
        static const QRegularExpression nameRe(
            QStringLiteral("node\\.name\\s*=\\s*\"([^\"]*)\""));
        static const QRegularExpression descRe(
            QStringLiteral("node\\.description\\s*=\\s*\"([^\"]*)\""));
        const ToolOutput info = runWpctl(
            {QStringLiteral("inspect"), QStringLiteral("@DEFAULT_AUDIO_SINK@")}, 4000);
        if (info.ok) {
            const QRegularExpressionMatch nameMatch = nameRe.match(info.out);
            const QRegularExpressionMatch descMatch = descRe.match(info.out);
            if (nameMatch.hasMatch())
                obj.insert(QStringLiteral("sink"), nameMatch.captured(1));
            if (descMatch.hasMatch())
                obj.insert(QStringLiteral("description"), descMatch.captured(1));
        }

        // One pw-dump snapshot feeds the output list and the application
        // mixer; the wpctl status parse is the fallback for the outputs.
        const PwSnapshot snap = pwSnapshot(obj.value(QStringLiteral("sink")).toString());
        QList<AudioOutput> outputs = snap.outputs;
        if (outputs.isEmpty())
            outputs = outputsFromWpctlStatus();
        obj.insert(QStringLiteral("outputs"), audioOutputArray(outputs));

        // Default audio input (source): volume, mute, and node names.
        const VolumeState inVol = readVolume(QStringLiteral("@DEFAULT_AUDIO_SOURCE@"), 3000);
        if (inVol.ok) {
            input.insert(QStringLiteral("available"), true);
            input.insert(QStringLiteral("volume"), inVol.volume);
            input.insert(QStringLiteral("muted"), inVol.muted);
            const ToolOutput inInfo = runWpctl(
                {QStringLiteral("inspect"), QStringLiteral("@DEFAULT_AUDIO_SOURCE@")}, 3000);
            if (inInfo.ok) {
                const QRegularExpressionMatch nameMatch = nameRe.match(inInfo.out);
                const QRegularExpressionMatch descMatch = descRe.match(inInfo.out);
                if (nameMatch.hasMatch())
                    input.insert(QStringLiteral("name"), nameMatch.captured(1));
                if (descMatch.hasMatch())
                    input.insert(QStringLiteral("description"), descMatch.captured(1));
            }
            if (input.value(QStringLiteral("description")).toString().isEmpty())
                input.insert(QStringLiteral("description"), QStringLiteral("Audio input"));
        }
        obj.insert(QStringLiteral("input"), input);
        obj.insert(QStringLiteral("streams"), audioStreamArray(snap.streams));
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

    // Synchronous variant used by `xyldara-control --network-action ...`.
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

    // Synchronous variant used by `xyldara-control --audio-action ...`.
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

    // Current computer name for the System pane (hostnamectl changes
    // /proc/sys/kernel/hostname immediately).
    Q_INVOKABLE QString systemJson()
    {
        QString hostname;
        QFile file(QStringLiteral("/proc/sys/kernel/hostname"));
        if (file.open(QIODevice::ReadOnly))
            hostname = QString::fromUtf8(file.readAll()).trimmed();
        QJsonObject obj;
        obj.insert(QStringLiteral("hostname"), hostname);
        obj.insert(QStringLiteral("timezone"), readTimezone());
        obj.insert(QStringLiteral("locale"), readLocale());
        obj.insert(QStringLiteral("keyboard"), readKeyboard());
        obj.insert(QStringLiteral("proxy"), readProxy());
        obj.insert(QStringLiteral("perUser"), !isRootUser());
        QJsonArray zones;
        for (const QString &zone : timezoneIds()) {
            QJsonObject entry;
            entry.insert(QStringLiteral("id"), zone);
            entry.insert(QStringLiteral("label"), zone);
            zones.append(entry);
        }
        obj.insert(QStringLiteral("zones"), zones);
        QJsonArray locales;
        for (const QString &id : localeIds()) {
            QJsonObject entry;
            entry.insert(QStringLiteral("id"), id);
            entry.insert(QStringLiteral("label"), localeLabel(id));
            locales.append(entry);
        }
        obj.insert(QStringLiteral("locales"), locales);
        QJsonArray keyboards;
        for (const QString &id : keyboardIds()) {
            QJsonObject entry;
            entry.insert(QStringLiteral("id"), id);
            entry.insert(QStringLiteral("label"), keyboardLabel(id));
            keyboards.append(entry);
        }
        obj.insert(QStringLiteral("keyboards"), keyboards);
        return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    }

    // Runs one system action asynchronously (set-hostname) and emits
    // systemFinished when done. Time zone and language changes are fast and
    // run in place.
    Q_INVOKABLE void systemAction(const QString &action, const QString &arg)
    {
        if (m_systemProcess) {
            emit systemFinished(false, QStringLiteral("A system task is already running."));
            return;
        }
        if (action == QLatin1String("set-timezone") || action == QLatin1String("set-locale")
            || action == QLatin1String("set-keymap") || action == QLatin1String("set-proxy")
            || action == QLatin1String("clear-proxy")) {
            QString message;
            bool ok = false;
            if (action == QLatin1String("set-timezone"))
                ok = setTimezone(arg, &message);
            else if (action == QLatin1String("set-locale"))
                ok = setLocale(arg, &message);
            else if (action == QLatin1String("set-keymap"))
                ok = setKeyboard(arg, &message);
            else if (action == QLatin1String("set-proxy"))
                ok = setProxy(arg, &message);
            else
                ok = clearProxy(&message);
            emit systemFinished(ok, message);
            return;
        }
        if (action != QLatin1String("set-hostname")) {
            emit systemFinished(false, QStringLiteral("Unknown system action."));
            return;
        }
        if (!isRootUser()) {
            emit systemFinished(false, QStringLiteral("System-wide changes need the root account."));
            return;
        }
        QString name;
        QString error;
        if (!validHostname(arg, &name, &error)) {
            emit systemFinished(false, error);
            return;
        }
        auto *proc = new QProcess(this);
        m_systemProcess = proc;
        connect(proc, &QProcess::errorOccurred, this, [this, proc](QProcess::ProcessError err) {
            if (err != QProcess::FailedToStart || m_systemProcess != proc)
                return;
            m_systemProcess = nullptr;
            proc->deleteLater();
            emit systemFinished(false,
                                QStringLiteral("hostnamectl is not installed or cannot start."));
        });
        connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
                [this, proc](int code, QProcess::ExitStatus status) {
                    if (m_systemProcess != proc)
                        return;
                    m_systemProcess = nullptr;
                    const QString err = QString::fromUtf8(proc->readAllStandardError()).trimmed();
                    proc->deleteLater();
                    const bool ok = status == QProcess::NormalExit && code == 0;
                    emit systemFinished(ok, ok
                        ? QStringLiteral("Computer name changed.")
                        : (err.isEmpty() ? QStringLiteral("Could not change the computer name.")
                                         : err));
                });
        proc->start(QStringLiteral("hostnamectl"),
                    {QStringLiteral("set-hostname"), name});
    }

    // Synchronous variant used by `xyldara-control --system-action ...`.
    bool systemActionSync(const QString &action, const QString &arg, QString *message)
    {
        if (action == QLatin1String("set-timezone"))
            return setTimezone(arg, message);
        if (action == QLatin1String("set-locale"))
            return setLocale(arg, message);
        if (action == QLatin1String("set-keymap"))
            return setKeyboard(arg, message);
        if (action == QLatin1String("set-proxy"))
            return setProxy(arg, message);
        if (action == QLatin1String("clear-proxy"))
            return clearProxy(message);
        if (action != QLatin1String("set-hostname")) {
            *message = QStringLiteral("Unknown system action.");
            return false;
        }
        if (!requireRoot(message))
            return false;
        QString name;
        QString error;
        if (!validHostname(arg, &name, &error)) {
            *message = error;
            return false;
        }
        const ToolOutput result = runTool(
            QStringLiteral("hostnamectl"), {QStringLiteral("set-hostname"), name}, 10000,
            QStringLiteral("hostnamectl is not installed or cannot start."),
            QStringLiteral("hostnamectl did not answer in time."));
        if (result.ok) {
            *message = QStringLiteral("Computer name changed.");
            return true;
        }
        *message = result.err.isEmpty() ? QStringLiteral("Could not change the computer name.")
                                        : result.err;
        return false;
    }

    // Top-bar clock options and the active Wayland output (wlr-randr) for the
    // Display pane. The Xyldara shell reads the clock file; defaults are a
    // 24-hour clock without seconds.
    Q_INVOKABLE QString displayJson()
    {
        bool clock24 = true;
        bool seconds = false;
        readDisplayConf(&clock24, &seconds);
        QJsonObject obj;
        obj.insert(QStringLiteral("clock24"), clock24);
        obj.insert(QStringLiteral("clock_seconds"), seconds);
        obj.insert(QStringLiteral("perUser"), !isRootUser());
        obj.insert(QStringLiteral("path"), displayConfPath());
        const ScreenOutput screen = readScreenOutput();
        QJsonObject output;
        output.insert(QStringLiteral("available"), screen.ok);
        output.insert(QStringLiteral("name"), screen.name);
        output.insert(QStringLiteral("width"), screen.width);
        output.insert(QStringLiteral("height"), screen.height);
        output.insert(QStringLiteral("scale"), screen.scale);
        output.insert(QStringLiteral("preferred"), screen.preferred);
        QJsonArray modes;
        for (const QPair<int, int> &mode : screen.modes) {
            QJsonArray entry;
            entry.append(mode.first);
            entry.append(mode.second);
            modes.append(entry);
        }
        output.insert(QStringLiteral("modes"), modes);
        if (!screen.ok)
            output.insert(QStringLiteral("error"), screen.error);
        obj.insert(QStringLiteral("output"), output);
        return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    }

    // Writes one top-bar clock option, or changes the output mode/scale, and
    // emits displayFinished.
    Q_INVOKABLE void displayAction(const QString &action, const QString &arg)
    {
        QString message;
        const bool ok = displayActionSync(action, arg, &message);
        emit displayFinished(ok, message);
    }

    // Synchronous variant used by `xyldara-control --display-action ...`.
    bool displayActionSync(const QString &action, const QString &arg, QString *message)
    {
        // Output mode and scale (wlr-randr, labwc). These apply to the live
        // session now; display.conf keeps the clock options only.
        if (action == QLatin1String("set-mode") || action == QLatin1String("set-scale")) {
            const ScreenOutput screen = readScreenOutput();
            if (!screen.ok) {
                *message = QStringLiteral("Cannot read the display output: %1").arg(screen.error);
                return false;
            }
            if (action == QLatin1String("set-mode")) {
                const QRegularExpression re(QStringLiteral("^(\\d{3,5})x(\\d{3,5})$"));
                const QRegularExpressionMatch m = re.match(arg.trimmed());
                if (!m.hasMatch()) {
                    *message = QStringLiteral("Type a display mode as WIDTHxHEIGHT, for example 1024x768.");
                    return false;
                }
                const QString mode = m.captured(1) + QLatin1Char('x') + m.captured(2);
                const ToolOutput result = runTool(
                    QStringLiteral("wlr-randr"),
                    {QStringLiteral("--output"), screen.name, QStringLiteral("--mode"), mode}, 5000,
                    QStringLiteral("wlr-randr is not installed or cannot start."),
                    QStringLiteral("The Wayland compositor did not answer in time."));
                if (result.ok) {
                    *message = QStringLiteral("Display mode changed to %1 × %2.")
                                   .arg(m.captured(1), m.captured(2));
                    return true;
                }
                *message = result.err.isEmpty()
                               ? QStringLiteral("Could not change the display mode.")
                               : QStringLiteral("Could not change the display mode: %1")
                                     .arg(result.err);
                return false;
            }
            QString scale;
            const QString value = arg.trimmed();
            if (value == QLatin1String("1") || value == QLatin1String("1.0")
                || value == QLatin1String("100%"))
                scale = QStringLiteral("1");
            else if (value == QLatin1String("0.75") || value == QLatin1String("75%"))
                scale = QStringLiteral("0.75");
            else {
                *message = QStringLiteral("Unknown display scale. Use 100% or 75%.");
                return false;
            }
            const ToolOutput result = runTool(
                QStringLiteral("wlr-randr"),
                {QStringLiteral("--output"), screen.name, QStringLiteral("--scale"), scale},
                5000, QStringLiteral("wlr-randr is not installed or cannot start."),
                QStringLiteral("The Wayland compositor did not answer in time."));
            if (result.ok) {
                *message = scale == QLatin1String("1")
                               ? QStringLiteral("Display scale changed to 100%.")
                               : QStringLiteral("Display scale changed to 75%.");
                return true;
            }
            *message = result.err.isEmpty()
                           ? QStringLiteral("Could not change the display scale.")
                           : QStringLiteral("Could not change the display scale: %1").arg(result.err);
            return false;
        }
        bool clock24 = true;
        bool seconds = false;
        readDisplayConf(&clock24, &seconds);
        bool value = false;
        if (action == QLatin1String("set-clock24") || action == QLatin1String("set-seconds")) {
            if (!parseSwitch(arg, &value)) {
                *message = QStringLiteral("Unknown display setting.");
                return false;
            }
            if (action == QLatin1String("set-clock24"))
                clock24 = value;
            else
                seconds = value;
        } else {
            *message = QStringLiteral("Unknown display action.");
            return false;
        }
        if (!writeDisplayConf(clock24, seconds)) {
            *message = QStringLiteral("Cannot write the display settings file.");
            return false;
        }
        *message = QStringLiteral("Display settings changed.");
        return true;
    }

signals:
    void networkFinished(bool ok, const QString &message);
    void audioFinished(bool ok, const QString &message);
    void systemFinished(bool ok, const QString &message);
    void displayFinished(bool ok, const QString &message);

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
    QProcess *m_systemProcess = nullptr;
};

// Headless CLI for the boot test and scripts:
//   xyldara-control --network-json
//   xyldara-control --network-action <scan|join|connect|disconnect|wifi-on|wifi-off> [arg1] [arg2]
//   xyldara-control --audio-json
//   xyldara-control --audio-action <volume-up|volume-down|toggle-mute|set-default|
//                               input-volume-up|input-volume-down|toggle-input-mute|
//                               stream-volume-up|stream-volume-down|toggle-stream-mute> [arg]
//   xyldara-control --system-json
//   xyldara-control --system-action <set-hostname|set-timezone|set-locale|set-keymap|set-proxy|clear-proxy> [arg]
//   xyldara-control --display-json
//   xyldara-control --display-action <set-clock24|set-seconds|set-mode|set-scale> [arg]
static int runCli(int argc, char **argv)
{
    const QString mode = QString::fromLocal8Bit(argv[1]);
    const bool known = mode == QLatin1String("--network-json")
        || mode == QLatin1String("--network-action") || mode == QLatin1String("--audio-json")
        || mode == QLatin1String("--audio-action") || mode == QLatin1String("--system-json")
        || mode == QLatin1String("--system-action") || mode == QLatin1String("--display-json")
        || mode == QLatin1String("--display-action");
    if (!known)
        return -1;
    QCoreApplication app(argc, argv);
    XyldaraSettingsBackend backend;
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
    if (mode == QLatin1String("--system-json")) {
        const QByteArray out = backend.systemJson().toUtf8();
        fwrite(out.constData(), 1, size_t(out.size()), stdout);
        fputc('\n', stdout);
        return 0;
    }
    if (mode == QLatin1String("--display-json")) {
        const QByteArray out = backend.displayJson().toUtf8();
        fwrite(out.constData(), 1, size_t(out.size()), stdout);
        fputc('\n', stdout);
        return 0;
    }
    if (mode == QLatin1String("--audio-action")) {
        if (argc < 3) {
            fprintf(stderr, "usage: xyldara-control --audio-action <volume-up|volume-down|toggle-mute|set-default|input-volume-up|input-volume-down|toggle-input-mute|stream-volume-up|stream-volume-down|toggle-stream-mute> [arg]\n");
            return 64;
        }
        const QString action = QString::fromLocal8Bit(argv[2]);
        const QString arg = argc > 3 ? QString::fromLocal8Bit(argv[3]) : QString();
        QString message;
        const bool ok = backend.audioActionSync(action, arg, &message);
        fprintf(stdout, "%s\n", message.toUtf8().constData());
        return ok ? 0 : 1;
    }
    if (mode == QLatin1String("--system-action")) {
        if (argc < 3) {
            fprintf(stderr, "usage: xyldara-control --system-action <set-hostname|set-timezone|set-locale|set-keymap|set-proxy|clear-proxy> [arg]\n");
            return 64;
        }
        const QString action = QString::fromLocal8Bit(argv[2]);
        const QString arg = argc > 3 ? QString::fromLocal8Bit(argv[3]) : QString();
        QString message;
        const bool ok = backend.systemActionSync(action, arg, &message);
        fprintf(stdout, "%s\n", message.toUtf8().constData());
        return ok ? 0 : 1;
    }
    if (mode == QLatin1String("--display-action")) {
        if (argc < 3) {
            fprintf(stderr, "usage: xyldara-control --display-action <set-clock24|set-seconds|set-mode|set-scale> [arg]\n");
            return 64;
        }
        const QString action = QString::fromLocal8Bit(argv[2]);
        const QString arg = argc > 3 ? QString::fromLocal8Bit(argv[3]) : QString();
        QString message;
        const bool ok = backend.displayActionSync(action, arg, &message);
        fprintf(stdout, "%s\n", message.toUtf8().constData());
        return ok ? 0 : 1;
    }
    if (argc < 3) {
        fprintf(stderr, "usage: xyldara-control --network-action <scan|join|connect|disconnect|wifi-on|wifi-off> [arg1] [arg2]\n");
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
    app.setApplicationName(QStringLiteral("xyldara-control"));
    app.setApplicationDisplayName(QStringLiteral("Xyldara Control"));
    app.setApplicationVersion(QStringLiteral("0.7.0"));
    app.setOrganizationName(QStringLiteral("YeeYeeDevelopment"));

    QFont font(QStringLiteral("DejaVu Sans"));
    font.setPointSize(10);
    app.setFont(font);

    QString qmlDir = qEnvironmentVariable("XYLDARA_SETTINGS_QML");
    if (qmlDir.isEmpty())
        qmlDir = qEnvironmentVariable("YEE_SETTINGS_QML"); // legacy name
    if (qmlDir.isEmpty())
        qmlDir = QStringLiteral("/usr/share/xyldara/settings");
    const QUrl url = QUrl::fromLocalFile(QDir(qmlDir).filePath(QStringLiteral("main.qml")));

    QQmlApplicationEngine engine;
    XyldaraSettingsBackend backend;
    engine.rootContext()->setContextProperty(QStringLiteral("backend"), &backend);

    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreated, &app,
        [url](QObject *object, const QUrl &objectUrl) {
            if (!object && objectUrl == url) {
                qCritical() << "xyldara-control: failed to load" << url.toString();
                QCoreApplication::exit(2);
            }
        },
        Qt::QueuedConnection);

    engine.load(url);
    if (engine.rootObjects().isEmpty()) {
        qCritical() << "xyldara-control: no root window for" << url.toString();
        return 2;
    }
    return app.exec();
}

#include "main.moc"
