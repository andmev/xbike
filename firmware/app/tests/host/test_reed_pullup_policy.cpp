// Reed pull-up policy (FW3.15): reed/pullup_policy.h. Catalogue 7.1 R2, R14-R16.
#include "reed/pullup_policy.h"

#include <cstdint>
#include <initializer_list>

#include <xbike/cadence.h>
#include <xbike/crank.h>
#include <xbike/debounce.h>

#include "third_party/doctest.h"

using namespace xbike;
using namespace xbike::app;

namespace {

constexpr std::uint64_t kS = kTicksPerSecond;
constexpr std::uint64_t kPark = kReedParkAfterTicks;
constexpr std::uint64_t kPeriod = kReedSamplePeriodTicks;

void check(const ReedPullDecision &d, ReedPullMode mode, bool report_open, std::uint64_t next)
{
	CHECK(d.mode == mode);
	CHECK(d.report_open == report_open);
	CHECK(d.next_timer == next);
}

// A policy whose line closed at `t0` and has been timed since.
ReedPullupPolicy closed_at(std::uint64_t t0)
{
	ReedPullupPolicy p;
	p.start(false, 0);
	p.on_edge(true, t0);
	return p;
}

// A policy that parked at `t` (closed at t - kPark).
ReedPullupPolicy parked_at(std::uint64_t t)
{
	ReedPullupPolicy p = closed_at(t - kPark);
	REQUIRE(p.on_timer(true, t).mode == ReedPullMode::Parked);
	return p;
}

}  // namespace

TEST_CASE("reed pull-up: the numbers")
{
	CHECK(kReedParkAfterTicks == 5 * kS);
	CHECK(kReedSamplePeriodTicks == 1 * kS);
	CHECK(kReedSettleMicros >= 50U);
	CHECK(kReedSettleMicros == 100U);
	// Parking waits longer than a whole revolution at 20 rpm, the slowest pedalling, and longer
	// than the core's cadence stop timeout: a moving pedal never parks the line.
	CHECK(kReedParkAfterTicks > 3 * kS);
	CHECK(kReedParkAfterTicks > Cadence::kDefaultStopTimeout);
}

TEST_CASE("reed pull-up: start")
{
	ReedPullupPolicy p;
	CHECK(p.mode() == ReedPullMode::Normal);
	SUBCASE("open: Normal, no timer") { check(p.start(false, 100), ReedPullMode::Normal, false, kNoDeadline); }
	SUBCASE("closed: Normal, timer at start + 5 s")
	{
		check(p.start(true, 100), ReedPullMode::Normal, false, 100 + kPark);
	}
	SUBCASE("start resets a parked policy to Normal")
	{
		p = parked_at(10 * kS);
		check(p.start(false, 11 * kS), ReedPullMode::Normal, false, kNoDeadline);
		CHECK(p.mode() == ReedPullMode::Normal);
	}
	SUBCASE("start closed near the end of time: the deadline saturates")
	{
		check(p.start(true, UINT64_MAX - 3), ReedPullMode::Normal, false, kNoDeadline);
	}
}

TEST_CASE("reed pull-up: Normal edges")
{
	ReedPullupPolicy p;
	p.start(false, 0);
	check(p.on_edge(true, 1000), ReedPullMode::Normal, false, 1000 + kPark);
	check(p.on_edge(false, 1200), ReedPullMode::Normal, false, kNoDeadline);
	check(p.on_edge(true, 5000), ReedPullMode::Normal, false, 5000 + kPark);
	SUBCASE("a second closing edge restarts the clock (parks later, never earlier)")
	{
		check(p.on_edge(true, 7000), ReedPullMode::Normal, false, 7000 + kPark);
		check(p.on_timer(true, 5000 + kPark), ReedPullMode::Normal, false, 7000 + kPark);
		check(p.on_timer(true, 7000 + kPark), ReedPullMode::Parked, false, 7000 + kPark + kPeriod);
	}
	SUBCASE("equal timestamps") { check(p.on_edge(false, 5000), ReedPullMode::Normal, false, kNoDeadline); }
}

