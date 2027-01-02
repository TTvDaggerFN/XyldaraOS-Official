// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// xyldara-hwd: XYLDARA OS hardware detection tool.
//
// Collects CPU, memory, GPU, storage, network, audio, and firmware facts from
// /proc, /sys, lspci, lsblk, and ip, and writes a JSON report. Xyldara Control
// reads the report; the xyldara-hwd systemd service writes it to
// /run/xyldara/hardware.json at boot.
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSysInfo>
#include <QTextStream>
#include <functional>

static QString readFirstLine(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readLine()).trimmed();
}

static QString readFileAll(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(file.readAll());
}

static QString run(const QString &program, const QStringList &args)
{
    QProcess proc;
    proc.start(program, args);
    if (!proc.waitForFinished(8000)) {
        proc.kill();
        proc.waitForFinished(1000);
        return {};
    }
    return QString::fromUtf8(proc.readAllStandardOutput());
}

static QHash<QString, QString> parseOsRelease()
{
    QHash<QString, QString> map;
    const QStringList lines = readFileAll(QStringLiteral("/etc/os-release")).split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        if (line.startsWith(QLatin1Char('#')) || !line.contains(QLatin1Char('=')))
            continue;
        const int eq = line.indexOf(QLatin1Char('='));
        QString value = line.mid(eq + 1).trimmed();
        if (value.size() >= 2 && value.startsWith(QLatin1Char('"')) && value.endsWith(QLatin1Char('"')))
            value = value.mid(1, value.size() - 2);
        map.insert(line.left(eq).trimmed(), value);
    }
    return map;
}

struct PciDevice {
    QString name;
    QString deviceClass;
    QString driver;
    QStringList modules;
};

static QList<PciDevice> pciDevices()
{
    QList<PciDevice> devices;
    PciDevice current;
    bool have = false;
    const QStringList lines = run(QStringLiteral("lspci"), {QStringLiteral("-nnk")}).split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        if (line.trimmed().isEmpty())
            continue;
        if (!line.startsWith(QLatin1Char('\t')) && !line.startsWith(QLatin1Char(' '))) {
            if (have)
                devices.append(current);
            current = PciDevice();
            have = true;
            // "00:02.0 VGA compatible controller [0300]: Red Hat, Inc. Virtio ..."
            const int colon = line.indexOf(QLatin1String(": "));
            if (colon > 0) {
                current.name = line.mid(colon + 2).trimmed();
                QString cls = line.left(colon);
                const int space = cls.indexOf(QLatin1Char(' '));
                cls = space > 0 ? cls.mid(space + 1) : cls;
                cls.remove(QRegularExpression(QStringLiteral("\\s*\\[[0-9a-fA-F]{4}\\]")));
                current.deviceClass = cls.trimmed();
            } else {
                current.name = line.trimmed();
            }
        } else {
            const QString text = line.trimmed();
            if (text.startsWith(QLatin1String("Kernel driver in use:"))) {
                current.driver = text.section(QLatin1Char(':'), 1).trimmed();
            } else if (text.startsWith(QLatin1String("Kernel modules:"))) {
                const QStringList mods = text.section(QLatin1Char(':'), 1).split(QLatin1Char(','));
                for (QString mod : mods) {
                    mod = mod.trimmed();
                    if (!mod.isEmpty())
                        current.modules.append(mod);
                }
            }
        }
    }
    if (have)
        devices.append(current);
    return devices;
}

static QJsonArray pciToJson(const QList<PciDevice> &devices, const QStringList &classNeedles)
{
    QJsonArray array;
    for (const PciDevice &device : devices) {
        bool match = false;
        for (const QString &needle : classNeedles) {
            if (device.deviceClass.contains(needle, Qt::CaseInsensitive)) {
                match = true;
                break;
            }
        }
        if (!match)
            continue;
        QJsonObject obj;
        obj.insert(QStringLiteral("name"), device.name);
        obj.insert(QStringLiteral("class"), device.deviceClass);
        obj.insert(QStringLiteral("driver"), device.driver);
        obj.insert(QStringLiteral("modules"), QJsonArray::fromStringList(device.modules));
        array.append(obj);
    }
    return array;
}

