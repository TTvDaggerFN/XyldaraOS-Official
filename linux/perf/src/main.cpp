// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// Xyldara Performance 0.2.0 preview: a local, read-only performance report
// for XYLDARA OS. It measures the boot breakdown (systemd-analyze), a system
// snapshot (CPU, memory, load, uptime), and eight local micro-benchmarks.
// Nothing is uploaded and no system setting is changed; the only temporary
// file writes are under /tmp for the tmpfs benchmark. Each benchmark run
// appends one line to the benchmark history file
// /var/lib/xyldara/performance/history.jsonl (keeps the last 200 runs).
//
// CLI: xyldara-perf version | help | info [--json] | bench [--json] [--no-save]
//      | report [--json] | history [--json] [--limit N] [--clear]
// GUI: xyldara-perf (no arguments) opens the Qt Quick "Xyldara Performance"
//      window. Results and errors are printed as XYLDARA_PERF_* markers.
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QObject>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlError>
#include <QRegularExpression>
#include <QStringList>
#include <QSysInfo>
#include <QThread>
#include <QUrl>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {

const char *kVersion = "0.2.0";
const char *kProduct = "Xyldara Performance";
const char *kQmlDefault = "/usr/share/xyldara/perf";
const char *kHistoryDefault = "/var/lib/xyldara/performance/history.jsonl";
const int kBenchCount = 8;
const int kHistoryMax = 200;

enum ExitCode {
    Ok = 0,
    Usage = 2,
    OpFailed = 3,
    ThresholdFailed = 4,
};

using Clock = std::chrono::steady_clock;

double elapsedMs(Clock::time_point start, Clock::time_point end)
{
    return std::chrono::duration<double, std::milli>(end - start).count();
}

double elapsedS(Clock::time_point start, Clock::time_point end)
{
    return std::chrono::duration<double>(end - start).count();
}

double round1(double value)
{
    return std::round(value * 10.0) / 10.0;
}

QString fmt1(double value)
{
    return QString::number(value, 'f', 1);
}

QString fmt2(double value)
{
    return QString::number(value, 'f', 2);
}

void printOut(const QString &line)
{
    fprintf(stdout, "%s\n", line.toUtf8().constData());
    fflush(stdout);
}

void printErr(const QString &message)
{
    fprintf(stderr, "xyldara-perf: %s\n", message.toUtf8().constData());
    fflush(stderr);
}

QString readText(const QString &path, int maxBytes = 262144)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    const QByteArray data = file.read(maxBytes);
    return QString::fromUtf8(data);
}

QString cleanText(QString value)
{
    value.replace(QLatin1Char('"'), QLatin1Char('\''));
    value.replace(QLatin1Char('\n'), QLatin1Char(' '));
    value.replace(QLatin1Char('\r'), QLatin1Char(' '));
    return value.simplified();
}

QString quoteText(const QString &value)
{
    return QStringLiteral("\"") + cleanText(value) + QStringLiteral("\"");
}

QJsonObject toolInfo()
{
    QJsonObject tool;
    tool.insert(QStringLiteral("name"), QString::fromLatin1(kProduct));
    tool.insert(QStringLiteral("version"), QString::fromLatin1(kVersion));
    tool.insert(QStringLiteral("preview"), true);
    tool.insert(QStringLiteral("read_only"), true);
    tool.insert(QStringLiteral("local_only"), true);
    tool.insert(QStringLiteral("history"), true);
    return tool;
}

