#pragma once
// Grip touch: edges of the grip board's output `O` (D6) in, "hands on" / "hands off" and whether
// to celebrate out (FW3.13). The board gives no usable heart rate (tasks/pulse-re.md, FW3.12); it
// stays useful as a touch sensor.
//
// The signal (tools/hil/data/pulse-2026-11-30-board-only.log): with both hands on the grips the
// board pulls `O` low for about 2 ms every 100.15 ms (standard deviation 0.11 ms); with hands off
// the line stays high. Taking hold and shifting the hands give 330-560 ms glitches (the line low
// or high for that long).
//
//   pulse      a falling edge: a report of the line low after it was last reported high (or after
//              start or reset()). Repeated low reports (a stuck-low line) are one pulse.
//   Touched    on the pulse that completes a run of `pulses_to_touch` (8) pulses, each spaced
//              80-130 ms from the one before (about 0.7 s of train; a spacing outside the window
//              starts a new run with that pulse). Only while not touched.
//   Released   `release_ticks` (1 s) after the last pulse of any spacing, so a glitch inside a hold
//              gives neither a Released nor a new Touched.
//   celebrate  set on a Touched when no celebration was shown in the last `cooldown_ticks` (600 s):
//              the caller may celebrate. Only the caller knows whether it did (the display may be off, a
//              message may be on top), so the cooldown starts when it says so with celebrated(), not
//              on the Touched: a celebration that is not shown does not use up the 10 minutes. Until
//              the first celebrated() after boot every Touched asks.
//
// Time is the caller's: every call carries ticks. A timestamp older than the newest one seen is
// treated as the newest. Equal timestamps space pulses 0 apart, which breaks a run, so equal or
// backward timestamps and floods of edges never give a Touched. Each call does a fixed amount of
// work: the state is a few counters, no history.
#include <cstdint>

#include "xbike/ticks.h"

namespace xbike {

enum class GripEvent : std::uint8_t { None, Touched, Released };

struct GripResult {
  GripEvent event = GripEvent::None;
  bool celebrate = false;  // only ever true with Touched: no celebration shown within the cooldown
};

// Tick counts are 32-bit (up to 36 hours) to keep the object small.
struct GripConfig {
  std::uint32_t min_spacing_ticks = 80U * kTicksPerSecond / 1000;   // 2621
  std::uint32_t max_spacing_ticks = 130U * kTicksPerSecond / 1000;  // 4259
  std::uint32_t release_ticks = kTicksPerSecond;
  std::uint32_t cooldown_ticks = 600U * kTicksPerSecond;
  std::uint8_t pulses_to_touch = 8;
};

class GripTouch {
 public:
  // Made safe: at least 2 pulses to touch, max spacing >= min spacing, release > max spacing (so a
  // pulse that ends a hold by arriving late can never also complete a run in the same call).
  explicit GripTouch(const GripConfig& config = GripConfig());

  // A reported level of `O` (`low` true: the line is low). Returns the Released that fell due
  // before this edge, or the Touched this pulse completes; never both (see the constructor).
  GripResult on_edge(bool low, std::uint64_t ticks);
  // Released, once its deadline has passed; otherwise None.
  GripResult poll(std::uint64_t now_ticks);
  // The caller showed a celebration at `ticks`: the cooldown runs from there (from the newest tick seen, if
  // `ticks` is older). Called for a Touched with celebrate, and only if the celebration was actually shown.
  void celebrated(std::uint64_t ticks);

  // Ticks from `now_ticks` until poll() can give the Released (0 if already due), or kNoDeadline
  // while not touched: no wake-ups while hands are off or while a run is building (a Touched only
  // ever comes from an edge).
  std::uint64_t ticks_until_deadline(std::uint64_t now_ticks) const;

  bool touched() const { return touched_; }
  const GripConfig& config() const { return cfg_; }

  // The board was powered down (the ride ended): forget the hold and the run, without a Released.
  // The celebration cooldown and the clock are kept.
  void reset();

 private:
  std::uint64_t advance(std::uint64_t ticks);
  bool release_due() const;

  GripConfig cfg_;
  std::uint8_t run_ = 0;           // pulses in the current run, capped at pulses_to_touch
  bool line_low_ = false;          // the level last reported
  bool have_pulse_ = false;        // last_pulse_ is valid
  bool touched_ = false;
  bool celebrated_ = false;        // last_celebration_ is valid: a celebration was shown
  std::uint64_t now_ = 0;          // the newest tick seen
  std::uint64_t last_pulse_ = 0;
  std::uint64_t last_celebration_ = 0;
};

}  // namespace xbike
