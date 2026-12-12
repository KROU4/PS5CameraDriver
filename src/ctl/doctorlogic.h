#pragma once

#include <array>
#include <cmath>
#include <optional>
#include <string_view>

#include "../common/latencyreader.h"

namespace ps5cam::doctor {

using Version = std::array<unsigned, 4>;

inline std::optional<Version> ParseVersion(std::wstring_view text)
{
    Version result = {};
    for (size_t i = 0; i < result.size(); ++i) {
        size_t digits = 0;
        while (digits < text.size() && text[digits] >= L'0' && text[digits] <= L'9') {
            result[i] = result[i] * 10 + (text[digits++] - L'0');
            if (result[i] > 65535) return std::nullopt;
        }
        if (!digits) return std::nullopt;
        text.remove_prefix(digits);
        if (text.empty()) return i >= 2 ? std::optional(result) : std::nullopt;
        if (text.front() != L'.') return std::nullopt;
        text.remove_prefix(1);
    }
    return std::nullopt;
}

enum class Arguments { Capture, NoCapture, Help, Invalid };

inline Arguments ParseArguments(int argc, wchar_t* const* argv)
{
    if (!argc) return Arguments::Capture;
    if (argc != 1 || !argv || !argv[0]) return Arguments::Invalid;
    const std::wstring_view arg = argv[0];
    if (arg == L"--no-capture") return Arguments::NoCapture;
    if (arg == L"--help" || arg == L"-h" || arg == L"/?") return Arguments::Help;
    return Arguments::Invalid;
}

// Read the explicitly configured mode, if available.
std::optional<bool> ReadConfiguredDeviceMft();

constexpr bool AllowsRawCapture(std::optional<bool> configuredDeviceMft, bool physicalCameraHidden)
{
    return configuredDeviceMft != false && !physicalCameraHidden;
}

struct BlackFrames {
    unsigned inspected = 0, nearBlack = 0;

    void Add(unsigned dark, unsigned sampled)
    {
        if (!sampled || dark > sampled) return;
        ++inspected;
        if (uint64_t(dark) * 100 >= uint64_t(sampled) * 98) ++nearBlack;
    }

    bool MostlyBlack() const
    {
        return inspected >= 5 && uint64_t(nearBlack) * 100 >= uint64_t(inspected) * 90;
    }
};

enum class DelayOrigin { Driver, Device };

struct DelayTail {
    explicit DelayTail(DelayOrigin origin = DelayOrigin::Driver) : m_origin(origin) {}

    unsigned observed = 0, over100ms = 0;
    SampleLatency worst;

    std::optional<double> Delay(const SampleLatency& sample) const
    {
        return m_origin == DelayOrigin::Device ? sample.deviceToApp : sample.driverToApp;
    }

    void Add(const SampleLatency& sample)
    {
        const auto delay = Delay(sample);
        if (!delay || !std::isfinite(*delay) || *delay < 0) return;
        ++observed;
        if (*delay > 100) ++over100ms;
        if (*delay > Delay(worst).value_or(-1)) worst = sample;
    }

private:
    DelayOrigin m_origin;
};

}  // namespace ps5cam::doctor