static QJsonArray networkInterfaces()
{
    QJsonArray array;
    QHash<QString, QJsonObject> ipByInterface;
    const QJsonDocument ipDoc = QJsonDocument::fromJson(
        run(QStringLiteral("ip"), {QStringLiteral("-j"), QStringLiteral("addr")}).toUtf8());
    for (const QJsonValue &value : ipDoc.array()) {
        const QJsonObject obj = value.toObject();
        ipByInterface.insert(obj.value(QStringLiteral("ifname")).toString(), obj);
    }

    const QDir netDir(QStringLiteral("/sys/class/net"));
    const QStringList names = netDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &name : names) {
        if (name == QLatin1String("lo"))
            continue;
        const QDir dir(netDir.filePath(name));
        QJsonObject obj;
        obj.insert(QStringLiteral("name"), name);
        obj.insert(QStringLiteral("state"), readFirstLine(dir.filePath(QStringLiteral("operstate"))));
        obj.insert(QStringLiteral("mac"), readFirstLine(dir.filePath(QStringLiteral("address"))));
        obj.insert(QStringLiteral("wireless"), QFile::exists(dir.filePath(QStringLiteral("wireless"))));
        const QString driverTarget = QFileInfo(dir.filePath(QStringLiteral("device/driver"))).symLinkTarget();
        obj.insert(QStringLiteral("driver"), driverTarget.isEmpty() ? QString() : QFileInfo(driverTarget).fileName());
        const QString speed = readFirstLine(dir.filePath(QStringLiteral("speed")));
        bool speedOk = false;
        const int speedMbps = speed.toInt(&speedOk);
        obj.insert(QStringLiteral("speed_mbps"), (speedOk && speedMbps > 0) ? speedMbps : 0);

        QJsonArray ipv4;
        const QJsonObject ipObj = ipByInterface.value(name);
        for (const QJsonValue &addrValue : ipObj.value(QStringLiteral("addr_info")).toArray()) {
            const QJsonObject addr = addrValue.toObject();
            if (addr.value(QStringLiteral("family")).toString() == QLatin1String("inet")) {
                ipv4.append(addr.value(QStringLiteral("local")).toString() + QLatin1Char('/')
                            + QString::number(addr.value(QStringLiteral("prefixlen")).toInt()));
            }
        }
        obj.insert(QStringLiteral("ipv4"), ipv4);
        array.append(obj);
    }
    return array;
}

static QJsonArray storageDevices()
{
    QJsonArray array;
    const QByteArray raw = run(QStringLiteral("lsblk"),
                               {QStringLiteral("-J"), QStringLiteral("-b"), QStringLiteral("-o"),
                                QStringLiteral("NAME,SIZE,TYPE,MODEL,TRAN,MOUNTPOINTS")})
                               .toUtf8();
    const QJsonObject root = QJsonDocument::fromJson(raw).object();
    std::function<void(const QJsonArray &)> walk = [&](const QJsonArray &devices) {
        for (const QJsonValue &value : devices) {
            const QJsonObject dev = value.toObject();
            const QString type = dev.value(QStringLiteral("type")).toString();
            if (type == QLatin1String("disk") || type == QLatin1String("rom")) {
                QJsonObject obj;
                obj.insert(QStringLiteral("name"), QStringLiteral("/dev/") + dev.value(QStringLiteral("name")).toString());
                obj.insert(QStringLiteral("size_bytes"), double(dev.value(QStringLiteral("size")).toVariant().toLongLong()));
                obj.insert(QStringLiteral("type"), type);
                obj.insert(QStringLiteral("model"), dev.value(QStringLiteral("model")).toString().trimmed());
                obj.insert(QStringLiteral("transport"), dev.value(QStringLiteral("tran")).toString());
                QJsonArray mounts;
                for (const QJsonValue &mount : dev.value(QStringLiteral("mountpoints")).toArray()) {
                    if (!mount.isNull() && !mount.toString().isEmpty())
                        mounts.append(mount.toString());
                }
                obj.insert(QStringLiteral("mountpoints"), mounts);
                array.append(obj);
            }
            if (dev.contains(QStringLiteral("children")))
                walk(dev.value(QStringLiteral("children")).toArray());
        }
    };
    walk(root.value(QStringLiteral("blockdevices")).toArray());
    return array;
}

static QJsonArray soundCards()
{
    QJsonArray array;
    const QStringList lines = readFileAll(QStringLiteral("/proc/asound/cards"))
                                  .split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    const QRegularExpression re(QStringLiteral("^\\s*(\\d+)\\s+\\[([^\\]]+)\\]:\\s+(\\S+)\\s+-\\s+(.*)$"));
    for (int i = 0; i < lines.size(); ++i) {
        const QRegularExpressionMatch match = re.match(lines.at(i));
        if (!match.hasMatch())
            continue;
        QJsonObject obj;
        obj.insert(QStringLiteral("index"), match.captured(1).toInt());
        obj.insert(QStringLiteral("id"), match.captured(2).trimmed());
        obj.insert(QStringLiteral("driver"), match.captured(3));
        obj.insert(QStringLiteral("name"), match.captured(4).trimmed());
        if (i + 1 < lines.size() && lines.at(i + 1).startsWith(QLatin1String("  ")))
            obj.insert(QStringLiteral("description"), lines.at(i + 1).trimmed());
        array.append(obj);
    }
    return array;
}