QString compactString(const QJsonObject &object)
{
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

// ------------------------------------------------------------ system snapshot
QJsonObject systemInfo()
{
    qint64 memTotal = 0, memAvailable = 0, swapTotal = 0;
    for (const QString &line : readText(QStringLiteral("/proc/meminfo")).split(QLatin1Char('\n'))) {
        const QStringList parts = line.simplified().split(QLatin1Char(' '));
        if (parts.size() < 2)
            continue;
        bool ok = false;
        const qint64 kib = parts.at(1).toLongLong(&ok);
        if (!ok)
            continue;
        if (parts.at(0) == QLatin1String("MemTotal:"))
            memTotal = kib / 1024;
        else if (parts.at(0) == QLatin1String("MemAvailable:"))
            memAvailable = kib / 1024;
        else if (parts.at(0) == QLatin1String("SwapTotal:"))
            swapTotal = kib / 1024;
    }

    double load1 = -1.0, load5 = -1.0, load15 = -1.0;
    const QStringList loadParts = readText(QStringLiteral("/proc/loadavg")).simplified().split(QLatin1Char(' '));
    if (loadParts.size() >= 3) {
        load1 = loadParts.at(0).toDouble();
        load5 = loadParts.at(1).toDouble();
        load15 = loadParts.at(2).toDouble();
    }

    double uptime = 0.0;
    const QStringList uptimeParts = readText(QStringLiteral("/proc/uptime")).simplified().split(QLatin1Char(' '));
    if (!uptimeParts.isEmpty())
        uptime = uptimeParts.at(0).toDouble();

    QString cpuModel;
    int cpuCount = 0;
    for (const QString &line : readText(QStringLiteral("/proc/cpuinfo")).split(QLatin1Char('\n'))) {
        const QString lower = line.toLower();
        if (lower.startsWith(QLatin1String("processor")))
            ++cpuCount;
        else if (cpuModel.isEmpty() && lower.startsWith(QLatin1String("model name"))) {
            const int colon = line.indexOf(QLatin1Char(':'));
            if (colon >= 0)
                cpuModel = line.mid(colon + 1).simplified();
        }
    }
    if (cpuCount <= 0)
        cpuCount = QThread::idealThreadCount();

    QString pretty;
    for (const QString &path : {QStringLiteral("/etc/os-release"), QStringLiteral("/usr/lib/os-release")}) {
        for (const QString &line : readText(path).split(QLatin1Char('\n'))) {
            if (line.startsWith(QLatin1String("PRETTY_NAME="))) {
                pretty = line.mid(12).trimmed();
                if (pretty.size() >= 2 && pretty.startsWith(QLatin1Char('"')) && pretty.endsWith(QLatin1Char('"')))
                    pretty = pretty.mid(1, pretty.size() - 2);
                break;
            }
        }
        if (!pretty.isEmpty())
            break;
    }

    double rootTotalGib = -1.0, rootFreeGib = -1.0;
    struct statvfs stats;
    if (::statvfs("/", &stats) == 0) {
        rootTotalGib = round1(double(stats.f_blocks) * double(stats.f_frsize) / (1024.0 * 1024.0 * 1024.0));
        rootFreeGib = round1(double(stats.f_bavail) * double(stats.f_frsize) / (1024.0 * 1024.0 * 1024.0));
    }

    QString hostname = readText(QStringLiteral("/proc/sys/kernel/hostname")).trimmed();
    if (hostname.isEmpty())
        hostname = QSysInfo::machineHostName();
    QString kernel = readText(QStringLiteral("/proc/sys/kernel/osrelease")).trimmed();
    if (kernel.isEmpty())
        kernel = QSysInfo::kernelVersion();

    QJsonObject system;
    system.insert(QStringLiteral("os"), pretty.isEmpty() ? QSysInfo::prettyProductName() : pretty);
    system.insert(QStringLiteral("hostname"), hostname);
    system.insert(QStringLiteral("kernel"), kernel);
    system.insert(QStringLiteral("architecture"), QSysInfo::currentCpuArchitecture());
    system.insert(QStringLiteral("cpu_model"), cpuModel.isEmpty() ? QStringLiteral("unknown CPU") : cpuModel);
    system.insert(QStringLiteral("cpu_count"), cpuCount);
    system.insert(QStringLiteral("memory_total_mib"), double(memTotal));
    system.insert(QStringLiteral("memory_available_mib"), double(memAvailable));
    system.insert(QStringLiteral("memory_used_mib"), double(std::max<qint64>(0, memTotal - memAvailable)));
    system.insert(QStringLiteral("swap_total_mib"), double(swapTotal));
    system.insert(QStringLiteral("uptime_seconds"), double(qint64(uptime)));
    system.insert(QStringLiteral("load1"), round1(load1));
    system.insert(QStringLiteral("load5"), round1(load5));
    system.insert(QStringLiteral("load15"), round1(load15));
    system.insert(QStringLiteral("root_total_gib"), rootTotalGib);
    system.insert(QStringLiteral("root_free_gib"), rootFreeGib);
    return system;
}

// --------------------------------------------------------------- boot report
double unitToSeconds(double value, const QString &unit)
{
    if (unit == QLatin1String("ms"))
        return value / 1000.0;
    if (unit == QLatin1String("min"))
        return value * 60.0;
    return value;
}

QJsonObject bootInfo()
{
    QJsonObject boot;
    boot.insert(QStringLiteral("analyze_ok"), false);
    for (const QString &key : {QStringLiteral("firmware_s"), QStringLiteral("loader_s"), QStringLiteral("kernel_s"),
                               QStringLiteral("initrd_s"), QStringLiteral("userspace_s"), QStringLiteral("total_s"),
                               QStringLiteral("graphical_target_s")})
        boot.insert(key, -1.0);
    boot.insert(QStringLiteral("services"), QJsonArray());

    QProcess timeProc;
    timeProc.start(QStringLiteral("systemd-analyze"), {QStringLiteral("time")});
    if (!timeProc.waitForStarted(3000) || !timeProc.waitForFinished(10000)) {
        timeProc.kill();
        timeProc.waitForFinished(1000);
        return boot;
    }
    if (timeProc.exitStatus() != QProcess::NormalExit || timeProc.exitCode() != 0)
        return boot;
    const QString out = QString::fromUtf8(timeProc.readAllStandardOutput());
    if (!out.contains(QLatin1String("Startup finished in")))
        return boot;

    QRegularExpression partRx(QStringLiteral("([0-9]+(?:\\.[0-9]+)?)(ms|s|min)\\s+\\((firmware|loader|kernel|initrd|userspace)\\)"));
    QRegularExpressionMatchIterator it = partRx.globalMatch(out);
    bool anyPart = false;
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        const double seconds = unitToSeconds(m.captured(1).toDouble(), m.captured(2));
        boot.insert(m.captured(3) + QStringLiteral("_s"), round1(seconds));
        anyPart = true;
    }
    const QRegularExpression totalRx(QStringLiteral("=\\s*([0-9]+(?:\\.[0-9]+)?)s"));
    const QRegularExpressionMatch totalMatch = totalRx.match(out);
    if (totalMatch.hasMatch())
        boot.insert(QStringLiteral("total_s"), round1(totalMatch.captured(1).toDouble()));
    const QRegularExpression graphRx(QStringLiteral("graphical\\.target reached after ([0-9]+(?:\\.[0-9]+)?)s"));
    const QRegularExpressionMatch graphMatch = graphRx.match(out);
    if (graphMatch.hasMatch())
        boot.insert(QStringLiteral("graphical_target_s"), round1(graphMatch.captured(1).toDouble()));
    boot.insert(QStringLiteral("analyze_ok"), anyPart);

    QProcess blameProc;
    blameProc.start(QStringLiteral("systemd-analyze"), {QStringLiteral("blame")});
    if (blameProc.waitForStarted(3000) && blameProc.waitForFinished(10000)
        && blameProc.exitStatus() == QProcess::NormalExit && blameProc.exitCode() == 0) {
        const QString blameOut = QString::fromUtf8(blameProc.readAllStandardOutput());
        const QRegularExpression lineRx(QStringLiteral("^\\s*(?:([0-9]+)min\\s+)?([0-9]+(?:\\.[0-9]+)?)(ms|s)\\s+(\\S+)\\s*$"));
        QJsonArray services;
        int added = 0;
        for (const QString &line : blameOut.split(QLatin1Char('\n'))) {
            const QRegularExpressionMatch m = lineRx.match(line);
            if (!m.hasMatch())
                continue;
            // Skip aggregate target lines such as "graphical.target @11.556s".
            if (line.contains(QLatin1Char('@')))
                continue;
            double seconds = unitToSeconds(m.captured(2).toDouble(), m.captured(3));
            if (!m.captured(1).isEmpty())
                seconds += m.captured(1).toDouble() * 60.0;
            QJsonObject service;
            service.insert(QStringLiteral("name"), m.captured(4));
            service.insert(QStringLiteral("seconds"), round1(seconds * 1000.0) / 1000.0);
            services.append(service);
            if (++added >= 5)
                break;
        }
        boot.insert(QStringLiteral("services"), services);
    } else {
        blameProc.kill();
        blameProc.waitForFinished(1000);
    }
    return boot;
}

