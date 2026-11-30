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
//
// The fit is resumable (docs/firmware-architecture.md 5.3, "the coast check in steps"): when the
// stop is found, poll() captures the coast intervals into a buffer of their own (immutable from
// then on), forgets the pulse history, and fits the 16 levels in bounded steps of at most
// `max_evals` evaluations of the model cost, one step per poll() call. The result is
// bit-identical to fitting in one go (max_evals = 0); only the call that returns it is later.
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

  // Work of the fit, counted, never timed. One evaluation of the model cost integrates kSpeedSteps
  // speed steps and visits each coast interval once: kSpeedSteps + intervals + 1 operations.
  static constexpr std::uint16_t kLevelsFitted = 16;  // power_table.h kNumLevels (checked)
  static constexpr std::uint16_t kSpeedSteps = 256;
  static constexpr std::uint16_t kEvalsPerLevel = 26;  // golden-section search: 2 + 24 iterations
  static constexpr std::uint16_t kEvalsPerAnalysis = kLevelsFitted * kEvalsPerLevel;  // 416
  static constexpr std::uint32_t kMaxOpsPerEval = kSpeedSteps + kMaxIntervals;  // 384
  // Capturing a stop (finding the run, trimming it, copying it: at most kMaxIntervals each) and
  // the final bracket over the levels (2 x kLevelsFitted).
  static constexpr std::uint32_t kMaxOpsOverhead = 3U * kMaxIntervals + 2U * kLevelsFitted;
  // The most work one poll(now, max_evals) does: the bound the step-cost test checks.
  static constexpr std::uint32_t max_ops_per_poll(std::uint16_t max_evals) {
    return static_cast<std::uint32_t>(max_evals == 0 ? kEvalsPerAnalysis : max_evals) * kMaxOpsPerEval +
           kMaxOpsOverhead;
  }

  explicit CoastDetector(const CoastConfig& config = CoastConfig{});

  // As constructed with `config` (history and any unfinished analysis dropped), in place: the
  // detector is over 1 kB, too large to assign from a temporary on a 3 kB stack.
  void reset(const CoastConfig& config);
  void reset() { reset(config_); }
  // Forgets the pulse history (a coast in progress) but lets a fit already captured finish: its
  // coast ended before whatever calls this.
  void forget_history() {
    clear();
    has_last_ = false;
  }

  // One accepted (debounced) reed pulse. Pulses at or before the previous one are ignored. A
  // gap of at least the stop timeout without a poll() in between starts a fresh history.
  // During an analysis the pulse starts the next history; the captured coast is not touched.
  void on_pulse(std::uint64_t ticks);

  // Returns a result exactly once per stop. A stop is found when now - last pulse >= stop timeout
  // (not when now is earlier than the last pulse). With max_evals = 0 the fit runs to completion
  // and the result comes from the same call. Otherwise each call does at most max_evals cost
  // evaluations of an analysis in progress (whatever `now` is) and returns the result from the
  // call that completes it; busy() is true in between. A stop found while an analysis is still in
  // progress is captured by the first call after that analysis has returned its result.
  std::optional<CoastResult> poll(std::uint64_t now_ticks, std::uint16_t max_evals = 0);

  // An analysis is captured and unfinished: poll() again soon to complete it.
  bool busy() const { return fitting_; }

  // Work done by the last poll(): operations (see kMaxOpsPerEval) and cost evaluations.
  std::uint32_t last_poll_ops() const { return ops_; }
  std::uint16_t last_poll_evals() const { return evals_; }

 private:
  // The captured coast, as the fit sees it.
  struct Captured {
    std::array<std::uint32_t, kMaxIntervals> intervals{};  // coast intervals only, from index 0
    int k = 0;                // coast intervals
    float w0_ref = 0.0F;      // reference speed, rad/s
    bool steady = false;      // steady_reference() of the run start, taken at capture
  };
  // Golden-section search of one level, resumable after every cost evaluation.
  struct Search {
    float lo = 0.0F;
    float hi = 0.0F;
    float x1 = 0.0F;
    float x2 = 0.0F;
    float f1 = 0.0F;
    float f2 = 0.0F;
    std::uint16_t eval = 0;  // evaluations done for this level, 0..kEvalsPerLevel
  };

  std::optional<CoastResult> capture();
  std::optional<CoastResult> fit(std::uint16_t max_evals);
  void eval_once();
  CoastResult finish();
  bool steady_reference(int m) const;
  void clear();

  CoastConfig config_;
  float step_rad_;
  std::array<std::uint32_t, kMaxIntervals> intervals_{};  // ring buffer, ticks
  std::uint16_t head_ = 0;   // index of the oldest interval
  std::uint16_t count_ = 0;  // intervals stored
  std::uint64_t last_ = 0;
  bool has_last_ = false;

  // The analysis in progress (fitting_).
  bool fitting_ = false;
  Captured cap_{};
  Search search_{};
  std::array<float, kLevelsFitted> costs_{};
  std::uint8_t level_ = 0;  // index of the level being fitted
  std::uint8_t best_ = 0;   // index of the best level so far
  std::uint32_t ops_ = 0;
  std::uint16_t evals_ = 0;
};

}  // namespace xbike