static QJsonObject detect()
{
    const QHash<QString, QString> os = parseOsRelease();
    const QList<PciDevice> pci = pciDevices();

    // CPU and memory from /proc.
    QString cpuModel;
    QString cpuVendor;
    int cpuCores = 0;
    const QStringList cpuLines = readFileAll(QStringLiteral("/proc/cpuinfo")).split(QLatin1Char('\n'));
    for (const QString &line : cpuLines) {
        if (line.startsWith(QLatin1String("processor")))
            ++cpuCores;
        else if (cpuModel.isEmpty() && line.startsWith(QLatin1String("model name")))
            cpuModel = line.section(QLatin1Char(':'), 1).trimmed();
        else if (cpuVendor.isEmpty() && line.startsWith(QLatin1String("vendor_id")))
            cpuVendor = line.section(QLatin1Char(':'), 1).trimmed();
    }
    qint64 totalMib = 0;
    const QStringList memLines = readFileAll(QStringLiteral("/proc/meminfo")).split(QLatin1Char('\n'));
    for (const QString &line : memLines) {
        if (line.startsWith(QLatin1String("MemTotal:")))
            totalMib = line.section(QLatin1Char(':'), 1).trimmed().section(QLatin1Char(' '), 0, 0).toLongLong() / 1024;
    }

    QJsonObject system;
    system.insert(QStringLiteral("os"), os.value(QStringLiteral("PRETTY_NAME")));
    system.insert(QStringLiteral("name"), os.value(QStringLiteral("NAME")));
    system.insert(QStringLiteral("version_id"), os.value(QStringLiteral("VERSION_ID")));
    system.insert(QStringLiteral("kernel"), QSysInfo::kernelVersion());
    system.insert(QStringLiteral("hostname"), QSysInfo::machineHostName());
    system.insert(QStringLiteral("arch"), QSysInfo::currentCpuArchitecture());
    system.insert(QStringLiteral("vendor"), readFirstLine(QStringLiteral("/sys/class/dmi/id/sys_vendor")));
    system.insert(QStringLiteral("product"), readFirstLine(QStringLiteral("/sys/class/dmi/id/product_name")));
    system.insert(QStringLiteral("product_version"), readFirstLine(QStringLiteral("/sys/class/dmi/id/product_version")));
    system.insert(QStringLiteral("bios"), readFirstLine(QStringLiteral("/sys/class/dmi/id/bios_version")));

    QJsonObject cpu;
    cpu.insert(QStringLiteral("model"), cpuModel);
    cpu.insert(QStringLiteral("vendor"), cpuVendor);
    cpu.insert(QStringLiteral("cores"), cpuCores);

    QJsonObject memory;
    memory.insert(QStringLiteral("total_mib"), double(totalMib));

    QJsonObject network;
    network.insert(QStringLiteral("pci"), pciToJson(pci, {QStringLiteral("Ethernet controller"),
                                                          QStringLiteral("Network controller")}));
    network.insert(QStringLiteral("interfaces"), networkInterfaces());

    QJsonObject audio;
    audio.insert(QStringLiteral("pci"), pciToJson(pci, {QStringLiteral("Audio device"),
                                                        QStringLiteral("Multimedia audio controller")}));
    audio.insert(QStringLiteral("cards"), soundCards());

    QJsonArray ucode;
    if (QFileInfo::exists(QStringLiteral("/usr/lib/firmware/intel-ucode")))
        ucode.append(QStringLiteral("intel"));
    if (QFileInfo::exists(QStringLiteral("/usr/lib/firmware/amd-ucode")))
        ucode.append(QStringLiteral("amd"));
    QJsonObject firmware;
    firmware.insert(QStringLiteral("ucode"), ucode);
    firmware.insert(QStringLiteral("linux_firmware"), QFileInfo::exists(QStringLiteral("/usr/lib/firmware")));

    QJsonObject report;
    report.insert(QStringLiteral("schema"), 1);
    report.insert(QStringLiteral("tool"), QStringLiteral("xyldara-hwd"));
    report.insert(QStringLiteral("version"), QStringLiteral("1.0.0"));
    report.insert(QStringLiteral("system"), system);
    report.insert(QStringLiteral("cpu"), cpu);
    report.insert(QStringLiteral("memory"), memory);
    report.insert(QStringLiteral("gpus"), pciToJson(pci, {QStringLiteral("VGA"), QStringLiteral("3D controller"),
                                                          QStringLiteral("Display controller")}));
    report.insert(QStringLiteral("storage"), storageDevices());
    report.insert(QStringLiteral("network"), network);
    report.insert(QStringLiteral("audio"), audio);
    report.insert(QStringLiteral("firmware"), firmware);
    return report;
}

