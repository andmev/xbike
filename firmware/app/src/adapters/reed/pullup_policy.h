// Reed pull-up policy (FW3.15; docs/firmware-architecture.md 5.1, catalogue 7.1 R14-R16).
// Zephyr-free, host-tested (firmware/app/tests/host/test_reed_pullup_policy.cpp).
//
// Without the stock console the device itself holds the reed line high with the nRF52840 internal
// pull-up (about 13 kOhm). The reed shorts the line to GND when the magnet passes, so a magnet
// resting on the reed would draw 3 V / 13 kOhm = about 230 uA for as long as the bike stands. This
// state machine decides when the adapter (reed_gpio.cpp) may switch the pull-up off:
//
//   Normal  pull-up ON, interrupt on both edges (the unchanged ISR path).
//           -> Parked when a check finds the line closed and continuously closed (since the last
//              closing edge) for kReedParkAfterTicks or more.
//   Parked  pull-up OFF, edge interrupt OFF; once per kReedSamplePeriodTicks the adapter turns
//           the pull-up on, waits kReedSettleMicros, reads the line and calls on_timer().
//           -> Normal when a sample reads open; the decision then carries report_open: the adapter
//              posts ReedEdge{closed = false} stamped with the sample's time, so the core sees an
//              ordinary opening and counts the next closure as a revolution.
//
// Every input returns the full decision (mode, report_open, next deadline); the adapter applies it.
// Time is the 64-bit tick of the firmware (1/32768 s). Equal and backward timestamps are safe: an
// elapsed time is never negative (elapsed_ticks) and a deadline never wraps (add_sat).
#pragma once

#include <cstdint>

#include <xbike/ticks.h>

namespace xbike::app {

// DECISION: 5 s. One closure per pedal revolution (one magnet). The slowest cadence that still
// counts as pedalling is about 20 rpm = 3 s per revolution (the core's cadence stop timeout is
// also 3 s), and the reed is closed only while the magnet passes it: a small arc of the turn,
// well under half a revolution, so under 1.5 s even at 20 rpm. 5 s is more than three times that,
// and longer than a full revolution at 20 rpm: a moving pedal never parks the line. A rider who
// stops with the magnet on the reed costs 230 uA for 5 s, once.
constexpr std::uint64_t kReedParkAfterTicks = 5ULL * kTicksPerSecond;

// DECISION: 1 s. The first revolution after a parked stop is seen at most this late (plan 5),
// and the cost of sampling grows with its rate (estimate in docs/firmware-architecture.md 5.1).
constexpr std::uint64_t kReedSamplePeriodTicks = 1ULL * kTicksPerSecond;

// DECISION: 100 us settle between "pull-up on" and the read of a sample. RC of the line: the
// pull-up (11-16 kOhm, nominal 13 kOhm) charges the pin directly and the cable through the 1 kOhm
// series resistor: R <= 17 kOhm. C: a 1-2 m two-wire cable is about 50-100 pF/m, so <= 200 pF,
// plus the pin and the plug, about 250 pF in all: tau = 17 kOhm x 250 pF = 4.3 us, and the
// input reads high (0.7 VDD) after 1.2 tau = 5 us. 100 us is 23 tau, and still 5.9 tau for a
// 1 nF line (four times the estimate).
constexpr std::uint32_t kReedSettleMicros = 100U;

enum class ReedPullMode : std::uint8_t {
	Normal,  // pull-up on, edge interrupt on
	Parked,  // pull-up off, edge interrupt off, sampled once per period
};

struct ReedPullDecision {
	ReedPullMode mode;          // the mode the pin must be in after this input
	bool report_open;           // post ReedEdge{closed = false} at the input's time (leaving Parked)
	std::uint64_t next_timer;   // absolute tick for the next on_timer(); kNoDeadline = no timer
};

class ReedPullupPolicy {
 public:
	explicit ReedPullupPolicy(std::uint64_t park_after_ticks = kReedParkAfterTicks,
				  std::uint64_t sample_period_ticks = kReedSamplePeriodTicks)
	    : park_after_(park_after_ticks), sample_period_(sample_period_ticks)
	{
	}

	// At init: the line level read with the pull-up on. Always Normal.
	ReedPullDecision start(bool closed, std::uint64_t now);

	// Normal: an edge the ISR posted (the sampled level and its timestamp). A closing edge starts
	// the "closed since" clock. Parked: ignored (the edge interrupt is off; a stale one changes
	// nothing).
	ReedPullDecision on_edge(bool closed, std::uint64_t ticks);

	// The timer at next_timer fired. `closed` is the line read with the pull-up on (in Parked the
	// adapter switched it on and waited kReedSettleMicros first).
	ReedPullDecision on_timer(bool closed, std::uint64_t now);

	ReedPullMode mode() const { return mode_; }

 private:
	ReedPullDecision decision(bool report_open) const
	{
		return ReedPullDecision{mode_, report_open, next_timer_};
	}

	std::uint64_t park_after_;
	std::uint64_t sample_period_;
	ReedPullMode mode_ = ReedPullMode::Normal;
	bool line_closed_ = false;         // Normal: the last level seen
	std::uint64_t closed_since_ = 0;   // Normal, line_closed_: time of the closing edge
	std::uint64_t next_timer_ = kNoDeadline;
};

}  // namespace xbike::app
