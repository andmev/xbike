// Button edge settling: edge_settle.h, one instance per pin, as buttons_gpio.cpp uses it, feeding
// the real core debouncer and gesture logic (xbike/button.h). Catalogue 7.4 U1-U16, U30.
//
// The harness plays the adapter: every non-silent transition of a pin is a PORT event of that pin
// that (re)starts that pin's settle timer; the timer reads the pin as it is when it fires. The level
// the ISR would read is never used. A silent transition changes the line without an interrupt: the
// nRF driver wiping a LATCH bit during a bounce (reed_gpio.cpp, "Low power").
#include "edge_settle.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

#include <xbike/button.h>

#include "third_party/doctest.h"

using namespace xbike;
using namespace xbike::app;

namespace {

constexpr std::uint64_t kSettle = 164;  // 5 ms rounded up, the adapter's default
constexpr std::uint64_t kMaxBurst = 984;  // 30 ms rounded up, CONFIG_XBIKE_EDGE_SETTLE_MAX_BURST_US
constexpr std::uint64_t kMs = kTicksPerSecond / 1000;  // 32 ticks (rounded down)

struct Transition {
	std::uint64_t ticks;
	std::size_t pin;  // 0 = Up, 1 = Down
	bool pressed;  // the line after this transition (logical)
	bool silent;   // no interrupt for it
};

struct Posted {
	std::uint64_t deliver;  // when the settle timer fired
	std::uint64_t ticks;    // the stamp: the burst's first edge
	std::size_t pin;
	bool pressed;
};

std::vector<Posted> settle(std::vector<Transition> line, std::uint64_t settle_ticks = kSettle)
{
	std::stable_sort(line.begin(), line.end(),
			 [](const Transition &a, const Transition &b) { return a.ticks < b.ticks; });
	std::array<EdgeSettle, 2> s{EdgeSettle(settle_ticks, kMaxBurst), EdgeSettle(settle_ticks, kMaxBurst)};
	s[0].start(false);
	s[1].start(false);
	std::array<bool, 2> level{false, false};
	std::array<bool, 2> pending{false, false};
	std::array<std::uint64_t, 2> deadline{0, 0};
	std::vector<Posted> out;
	// Fire every pending timer due by `t`, in deadline order.
	auto fire_until = [&](std::uint64_t t) {
		for (;;) {
			std::size_t next = 2;
			for (std::size_t p = 0; p < 2; ++p) {
				if (pending[p] && deadline[p] <= t && (next == 2 || deadline[p] < deadline[next])) {
					next = p;
				}
			}
			if (next == 2) {
				return;
			}
			const SettledLevel r = s[next].on_settled(level[next]);
			if (r.post) {
				out.push_back(Posted{deadline[next], r.ticks, next, r.active});
			}
			pending[next] = false;
		}
	};
	for (const Transition &t : line) {
		fire_until(t.ticks);
		level[t.pin] = t.pressed;
		if (!t.silent) {
			deadline[t.pin] = s[t.pin].on_interrupt(t.ticks);
			pending[t.pin] = true;
		}
	}
	fire_until(kNoDeadline);
	return out;
}

struct Seen {
	ButtonEventKind kind;
	ButtonId id;
	std::uint64_t at;
};

// The app thread: each post reaches the core when its timer fired, the core is polled at its own
// deadlines in between, and once more up to `end`.
std::vector<Seen> core(const std::vector<Posted> &posts, std::uint64_t end)
{
	Buttons b;
	std::vector<Seen> out;
	auto take = [&](const ButtonEvents &ev) {
		for (const ButtonEvent &e : ev) {
			out.push_back(Seen{e.kind, e.id, e.at});
		}
	};
	std::uint64_t now = 0;
	auto poll_until = [&](std::uint64_t t) {
		for (;;) {
			const std::uint64_t d = b.ticks_until_deadline(now);
			if (d == kNoDeadline || now + d > t) {
				break;
			}
			now += d;
			take(b.poll(now));
		}
		now = std::max(now, t);
	};
	for (const Posted &p : posts) {
		poll_until(p.deliver);
		take(b.on_edge(p.pin == 0 ? ButtonId::Up : ButtonId::Down, p.pressed, p.ticks));
	}
	poll_until(end);
	return out;
}

// The same as the adapter sees it: a contact change at `t`, then `bounces` spikes back to the old
// level, 2 ticks (60 us) apart; with `nrf`, the last return to the new level makes no interrupt
// (the ISR ran during the spike and read the wrong level).
void add_change(std::vector<Transition> &line, std::uint64_t t, std::size_t pin, bool pressed,
		int bounces, bool nrf = false)
{
	line.push_back(Transition{t, pin, pressed, false});
	for (int i = 0; i < bounces; ++i) {
		const auto at = t + 2U * static_cast<std::uint64_t>(i) + 1U;
		line.push_back(Transition{at, pin, !pressed, false});
		line.push_back(Transition{at + 1U, pin, pressed, nrf && i == bounces - 1});
	}
}

std::size_t count(const std::vector<Seen> &seen, ButtonEventKind kind)
{
	return static_cast<std::size_t>(
		std::count_if(seen.begin(), seen.end(), [&](const Seen &s) { return s.kind == kind; }));
}

}  // namespace

