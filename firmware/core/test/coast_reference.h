#pragma once
// TEST-ONLY REFERENCE: the coast detector exactly as it was before the analysis was split into
// bounded steps (develop 4751ce2, firmware/core/src/coast.cpp and include/xbike/coast.h), renamed
// MonolithicCoast. analyse() runs to completion inside poll(). test_coast_steps.cpp checks that
// the stepped CoastDetector gives bit-identical results. Never linked into the product; do not
// edit the algorithm here (it is the reference), only keep it compiling.
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>

#include <power_table.h>

#include "xbike/coast.h"
#include "xbike/ticks.h"

namespace xbike::ref_coast {

class MonolithicCoast {
 public:
  static constexpr std::uint16_t kMaxIntervals = 128;  // newest intervals kept
  static constexpr float kSigma = 0.05F;      // angle error at pulse n: kSigma * step * sqrt(n)
  static constexpr float kPriorTol = 0.05F;   // w0 within ~5 % of the reference cadence
  static constexpr float kBracketCost = 4.0F; // levels within this cost of the best are "as good"
  static constexpr float kMaxQuality = 0.2F;  // refuse when best cost per observation exceeds it

  explicit MonolithicCoast(const CoastConfig& config = CoastConfig{});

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


namespace detail {
constexpr float kTwoPi = 6.28318531F;
constexpr float kSecondsPerTick = 1.0F / static_cast<float>(kTicksPerSecond);
// Speed steps of the model integration from w0 down to 0 (midpoint rule in w).
constexpr int kSpeedSteps = 256;
constexpr int kGoldenIters = 24;
constexpr float kGolden = 0.618034F;
// w0 is searched within +-kSearchWidth * kPriorTol of the reference speed.
constexpr float kSearchWidth = 3.0F;
// A run interval counts as coasting only if it is longer than the one before by at least this
// share of what level 1 (the weakest brake) would add; shorter growth is pedalling jitter.
constexpr float kTrimShare = 0.35F;

inline float decel(const LevelParams& p, float w) {
  const float x = w / kWcRadS;
  return p.a + p.b * w / (1.0F + x * x);
}

inline float sq(float x) { return x * x; }

// Observed coast: k pulse times (s after the coast start) at angles step * 1..k, and no pulse
// at step * (k + 1).
struct Coast {
  const std::uint32_t* ring;
  std::uint16_t first;  // ring index of the first coast interval
  int k;
  float step;
  float w0_ref;
};

// Squared, normalised misfit of `level` started at w0: relative angle error at every observed
// pulse, a penalty if the model would have produced another pulse before stopping, and the
// distance of w0 from the reference cadence.
inline float cost(const LevelParams& p, float w0, const Coast& c) {
  const float h = w0 / static_cast<float>(kSpeedSteps);
  float th = 0.0F;
  float t = 0.0F;
  float w = w0;
  float sum = 0.0F;
  int i = 0;
  std::uint64_t cum = 0;
  float t_obs = 0.0F;
  auto next_obs = [&]() {
    cum += c.ring[(c.first + i) % MonolithicCoast::kMaxIntervals];
    t_obs = static_cast<float>(cum) * kSecondsPerTick;
  };
  // Variance of the angle error at pulse n: (kSigma * step)^2 * n. The model error is mostly
  // systematic and grows along the coast; sqrt(n) keeps late pulses (where a turned knob
  // shows) from being drowned, unlike a plain relative error.
  const float var1 = sq(MonolithicCoast::kSigma * c.step);
  auto add = [&](float angle) {
    const float n = static_cast<float>(i + 1);
    sum += sq(angle - c.step * n) / (var1 * n);
    ++i;
  };
  if (c.k > 0) {
    next_obs();
  }
  for (int s = 0; s < kSpeedSteps; ++s) {
    const float wm = w - 0.5F * h;
    const float dt = h / decel(p, wm);
    const float dth = wm * dt;
    while (i < c.k && t_obs <= t + dt) {
      add(th + dth * (t_obs - t) / dt);
      if (i < c.k) {
        next_obs();
      }
    }
    th += dth;
    t += dt;
    w -= h;
  }
  while (i < c.k) {
    add(th);  // the model stopped before this pulse
  }
  const float no_pulse = c.step * static_cast<float>(c.k + 1);
  if (th > no_pulse) {
    sum += sq(th - no_pulse) / (var1 * static_cast<float>(c.k + 1));
  }
  return sum + sq((w0 - c.w0_ref) / (MonolithicCoast::kPriorTol * c.w0_ref));
}

// Least cost over w0 for one level (golden-section search).
inline float fit_level(const LevelParams& p, const Coast& c) {
  float lo = c.w0_ref * (1.0F - kSearchWidth * MonolithicCoast::kPriorTol);
  float hi = c.w0_ref * (1.0F + kSearchWidth * MonolithicCoast::kPriorTol);
  float x1 = hi - kGolden * (hi - lo);
  float x2 = lo + kGolden * (hi - lo);
  float f1 = cost(p, x1, c);
  float f2 = cost(p, x2, c);
  for (int it = 0; it < kGoldenIters; ++it) {
    if (f1 < f2) {
      hi = x2;
      x2 = x1;
      f2 = f1;
      x1 = hi - kGolden * (hi - lo);
      f1 = cost(p, x1, c);
    } else {
      lo = x1;
      x1 = x2;
      f1 = f2;
      x2 = lo + kGolden * (hi - lo);
      f2 = cost(p, x2, c);
    }
  }
  return std::min(f1, f2);
}
}  // namespace detail
using namespace detail;

inline MonolithicCoast::MonolithicCoast(const CoastConfig& config)
    : config_(config),
      step_rad_(kTwoPi /
                static_cast<float>(config.pulses_per_rev == 0 ? 1 : config.pulses_per_rev)) {}

inline void MonolithicCoast::clear() {
  head_ = 0;
  count_ = 0;
}

inline void MonolithicCoast::on_pulse(std::uint64_t ticks) {
  if (!has_last_) {
    has_last_ = true;
    last_ = ticks;
    return;
  }
  if (ticks <= last_) {
    return;  // duplicate or clock went backwards
  }
  const std::uint64_t dt = ticks - last_;
  last_ = ticks;
  if (dt >= config_.stop_timeout_ticks) {
    clear();  // a stop nobody polled: start over
    return;
  }
  const auto v = static_cast<std::uint32_t>(std::min<std::uint64_t>(dt, UINT32_MAX));
  if (count_ < kMaxIntervals) {
    intervals_[(head_ + count_) % kMaxIntervals] = v;
    ++count_;
  } else {
    intervals_[head_] = v;
    head_ = static_cast<std::uint16_t>((head_ + 1) % kMaxIntervals);
  }
}

inline std::optional<CoastResult> MonolithicCoast::poll(std::uint64_t now_ticks) {
  if (!has_last_ || elapsed_ticks(now_ticks, last_) < config_.stop_timeout_ticks) {
    return std::nullopt;
  }
  const CoastResult r = analyse();
  clear();
  has_last_ = false;
  return r;
}

inline bool MonolithicCoast::steady_reference(int m) const {
  // "Stopped from a known cadence": the reference interval is within 10 % of the one before
  // (not a single push after a coast, which would otherwise look like a strong brake).
  const std::uint64_t ref = intervals_[static_cast<std::size_t>((head_ + m) % kMaxIntervals)];
  const std::uint64_t prev = intervals_[static_cast<std::size_t>((head_ + m - 1) % kMaxIntervals)];
  return prev * 10 <= ref * 11 && ref * 10 <= prev * 11;
}

inline CoastResult MonolithicCoast::analyse() const {
  CoastResult r;
  const int n = count_;
  if (n == 0) {
    return r;  // kNone, kTooFewIntervals
  }
  auto at = [&](int i) {
    return intervals_[static_cast<std::size_t>((head_ + i) % kMaxIntervals)];
  };
  // Trailing run of strictly lengthening intervals; its first one is the reference.
  int m = n - 1;
  while (m > 0 && at(m - 1) < at(m)) {
    --m;
  }
  if (m == 0) {
    r.reason = CoastReason::kNoReference;  // nothing shows the run started from pedalling
    return r;
  }
  // Drop leading run intervals that grow too little to be coasting (pedalling jitter).
  const LevelParams& weakest = kLevels[0];
  while (m < n - 1) {
    const float w = step_rad_ / (static_cast<float>(at(m)) * kSecondsPerTick);
    const float min_ratio = 1.0F + kTrimShare * decel(weakest, w) * step_rad_ / (w * w);
    if (static_cast<float>(at(m + 1)) >= static_cast<float>(at(m)) * min_ratio) {
      break;
    }
    ++m;
  }
  Coast c{intervals_.data(), static_cast<std::uint16_t>((head_ + m + 1) % kMaxIntervals),
          n - 1 - m, step_rad_, step_rad_ / (static_cast<float>(at(m)) * kSecondsPerTick)};

  std::array<float, kNumLevels> costs{};
  std::size_t best = 0;
  for (std::size_t l = 0; l < kNumLevels; ++l) {
    costs[l] = fit_level(kLevels[l], c);
    if (costs[l] < costs[best]) {
      best = l;
    }
  }
  std::size_t lo = kNumLevels;
  std::size_t hi = 0;
  for (std::size_t l = 0; l < kNumLevels; ++l) {
    if (costs[l] <= costs[best] + kBracketCost) {
      lo = std::min(lo, l);
      hi = l;
    }
  }
  r.level = static_cast<std::uint8_t>(best + 1);
  r.level_lo = static_cast<std::uint8_t>(lo + 1);
  r.level_hi = static_cast<std::uint8_t>(hi + 1);
  r.intervals_used = static_cast<std::uint8_t>(c.k);
  r.quality = costs[best] / static_cast<float>(c.k + 1);
  r.start_rpm = c.w0_ref * 60.0F / kTwoPi;
  const bool fits = r.quality <= kMaxQuality;
  if (c.k >= config_.min_intervals) {
    if (fits) {
      r.kind = CoastKind::kEstimate;
      r.reason = CoastReason::kOk;
    } else {
      r.reason = (best == 0 || best == kNumLevels - 1) ? CoastReason::kNotPlausible
                                                       : CoastReason::kInconsistent;
    }
  } else if (fits && r.level_lo >= config_.heavy_level && steady_reference(m)) {
    r.kind = CoastKind::kHeavyOnly;
    r.reason = CoastReason::kOk;
  }
  return r;
}

}  // namespace xbike::ref_coast
