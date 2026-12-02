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
// Posts made by other paths (the reed's parked sample and catch-up reads, the buttons' boot
// correction and resync) go through posted(), so "the last level posted" is always what the core
// was last told. Timestamps posted through this class never go backwards: a burst whose first edge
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
};

class EdgeSettle {
 public:
	explicit EdgeSettle(std::uint64_t settle_ticks) : settle_(settle_ticks) {}

	// At init: the level the core already knows before the interrupt is enabled (not posted: the
	// reed starts open in the core; the buttons hand their boot level to the core in Boot).
	void start(bool active)
	{
		last_active_ = active;
		last_ticks_ = 0;
		burst_open_ = false;
	}

	// A PORT event at `now`. Returns the absolute tick at which the settle timer must fire.
	std::uint64_t on_interrupt(std::uint64_t now)
	{
		if (!burst_open_) {
			burst_open_ = true;
			first_ = now;
		}
		return add_sat(now, settle_);
	}

	// The settle timer fired and read `active`. Ends the burst. A stale timer (no burst open: it
	// was cancelled) posts nothing.
	SettledLevel on_settled(bool active)
	{
		const std::uint64_t ticks = first_ > last_ticks_ ? first_ : last_ticks_;
		const bool was_open = burst_open_;
		burst_open_ = false;
		if (!was_open || active == last_active_) {
			return SettledLevel{false, active, ticks};
		}
		posted(active, ticks);
		return SettledLevel{true, active, ticks};
	}

	// Another path posted the level `active` at `ticks`.
	void posted(bool active, std::uint64_t ticks)
	{
		last_active_ = active;
		last_ticks_ = ticks > last_ticks_ ? ticks : last_ticks_;
	}

	// Drop an open burst (the reed line is parked: its level is known only from the samples).
	void cancel() { burst_open_ = false; }

	bool burst_open() const { return burst_open_; }
	bool last_active() const { return last_active_; }

 private:
	std::uint64_t settle_;
	bool burst_open_ = false;
	std::uint64_t first_ = 0;
	bool last_active_ = false;
	std::uint64_t last_ticks_ = 0;
};

}  // namespace xbike::app
