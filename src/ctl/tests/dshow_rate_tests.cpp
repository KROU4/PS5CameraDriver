#include "../dshowratelogic.h"
#include <cstdio>

namespace {
int checks = 0;
int failures = 0;

void Check(bool result, const char* text)
{
    ++checks;
    if (!result) {
        ++failures;
        std::fprintf(stderr, "%s\n", text);
    }
}
}  // namespace

int main()
{
    using ps5cam::dshow::AcceptsFullHd;
    using ps5cam::dshow::CompatibleRate;

    Check(AcceptsFullHd(true, 1920, 1080, 1920, 1080),
        "accepts a capture pin fixed at 1920x1080");
    Check(AcceptsFullHd(true, 1280, 720, 3840, 2160),
        "accepts a capture pin whose size range contains 1920x1080");
    Check(!AcceptsFullHd(false, 1920, 1080, 1920, 1080),
        "rejects a preview or still pin even when it supports 1920x1080");
    Check(!AcceptsFullHd(true, 1921, 1080, 3840, 1080),
        "rejects 1920x1080 when the minimum width exceeds 1920");
    Check(!AcceptsFullHd(true, 1280, 1080, 1919, 1080),
        "rejects 1920x1080 when the maximum width is below 1920");
    Check(!AcceptsFullHd(true, 1920, 1081, 1920, 2160),
        "rejects 1920x1080 when the minimum height exceeds 1080");
    Check(!AcceptsFullHd(true, 1920, 720, 1920, 1079),
        "rejects 1920x1080 when the maximum height is below 1080");

    Check(CompatibleRate(60, 166666, 166667) == 600000u,
        "keeps exactly 60 fps when both nearest intervals are allowed");
    Check(CompatibleRate(60, 166667, 166667) == 599998u,
        "selects 59.9998 fps for an interval pinned at 166667 ticks");
    Check(CompatibleRate(60, 166665, 166665) == 600006u,
        "selects 60.0006 fps for an interval one tick below the truncated 60 fps interval");
    Check(CompatibleRate(30, 333333, 333333) == 300000u,
        "keeps exactly 30 fps for an interval pinned at 333333 ticks");
    Check(CompatibleRate(30, 333334, 333334) == 299999u,
        "selects 29.9999 fps for an interval pinned at 333334 ticks");
    Check(!CompatibleRate(60, 166668, 166668),
        "rejects an interval outside the one-tick allowance");
    Check(!CompatibleRate(60, 166667, 166666), "rejects a reversed interval range");
    Check(!CompatibleRate(60, 0, 166666), "rejects a zero minimum interval");
    Check(!CompatibleRate(60, -1, 166666), "rejects a negative minimum interval");
    Check(!CompatibleRate(0, 166666, 166667), "rejects zero nominal fps");
    Check(!CompatibleRate(24, 416666, 416667), "rejects unsupported nominal 24 fps");
    Check(!CompatibleRate(120, 83333, 83334), "rejects unsupported nominal 120 fps");

    std::printf("DirectShow rate: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
