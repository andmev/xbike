// Reed edge settling (docs/firmware-architecture.md 5.1; catalogue 7.1 R9, R16).
// Zephyr-free, header-only, host-tested (firmware/app/tests/host/test_reed_edge_settle.cpp).
//
// Why: the reed's contacts bounce when they close. On the nRF52840 the PORT ISR runs some
// microseconds after the first edge and, on the real bike (tools/hil/data/
// reed-trace-2026-12-02-breadboard.log), read the line HIGH ("open") during a bounce for 36 of
// about 38 closures. The driver had already re-armed SENSE for HIGH and cleared the LATCH bit of
// that bounce, so the line settling LOW gave no further event: the closure was lost
// (reed_gpio.cpp has the driver details). A level read inside the ISR cannot be trusted.
//
// What: an interrupt only says "the line moved". The adapter calls on_interrupt() for every PORT
// event; it records the time of the first edge of a burst and returns the deadline of a one-shot
// settle timer, restarted by every further edge of the burst. When the timer fires the adapter
// reads the settled level and calls on_settled(): a level different from the last one posted is
// posted once, stamped with the burst's FIRST edge (the true moment of the closure or opening, so
// the cadence keeps its timing). A burst that settles at the level already posted (a bounce, a
// spike, a pull-up reconfiguration) posts nothing.
//
// Posts made by other paths (the parked sample, the catch-up reads of reed_gpio.cpp) go through
// posted(), so "the last level posted" is always what the core was last told. Timestamps posted
// through this class never go backwards: a burst whose first edge lies before the last post is
// stamped with the last post's time.
//
// Time is the 64-bit tick of the firmware (1/32768 s).
#pragma once

#include <cstdint>

#include <xbike/ticks.h>

namespace xbike::app {

struct ReedSettled {
	bool post;             // post ReedEdge{closed} stamped `ticks`
	bool closed;           // the settled level
	std::uint64_t ticks;   // the burst's first edge (never before the last post)
};

class ReedEdgeSettle {
 public:
	explicit ReedEdgeSettle(std::uint64_t settle_ticks) : settle_(settle_ticks) {}

	// At init: the level the line has before the interrupt is enabled (not posted: the core
	// starts with the line open; a closed line at init is posted by the adapter through posted()).
	void start(bool closed)
	{
		last_closed_ = closed;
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

	// The settle timer fired and read `closed`. Ends the burst. A stale timer (no burst open: it
	// was cancelled) posts nothing.
	ReedSettled on_settled(bool closed)
	{
		const std::uint64_t ticks = first_ > last_ticks_ ? first_ : last_ticks_;
		const bool was_open = burst_open_;
		burst_open_ = false;
		if (!was_open || closed == last_closed_) {
			return ReedSettled{false, closed, ticks};
		}
		posted(closed, ticks);
		return ReedSettled{true, closed, ticks};
	}

	// Another path posted ReedEdge{closed} at `ticks`.
	void posted(bool closed, std::uint64_t ticks)
	{
		last_closed_ = closed;
		last_ticks_ = ticks > last_ticks_ ? ticks : last_ticks_;
	}

	// Drop an open burst (the line is parked: its level is known only from the samples).
	void cancel() { burst_open_ = false; }

	bool burst_open() const { return burst_open_; }
	bool last_closed() const { return last_closed_; }

 private:
	std::uint64_t settle_;
	bool burst_open_ = false;
	std::uint64_t first_ = 0;
	bool last_closed_ = false;
	std::uint64_t last_ticks_ = 0;
};

}  // namespace xbike::app
