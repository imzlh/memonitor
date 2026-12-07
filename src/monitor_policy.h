#pragma once

#include <chrono>
#include <cstdint>
#include <limits>

namespace memonitor {

constexpr unsigned kWarningPercent = 30U;

inline std::uint64_t warningThresholdBytes(std::uint64_t totalBytes, unsigned percent = kWarningPercent)
{
    return totalBytes / 100U * percent
        + (totalBytes % 100U) * percent / 100U;
}

inline bool exceedsWarningThreshold(std::uint64_t valueBytes, std::uint64_t totalBytes,
                                    unsigned percent = kWarningPercent)
{
    if (totalBytes == 0) {
        return false;
    }

    return valueBytes > warningThresholdBytes(totalBytes, percent);
}

inline bool exceedsAbnormalGrowthThreshold(std::uint64_t previousBytes, std::uint64_t currentBytes,
                                           std::uint64_t totalBytes, unsigned percent)
{
    if (totalBytes == 0 || currentBytes <= previousBytes || percent == 0 || percent > 100) {
        return false;
    }

    std::uint64_t threshold = warningThresholdBytes(totalBytes, percent);
    if ((totalBytes % 100U) * percent % 100U != 0U) {
        ++threshold;
    }
    return threshold != 0 && currentBytes - previousBytes >= threshold;
}

inline bool withinProtectionWindow(std::chrono::steady_clock::time_point startedAt,
                                   std::chrono::steady_clock::time_point now,
                                   std::chrono::milliseconds maximumAge)
{
    return startedAt != std::chrono::steady_clock::time_point{} && startedAt <= now
        && now - startedAt <= maximumAge;
}

inline bool withinBootTimeWindow(std::uint64_t startedTicks, std::uint64_t nowTicks,
                                 std::uint64_t maximumAgeTicks)
{
    return startedTicks != 0 && nowTicks >= startedTicks
        && nowTicks - startedTicks <= maximumAgeTicks;
}

inline bool processStartedBetweenSamples(std::uint64_t startTimeTicks, std::uint64_t previousBootTimeTicks,
                                         std::uint64_t currentBootTimeTicks, std::uint64_t finishedBootTimeTicks)
{
    return previousBootTimeTicks != 0 && currentBootTimeTicks > previousBootTimeTicks
        && finishedBootTimeTicks >= currentBootTimeTicks
        && startTimeTicks > previousBootTimeTicks && startTimeTicks <= finishedBootTimeTicks;
}

inline bool eligibleForAbnormalGrowthProtection(std::int64_t pid, std::int64_t monitorPid,
                                                std::uint64_t uid, std::uint64_t effectiveUid,
                                                std::uint64_t startTimeTicks, bool pssExact)
{
    if (pid <= 0 || pid == monitorPid || uid == 0 || uid == std::numeric_limits<std::uint64_t>::max()
        || startTimeTicks == 0 || !pssExact) {
        return false;
    }
    return effectiveUid != 0 && uid == effectiveUid;
}

inline bool belowAvailableThreshold(std::uint64_t valueBytes, std::uint64_t totalBytes, unsigned percent)
{
    if (totalBytes == 0) {
        return false;
    }

    const std::uint64_t threshold = warningThresholdBytes(totalBytes, percent);
    return valueBytes < threshold
        || (valueBytes == threshold && (totalBytes % 100U) * percent % 100U != 0U);
}

inline bool memoryPressureWarrantsTermination(std::uint64_t availableBytes, std::uint64_t totalBytes,
                                               bool pressureReadable, double someAverage, double fullAverage)
{
    if (totalBytes == 0 || availableBytes > totalBytes) {
        return false;
    }
    if (belowAvailableThreshold(availableBytes, totalBytes, 10U)) {
        return true;
    }
    return pressureReadable && someAverage >= 0.0 && someAverage <= 100.0
        && fullAverage >= 0.0 && fullAverage <= 100.0
        && (someAverage >= 25.0 || fullAverage >= 1.0);
}

} // namespace memonitor
