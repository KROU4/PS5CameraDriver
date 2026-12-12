#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>

namespace ps5cam::dshow {

inline constexpr std::uint32_t kRateScale = 10'000;

inline constexpr bool AcceptsFullHd(bool capturePin, long minWidth, long minHeight, long maxWidth, long maxHeight)
{
    return capturePin && minWidth <= 1920 && 1920 <= maxWidth && minHeight <= 1080 && 1080 <= maxHeight;
}

inline std::optional<std::uint32_t> CompatibleRate(unsigned nominalFps, std::int64_t minInterval,
                                                   std::int64_t maxInterval)
{
    if ((nominalFps != 30 && nominalFps != 60) || minInterval <= 0 || maxInterval < minInterval)
        return std::nullopt;

    constexpr std::int64_t ticksPerSecond = 10'000'000;
    constexpr std::int64_t scaledTicksPerSecond = ticksPerSecond * kRateScale;
    // FFmpeg's DirectShow input converts its requested rate to a 100 ns period with integer division.
    const std::int64_t requested = ticksPerSecond / nominalFps;
    const std::int64_t closest = std::clamp(requested, minInterval, maxInterval);
    if (closest == requested) return nominalFps * kRateScale;
    if (closest < requested - 1 || closest > requested + 1) return std::nullopt;

    const auto rate = static_cast<std::uint32_t>(scaledTicksPerSecond / closest);
    if (scaledTicksPerSecond / rate != closest) return std::nullopt;
    return rate;
}

}  // namespace ps5cam::dshow
