// Reed edge settling: edge_settle.h (reed_gpio.cpp, header comment "Contact bounce").
// Catalogue 7.1 R9, R16; the bench trace tools/hil/data/reed-trace-2026-12-02-breadboard.log.
#include "edge_settle.h"

#include <algorithm>
#include <cstdint>
#include <vector>

#include <xbike/crank.h>
#include <xbike/debounce.h>

#include "third_party/doctest.h"

using namespace xbike;
using namespace xbike::app;

namespace {

constexpr std::uint64_t kSettle = 99;  // 3 ms, the adapter's default
constexpr std::uint64_t kMaxBurst = 984;  // 30 ms rounded up, CONFIG_XBIKE_EDGE_SETTLE_MAX_BURST_US
constexpr std::uint64_t kMs = kTicksPerSecond / 1000;  // 32 ticks (rounded down)

struct Transition {
	std::uint64_t ticks;
	bool closed;  // the line after this transition
};

struct Posted {
	std::uint64_t ticks;
	bool closed;
};

// The adapter's timing around EdgeSettle: every transition is a PORT event that (re)starts the
// settle timer; the timer reads the line as it is when it fires (the ISR's own read is not used).
std::vector<Posted> run(const std::vector<Transition> &line, std::uint64_t settle = kSettle)
{
	EdgeSettle s(settle, kMaxBurst);
	s.start(false);
	std::vector<Posted> out;
	bool level = false;
	bool pending = false;
	std::uint64_t deadline = 0;
	auto fire = [&]() {
		const SettledLevel r = s.on_settled(level);
		if (r.post) {
			out.push_back(Posted{r.ticks, r.active});
		}
		pending = false;
	};
	for (const Transition &t : line) {
		if (pending && deadline <= t.ticks) {
			fire();
		}
		level = t.closed;
		deadline = s.on_interrupt(t.ticks);
		pending = true;
	}
	if (pending) {
		fire();
	}
	return out;
}

// A contact change at `t` with `bounces` extra spikes back to the old level, one every 2 ticks.
void add_change(std::vector<Transition> &line, std::uint64_t t, bool closed, int bounces)
{
	line.push_back(Transition{t, closed});
	for (int i = 0; i < bounces; ++i) {
		const auto at = t + 2U * static_cast<std::uint64_t>(i) + 1U;
		line.push_back(Transition{at, !closed});
		line.push_back(Transition{at + 1U, closed});
	}
}

std::uint32_t revolutions(const std::vector<Posted> &posted)
{
	Debounce debounce;
	Crank crank;
	for (const Posted &p : posted) {
		if (debounce.on_edge(p.closed, p.ticks)) {
			(void)crank.on_pulse(p.ticks);
		}
	}
	return crank.total_revolutions();
}

}  // namespace

TEST_CASE("reed settle: a clean closure and opening are posted with their edge times")
{
	EdgeSettle s(kSettle, kMaxBurst);
	s.start(false);
	CHECK_FALSE(s.burst_open());
	CHECK(s.on_interrupt(1000) == 1000 + kSettle);
	CHECK(s.burst_open());
	const SettledLevel c = s.on_settled(true);
	CHECK(c.post);
	CHECK(c.active);
	CHECK(c.ticks == 1000);
	CHECK_FALSE(s.burst_open());
	CHECK(s.last_active());

	CHECK(s.on_interrupt(4000) == 4000 + kSettle);
	const SettledLevel o = s.on_settled(false);
	CHECK(o.post);
	CHECK_FALSE(o.active);
	CHECK(o.ticks == 4000);
}

TEST_CASE("reed settle: bounce restarts the timer and keeps the first edge's time")
{
	EdgeSettle s(kSettle, kMaxBurst);
	s.start(false);
	CHECK(s.on_interrupt(500) == 500 + kSettle);
	CHECK(s.on_interrupt(503) == 503 + kSettle);
	CHECK(s.on_interrupt(510) == 510 + kSettle);
	const SettledLevel r = s.on_settled(true);
	CHECK(r.post);
	CHECK(r.ticks == 500);
}

