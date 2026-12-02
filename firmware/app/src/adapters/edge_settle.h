// Edge settling for a bouncing contact on a SENSE/PORT-event pin (docs/firmware-architecture.md
// 5.1, 5.4; catalogue 7.1 R9, R16; 7.4 U30). Used by the reed (reed_gpio.cpp) and, one instance per
// pin, by the two buttons (buttons_gpio.cpp). Zephyr-free, header-only, host-tested
// (firmware/app/tests/host/test_reed_edge_settle.cpp, test_button_edge_settle.cpp).
//
// Why: contacts bounce when they close or open. On the nRF52840 the PORT ISR runs some
// microseconds after the first edge and, on the real bike (tools/hil/data/
// reed-trace-2026-12-02-breadboard.log), read the reed line HIGH ("open") during a bounce for 36
// of about 38 closures. The driver had already re-armed SENSE for HIGH and cleared the LATCH bit of
// that bounce, so the line settling LOW gave no further event: the closure was lost
// (reed_gpio.cpp has the driver details). A level read inside the ISR cannot be trusted. The
// buttons use the same driver path, so a lost release would leave the core believing the button
// held, and it would repeat.
//
// What: an interrupt only says "the line moved". The adapter calls on_interrupt() for every PORT
// event; it records the time of the first edge of a burst and returns the deadline of a one-shot
// settle timer, restarted by every further edge of the burst. When the timer fires the adapter
// reads the settled level and calls on_settled(): a level different from the last one posted is
// posted once, stamped with the burst's FIRST edge (the true moment of the closure or opening, so
// cadence and button debounce keep their timing). A burst that settles at the level already posted
// (a bounce, a spike, a pull-up reconfiguration) posts nothing. "active" is the logical level:
// reed closed, button pressed. One instance per pin: two pins never share a burst.
//
// A burst is capped: the timer never fires later than `max_burst` after the burst's first edge,
// even if the line is still moving (noise faster than one edge per settle time would otherwise
// restart the timer for ever: nothing posted, and the reed's park policy never told, so a noisy
// closed line would never park and would keep drawing about 230 uA). The level read at the cap is
// handled like a settled one, and the result says `forced`: the line was still moving when it was
// read. The next edge opens a new burst.
// DECISION: the cap is CONFIG_XBIKE_EDGE_SETTLE_MAX_BURST_US (30 ms by default, Kconfig.xbike).
// Real contact bounce lasts well under 5 ms, so a real closure, opening, press or release always
// settles before the cap and keeps its exact behaviour; only a line that chatters for 30 ms is read
// at the cap. 30 ms is also far below the reed's shortest closure that matters (about 18 ms of
// quiet closure at 250 rpm comes after a bounce of under 1 ms) and below the 1 s a parked sample
// takes, so the cap never delays a real edge. Cost: one extra timer expiry per 30 ms of noise.
//
// start() sets the level the core already knows before the interrupt is enabled; both adapters call
// it in their init path (the reed: open, the core's own start; the buttons: the level read for the
// Boot event). Posts made by other paths (the reed's parked sample and its catch-up reads, the
// buttons' boot correction and resync) go through posted(), so "the last level posted" is always
// what the core was last told. Timestamps posted through this class never go backwards: a burst whose first edge
// lies before the last post is stamped with the last post's time.
//
// Time is the 64-bit tick of the firmware (1/32768 s).
#pragma once

#include <cstdint>

#include <xbike/ticks.h>

namespace xbike::app {

struct SettledLevel {
	bool post;             // post the edge (level `active`) stamped `ticks`
	bool active;           // the settled logical level (reed closed, button pressed)
	std::uint64_t ticks;   // the burst's first edge (never before the last post)
	bool forced;           // read at the burst cap: the line was still moving
};

class EdgeSettle {
 public:
	EdgeSettle(std::uint64_t settle_ticks, std::uint64_t max_burst_ticks)
	    : settle_(settle_ticks), max_burst_(max_burst_ticks)
	{
	}

	// At init: the level the core already knows before the interrupt is enabled (not posted: the
	// reed starts open in the core; the buttons hand their boot level to the core in Boot).
	void start(bool active)
	{
		last_active_ = active;
		last_ticks_ = 0;
		burst_open_ = false;
		forced_ = false;
	}

	// A PORT event at `now`. Returns the absolute tick at which the settle timer must fire: the
	// settle time after this edge, but never later than the cap after the burst's first edge.
	std::uint64_t on_interrupt(std::uint64_t now)
	{
		if (!burst_open_) {
			burst_open_ = true;
			first_ = now;
		}
		const std::uint64_t quiet = add_sat(now, settle_);
		const std::uint64_t cap = add_sat(first_, max_burst_);
		forced_ = cap < quiet;
		return forced_ ? cap : quiet;
	}

	// The settle timer fired and read `active`. Ends the burst. A stale timer (no burst open: it
	// was cancelled) posts nothing.
	SettledLevel on_settled(bool active)
	{
		const std::uint64_t ticks = first_ > last_ticks_ ? first_ : last_ticks_;
		const bool was_open = burst_open_;
		burst_open_ = false;
		const bool forced = was_open && forced_;
		forced_ = false;
		if (!was_open || active == last_active_) {
			return SettledLevel{false, active, ticks, forced};
		}
		posted(active, ticks);
		return SettledLevel{true, active, ticks, forced};
	}

	// Another path posted the level `active` at `ticks`.
	void posted(bool active, std::uint64_t ticks)
	{
		last_active_ = active;
		last_ticks_ = ticks > last_ticks_ ? ticks : last_ticks_;
	}

	// Drop an open burst (the reed line is parked: its level is known only from the samples).
	void cancel()
	{
		burst_open_ = false;
		forced_ = false;
	}

	bool burst_open() const { return burst_open_; }
	bool last_active() const { return last_active_; }

 private:
	std::uint64_t settle_;
	std::uint64_t max_burst_;
	bool burst_open_ = false;
	bool forced_ = false;  // the timer of the open burst is set to the cap
	std::uint64_t first_ = 0;
	bool last_active_ = false;
	std::uint64_t last_ticks_ = 0;
};

}  // namespace xbike::app
