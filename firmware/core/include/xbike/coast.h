#pragma once
// Free coast-to-stop detector and resistance-level estimator: the independent check of the
// level the rider entered by hand (docs/firmware-architecture.md 5.3, docs/coast-accuracy.md).
//
// Feed every reed-switch pulse (pedalling and coasting alike) to on_pulse() and call poll()
// periodically. When no pulse has arrived for the stop timeout, poll() returns one result for
// the pulses before it, then forgets them.
//
// Method: the coast is the trailing run of strictly lengthening intervals; the shortest
// interval that starts the run (the last pedalling one) gives the reference cadence w0. For
// each level L the free-coast model dw/dt = -(a_L + b_L * g(w)) from <power_table.h> is
// integrated from w0 (fitted within a few % of the reference) and its crank angle at the
// observed pulse times is compared with the observed angles (n * 2pi / pulses_per_rev);
// "the crank stopped before the next pulse" is a constraint too. The level with the least
// squared relative error wins.
#include <array>
#include <cstdint>
#include <optional>

#include "xbike/ticks.h"

namespace xbike {

enum class CoastKind : std::uint8_t {
  kNone,       // no usable coast: see reason
  kEstimate,   // level, with the range [level_lo, level_hi] that fits about as well
  kHeavyOnly,  // too few intervals for a level, but every level that fits is >= heavy_level
};

enum class CoastReason : std::uint8_t {
  kOk,               // kind is kEstimate or kHeavyOnly
  kTooFewIntervals,  // fewer than min_intervals coast intervals (includes "resumed pedalling")
  kNoReference,      // no pedalling interval before the coast in the buffer
  kNotPlausible,     // no level fits; best is 1 (still pushing) or 16 (braked harder than 16)
  kInconsistent,     // no level fits, best in between (knob turned mid-coast, irregular)
};

struct CoastResult {
  CoastKind kind = CoastKind::kNone;
  CoastReason reason = CoastReason::kTooFewIntervals;
  std::uint8_t level = 0;     // best level 1..16 (0 when not fitted)
  std::uint8_t level_lo = 0;  // lowest level whose fit cost is within kBracketCost of the best
  std::uint8_t level_hi = 0;  // highest such level
  std::uint8_t intervals_used = 0;  // coast intervals (pulses after the coast start)
  float quality = 0.0F;     // best fit cost per observation; small is good, > kMaxQuality refused
  float start_rpm = 0.0F;   // reference cadence before the coast (crank rpm)
};

struct CoastConfig {
  std::uint8_t pulses_per_rev = 1;  // 0 is treated as 1
  // Must exceed the longest interval of a coast that still completes a step: about
  // sqrt(2 * step / a_1) = 3.8 s at 1 pulse per revolution.
  std::uint64_t stop_timeout_ticks = 4ULL * kTicksPerSecond;
  std::uint8_t min_intervals = 3;  // fewer coast intervals: no level estimate
  std::uint8_t heavy_level = 12;   // kHeavyOnly when every fitting level is >= this
};

class CoastDetector {
 public:
  static constexpr std::uint16_t kMaxIntervals = 128;  // newest intervals kept
  static constexpr float kSigma = 0.05F;      // angle error at pulse n: kSigma * step * sqrt(n)
  static constexpr float kPriorTol = 0.05F;   // w0 within ~5 % of the reference cadence
  static constexpr float kBracketCost = 4.0F; // levels within this cost of the best are "as good"
  static constexpr float kMaxQuality = 0.2F;  // refuse when best cost per observation exceeds it

  explicit CoastDetector(const CoastConfig& config = CoastConfig{});

  // One accepted (debounced) reed pulse. Pulses at or before the previous one are ignored. A
  // gap of at least the stop timeout without a poll() in between starts a fresh history.
  void on_pulse(std::uint64_t ticks);

  // Returns a result exactly once per stop, when now - last pulse >= stop timeout; otherwise
  // (also when now is earlier than the last pulse) nothing.
  std::optional<CoastResult> poll(std::uint64_t now_ticks);

 private:
  CoastResult analyse() const;
  bool steady_reference(int m) const;
  void clear();

  CoastConfig config_;
  float step_rad_;
  std::array<std::uint32_t, kMaxIntervals> intervals_{};  // ring buffer, ticks
  std::uint16_t head_ = 0;   // index of the oldest interval
  std::uint16_t count_ = 0;  // intervals stored
  std::uint64_t last_ = 0;
  bool has_last_ = false;
};

}  // namespace xbike