TEST_CASE("reed settle: a burst that ends at the level already posted posts nothing")
{
	EdgeSettle s(kSettle, kMaxBurst);
	s.start(false);
	s.on_interrupt(100);
	s.on_interrupt(101);
	CHECK_FALSE(s.on_settled(false).post);
	CHECK_FALSE(s.burst_open());
	// The next burst starts afresh: its own first edge.
	s.on_interrupt(900);
	const SettledLevel r = s.on_settled(true);
	CHECK(r.post);
	CHECK(r.ticks == 900);
}

TEST_CASE("reed settle: start with the line closed")
{
	EdgeSettle s(kSettle, kMaxBurst);
	s.start(true);
	CHECK(s.last_active());
	s.on_interrupt(10);
	CHECK_FALSE(s.on_settled(true).post);
	s.on_interrupt(20);
	const SettledLevel r = s.on_settled(false);
	CHECK(r.post);
	CHECK(r.ticks == 20);
}

TEST_CASE("reed settle: a stale or cancelled timer posts nothing")
{
	EdgeSettle s(kSettle, kMaxBurst);
	s.start(false);
	SUBCASE("no burst at all") { CHECK_FALSE(s.on_settled(true).post); }
	SUBCASE("cancelled (parked)")
	{
		s.on_interrupt(50);
		s.cancel();
		CHECK_FALSE(s.burst_open());
		CHECK_FALSE(s.on_settled(true).post);
	}
	CHECK_FALSE(s.last_active());
}

TEST_CASE("reed settle: posts of other paths count as the last level, and time never goes back")
{
	EdgeSettle s(kSettle, kMaxBurst);
	s.start(false);
	SUBCASE("a catch-up closing, then a burst that settles closed: no duplicate")
	{
		s.on_interrupt(100);
		s.posted(true, 120);
		CHECK(s.last_active());
		CHECK_FALSE(s.on_settled(true).post);
	}
	SUBCASE("a burst that began before the last post is stamped with the post's time")
	{
		s.on_interrupt(100);
		s.posted(true, 120);
		const SettledLevel r = s.on_settled(false);
		CHECK(r.post);
		CHECK(r.ticks == 120);
	}
	SUBCASE("an older post does not move the last time back")
	{
		s.posted(true, 500);
		s.posted(false, 400);
		s.on_interrupt(450);
		const SettledLevel r = s.on_settled(true);
		CHECK(r.post);
		CHECK(r.ticks == 500);
	}
}

TEST_CASE("reed settle: add_sat near the end of time")
{
	EdgeSettle s(kSettle, kMaxBurst);
	s.start(false);
	CHECK(s.on_interrupt(kNoDeadline - 1) == kNoDeadline);
}

// The bench trace: each pass of the magnet closed the reed for 90-120 ms of a 1.1-1.6 s
// revolution, with contact bounce. Whatever the ISR would have read, the settled levels give one
// closing and one opening per revolution, at the first edge of each burst: 38 revolutions.
TEST_CASE("reed settle: the bench ride with bounce counts every revolution")
{
	std::vector<Transition> line;
	std::vector<std::uint64_t> closings;
	std::uint64_t t = kTicksPerSecond;
	for (int i = 0; i < 38; ++i) {
		const std::uint64_t period = (1100U + static_cast<std::uint64_t>((i * 37) % 500)) * kMs;
		const std::uint64_t closed = (90U + static_cast<std::uint64_t>((i * 11) % 31)) * kMs;
		closings.push_back(t);
		add_change(line, t, true, 1 + i % 5);
		add_change(line, t + closed, false, i % 3);
		t += period;
	}
	const std::vector<Posted> posted = run(line);
	REQUIRE(posted.size() == 76u);
	for (std::size_t k = 0; k < posted.size(); ++k) {
		CHECK(posted[k].closed == (k % 2 == 0));
	}
	for (std::size_t i = 0; i < closings.size(); ++i) {
		CHECK(posted[2 * i].ticks == closings[i]);
	}
	CHECK(revolutions(posted) == 38u);
}

// 20 to 250 rpm, the reed closed for a tenth of the revolution, bounce at both edges: no lost
// and no extra revolution.
TEST_CASE("reed settle: 20 to 250 rpm with bounce, none lost or added")
{
	for (const std::uint64_t rpm : {20U, 60U, 120U, 180U, 250U}) {
		CAPTURE(rpm);
		const std::uint64_t period = 60U * kTicksPerSecond / rpm;
		std::vector<Transition> line;
		std::uint64_t t = kTicksPerSecond;
		for (int i = 0; i < 50; ++i) {
			add_change(line, t, true, 3);
			add_change(line, t + period / 10U, false, 2);
			t += period;
		}
		const std::vector<Posted> posted = run(line);
		REQUIRE(posted.size() == 100u);
		CHECK(revolutions(posted) == 50u);
	}
}