// --------------------------------------------------------------- benchmarks
struct BenchResult {
    QString name;
    QString label;
    QString unit;
    QString detail;
    double value = 0.0;
    double threshold = 0.0;
    bool minDirection = true;
    bool ok = false;
    double ms = 0.0;
};

QJsonObject benchToJson(const BenchResult &b)
{
    QJsonObject o;
    o.insert(QStringLiteral("name"), b.name);
    o.insert(QStringLiteral("label"), b.label);
    o.insert(QStringLiteral("value"), round1(b.value));
    o.insert(QStringLiteral("unit"), b.unit);
    o.insert(QStringLiteral("threshold"), b.threshold);
    o.insert(QStringLiteral("direction"), b.minDirection ? QStringLiteral("min") : QStringLiteral("max"));
    o.insert(QStringLiteral("ok"), b.ok);
    o.insert(QStringLiteral("ms"), round1(b.ms));
    o.insert(QStringLiteral("detail"), b.detail);
    return o;
}

BenchResult benchCpuInt()
{
    BenchResult r;
    r.name = QStringLiteral("cpu_int");
    r.label = QStringLiteral("CPU integer");
    r.unit = QStringLiteral("Mops/s");
    r.detail = QStringLiteral("20,000,000 xorshift64* steps");
    r.threshold = 20.0;
    r.minDirection = true;
    const quint64 iters = 20000000ULL;
    quint64 x = 0x9E3779B97F4A7C15ULL;
    const auto t0 = Clock::now();
    for (quint64 i = 0; i < iters; ++i) {
        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        x *= 2685821657736338717ULL;
    }
    const auto t1 = Clock::now();
    volatile quint64 sink = x;
    (void)sink;
    r.ms = elapsedMs(t0, t1);
    const double seconds = std::max(0.000001, elapsedS(t0, t1));
    r.value = double(iters) / seconds / 1.0e6;
    r.ok = r.value >= r.threshold;
    return r;
}

BenchResult benchCpuFloat()
{
    BenchResult r;
    r.name = QStringLiteral("cpu_float");
    r.label = QStringLiteral("CPU float");
    r.unit = QStringLiteral("Mflop/s");
    r.detail = QStringLiteral("10,000,000 double multiply-add steps, 4 flops each");
    r.threshold = 10.0;
    r.minDirection = true;
    const quint64 iters = 10000000ULL;
    double a = 1.000001, b = 0.999999, c = 0.0000003;
    const auto t0 = Clock::now();
    for (quint64 i = 0; i < iters; ++i) {
        a = a * 1.0000001 + c;
        b = b * 0.9999999 + c;
    }
    const auto t1 = Clock::now();
    volatile double sink = a + b;
    (void)sink;
    r.ms = elapsedMs(t0, t1);
    const double seconds = std::max(0.000001, elapsedS(t0, t1));
    r.value = double(iters) * 4.0 / seconds / 1.0e6;
    r.ok = r.value >= r.threshold;
    return r;
}

BenchResult benchMemoryCopy()
{
    BenchResult r;
    r.name = QStringLiteral("memory_copy");
    r.label = QStringLiteral("Memory copy");
    r.unit = QStringLiteral("MiB/s");
    r.detail = QStringLiteral("16 MiB x 8 memcpy passes");
    r.threshold = 200.0;
    r.minDirection = true;
    const size_t bytes = 16u * 1024u * 1024u;
    const int passes = 8;
    std::vector<unsigned char> src(bytes), dst(bytes);
    for (size_t i = 0; i < bytes; i += 4096)
        src[i] = static_cast<unsigned char>(i >> 12);
    const auto t0 = Clock::now();
    for (int p = 0; p < passes; ++p)
        std::memcpy(dst.data(), src.data(), bytes);
    const auto t1 = Clock::now();
    volatile unsigned char sink = dst[bytes - 1] + dst[0];
    (void)sink;
    r.ms = elapsedMs(t0, t1);
    const double seconds = std::max(0.000001, elapsedS(t0, t1));
    r.value = (double(bytes) * passes / (1024.0 * 1024.0)) / seconds;
    r.ok = r.value >= r.threshold;
    return r;
}

QString tmpDirPath()
{
    QString dir = QString::fromLocal8Bit(qgetenv("XYLDARA_PERF_TMP_DIR"));
    if (dir.isEmpty())
        dir = QStringLiteral("/tmp");
    return dir;
}