// With `nrf` the last interrupt of each burst ran during a spike: reading the level there posted
// "released" for the press and "pressed" for the release, leaving the core believing the button
// held, and repeating.
TEST_CASE("button settle: a bouncing press and release, misread by the ISR, are one edge each")
{
	for (const bool nrf : {false, true}) {
		CAPTURE(nrf);
		std::vector<Transition> line;
		add_change(line, 1000, 0, true, 4, nrf);
		add_change(line, 1000 + 80 * kMs, 0, false, 3, nrf);
		const std::vector<Posted> p = settle(line);
		REQUIRE(p.size() == 2u);
		CHECK(p[0].pressed);
		CHECK(p[0].ticks == 1000);
		CHECK_FALSE(p[1].pressed);
		CHECK(p[1].ticks == 1000 + 80 * kMs);
		const std::vector<Seen> seen = core(p, 10 * kTicksPerSecond);
		REQUIRE(seen.size() == 1u);
		CHECK(seen[0].kind == ButtonEventKind::Press);
		CHECK(seen[0].id == ButtonId::Up);
	}
}

// Bounce plus settle (here 6 spikes, 0.4 ms, plus 5 ms) stays below the core's 20 ms debounce, and
// the post carries the first edge's time, so the core's deadlines do not move.
TEST_CASE("button settle: the felt latency is that of a clean contact")
{
	// Reference: the same press on a contact that does not bounce, delivered at once.
	const std::uint64_t press = 1000;
	const std::uint64_t release = press + 80 * kMs;
	const std::vector<Seen> clean =
		core({Posted{press, press, 0, true}, Posted{release, release, 0, false}}, kTicksPerSecond * 2);
	REQUIRE(clean.size() == 1u);

	std::vector<Transition> line;
	add_change(line, press, 0, true, 6, true);
	add_change(line, release, 0, false, 6, true);
	const std::vector<Seen> seen = core(settle(line), kTicksPerSecond * 2);
	REQUIRE(seen.size() == 1u);
	CHECK(seen[0].at == clean[0].at);  // release + 20 ms, as without bounce

	// A held press: shown at press + 20 ms + 150 ms, as without bounce.
	std::vector<Transition> held;
	add_change(held, press, 1, true, 6, true);
	const std::vector<Seen> h = core(settle(held), press + 300 * kMs);
	REQUIRE(h.size() == 1u);
	CHECK(h[0].kind == ButtonEventKind::Press);
	CHECK(h[0].at == press + ButtonConfig().debounce_ticks + ButtonConfig().chord_window_ticks);
}