// A closure shorter than the settle time is not seen (the documented minimum pulse width).
TEST_CASE("reed settle: a closure shorter than the settle time posts nothing")
{
	std::vector<Transition> line;
	line.push_back(Transition{1000, true});
	line.push_back(Transition{1000 + kSettle - 1, false});
	CHECK(run(line).empty());
}

// The burst cap (edge_settle.h, DECISION): noise faster than one edge per settle time no longer
// restarts the timer for ever. The read happens at most kMaxBurst after the burst's first edge.
TEST_CASE("reed settle: a burst still moving at the cap is read there and marked forced")
{
	EdgeSettle s(kSettle, kMaxBurst);
	s.start(false);
	std::uint64_t t = 1000;
	std::uint64_t at = s.on_interrupt(t);
	CHECK(at == t + kSettle);
	// An edge every 50 ticks (1.5 ms): each one restarts the settle time until the cap is nearer.
	for (int i = 0; i < 40; ++i) {
		t += 50;
		at = s.on_interrupt(t);
		CHECK(at == std::min(t + kSettle, 1000 + kMaxBurst));
	}
	CHECK(at == 1000 + kMaxBurst);
	const SettledLevel r = s.on_settled(true);
	CHECK(r.post);
	CHECK(r.forced);
	CHECK(r.active);
	CHECK(r.ticks == 1000);
	CHECK_FALSE(s.burst_open());
	// The next edge opens a new burst with its own first edge and an ordinary settle.
	CHECK(s.on_interrupt(t + 50) == t + 50 + kSettle);
	const SettledLevel q = s.on_settled(true);
	CHECK_FALSE(q.post);
	CHECK_FALSE(q.forced);
}

TEST_CASE("reed settle: a quiet burst is never forced; a late edge past the cap is")
{
	EdgeSettle s(kSettle, kMaxBurst);
	s.start(false);
	s.on_interrupt(100);
	s.on_interrupt(102);
	const SettledLevel r = s.on_settled(true);
	CHECK(r.post);
	CHECK_FALSE(r.forced);
	// An edge of the same burst handled after the cap has passed: the timer is due at once.
	s.on_interrupt(5000);
	CHECK(s.on_interrupt(5000 + kMaxBurst + 7) == 5000 + kMaxBurst);
	CHECK(s.on_settled(false).forced);
	// A cancelled burst forgets its cap.
	s.on_interrupt(9000);
	s.on_interrupt(9000 + kMaxBurst - 1);
	s.cancel();
	CHECK_FALSE(s.on_settled(true).forced);
}

// The review's case: a closed line with a 1 kHz spike (open for 30 us every millisecond). Without
// the cap nothing was ever read; with it the line is read once per cap, always closed, so the
// closing is posted once and every forced read reports "closed" (the adapter can decide to park).
TEST_CASE("reed settle: a noisy closed line is read once per cap and posted once")
{
	EdgeSettle s(kSettle, kMaxBurst);
	s.start(false);
	std::size_t posts = 0;
	std::size_t forced = 0;
	bool pending = false;
	std::uint64_t deadline = 0;
	bool level = false;
	auto fire_until = [&](std::uint64_t t) {
		if (pending && deadline <= t) {
			const SettledLevel r = s.on_settled(level);
			posts += r.post ? 1U : 0U;
			forced += r.forced ? 1U : 0U;
			CHECK(r.active);
			pending = false;
		}
	};
	const std::uint64_t start = 1000;
	level = true;
	deadline = s.on_interrupt(start);
	pending = true;
	for (std::uint64_t t = start + kMs; t < start + kTicksPerSecond; t += kMs) {
		fire_until(t);
		level = false;
		deadline = s.on_interrupt(t);
		pending = true;
		fire_until(t + 1);
		level = true;
		deadline = s.on_interrupt(t + 1);
	}
	fire_until(kNoDeadline);
	CHECK(posts == 1u);
	// 1 s of noise read once per cap (30 ms), give or take the bursts' first edges.
	CHECK(forced >= 30u);
	CHECK(forced <= 34u);
}