bool benchTmpfs(BenchResult &writeResult, BenchResult &readResult)
{
    writeResult.name = QStringLiteral("tmpfs_write");
    writeResult.label = QStringLiteral("tmpfs write");
    writeResult.unit = QStringLiteral("MiB/s");
    writeResult.detail = QStringLiteral("32 MiB file + fsync under /tmp");
    writeResult.threshold = 20.0;
    writeResult.minDirection = true;
    readResult.name = QStringLiteral("tmpfs_read");
    readResult.label = QStringLiteral("tmpfs read");
    readResult.unit = QStringLiteral("MiB/s");
    readResult.detail = QStringLiteral("32 MiB file read back from /tmp");
    readResult.threshold = 100.0;
    readResult.minDirection = true;

    const int chunks = 32;
    const size_t chunkSize = 1024u * 1024u;
    const QString path = tmpDirPath() + QStringLiteral("/xyldara-perf-%1.tmp").arg(::getpid());
    std::vector<unsigned char> buffer(chunkSize);
    for (size_t i = 0; i < chunkSize; ++i)
        buffer[i] = static_cast<unsigned char>((i * 31u + 7u) & 0xFFu);

    const int fd = ::open(path.toLocal8Bit().constData(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) {
        writeResult.ok = false;
        writeResult.detail += QStringLiteral(" (cannot create file)");
        readResult.ok = false;
        readResult.detail += QStringLiteral(" (cannot create file)");
        return false;
    }
    const auto w0 = Clock::now();
    bool writeOk = true;
    for (int i = 0; i < chunks; ++i) {
        ssize_t written = 0;
        while (written < ssize_t(chunkSize)) {
            const ssize_t n = ::write(fd, buffer.data() + written, chunkSize - size_t(written));
            if (n <= 0) {
                writeOk = false;
                break;
            }
            written += n;
        }
        if (!writeOk)
            break;
    }
    if (writeOk && ::fsync(fd) != 0)
        writeOk = false;
    ::close(fd);
    const auto w1 = Clock::now();
    if (writeOk) {
        writeResult.ms = elapsedMs(w0, w1);
        const double seconds = std::max(0.000001, elapsedS(w0, w1));
        writeResult.value = double(chunks) / seconds;
        writeResult.ok = writeResult.value >= writeResult.threshold;
    } else {
        writeResult.ok = false;
        writeResult.detail += QStringLiteral(" (write failed)");
    }

    const int rfd = ::open(path.toLocal8Bit().constData(), O_RDONLY);
    if (rfd < 0) {
        readResult.ok = false;
        readResult.detail += QStringLiteral(" (cannot open file)");
        ::unlink(path.toLocal8Bit().constData());
        return false;
    }
    readResult.ok = true;
    const auto r0 = Clock::now();
    size_t totalRead = 0;
    for (;;) {
        const ssize_t n = ::read(rfd, buffer.data(), chunkSize);
        if (n < 0) {
            readResult.ok = false;
            readResult.detail += QStringLiteral(" (read failed)");
            break;
        }
        if (n == 0)
            break;
        totalRead += size_t(n);
    }
    ::close(rfd);
    const auto r1 = Clock::now();
    ::unlink(path.toLocal8Bit().constData());
    if (readResult.ok || totalRead > 0) {
        readResult.ms = elapsedMs(r0, r1);
        const double seconds = std::max(0.000001, elapsedS(r0, r1));
        readResult.value = (double(totalRead) / (1024.0 * 1024.0)) / seconds;
        readResult.ok = readResult.ok && totalRead == size_t(chunks) * chunkSize && readResult.value >= readResult.threshold;
        if (totalRead != size_t(chunks) * chunkSize)
            readResult.detail += QStringLiteral(" (short read)");
    }
    return writeResult.ok && readResult.ok;
}

BenchResult benchIsoRead()
{
    BenchResult r;
    r.name = QStringLiteral("iso_read");
    r.label = QStringLiteral("ISO image read");
    r.unit = QStringLiteral("MiB/s");
    r.threshold = 5.0;
    r.minDirection = true;
    QString path = QString::fromLocal8Bit(qgetenv("XYLDARA_PERF_FILE"));
    if (path.isEmpty()) {
        for (const QString &candidate : {QStringLiteral("/usr/lib/libQt6WebEngineCore.so.6"),
                                         QStringLiteral("/usr/lib/libQt6Quick.so.6"),
                                         QStringLiteral("/usr/lib/libQt6Core.so.6"),
                                         QStringLiteral("/usr/local/bin/xyldara-shell")}) {
            const QFileInfo info(candidate);
            if (info.exists() && info.isFile() && info.size() > 0) {
                path = candidate;
                break;
            }
        }
    }
    if (path.isEmpty()) {
        r.ok = false;
        r.detail = QStringLiteral("no readable image file found");
        return r;
    }
    const QString resolved = QFileInfo(path).canonicalFilePath();
    const QString shown = resolved.isEmpty() ? path : resolved;
    const int fd = ::open(path.toLocal8Bit().constData(), O_RDONLY);
    if (fd < 0) {
        r.ok = false;
        r.detail = QStringLiteral("cannot open ") + shown;
        return r;
    }
    const size_t chunkSize = 1024u * 1024u;
    const int maxChunks = 32;
    std::vector<unsigned char> buffer(chunkSize);
    size_t totalRead = 0;
    const auto t0 = Clock::now();
    for (int i = 0; i < maxChunks; ++i) {
        const ssize_t n = ::read(fd, buffer.data(), chunkSize);
        if (n <= 0)
            break;
        totalRead += size_t(n);
    }
    const auto t1 = Clock::now();
    ::close(fd);
    r.ms = elapsedMs(t0, t1);
    const double seconds = std::max(0.000001, elapsedS(t0, t1));
    const double mib = double(totalRead) / (1024.0 * 1024.0);
    r.value = mib / seconds;
    r.ok = totalRead >= 4u * 1024u * 1024u && r.value >= r.threshold;
    r.detail = QStringLiteral("%1 MiB of %2").arg(fmt1(mib), shown);
    if (totalRead < 4u * 1024u * 1024u)
        r.detail += QStringLiteral(" (file too small)");
    return r;
}

BenchResult benchProcessSpawn()
{
    BenchResult r;
    r.name = QStringLiteral("process_spawn");
    r.label = QStringLiteral("Process spawn");
    r.unit = QStringLiteral("ms");
    r.detail = QStringLiteral("fork + exec /bin/true, average of 5");
    r.threshold = 500.0;
    r.minDirection = false;
    const int runs = 5;
    double totalMs = 0.0;
    bool ok = true;
    for (int i = 0; i < runs; ++i) {
        const auto t0 = Clock::now();
        const pid_t pid = ::fork();
        if (pid == 0) {
            ::execl("/bin/true", "true", static_cast<char *>(nullptr));
            ::_exit(127);
        }
        if (pid < 0) {
            ok = false;
            break;
        }
        int status = 0;
        if (::waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
            ok = false;
            break;
        }
        totalMs += elapsedMs(t0, Clock::now());
    }
    r.ms = totalMs;
    r.value = ok ? totalMs / runs : 0.0;
    r.ok = ok && r.value <= r.threshold;
    if (!ok)
        r.detail += QStringLiteral(" (spawn failed)");
    return r;
}

BenchResult benchAppStart(const QString &selfExe)
{
    BenchResult r;
    r.name = QStringLiteral("app_start");
    r.label = QStringLiteral("App start");
    r.unit = QStringLiteral("ms");
    r.detail = QStringLiteral("xyldara-perf version, average of 3");
    r.threshold = 2000.0;
    r.minDirection = false;
    const int runs = 3;
    double totalMs = 0.0;
    bool ok = true;
    for (int i = 0; i < runs; ++i) {
        QProcess proc;
        const auto t0 = Clock::now();
        proc.start(selfExe, {QStringLiteral("version")});
        if (!proc.waitForStarted(3000) || !proc.waitForFinished(5000) || proc.exitStatus() != QProcess::NormalExit
            || proc.exitCode() != 0) {
            proc.kill();
            proc.waitForFinished(1000);
            ok = false;
            break;
        }
        totalMs += elapsedMs(t0, Clock::now());
    }
    r.ms = totalMs;
    r.value = ok ? totalMs / runs : 0.0;
    r.ok = ok && r.value <= r.threshold;
    if (!ok)
        r.detail += QStringLiteral(" (start failed)");
    return r;
}

QJsonObject runBenchmarksJson(double *durationMsOut = nullptr)
{
    const auto start = Clock::now();
    const QString selfExe = QCoreApplication::applicationFilePath();
    QList<BenchResult> results;
    results.append(benchCpuInt());
    results.append(benchCpuFloat());
    results.append(benchMemoryCopy());
    BenchResult tmpWrite, tmpRead;
    benchTmpfs(tmpWrite, tmpRead);
    results.append(tmpWrite);
    results.append(tmpRead);
    results.append(benchIsoRead());
    results.append(benchProcessSpawn());
    results.append(benchAppStart(selfExe));

    QJsonArray array;
    int passed = 0, failed = 0;
    for (const BenchResult &b : results) {
        array.append(benchToJson(b));
        if (b.ok)
            ++passed;
        else
            ++failed;
    }
    const double totalMs = elapsedMs(start, Clock::now());
    if (durationMsOut)
        *durationMsOut = round1(totalMs);
    QJsonObject out;
    out.insert(QStringLiteral("benchmarks"), array);
    out.insert(QStringLiteral("passed"), passed);
    out.insert(QStringLiteral("failed"), failed);
    out.insert(QStringLiteral("ok"), failed == 0 && passed == kBenchCount);
    out.insert(QStringLiteral("duration_ms"), round1(totalMs));
    return out;
}

// ------------------------------------------------------------------ history
QString historyPath()
{
    const QString env = qEnvironmentVariable("XYLDARA_PERF_HISTORY");
    return env.isEmpty() ? QString::fromLatin1(kHistoryDefault) : env;
}

QList<QJsonObject> historyLoad()
{
    QList<QJsonObject> entries;
    QFile file(historyPath());
    if (!file.open(QIODevice::ReadOnly))
        return entries;
    while (!file.atEnd()) {
        const QByteArray line = file.readLine().trimmed();
        if (line.isEmpty())
            continue;
        const QJsonDocument doc = QJsonDocument::fromJson(line);
        if (doc.isObject())
            entries.append(doc.object());
    }
    return entries;
}

QJsonObject historyEntry(const QJsonObject &report, const QString &source)
{
    QJsonObject e;
    e.insert(QStringLiteral("time"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    e.insert(QStringLiteral("source"), source);
    e.insert(QStringLiteral("passed"), report.value(QStringLiteral("passed")).toInt());
    e.insert(QStringLiteral("failed"), report.value(QStringLiteral("failed")).toInt());
    e.insert(QStringLiteral("ok"), report.value(QStringLiteral("ok")).toBool());
    e.insert(QStringLiteral("duration_ms"), round1(report.value(QStringLiteral("duration_ms")).toDouble()));
    const QJsonObject boot = report.value(QStringLiteral("boot")).toObject();
    e.insert(QStringLiteral("boot_total_s"), round1(boot.value(QStringLiteral("total_s")).toDouble(-1.0)));
    QJsonObject values;
    for (const QJsonValue &value : report.value(QStringLiteral("benchmarks")).toArray()) {
        const QJsonObject b = value.toObject();
        values.insert(b.value(QStringLiteral("name")).toString(), round1(b.value(QStringLiteral("value")).toDouble()));
    }
    e.insert(QStringLiteral("benchmarks"), values);
    return e;
}

bool historyAppend(const QJsonObject &report, const QString &source, int *totalOut)
{
    QList<QJsonObject> entries = historyLoad();
    entries.append(historyEntry(report, source));
    while (entries.size() > kHistoryMax)
        entries.removeFirst();
    const QString path = historyPath();
    const QFileInfo info(path);
    if (!info.absoluteDir().exists() && !QDir().mkpath(info.absolutePath()))
        return false;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    for (const QJsonObject &e : entries) {
        file.write(QJsonDocument(e).toJson(QJsonDocument::Compact));
        file.write("\n");
    }
    file.close();
    if (file.error() != QFileDevice::NoError)
        return false;
    if (totalOut)
        *totalOut = entries.size();
    return true;
}

QJsonObject historySaveInfo(const QJsonObject &report, bool save, const QString &source, int *totalOut)
{
    int entries = historyLoad().size();
    bool saved = false;
    if (save)
        saved = historyAppend(report, source, &entries);
    QJsonObject h;
    h.insert(QStringLiteral("saved"), saved);
    h.insert(QStringLiteral("no_save"), !save);
    h.insert(QStringLiteral("entries"), entries);
    h.insert(QStringLiteral("source"), source);
    if (totalOut)
        *totalOut = entries;
    return h;
}

QJsonObject historySummary()
{
    const QList<QJsonObject> entries = historyLoad();
    QJsonObject o;
    o.insert(QStringLiteral("path"), historyPath());
    o.insert(QStringLiteral("total"), entries.size());
    o.insert(QStringLiteral("last"), entries.isEmpty() ? QJsonValue(QJsonValue::Null)
                                                        : QJsonValue(entries.last()));
    return o;
}

// ------------------------------------------------------------- text output
QString systemTextLine(const QJsonObject &system)
{
    return QStringLiteral("XYLDARA_PERF_SYSTEM hostname=%1 kernel=%2 arch=%3 cpu=%4 cpu_count=%5 "
                          "memory_total_mib=%6 memory_available_mib=%7 memory_used_mib=%8 swap_total_mib=%9 "
                          "uptime_seconds=%10 load1=%11 root_total_gib=%12 root_free_gib=%13")
        .arg(cleanText(system.value(QStringLiteral("hostname")).toString()),
             cleanText(system.value(QStringLiteral("kernel")).toString()),
             cleanText(system.value(QStringLiteral("architecture")).toString()),
             quoteText(system.value(QStringLiteral("cpu_model")).toString()))
        .arg(system.value(QStringLiteral("cpu_count")).toInt())
        .arg(qint64(system.value(QStringLiteral("memory_total_mib")).toDouble()))
        .arg(qint64(system.value(QStringLiteral("memory_available_mib")).toDouble()))
        .arg(qint64(system.value(QStringLiteral("memory_used_mib")).toDouble()))
        .arg(qint64(system.value(QStringLiteral("swap_total_mib")).toDouble()))
        .arg(qint64(system.value(QStringLiteral("uptime_seconds")).toDouble()))
        .arg(fmt2(system.value(QStringLiteral("load1")).toDouble()))
        .arg(fmt1(system.value(QStringLiteral("root_total_gib")).toDouble()))
        .arg(fmt1(system.value(QStringLiteral("root_free_gib")).toDouble()));
}

QString bootTextLine(const QJsonObject &boot)
{
    const QJsonArray services = boot.value(QStringLiteral("services")).toArray();
    return QStringLiteral("XYLDARA_PERF_BOOT analyze=%1 kernel_s=%2 userspace_s=%3 initrd_s=%4 firmware_s=%5 "
                          "loader_s=%6 total_s=%7 graphical_target_s=%8 services=%9")
        .arg(boot.value(QStringLiteral("analyze_ok")).toBool() ? 1 : 0)
        .arg(fmt1(boot.value(QStringLiteral("kernel_s")).toDouble()))
        .arg(fmt1(boot.value(QStringLiteral("userspace_s")).toDouble()))
        .arg(fmt1(boot.value(QStringLiteral("initrd_s")).toDouble()))
        .arg(fmt1(boot.value(QStringLiteral("firmware_s")).toDouble()))
        .arg(fmt1(boot.value(QStringLiteral("loader_s")).toDouble()))
        .arg(fmt1(boot.value(QStringLiteral("total_s")).toDouble()))
        .arg(fmt1(boot.value(QStringLiteral("graphical_target_s")).toDouble()))
        .arg(services.size());
}

QStringList benchTextLines(const QJsonObject &report)
{
    QStringList lines;
    for (const QJsonValue &value : report.value(QStringLiteral("benchmarks")).toArray()) {
        const QJsonObject b = value.toObject();
        lines.append(QStringLiteral("XYLDARA_PERF_BENCH name=%1 value=%2 unit=%3 threshold=%4 ok=%5 ms=%6")
                         .arg(b.value(QStringLiteral("name")).toString(), fmt1(b.value(QStringLiteral("value")).toDouble()),
                              b.value(QStringLiteral("unit")).toString(),
                              fmt1(b.value(QStringLiteral("threshold")).toDouble()),
                              b.value(QStringLiteral("ok")).toBool() ? QStringLiteral("1") : QStringLiteral("0"),
                              fmt1(b.value(QStringLiteral("ms")).toDouble())));
    }
    lines.append(QStringLiteral("XYLDARA_PERF_REPORT ok=%1 passed=%2 failed=%3 duration_ms=%4")
                     .arg(report.value(QStringLiteral("ok")).toBool() ? QStringLiteral("1") : QStringLiteral("0"))
                     .arg(report.value(QStringLiteral("passed")).toInt())
                     .arg(report.value(QStringLiteral("failed")).toInt())
                     .arg(fmt1(report.value(QStringLiteral("duration_ms")).toDouble())));
    return lines;
}

QJsonObject buildInfoJson()
{
    QJsonObject o;
    o.insert(QStringLiteral("ok"), true);
    o.insert(QStringLiteral("tool"), toolInfo());
    o.insert(QStringLiteral("system"), systemInfo());
    o.insert(QStringLiteral("boot"), bootInfo());
    o.insert(QStringLiteral("history"), historySummary());
    return o;
}

QJsonObject buildBenchJson(bool save, const QString &source)
{
    QJsonObject o;
    double duration = 0.0;
    const QJsonObject bench = runBenchmarksJson(&duration);
    o.insert(QStringLiteral("ok"), bench.value(QStringLiteral("ok")).toBool());
    o.insert(QStringLiteral("tool"), toolInfo());
    o.insert(QStringLiteral("system"), systemInfo());
    o.insert(QStringLiteral("boot"), bootInfo());
    o.insert(QStringLiteral("benchmarks"), bench.value(QStringLiteral("benchmarks")));
    o.insert(QStringLiteral("passed"), bench.value(QStringLiteral("passed")));
    o.insert(QStringLiteral("failed"), bench.value(QStringLiteral("failed")));
    o.insert(QStringLiteral("duration_ms"), bench.value(QStringLiteral("duration_ms")));
    o.insert(QStringLiteral("history"), historySaveInfo(o, save, source, nullptr));
    return o;
}

QJsonObject buildReportJson()
{
    QJsonObject o;
    double duration = 0.0;
    const QJsonObject bench = runBenchmarksJson(&duration);
    o.insert(QStringLiteral("ok"), bench.value(QStringLiteral("ok")).toBool());
    o.insert(QStringLiteral("tool"), toolInfo());
    o.insert(QStringLiteral("system"), systemInfo());
    o.insert(QStringLiteral("boot"), bootInfo());
    o.insert(QStringLiteral("benchmarks"), bench.value(QStringLiteral("benchmarks")));
    o.insert(QStringLiteral("passed"), bench.value(QStringLiteral("passed")));
    o.insert(QStringLiteral("failed"), bench.value(QStringLiteral("failed")));
    o.insert(QStringLiteral("duration_ms"), bench.value(QStringLiteral("duration_ms")));
    return o;
}

// -------------------------------------------------------------------- CLI
void printUsage(FILE *out)
{
    fprintf(out, "xyldara-perf %s (Xyldara Performance, XYLDARA OS)\n", kVersion);
    fprintf(out, "Usage:\n");
    fprintf(out, "  xyldara-perf                         open the Xyldara Performance window\n");
    fprintf(out, "  xyldara-perf version\n");
    fprintf(out, "  xyldara-perf info [--json]           boot time, system snapshot, history summary\n");
    fprintf(out, "  xyldara-perf bench [--json] [--no-save]\n");
    fprintf(out, "                                       system snapshot and 8 local benchmarks;\n");
    fprintf(out, "                                       saves one benchmark history line\n");
    fprintf(out, "  xyldara-perf report [--json]         info, benchmarks, and thresholds (no history)\n");
    fprintf(out, "  xyldara-perf history [--json] [--limit N] [--clear]\n");
    fprintf(out, "                                       benchmark history, newest first (default limit 10)\n");
}

int runCli(const QStringList &args)
{
    if (args.size() < 2) {
        printUsage(stderr);
        return Usage;
    }
    const QString cmd = args.at(1);
    if (cmd == QLatin1String("version") || cmd == QLatin1String("--version")) {
        printOut(QStringLiteral("xyldara-perf %1 (Xyldara Performance, XYLDARA OS)").arg(QString::fromLatin1(kVersion)));
        return Ok;
    }
    if (cmd == QLatin1String("help") || cmd == QLatin1String("--help") || cmd == QLatin1String("-h")) {
        printUsage(stdout);
        return Ok;
    }
    if (cmd == QLatin1String("info")) {
        bool json = false;
        for (int i = 2; i < args.size(); ++i) {
            if (args.at(i) == QLatin1String("--json"))
                json = true;
            else {
                printErr(QStringLiteral("unknown option: %1").arg(args.at(i)));
                return Usage;
            }
        }
        const QJsonObject result = buildInfoJson();
        if (json) {
            printOut(QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Indented)).trimmed());
        } else {
            const QJsonObject tool = result.value(QStringLiteral("tool")).toObject();
            printOut(QStringLiteral("XYLDARA_PERF_INFO name=%1 version=%2")
                         .arg(quoteText(tool.value(QStringLiteral("name")).toString()),
                              tool.value(QStringLiteral("version")).toString()));
            printOut(systemTextLine(result.value(QStringLiteral("system")).toObject()));
            printOut(bootTextLine(result.value(QStringLiteral("boot")).toObject()));
        }
        return Ok;
    }
    if (cmd == QLatin1String("bench") || cmd == QLatin1String("report")) {
        const bool benchCmd = cmd == QLatin1String("bench");
        bool json = false;
        bool save = true;
        for (int i = 2; i < args.size(); ++i) {
            const QString a = args.at(i);
            if (a == QLatin1String("--json")) {
                json = true;
            } else if (a == QLatin1String("--no-save") && benchCmd) {
                save = false;
            } else {
                printErr(QStringLiteral("unknown option: %1").arg(a));
                return Usage;
            }
        }
        const QJsonObject result = benchCmd ? buildBenchJson(save, QStringLiteral("cli")) : buildReportJson();
        if (json) {
            printOut(QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Indented)).trimmed());
        } else {
            const QJsonObject tool = result.value(QStringLiteral("tool")).toObject();
            printOut(QStringLiteral("XYLDARA_PERF_INFO name=%1 version=%2")
                         .arg(quoteText(tool.value(QStringLiteral("name")).toString()),
                              tool.value(QStringLiteral("version")).toString()));
            printOut(systemTextLine(result.value(QStringLiteral("system")).toObject()));
            if (result.contains(QStringLiteral("boot")))
                printOut(bootTextLine(result.value(QStringLiteral("boot")).toObject()));
            if (result.contains(QStringLiteral("benchmarks"))) {
                for (const QString &line : benchTextLines(result))
                    printOut(line);
            }
            if (benchCmd) {
                const QJsonObject h = result.value(QStringLiteral("history")).toObject();
                printOut(QStringLiteral("XYLDARA_PERF_HISTORY_SAVED saved=%1 entries=%2 source=%3")
                             .arg(h.value(QStringLiteral("saved")).toBool() ? QStringLiteral("1") : QStringLiteral("0"))
                             .arg(h.value(QStringLiteral("entries")).toInt())
                             .arg(h.value(QStringLiteral("source")).toString()));
            }
        }
        return result.value(QStringLiteral("ok")).toBool() ? Ok : ThresholdFailed;
    }
    if (cmd == QLatin1String("history")) {
        bool json = false;
        bool clear = false;
        int limit = 10;
        for (int i = 2; i < args.size(); ++i) {
            const QString a = args.at(i);
            if (a == QLatin1String("--json")) {
                json = true;
            } else if (a == QLatin1String("--clear")) {
                clear = true;
            } else if (a == QLatin1String("--limit")) {
                if (i + 1 >= args.size()) {
                    printErr(QStringLiteral("missing value for --limit"));
                    return Usage;
                }
                bool okNum = false;
                limit = args.at(++i).toInt(&okNum);
                if (!okNum || limit < 1 || limit > kHistoryMax) {
                    printErr(QStringLiteral("--limit must be 1..%1").arg(kHistoryMax));
                    return Usage;
                }
            } else {
                printErr(QStringLiteral("unknown option: %1").arg(a));
                return Usage;
            }
        }
        if (clear) {
            const QString path = historyPath();
            if (QFileInfo::exists(path) && !QFile::remove(path)) {
                printErr(QStringLiteral("cannot remove %1").arg(path));
                return OpFailed;
            }
            if (json) {
                QJsonObject o;
                o.insert(QStringLiteral("ok"), true);
                o.insert(QStringLiteral("tool"), toolInfo());
                o.insert(QStringLiteral("cleared"), true);
                o.insert(QStringLiteral("path"), path);
                o.insert(QStringLiteral("total"), 0);
                o.insert(QStringLiteral("count"), 0);
                o.insert(QStringLiteral("entries"), QJsonArray());
                printOut(QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Indented)).trimmed());
            } else {
                printOut(QStringLiteral("XYLDARA_PERF_HISTORY_CLEARED ok=1 path=%1").arg(quoteText(path)));
            }
            return Ok;
        }
        const QList<QJsonObject> all = historyLoad();
        QList<QJsonObject> shown;
        for (int i = all.size() - 1; i >= 0 && shown.size() < limit; --i)
            shown.append(all.at(i));
        if (json) {
            QJsonArray arr;
            for (const QJsonObject &e : shown)
                arr.append(e);
            QJsonObject o;
            o.insert(QStringLiteral("ok"), true);
            o.insert(QStringLiteral("tool"), toolInfo());
            o.insert(QStringLiteral("path"), historyPath());
            o.insert(QStringLiteral("total"), all.size());
            o.insert(QStringLiteral("count"), shown.size());
            o.insert(QStringLiteral("entries"), arr);
            printOut(QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Indented)).trimmed());
        } else {
            printOut(QStringLiteral("XYLDARA_PERF_HISTORY entries=%1 shown=%2")
                         .arg(all.size())
                         .arg(shown.size()));
            int idx = 0;
            for (const QJsonObject &e : shown) {
                ++idx;
                printOut(QStringLiteral("XYLDARA_PERF_HISTORY_ENTRY index=%1 time=%2 source=%3 "
                                        "passed=%4 failed=%5 ok=%6 duration_ms=%7 boot_total_s=%8")
                             .arg(idx)
                             .arg(e.value(QStringLiteral("time")).toString(),
                                  e.value(QStringLiteral("source")).toString())
                             .arg(e.value(QStringLiteral("passed")).toInt())
                             .arg(e.value(QStringLiteral("failed")).toInt())
                             .arg(e.value(QStringLiteral("ok")).toBool() ? QStringLiteral("1")
                                                                          : QStringLiteral("0"))
                             .arg(fmt1(e.value(QStringLiteral("duration_ms")).toDouble()))
                             .arg(fmt1(e.value(QStringLiteral("boot_total_s")).toDouble())));
            }
            printOut(QStringLiteral("XYLDARA_PERF_HISTORY_END entries=%1").arg(all.size()));
        }
        return Ok;
    }
    printErr(QStringLiteral("unknown command: %1").arg(cmd));
    printUsage(stderr);
    return Usage;
}

} // namespace

