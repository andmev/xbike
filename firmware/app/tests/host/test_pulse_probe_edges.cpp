// Pulse probe summary math (pulse_probe_math.h): cases the mutation campaign found unpinned
// (docs/mutation-report.md).
#include "pulse_probe_math.h"

#include "third_party/doctest.h"

using namespace xbike::app::probe;

namespace {
void check_empty(const Stats& s)
{
	CHECK(s.count == 0);
	CHECK(s.min == 0);
	CHECK(s.median == 0);
	CHECK(s.max == 0);
}
} // namespace

TEST_CASE("pulse probe edges: an empty list gives all zeros; a fresh accumulator summarises to zeros")
{
	std::uint32_t none[1] = {77};
	check_empty(stats_of(none, 0));
	CHECK(none[0] == 77);  // untouched
	PhaseAccumulator acc;
	const Summary s = acc.summary();
	CHECK(s.rises == 0);
	CHECK(s.falls == 0);
	check_empty(s.high);
	check_empty(s.low);
	check_empty(s.rise_dt);
	check_empty(s.fall_dt);
	CHECK(s.bpm_rise == 0);
	CHECK(s.bpm_fall == 0);
}

TEST_CASE("pulse probe edges: reset() forgets everything, the next edges are first edges again")
{
	PhaseAccumulator acc;
	for (std::uint32_t t = 1000; t < 5000; t += 400) {
		acc.on_edge(t, true);
		acc.on_edge(t + 40, false);
	}
	acc.reset();
	const Summary empty = acc.summary();
	CHECK(empty.rises == 0);
	CHECK(empty.falls == 0);
	check_empty(empty.high);
	check_empty(empty.low);
	check_empty(empty.rise_dt);
	check_empty(empty.fall_dt);
	CHECK(acc.on_edge(9000, true) == -1);   // no previous rise any more
	CHECK(acc.on_edge(9040, false) == -1);  // nor fall
	const Summary s = acc.summary();
	CHECK(s.rises == 1);
	CHECK(s.falls == 1);
	CHECK(s.high.count == 1);
	CHECK(s.high.max == 40);
	CHECK(s.low.count == 0);  // the rise after reset has no earlier fall
}

// A capture that starts while the line is high: the first edge is a fall. Without a rise before it there is no
// high level to measure; the next rise measures the low level as usual.
TEST_CASE("pulse probe edges: a fall before any rise measures no high level")
{
	PhaseAccumulator acc;
	CHECK(acc.on_edge(1000, false) == -1);
	CHECK(acc.on_edge(1300, true) == -1);
	CHECK(acc.on_edge(1340, false) == 340);
	const Summary s = acc.summary();
	CHECK(s.falls == 2);
	CHECK(s.rises == 1);
	CHECK(s.high.count == 1);  // only the rise at 1300 to the fall at 1340
	CHECK(s.high.max == 40);
	CHECK(s.low.count == 1);  // the fall at 1000 to the rise at 1300
	CHECK(s.low.max == 300);
}

TEST_CASE("pulse probe edges: the median of five is the middle value")
{
	std::uint32_t v[] = {50, 10, 40, 20, 30};
	CHECK(stats_of(v, 5).median == 30);
}

TEST_CASE("pulse probe edges: bpm rounds to the nearest beat")
{
	CHECK(bpm_from_interval_ms(1) == 60000);
	CHECK(bpm_from_interval_ms(11) == 5455);  // 5454.55
	CHECK(bpm_from_interval_ms(800) == 75);   // 75.0
	CHECK(bpm_from_interval_ms(799) == 75);   // 75.09
	CHECK(bpm_from_interval_ms(793) == 76);   // 75.66
}

TEST_CASE("pulse probe edges: each list keeps exactly kMaxSamples values")
{
	PhaseAccumulator acc;
	for (std::uint32_t i = 0; i < 300; ++i) {
		acc.on_edge(i * 100, (i % 2) == 0);
	}
	const Summary s = acc.summary();
	CHECK(s.rises == 150);
	CHECK(s.rise_dt.count == 128);
	CHECK(s.fall_dt.count == 128);
	CHECK(s.high.count == 128);
	CHECK(s.low.count == 128);
	CHECK(kMaxSamples == 128);
}
