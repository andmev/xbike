// Pulse probe summary math: pulse_probe_math.h.
#include "pulse_probe_math.h"

#include "third_party/doctest.h"

using namespace xbike::app::probe;

TEST_CASE("pulse probe: stats of an odd and an even list")
{
	std::uint32_t a[] = {30, 10, 20};
	Stats s = stats_of(a, 3);
	CHECK(s.count == 3);
	CHECK(s.min == 10);
	CHECK(s.median == 20);
	CHECK(s.max == 30);
	std::uint32_t b[] = {40, 10, 30, 20};
	s = stats_of(b, 4);
	CHECK(s.median == 25);
	CHECK(stats_of(b, 0).count == 0);
}

TEST_CASE("pulse probe: bpm from an interval")
{
	CHECK(bpm_from_interval_ms(1000) == 60);
	CHECK(bpm_from_interval_ms(500) == 120);
	CHECK(bpm_from_interval_ms(800) == 75);
	CHECK(bpm_from_interval_ms(0) == 0);
}

TEST_CASE("pulse probe: a 75 bpm train with 40 ms pulses")
{
	PhaseAccumulator acc;
	std::uint32_t t = 1000;
	CHECK(acc.on_edge(t, true) == -1);
	for (int i = 0; i < 5; i++) {
		CHECK(acc.on_edge(t + 40, false) == (i == 0 ? -1 : 800));
		t += 800;
		CHECK(acc.on_edge(t, true) == 800);
	}
	const Summary s = acc.summary();
	CHECK(s.rises == 6);
	CHECK(s.falls == 5);
	CHECK(s.high.median == 40);
	CHECK(s.high.count == 5);
	CHECK(s.low.median == 760);
	CHECK(s.bpm_rise == 75);
	CHECK(s.bpm_fall == 75);
}

TEST_CASE("pulse probe: one edge gives no bpm, the time base may wrap")
{
	PhaseAccumulator acc;
	acc.on_edge(100, true);
	CHECK(acc.summary().bpm_rise == 0);
	acc.reset();
	acc.on_edge(0xFFFFFF00u, true);
	CHECK(acc.on_edge(0x100u, true) == 0x200);
}

TEST_CASE("pulse probe: more edges than the lists hold are still counted")
{
	PhaseAccumulator acc;
	for (std::uint32_t i = 0; i < 1000; i++) {
		acc.on_edge(i * 10, (i % 2) == 0);
	}
	const Summary s = acc.summary();
	CHECK(s.rises == 500);
	CHECK(s.falls == 500);
	CHECK(s.rise_dt.count == kMaxSamples);
}
