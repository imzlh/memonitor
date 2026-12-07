#include "snapshot_dump.h"

#include "memory_sampler.h"

#include <QStringList>
#include <QTextStream>

#include <algorithm>
#include <cstdint>

namespace {

QString formatBytes(std::uint64_t bytes)
{
    static const QStringList units{QStringLiteral("B"), QStringLiteral("KiB"), QStringLiteral("MiB"), QStringLiteral("GiB"), QStringLiteral("TiB")};
    double value = static_cast<double>(bytes);
    int unit = 0;
    while (value >= 1024.0 && unit + 1 < units.size()) {
        value /= 1024.0;
        ++unit;
    }
    const int decimals = unit == 0 ? 0 : (value >= 100.0 ? 0 : (value >= 10.0 ? 1 : 2));
    return QStringLiteral("%1 %2").arg(QString::number(value, 'f', decimals), units.at(unit));
}

QString formatPercent(std::uint64_t value, std::uint64_t total)
{
    if (total == 0) {
        return QStringLiteral("unavailable");
    }
    const double percent = static_cast<double>(value) * 100.0 / static_cast<double>(total);
    return QStringLiteral("%1%").arg(QString::number(percent, 'f', percent >= 10.0 ? 1 : 2));
}

} // namespace

namespace memonitor {

bool writeSnapshot(QTextStream& out, const MemorySnapshot& snapshot)
{
    out << "Memory: " << (snapshot.memoryInfoComplete ? formatBytes(snapshot.memoryUsedBytes) : QStringLiteral("unavailable"))
        << " / " << (snapshot.memoryInfoComplete ? formatBytes(snapshot.memoryTotalBytes) : QStringLiteral("unavailable"))
        << " (estimated available " << (snapshot.memoryInfoComplete ? formatBytes(snapshot.memoryAvailableBytes) : QStringLiteral("unavailable"))
        << ", free " << (snapshot.memoryFreeReadable ? formatBytes(snapshot.memoryFreeBytes) : QStringLiteral("unavailable")) << ")\n";
    if (snapshot.swapInfoComplete && snapshot.swapTotalBytes == 0) {
        out << "Swap:   not enabled\n";
    } else {
        out << "Swap:   " << (snapshot.swapInfoComplete ? formatBytes(snapshot.swapUsedBytes) : QStringLiteral("unavailable"))
            << " / " << (snapshot.swapInfoComplete ? formatBytes(snapshot.swapTotalBytes) : QStringLiteral("unavailable"))
            << " (free " << (snapshot.swapInfoComplete ? formatBytes(snapshot.swapFreeBytes) : QStringLiteral("unavailable")) << ")\n";
    }
    const MemoryDiskUsage& tmpUsage = snapshot.tmpPathUsage;
    out << "Memory disk /tmp: ";
    if (!snapshot.memoryDisksReadable) {
        out << "unavailable (mount information unreadable)\n";
    } else if (!snapshot.memoryDiskTmpPathReadable) {
        out << "unavailable (cannot identify visible mount for /tmp)\n";
    } else if (!tmpUsage.tmpfs) {
        out << "not tmpfs (visible mount is not tmpfs)\n";
    } else if (!tmpUsage.readable || tmpUsage.totalBytes == 0) {
        out << "unavailable (filesystem statistics unreadable)\n";
    } else {
        out << formatPercent(tmpUsage.usedBytes, tmpUsage.totalBytes)
            << " used, " << formatBytes(tmpUsage.usedBytes) << " / " << formatBytes(tmpUsage.totalBytes)
            << " (available " << formatBytes(tmpUsage.availableBytes) << ")";
        if (tmpUsage.filesystemMountPoint != QStringLiteral("/tmp")) {
            out << " [filesystem mounted at " << tmpUsage.filesystemMountPoint << "; entire filesystem usage]";
        }
        out << "\n";
    }
    for (const MemoryDiskUsage& disk : snapshot.memoryDisks) {
        if (!disk.tmpfs || disk.mountPoint == tmpUsage.filesystemMountPoint) {
            continue;
        }
        out << "tmpfs " << disk.mountPoint << ": ";
        if (!disk.readable || disk.totalBytes == 0) {
            out << "unavailable\n";
        } else {
            out << formatPercent(disk.usedBytes, disk.totalBytes)
                << " used, " << formatBytes(disk.usedBytes) << " / " << formatBytes(disk.totalBytes)
                << " (available " << formatBytes(disk.availableBytes) << ")\n";
        }
    }
    out << "Memory PSI (avg10): some="
        << (snapshot.memoryPressureReadable ? QString::number(snapshot.memoryPressureSomeAvg10, 'f', 2) + QStringLiteral("%") : QStringLiteral("unavailable"))
        << ", full="
        << (snapshot.memoryPressureReadable ? QString::number(snapshot.memoryPressureFullAvg10, 'f', 2) + QStringLiteral("%") : QStringLiteral("unavailable")) << "\n";
    out << "OOM kills since boot: "
        << (snapshot.oomKillCountReadable ? QString::number(static_cast<qulonglong>(snapshot.oomKillCount)) : QStringLiteral("unavailable")) << "\n";
    for (const ZramDevice& device : snapshot.zramDevices) {
        out << "zram " << device.name << ": mem_used_total=" << (device.statisticsReadable ? formatBytes(device.memoryUsedBytes) : QStringLiteral("unavailable"))
            << ", orig_data=" << (device.statisticsReadable ? formatBytes(device.originalDataBytes) : QStringLiteral("unavailable"))
            << ", compr_data=" << (device.statisticsReadable ? formatBytes(device.compressedDataBytes) : QStringLiteral("unavailable"))
            << ", failed_writes=" << (device.ioStatisticsReadable ? QString::number(static_cast<qulonglong>(device.failedWrites)) : QStringLiteral("unavailable"))
            << ", algorithm=" << device.compressionAlgorithm << "\n";
    }
    out << "Processes: " << snapshot.processes.size() << ", skipped=" << snapshot.processesSkipped << "\n";
    const int count = static_cast<int>(std::min<qsizetype>(10, snapshot.processes.size()));
    for (int index = 0; index < count; ++index) {
        const ProcessMemory& process = snapshot.processes.at(index);
        out << process.pid << "\t" << process.name << "\tPSS=" << formatBytes(process.pssBytes)
            << "\tSwapPss=" << formatBytes(process.swapPssBytes)
            << "\tPSSExact=" << (process.pssExact ? "yes" : "no")
            << "\tSwapPssExact=" << (process.swapPssExact ? "yes" : "no")
            << "\tFootprint=" << formatBytes(process.footprintBytes()) << "\n";
    }
    out.flush();
    return out.status() == QTextStream::Ok;
}

} // namespace memonitor