TEST_CASE("reed pull-up: parking boundary at the exact tick and one tick before")
{
	const std::uint64_t t0 = 3 * kS + 17;
	SUBCASE("one tick before: stays Normal, re-armed at the deadline")
	{
		ReedPullupPolicy p = closed_at(t0);
		check(p.on_timer(true, t0 + kPark - 1), ReedPullMode::Normal, false, t0 + kPark);
		CHECK(p.mode() == ReedPullMode::Normal);
	}
	SUBCASE("the exact tick: Parked, first sample one period later")
	{
		ReedPullupPolicy p = closed_at(t0);
		check(p.on_timer(true, t0 + kPark), ReedPullMode::Parked, false, t0 + kPark + kPeriod);
		CHECK(p.mode() == ReedPullMode::Parked);
	}
	SUBCASE("late timer: Parked, sample one period after the late time")
	{
		ReedPullupPolicy p = closed_at(t0);
		check(p.on_timer(true, t0 + kPark + 99), ReedPullMode::Parked, false,
		      t0 + kPark + 99 + kPeriod);
	}
	SUBCASE("custom thresholds")
	{
		ReedPullupPolicy p(10, 3);
		p.start(true, 0);
		check(p.on_timer(true, 9), ReedPullMode::Normal, false, 10);
		check(p.on_timer(true, 10), ReedPullMode::Parked, false, 13);
		check(p.on_timer(true, 13), ReedPullMode::Parked, false, 16);
		check(p.on_timer(false, 16), ReedPullMode::Normal, true, kNoDeadline);
	}
}

TEST_CASE("reed pull-up: Normal timer when the line is open")
{
	SUBCASE("stale timer (the policy saw the opening): nothing to time")
	{
		ReedPullupPolicy p = closed_at(0);
		p.on_edge(false, 100);
		check(p.on_timer(true, kPark), ReedPullMode::Normal, false, kNoDeadline);
		CHECK(p.mode() == ReedPullMode::Normal);
	}
	SUBCASE("read open before the opening edge arrived: stays Normal, no timer")
	{
		ReedPullupPolicy p = closed_at(0);
		check(p.on_timer(false, kPark), ReedPullMode::Normal, false, kNoDeadline);
		// The line is now believed open: a later timer does not park even if it reads closed.
		check(p.on_timer(true, kPark + 10 * kS), ReedPullMode::Normal, false, kNoDeadline);
		// The next closing edge times again.
		check(p.on_edge(true, 20 * kS), ReedPullMode::Normal, false, 20 * kS + kPark);
	}
	SUBCASE("never started: open, no timer")
	{
		ReedPullupPolicy p;
		check(p.on_timer(true, 100 * kS), ReedPullMode::Normal, false, kNoDeadline);
	}
}

TEST_CASE("reed pull-up: Parked samples")
{
	const std::uint64_t tp = 50 * kS;
	ReedPullupPolicy p = parked_at(tp);
	SUBCASE("closed: stays Parked, next sample one period later")
	{
		check(p.on_timer(true, tp + kPeriod), ReedPullMode::Parked, false, tp + 2 * kPeriod);
		check(p.on_timer(true, tp + 2 * kPeriod + 5), ReedPullMode::Parked, false,
		      tp + 3 * kPeriod + 5);
	}
	SUBCASE("open: back to Normal with a synthetic opening, no timer")
	{
		check(p.on_timer(false, tp + kPeriod), ReedPullMode::Normal, true, kNoDeadline);
		CHECK(p.mode() == ReedPullMode::Normal);
		// Normal again: the next closing edge is timed as usual.
		check(p.on_edge(true, tp + kPeriod + kS), ReedPullMode::Normal, false,
		      tp + kPeriod + kS + kPark);
		// And the next timer while open does nothing.
		p.on_edge(false, tp + kPeriod + kS + 100);
		check(p.on_timer(true, tp + 100 * kS), ReedPullMode::Normal, false, kNoDeadline);
	}
	SUBCASE("edges are ignored while Parked")
	{
		check(p.on_edge(false, tp + 10), ReedPullMode::Parked, false, tp + kPeriod);
		check(p.on_edge(true, tp + 20), ReedPullMode::Parked, false, tp + kPeriod);
		CHECK(p.mode() == ReedPullMode::Parked);
		check(p.on_timer(true, tp + kPeriod), ReedPullMode::Parked, false, tp + 2 * kPeriod);
	}
	SUBCASE("a sample at the end of time saturates")
	{
		check(p.on_timer(true, UINT64_MAX - 1), ReedPullMode::Parked, false, kNoDeadline);
	}
}