class PerfBackend : public QObject
{
    Q_OBJECT
public:
    explicit PerfBackend(QObject *parent = nullptr) : QObject(parent) {}

    Q_INVOKABLE QString refresh()
    {
        const QJsonObject system = systemInfo();
        const QJsonObject boot = bootInfo();
        const QJsonObject history = historySummary();
        const double total = boot.value(QStringLiteral("total_s")).toDouble(-1.0);
        if (!m_readyPrinted) {
            printOut(QStringLiteral("XYLDARA_PERF_READY version=%1 boot_total_s=%2 cpu_count=%3 memory_total_mib=%4 benchmarks=%5 "
                                    "history=%6")
                         .arg(QString::fromLatin1(kVersion), fmt1(total))
                         .arg(system.value(QStringLiteral("cpu_count")).toInt())
                         .arg(qint64(system.value(QStringLiteral("memory_total_mib")).toDouble()))
                         .arg(kBenchCount)
                         .arg(history.value(QStringLiteral("total")).toInt()));
            m_readyPrinted = true;
        }
        QJsonObject o;
        o.insert(QStringLiteral("ok"), true);
        o.insert(QStringLiteral("infoOk"), true);
        o.insert(QStringLiteral("system"), system);
        o.insert(QStringLiteral("boot"), boot);
        o.insert(QStringLiteral("history"), history);
        o.insert(QStringLiteral("message"),
                 total > 0.0 ? QStringLiteral("Ready. Boot total %1 s. Press Run benchmarks.").arg(fmt1(total))
                             : QStringLiteral("Ready. Boot time is unavailable. Press Run benchmarks."));
        return compactString(o);
    }