static void printSummary(QTextStream &out, const QJsonObject &report)
{
    const QJsonObject system = report.value(QStringLiteral("system")).toObject();
    const QJsonObject cpu = report.value(QStringLiteral("cpu")).toObject();
    const QJsonObject memory = report.value(QStringLiteral("memory")).toObject();
    out << "XYLDARA OS hardware report\n";
    out << "  System:  " << system.value(QStringLiteral("os")).toString() << "\n";
    out << "  Kernel:  " << system.value(QStringLiteral("kernel")).toString() << " ("
        << system.value(QStringLiteral("arch")).toString() << ")\n";
    out << "  Machine: " << system.value(QStringLiteral("vendor")).toString() << " "
        << system.value(QStringLiteral("product")).toString() << "\n";
    out << "  CPU:     " << cpu.value(QStringLiteral("model")).toString() << " x"
        << cpu.value(QStringLiteral("cores")).toInt() << "\n";
    out << "  Memory:  " << int(memory.value(QStringLiteral("total_mib")).toDouble()) << " MiB\n";
    const QJsonArray gpus = report.value(QStringLiteral("gpus")).toArray();
    for (const QJsonValue &value : gpus) {
        const QJsonObject gpu = value.toObject();
        out << "  GPU:     " << gpu.value(QStringLiteral("name")).toString() << " ["
            << gpu.value(QStringLiteral("driver")).toString() << "]\n";
    }
    const QJsonArray ifaces = report.value(QStringLiteral("network")).toObject().value(QStringLiteral("interfaces")).toArray();
    for (const QJsonValue &value : ifaces) {
        const QJsonObject iface = value.toObject();
        QStringList addresses;
        for (const QJsonValue &addr : iface.value(QStringLiteral("ipv4")).toArray())
            addresses.append(addr.toString());
        out << "  Network: " << iface.value(QStringLiteral("name")).toString() << " "
            << iface.value(QStringLiteral("state")).toString() << " ["
            << iface.value(QStringLiteral("driver")).toString() << "] "
            << addresses.join(QLatin1Char(',')) << "\n";
    }
    const QJsonArray cards = report.value(QStringLiteral("audio")).toObject().value(QStringLiteral("cards")).toArray();
    for (const QJsonValue &value : cards) {
        const QJsonObject card = value.toObject();
        out << "  Audio:   " << card.value(QStringLiteral("name")).toString() << " ["
            << card.value(QStringLiteral("driver")).toString() << "]\n";
    }
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("xyldara-hwd"));
    app.setApplicationVersion(QStringLiteral("1.0.0"));

    QString outputPath = QStringLiteral("/run/xyldara/hardware.json");
    bool toStdout = false;
    bool summary = false;
    const QStringList args = app.arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString &arg = args.at(i);
        if (arg == QLatin1String("--json")) {
            toStdout = true;
        } else if (arg == QLatin1String("--summary")) {
            summary = true;
        } else if (arg == QLatin1String("--output") && i + 1 < args.size()) {
            outputPath = args.at(++i);
        } else if (arg == QLatin1String("--version")) {
            QTextStream(stdout) << "xyldara-hwd 1.0.0\n";
            return 0;
        } else if (arg == QLatin1String("--help") || arg == QLatin1String("-h")) {
            QTextStream(stdout) << "Usage: xyldara-hwd [--json] [--summary] [--output PATH]\n"
                                   "Writes the XYLDARA OS hardware report (default /run/xyldara/hardware.json).\n";
            return 0;
        } else {
            QTextStream(stderr) << "xyldara-hwd: unknown argument " << arg << "\n";
            return 2;
        }
    }

    const QJsonObject report = detect();
    if (summary) {
        QTextStream out(stdout);
        printSummary(out, report);
        return 0;
    }
    const QByteArray json = QJsonDocument(report).toJson(QJsonDocument::Indented);
    if (toStdout) {
        fwrite(json.constData(), 1, size_t(json.size()), stdout);
        return 0;
    }
    const QFileInfo outInfo(outputPath);
    QDir().mkpath(outInfo.absolutePath());
    QFile out(outputPath);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QTextStream(stderr) << "xyldara-hwd: cannot write " << outputPath << "\n";
        return 1;
    }
    out.write(json);
    out.close();
    QTextStream(stdout) << "xyldara-hwd: wrote " << outputPath << "\n";
    return 0;
}