TEST_CASE("reed pull-up: backward and equal time")
{
	SUBCASE("Normal timer earlier than the closing edge: stays Normal, original deadline")
	{
		ReedPullupPolicy p = closed_at(100 * kS);
		check(p.on_timer(true, 10 * kS), ReedPullMode::Normal, false, 100 * kS + kPark);
		check(p.on_timer(true, 100 * kS), ReedPullMode::Normal, false, 100 * kS + kPark);
	}
	SUBCASE("closing edge older than the previous one")
	{
		ReedPullupPolicy p = closed_at(100 * kS);
		check(p.on_edge(true, 50 * kS), ReedPullMode::Normal, false, 50 * kS + kPark);
		check(p.on_timer(true, 50 * kS + kPark), ReedPullMode::Parked, false,
		      50 * kS + kPark + kPeriod);
	}
	SUBCASE("Parked sample earlier than the last one")
	{
		ReedPullupPolicy p = parked_at(100 * kS);
		check(p.on_timer(true, 90 * kS), ReedPullMode::Parked, false, 90 * kS + kPeriod);
		check(p.on_timer(false, 90 * kS), ReedPullMode::Normal, true, kNoDeadline);
	}
}

TEST_CASE("reed pull-up: flapping at the threshold never parks a moving line")
{
	ReedPullupPolicy p;
	p.start(false, 0);
	std::uint64_t t = kS;
	for (int i = 0; i < 1000; ++i) {
		// Closed for one tick less than the threshold, open for one tick; the timer always
		// fires exactly at the deadline of the closing edge that is no longer current.
		const ReedPullDecision c = p.on_edge(true, t);
		REQUIRE(c.next_timer == t + kPark);
		p.on_edge(false, t + kPark - 1);
		check(p.on_timer(true, t + kPark), ReedPullMode::Normal, false, kNoDeadline);
		t += kPark;
	}
	// Closed exactly the threshold: parks.
	p.on_edge(true, t);
	check(p.on_timer(true, t + kPark), ReedPullMode::Parked, false, t + kPark + kPeriod);
	// Flapping while Parked (open, closed, open on consecutive samples): leaves on the first open.
	check(p.on_timer(false, t + kPark + kPeriod), ReedPullMode::Normal, true, kNoDeadline);
}

TEST_CASE("reed pull-up: a magnet parked for a simulated week")
{
	ReedPullupPolicy p;
	ReedPullDecision d = p.start(true, 0);
	REQUIRE(d.next_timer == kPark);
	d = p.on_timer(true, d.next_timer);
	REQUIRE(d.mode == ReedPullMode::Parked);
	constexpr std::uint64_t kWeek = 7ULL * 24 * 3600 * kS;
	std::uint64_t samples = 0;
	while (d.next_timer < kWeek) {
		const std::uint64_t t = d.next_timer;
		d = p.on_timer(true, t);
		++samples;
		REQUIRE(d.mode == ReedPullMode::Parked);
		REQUIRE_FALSE(d.report_open);
		REQUIRE(d.next_timer == t + kPeriod);
	}
	CHECK(samples == 7 * 24 * 3600 - 6);  // one per second, at 6 s, 7 s, ... up to a week - 1 s
	// Released after a week: the next sample leaves Parked.
	check(p.on_timer(false, d.next_timer), ReedPullMode::Normal, true, kNoDeadline);
}

// ---- end to end with the core: policy edges through debounce, crank and cadence --------------

namespace {

// The line as the core sees it: every ReedEdge the adapter would post, through the core's own
// debounce -> crank -> cadence chain. Records the highest cadence ever reported.
struct CoreChain {
	ReedPullupPolicy policy;
	Debounce debounce;
	Crank crank;
	Cadence cadence;
	float max_rpm = 0.0F;
	std::uint64_t timer = kNoDeadline;
	std::uint32_t synthetic_opens = 0;

	void post(bool closed, std::uint64_t t)
	{
		if (debounce.on_edge(closed, t) && crank.on_pulse(t)) {
			cadence.on_revolution(t);
		}
		const float rpm = cadence.rpm(t);
		max_rpm = rpm > max_rpm ? rpm : max_rpm;
	}
	// What reed_gpio.cpp does for a physical edge (the ISR runs only in Normal).
	void edge(bool closed, std::uint64_t t)
	{
		if (policy.mode() == ReedPullMode::Parked) {
			return;  // interrupt off: the edge is not seen
		}
		timer = policy.on_edge(closed, t).next_timer;
		post(closed, t);
	}
	// Run every timer due up to `until` with the line at `closed`.
	void run_timers(std::uint64_t until, bool closed)
	{
		while (timer != kNoDeadline && timer <= until) {
			const std::uint64_t t = timer;
			const ReedPullDecision d = policy.on_timer(closed, t);
			if (d.report_open) {
				++synthetic_opens;
				post(false, t);
			}
			timer = d.next_timer;
		}
	}
	// One revolution: closed at t for `closed_for`, then open.
	void revolution(std::uint64_t t, std::uint64_t closed_for)
	{
		run_timers(t, false);
		edge(true, t);
		run_timers(t + closed_for, true);
		edge(false, t + closed_for);
	}
};

}  // namespace