TEST_CASE("button settle: fast taps at 10 Hz are all counted")
{
	std::vector<Transition> line;
	std::uint64_t t = kTicksPerSecond;
	for (int i = 0; i < 20; ++i) {
		add_change(line, t, 0, true, 1 + i % 4, i % 2 == 0);
		add_change(line, t + 50 * kMs, 0, false, i % 3, i % 3 == 1);
		t += 100 * kMs;
	}
	const std::vector<Posted> p = settle(line);
	REQUIRE(p.size() == 40u);
	for (std::size_t k = 0; k < p.size(); ++k) {
		CHECK(p[k].pressed == (k % 2 == 0));
		CHECK(p[k].ticks == kTicksPerSecond + (k / 2) * 100 * kMs + (k % 2) * 50 * kMs);
	}
	const std::vector<Seen> seen = core(p, t + kTicksPerSecond);
	CHECK(seen.size() == 20u);
	CHECK(count(seen, ButtonEventKind::Press) == 20u);
}

TEST_CASE("button settle: both buttons at once settle independently (chord)")
{
	std::vector<Transition> line;
	const std::uint64_t t = kTicksPerSecond;
	// Down goes 1 tick after Up; their bounces interleave.
	add_change(line, t, 0, true, 5, true);
	add_change(line, t + 1, 1, true, 4, false);
	add_change(line, t + 3 * kTicksPerSecond, 1, false, 3, true);
	add_change(line, t + 3 * kTicksPerSecond + 2, 0, false, 5, false);
	const std::vector<Posted> p = settle(line);
	REQUIRE(p.size() == 4u);
	int up = 0;
	int down = 0;
	for (const Posted &e : p) {
		(e.pin == 0 ? up : down) += 1;
	}
	CHECK(up == 2);
	CHECK(down == 2);
	const std::vector<Seen> seen = core(p, t + 5 * kTicksPerSecond);
	CHECK(count(seen, ButtonEventKind::Press) == 0u);
	CHECK(count(seen, ButtonEventKind::Repeat) == 0u);
	CHECK(count(seen, ButtonEventKind::BothHeld2s) == 1u);
	CHECK(count(seen, ButtonEventKind::BothReleased) == 1u);
}

TEST_CASE("button settle: a held button stops repeating at its release")
{
	std::vector<Transition> line;
	const std::uint64_t t = kTicksPerSecond;
	const std::uint64_t release = t + 2 * kTicksPerSecond;
	add_change(line, t, 1, true, 3, true);
	add_change(line, release, 1, false, 5, true);
	const std::vector<Seen> seen = core(settle(line), release + 10 * kTicksPerSecond);
	REQUIRE(count(seen, ButtonEventKind::Press) == 1u);
	CHECK(count(seen, ButtonEventKind::Repeat) >= 4u);
	for (const Seen &s : seen) {
		CHECK(s.at <= release + ButtonConfig().debounce_ticks);
	}
}

// The burst cap (edge_settle.h): a release whose contact chatters for 100 ms (every 1 ms) is read
// at the cap instead of only when the line is quiet. Each forced read posts only a change; the
// last level posted is "released", and the core, which debounces 20 ms, never repeats after the
// chatter ends.
TEST_CASE("button settle: a release that chatters past the cap still ends released")
{
	std::vector<Transition> line;
	const std::uint64_t press = kTicksPerSecond;
	const std::uint64_t release = press + 300 * kMs;
	add_change(line, press, 0, true, 2);
	for (std::uint64_t i = 0; i < 100; ++i) {
		line.push_back(Transition{release + i * kMs, 0, i % 2 == 1, false});
	}
	line.push_back(Transition{release + 100 * kMs, 0, false, false});
	const std::vector<Posted> p = settle(line);
	REQUIRE(p.size() >= 2u);
	CHECK(p.front().pressed);
	CHECK_FALSE(p.back().pressed);
	// Bounded: at most one post per cap of chatter, plus the press and the quiet end.
	CHECK(p.size() <= 2u + 100u * kMs / kMaxBurst + 1u);
	for (std::size_t k = 1; k < p.size(); ++k) {
		CHECK(p[k].pressed != p[k - 1].pressed);
		CHECK(p[k].deliver - p[k].ticks <= kMaxBurst);
	}
	const std::vector<Seen> seen = core(p, release + 3 * kTicksPerSecond);
	for (const Seen &s : seen) {
		CHECK(s.at <= release + 100 * kMs + ButtonConfig().debounce_ticks);
	}
}