    Q_INVOKABLE QString run()
    {
        const QJsonObject report = buildReportJson();
        const bool ok = report.value(QStringLiteral("ok")).toBool();
        const int passed = report.value(QStringLiteral("passed")).toInt();
        const int failed = report.value(QStringLiteral("failed")).toInt();
        int entries = 0;
        historySaveInfo(report, true, QStringLiteral("window"), &entries);
        printOut(QStringLiteral("XYLDARA_PERF_RUN ok=%1 passed=%2 failed=%3 duration_ms=%4 history=%5")
                     .arg(ok ? QStringLiteral("1") : QStringLiteral("0"))
                     .arg(passed)
                     .arg(failed)
                     .arg(fmt1(report.value(QStringLiteral("duration_ms")).toDouble()))
                     .arg(entries));
        const double total = report.value(QStringLiteral("boot")).toObject().value(QStringLiteral("total_s")).toDouble(-1.0);
        QString message;
        if (ok)
            message = total > 0.0
                          ? QStringLiteral("All %1 benchmarks are within the test thresholds. Boot total %2 s.").arg(passed).arg(fmt1(total))
                          : QStringLiteral("All %1 benchmarks are within the test thresholds.").arg(passed);
        else
            message = QStringLiteral("%1 of %2 benchmarks failed the test thresholds.").arg(failed).arg(passed + failed);
        QJsonObject o;
        o.insert(QStringLiteral("ok"), true);
        o.insert(QStringLiteral("statusOk"), ok);
        o.insert(QStringLiteral("reportOk"), ok);
        o.insert(QStringLiteral("system"), report.value(QStringLiteral("system")));
        o.insert(QStringLiteral("boot"), report.value(QStringLiteral("boot")));
        o.insert(QStringLiteral("benchmarks"), report.value(QStringLiteral("benchmarks")));
        o.insert(QStringLiteral("passed"), passed);
        o.insert(QStringLiteral("failed"), failed);
        o.insert(QStringLiteral("duration_ms"), report.value(QStringLiteral("duration_ms")));
        o.insert(QStringLiteral("history"), historySummary());
        o.insert(QStringLiteral("message"), message);
        return compactString(o);
    }

private:
    bool m_readyPrinted = false;
};