TEST_CASE("reed pull-up + core: 20, 60, 120, 250 rpm are counted and never park")
{
	for (const std::uint64_t rpm : {20ULL, 60ULL, 120ULL, 250ULL}) {
		CAPTURE(rpm);
		CoreChain c;
		c.timer = c.policy.start(false, 0).next_timer;
		const std::uint64_t period = 60ULL * kS / rpm;
		const std::uint64_t closed_for = period / 4;  // a generous quarter turn
		std::uint64_t t = kS;
		for (int i = 0; i < 50; ++i) {
			c.revolution(t, closed_for);
			CHECK(c.policy.mode() == ReedPullMode::Normal);
			t += period;
		}
		CHECK(c.crank.total_revolutions() == 50U);
		CHECK(c.synthetic_opens == 0U);
		CHECK(c.max_rpm <= static_cast<float>(rpm) + 0.5F);
	}
}

TEST_CASE("reed pull-up + core: a parked stop and the first revolution after it")
{
	CoreChain c;
	c.timer = c.policy.start(false, 0).next_timer;
	const std::uint64_t period = kS;  // 60 rpm
	std::uint64_t t = kS;
	for (int i = 0; i < 10; ++i) {
		c.revolution(t, kS / 10);
		t += period;
	}
	REQUIRE(c.crank.total_revolutions() == 10U);

	// The rider stops with the magnet on the reed: closed at t, held for 30 s.
	c.run_timers(t, false);
	c.edge(true, t);
	CHECK(c.crank.total_revolutions() == 11U);  // the closing itself is a revolution
	c.run_timers(t + kPark - 1, true);
	CHECK(c.policy.mode() == ReedPullMode::Normal);
	c.run_timers(t + kPark, true);
	CHECK(c.policy.mode() == ReedPullMode::Parked);
	c.run_timers(t + 30 * kS, true);
	CHECK(c.policy.mode() == ReedPullMode::Parked);
	CHECK(c.cadence.rpm(t + 30 * kS) == 0.0F);

	// The magnet leaves at t + 30.4 s: the ISR is off, nothing is seen until the next sample.
	const std::uint64_t release = t + 30 * kS + 4 * kS / 10;
	c.edge(false, release);
	CHECK(c.crank.total_revolutions() == 11U);
	c.run_timers(release + kPeriod, false);
	CHECK(c.policy.mode() == ReedPullMode::Normal);
	CHECK(c.synthetic_opens == 1U);
	// Seen within one sample period of the release.
	CHECK(c.timer == kNoDeadline);

	// Pedalling resumes at 60 rpm: the next closure counts exactly once, no extra revolution.
	t = release + kPeriod + kS / 2;
	c.revolution(t, kS / 10);
	CHECK(c.crank.total_revolutions() == 12U);
	// The gap spans a stop: the cadence restarts, no spike from the long interval or the open.
	CHECK(c.cadence.rpm(t) == 0.0F);
	for (int i = 1; i <= 10; ++i) {
		c.revolution(t + static_cast<std::uint64_t>(i) * period, kS / 10);
	}
	CHECK(c.crank.total_revolutions() == 22U);
	CHECK(c.cadence.rpm(t + 10 * period) == doctest::Approx(60.0F));
	CHECK(c.max_rpm <= 60.5F);
}

TEST_CASE("reed pull-up + core: a closure right after the synthetic opening counts once")
{
	CoreChain c;
	c.timer = c.policy.start(true, 0).next_timer;
	c.post(true, 0);
	c.run_timers(20 * kS, true);
	REQUIRE(c.policy.mode() == ReedPullMode::Parked);
	REQUIRE(c.crank.total_revolutions() == 1U);
	// The sample at 21 s reads open; the adapter's re-read right after arming finds it closed
	// already (the next turn) and posts that closing; the edge ISR may report the same closing
	// again: the debounce counts it once.
	c.run_timers(21 * kS, false);
	REQUIRE(c.policy.mode() == ReedPullMode::Normal);
	c.edge(true, 21 * kS + 3);
	c.edge(true, 21 * kS + 5);
	c.edge(false, 21 * kS + kS / 10);
	CHECK(c.crank.total_revolutions() == 2U);
	CHECK(c.max_rpm == 0.0F);
}
