#include "../doctorlogic.h"
#include <cstdio>
#include <limits>

namespace {
using namespace ps5cam::doctor;

int checks = 0, failures = 0;

void Check(bool result, const char* text)
{
    ++checks;
    if (!result) {
        ++failures;
        std::fprintf(stderr, "%s\n", text);
    }
}

void CheckVersionParsing()
{
    Check(ParseVersion(L"1.2.9") == Version{1, 2, 9, 0},
        "defaults a missing fourth version component to zero");
    Check(ParseVersion(L"1.2.9.4") == Version{1, 2, 9, 4},
        "preserves the fourth version component");
    Check(ParseVersion(L"1.2.10") > ParseVersion(L"1.2.9"),
        "orders versions by numeric components");
    Check(ParseVersion(L"0.0.65535") == Version{0, 0, 65535, 0},
        "accepts the largest Windows file version component");
    Check(!ParseVersion(L"0.0.65536"), "rejects a component larger than 65535");
    Check(!ParseVersion(L"184467440737095516160.0.0"), "rejects overflowing decimal input");
    Check(!ParseVersion(L""), "rejects an empty version");
    Check(!ParseVersion(L"1.2"), "rejects a version with too few components");
    Check(!ParseVersion(L"1.2.3.4.5"), "rejects a version with too many components");
    Check(!ParseVersion(L"1..3"), "rejects an empty component");
    Check(!ParseVersion(L"1.2.3."), "rejects a trailing separator");
    Check(!ParseVersion(L"1.+2.3"), "rejects a signed component");
    Check(!ParseVersion(L"1.2.3-beta"), "rejects a suffix");
    Check(!ParseVersion(L"1.2.3 "), "rejects trailing whitespace");
}

void CheckArguments()
{
    Check(ParseArguments(0, nullptr) == Arguments::Capture, "selects capture by default");

    wchar_t noCapture[] = L"--no-capture";
    wchar_t unknown[] = L"--no-captur";
    wchar_t help[] = L"--help";
    wchar_t shortHelp[] = L"-h";
    wchar_t windowsHelp[] = L"/?";
    wchar_t* noCaptureArgs[] = {noCapture};
    wchar_t* unknownArgs[] = {unknown};
    wchar_t* helpArgs[] = {help};
    wchar_t* shortHelpArgs[] = {shortHelp};
    wchar_t* windowsHelpArgs[] = {windowsHelp};
    wchar_t* extraArgs[] = {noCapture, unknown};

    Check(ParseArguments(1, noCaptureArgs) == Arguments::NoCapture, "selects no-capture explicitly");
    Check(ParseArguments(1, unknownArgs) == Arguments::Invalid, "rejects a misspelled option");
    Check(ParseArguments(1, helpArgs) == Arguments::Help, "recognizes --help");
    Check(ParseArguments(1, shortHelpArgs) == Arguments::Help, "recognizes -h");
    Check(ParseArguments(1, windowsHelpArgs) == Arguments::Help, "recognizes /?");
    Check(ParseArguments(2, extraArgs) == Arguments::Invalid, "rejects arguments after no-capture");
}

void CheckRawCaptureFallback()
{
    Check(!AllowsRawCapture(false, false),
        "rejects a visible raw camera when the virtual camera is configured");
    Check(AllowsRawCapture(true, false),
        "allows a visible raw camera as a fallback in device MFT mode");
    Check(AllowsRawCapture(std::nullopt, false),
        "allows a visible raw camera as a fallback without a device MFT setting");
    Check(!AllowsRawCapture(true, true),
        "rejects a hidden raw camera in device MFT mode");
    Check(!AllowsRawCapture(std::nullopt, true),
        "rejects a hidden raw camera without a device MFT setting");
}

void CheckBlackFrames()
{
    BlackFrames frames;
    frames.Add(0, 0);
    Check(frames.inspected == 0, "ignores a frame without luminance samples");
    frames.Add(101, 100);
    Check(frames.inspected == 0, "ignores a frame with more dark points than sampled points");
    frames.Add(97, 100);
    Check(frames.nearBlack == 0, "a frame with 97 percent dark samples is below the threshold");
    frames.Add(98, 100);
    Check(frames.nearBlack == 1, "a frame with 98 percent dark samples reaches the threshold");

    BlackFrames fewFrames;
    for (unsigned frame = 0; frame < 4; ++frame) fewFrames.Add(100, 100);
    Check(!fewFrames.MostlyBlack(), "four dark frames are insufficient to classify a stream");
    fewFrames.Add(100, 100);
    Check(fewFrames.MostlyBlack(), "five completely dark frames are enough to classify a stream");

    BlackFrames mixedFrames;
    for (unsigned frame = 0; frame < 9; ++frame) mixedFrames.Add(100, 100);
    mixedFrames.Add(0, 100);
    Check(mixedFrames.MostlyBlack(), "90 percent near-black frames classify as mostly black");
    mixedFrames.Add(0, 100);
    Check(!mixedFrames.MostlyBlack(), "fewer than 90 percent near-black frames do not classify as mostly black");
}

void CheckDelayTail()
{
    DelayTail tail;
    ps5cam::SampleLatency sample;
    sample.deviceToApp = 200;
    tail.Add(sample);
    Check(tail.observed == 0, "omits a sample that has no driver-to-app latency");

    sample.driverToApp = -1;
    tail.Add(sample);
    Check(tail.observed == 0, "omits a negative driver-to-app latency");
    sample.driverToApp = std::numeric_limits<double>::quiet_NaN();
    tail.Add(sample);
    Check(tail.observed == 0, "omits a NaN driver-to-app latency");
    sample.driverToApp = std::numeric_limits<double>::infinity();
    tail.Add(sample);
    Check(tail.observed == 0, "omits an infinite driver-to-app latency");

    sample.driverToApp = 100;
    tail.Add(sample);
    Check(tail.observed == 1, "counts a sample with driver-to-app latency");
    Check(tail.over100ms == 0, "excludes exactly 100 ms from the delay tail");

    sample.driverToApp = 100.5;
    sample.processingSpan = 80;
    sample.queue = 10.5;
    sample.transport = 10;
    tail.Add(sample);
    Check(tail.over100ms == 1, "counts a delay above 100 ms even with a fractional part");

    sample.driverToApp = 95;
    sample.processingSpan = 10;
    sample.queue = 40;
    sample.transport = 45;
    tail.Add(sample);
    Check(tail.worst.driverToApp == 100.5, "selects the worst sample by total driver-to-app latency");
    Check(tail.worst.processingSpan == 80 && tail.worst.queue == 10.5 && tail.worst.transport == 10,
        "keeps the processing, queue and transport measurements from the same worst sample");
}

void CheckDeviceDelayTail()
{
    DelayTail tail(DelayOrigin::Device);
    ps5cam::SampleLatency sample;
    sample.driverToApp = 300;
    tail.Add(sample);
    Check(tail.observed == 0, "omits a sample with no device latency in a device-based delay tail");

    sample.deviceToApp = 80;
    tail.Add(sample);
    Check(tail.over100ms == 0, "does not count the driver latency in a device-based delay tail");

    sample.driverToApp = 90;
    sample.deviceToApp = 120;
    tail.Add(sample);
    Check(tail.over100ms == 1, "counts device-to-app latency above 100 ms in the device-based delay tail");
    Check(tail.worst.deviceToApp == 120, "selects the worst sample by device-to-app latency in device mode");
}
}  // namespace

int main()
{
    CheckVersionParsing();
    CheckArguments();
    CheckRawCaptureFallback();
    CheckBlackFrames();
    CheckDelayTail();
    CheckDeviceDelayTail();
    std::printf("doctor logic: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