int main(int argc, char **argv)
{
    if (argc > 1) {
        QCoreApplication app(argc, argv);
        app.setApplicationName(QStringLiteral("xyldara-perf"));
        app.setApplicationVersion(QString::fromLatin1(kVersion));
        return runCli(app.arguments());
    }

    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("xyldara-perf"));
    app.setApplicationDisplayName(QStringLiteral("Xyldara Performance"));
    app.setApplicationVersion(QString::fromLatin1(kVersion));
    app.setOrganizationName(QStringLiteral("YeeYeeDevelopment"));

    QFont font(QStringLiteral("DejaVu Sans"));
    font.setPointSize(10);
    app.setFont(font);

    QString qmlDir = qEnvironmentVariable("XYLDARA_PERF_QML");
    if (qmlDir.isEmpty())
        qmlDir = QString::fromLatin1(kQmlDefault);
    const QUrl url = QUrl::fromLocalFile(QDir(qmlDir).filePath(QStringLiteral("main.qml")));
    if (!QFileInfo::exists(url.toLocalFile())) {
        printErr(QStringLiteral("main.qml not found in %1").arg(qmlDir));
        return OpFailed;
    }

    PerfBackend backend;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("perf"), &backend);
    QObject::connect(&engine, &QQmlApplicationEngine::warnings, &app,
                     [](const QList<QQmlError> &warnings) {
                         for (const QQmlError &warning : warnings) {
                             printErr(QStringLiteral("QML: %1").arg(warning.toString()));
                             printOut(QStringLiteral("XYLDARA_PERF_ERROR qml"));
                         }
                     });
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreated, &app,
        [url](QObject *object, const QUrl &objectUrl) {
            if (!object && objectUrl == url) {
                qCritical() << "xyldara-perf: failed to load" << url.toString();
                printOut(QStringLiteral("XYLDARA_PERF_ERROR qml load failed"));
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
