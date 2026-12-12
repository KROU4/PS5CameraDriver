#include "latencystats.h"
#include <cmath>
#include <cstdio>
#include <limits>

int main()
{
    using namespace ps5cam::latency;
    int failures = 0;
    auto check = [&](bool value, const char* name) {
        if (!value) { ++failures; std::fprintf(stderr, "%s\n", name); }
    };
    check(ElapsedMs(20000, 35000).value_or(-1) == 1.5, "100ns timestamps must become milliseconds");
    check(!ElapsedMs(35000, 20000), "future timestamps must not wrap into a latency");
    check(ElapsedMs(90000, 90000).value_or(-1) == 0, "simultaneous boundaries have zero elapsed time");
    Series ages;
    check(!ages.Summarize(), "missing samples must not look like zero latency");
    for (double value : {15.0, 1.0, 9.0, 3.0}) check(ages.Add(value), "valid sample rejected");
    check(!ages.Add(-1) && !ages.Add(std::numeric_limits<double>::infinity()) &&
          !ages.Add(std::numeric_limits<double>::quiet_NaN()), "invalid measurement accepted");
    const auto result = ages.Summarize();
    check(result && result->count == 4 && result->mean == 7 && result->p50 == 3 &&
          result->p95 == 15 && result->maximum == 15, "known sample distribution misreported");
    check(ages.Summarize()->mean == 7, "reporting must not change the recorded measurements");
    SequenceGaps empty;
    check(empty.Pairs() == 0 && empty.Missing() == 0, "no sequence samples produce no gaps");
    empty.Add(std::nullopt);
    empty.Add(std::nullopt);
    check(empty.Pairs() == 0 && empty.Missing() == 0, "unavailable sequence samples produce no gaps");
    empty.Add(0);
    check(empty.Pairs() == 0 && empty.Missing() == 0, "one numbered sample cannot show a gap");

    SequenceGaps increasing;
    increasing.Add(0);
    increasing.Add(1);
    check(increasing.Pairs() == 1 && increasing.Missing() == 0, "consecutive samples form a pair with no gap");
    increasing.Add(4);
    increasing.Add(6);
    check(increasing.Pairs() == 3 && increasing.Missing() == 3, "increasing pairs accumulate only intervening numbers");

    SequenceGaps interrupted;
    interrupted.Add(4);
    interrupted.Add(std::nullopt);
    interrupted.Add(11);
    check(interrupted.Pairs() == 0 && interrupted.Missing() == 0, "a missing sequence breaks the comparison");
    interrupted.Add(13);
    check(interrupted.Pairs() == 1 && interrupted.Missing() == 1, "comparison resumes after a new numbered sample");

    SequenceGaps resets;
    resets.Add(8);
    resets.Add(11);
    resets.Add(11);
    resets.Add(4);
    check(resets.Pairs() == 1 && resets.Missing() == 2, "repeated or decreasing sequences leave gap totals intact");
    resets.Add(7);
    check(resets.Pairs() == 2 && resets.Missing() == 4, "a decrease establishes the next comparison baseline");

    const auto maximumSequence = (std::numeric_limits<uint64_t>::max)();
    SequenceGaps wrap;
    wrap.Add(maximumSequence - 5);
    wrap.Add(0);
    check(wrap.Pairs() == 0 && wrap.Missing() == 0, "decreasing sequences near UINT64_MAX never wrap into a gap");
    wrap.Add(2);
    check(wrap.Pairs() == 1 && wrap.Missing() == 1, "zero is a valid baseline after a decrease");

    SequenceGaps overflowing;
    overflowing.Add(0);
    overflowing.Add(maximumSequence);
    check(overflowing.Pairs() == 1 && overflowing.Missing() == maximumSequence - 1,
          "one maximum-length jump has UINT64_MAX minus one intervening numbers");
    overflowing.Add(0);
    overflowing.Add(3);
    check(overflowing.Pairs() == 2 && overflowing.Missing() == maximumSequence,
          "accumulated gaps saturate at UINT64_MAX while pairs still count");

    std::printf("latency statistics: %d failures\n", failures);
    return failures ? 1 : 0;
}
