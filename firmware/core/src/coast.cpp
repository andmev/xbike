#include "xbike/coast.h"

#include <algorithm>

#include <power_table.h>

namespace xbike {

static_assert(CoastDetector::kLevelsFitted == kNumLevels, "one fit per level of the power table");

namespace {
constexpr float kTwoPi = 6.28318531F;
constexpr float kSecondsPerTick = 1.0F / static_cast<float>(kTicksPerSecond);
// Speed steps of the model integration from w0 down to 0 (midpoint rule in w).
constexpr int kSpeedSteps = CoastDetector::kSpeedSteps;
// Golden-section search per level: 2 evaluations, then 24 iterations of one each.
static_assert(CoastDetector::kEvalsPerLevel == 2 + 24, "24 golden-section iterations per level");
constexpr float kGolden = 0.618034F;
// w0 is searched within +-kSearchWidth * kPriorTol of the reference speed.
constexpr float kSearchWidth = 3.0F;
// A run interval counts as coasting only if it is longer than the one before by at least this
// share of what level 1 (the weakest brake) would add; shorter growth is pedalling jitter.
constexpr float kTrimShare = 0.35F;

float decel(const LevelParams& p, float w) {
  const float x = w / kWcRadS;
  return p.a + p.b * w / (1.0F + x * x);
}

float sq(float x) { return x * x; }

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
float cost(const LevelParams& p, float w0, const Coast& c) {
  const float h = w0 / static_cast<float>(kSpeedSteps);
  float th = 0.0F;
  float t = 0.0F;
  float w = w0;
  float sum = 0.0F;
  int i = 0;
  std::uint64_t cum = 0;
  float t_obs = 0.0F;
  auto next_obs = [&]() {
    cum += c.ring[(c.first + i) % CoastDetector::kMaxIntervals];
    t_obs = static_cast<float>(cum) * kSecondsPerTick;
  };
  // Variance of the angle error at pulse n: (kSigma * step)^2 * n. The model error is mostly
  // systematic and grows along the coast; sqrt(n) keeps late pulses (where a turned knob
  // shows) from being drowned, unlike a plain relative error.
  const float var1 = sq(CoastDetector::kSigma * c.step);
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
  return sum + sq((w0 - c.w0_ref) / (CoastDetector::kPriorTol * c.w0_ref));
}

}  // namespace

CoastDetector::CoastDetector(const CoastConfig& config)
    : config_(config),
      step_rad_(kTwoPi /
                static_cast<float>(config.pulses_per_rev == 0 ? 1 : config.pulses_per_rev)) {}

// Only what is read before it is written again: the ring beyond count_, last_ without has_last_
// and the fit state before capture() are never read.
void CoastDetector::reset(const CoastConfig& config) {
  config_ = config;
  step_rad_ = kTwoPi / static_cast<float>(config.pulses_per_rev == 0 ? 1 : config.pulses_per_rev);
  clear();
  has_last_ = false;
  fitting_ = false;
}

void CoastDetector::clear() {
  head_ = 0;
  count_ = 0;
}

void CoastDetector::on_pulse(std::uint64_t ticks) {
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

std::optional<CoastResult> CoastDetector::poll(std::uint64_t now_ticks, std::uint16_t max_evals) {
  ops_ = 0;
  evals_ = 0;
  if (!fitting_) {
    if (!has_last_ || elapsed_ticks(now_ticks, last_) < config_.stop_timeout_ticks) {
      return std::nullopt;
    }
    const std::optional<CoastResult> early = capture();
    clear();
    has_last_ = false;
    if (early) {
      return early;  // nothing to fit
    }
  }
  return fit(max_evals);
}

bool CoastDetector::steady_reference(int m) const {
  // "Stopped from a known cadence": the reference interval is within 10 % of the one before
  // (not a single push after a coast, which would otherwise look like a strong brake).
  const std::uint64_t ref = intervals_[static_cast<std::size_t>((head_ + m) % kMaxIntervals)];
  const std::uint64_t prev = intervals_[static_cast<std::size_t>((head_ + m - 1) % kMaxIntervals)];
  return prev * 10 <= ref * 11 && ref * 10 <= prev * 11;
}

// The stop is found: the coast is taken out of the history into cap_ (from here on immutable
// until the result), or, when there is nothing to fit, the result is returned at once.
std::optional<CoastResult> CoastDetector::capture() {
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
    ++ops_;
  }
  if (m == 0) {
    r.reason = CoastReason::kNoReference;  // nothing shows the run started from pedalling
    return r;
  }
  // Drop leading run intervals that grow too little to be coasting (pedalling jitter).
  const LevelParams& weakest = kLevels[0];
  while (m < n - 1) {
    ++ops_;
    const float w = step_rad_ / (static_cast<float>(at(m)) * kSecondsPerTick);
    const float min_ratio = 1.0F + kTrimShare * decel(weakest, w) * step_rad_ / (w * w);
    if (static_cast<float>(at(m + 1)) >= static_cast<float>(at(m)) * min_ratio) {
      break;
    }
    ++m;
  }
  cap_.k = n - 1 - m;
  for (int i = 0; i < cap_.k; ++i) {
    cap_.intervals[static_cast<std::size_t>(i)] = at(m + 1 + i);
    ++ops_;
  }
  cap_.w0_ref = step_rad_ / (static_cast<float>(at(m)) * kSecondsPerTick);
  cap_.steady = steady_reference(m);
  // A fit dropped by reset() may have stopped inside a level. costs_ needs no clearing: every
  // entry is written before it is read.
  fitting_ = true;
  search_ = Search{};
  level_ = 0;
  best_ = 0;
  return std::nullopt;
}

std::optional<CoastResult> CoastDetector::fit(std::uint16_t max_evals) {
  while (max_evals == 0 || evals_ < max_evals) {
    eval_once();
    if (level_ == kLevelsFitted) {
      fitting_ = false;
      return finish();
    }
  }
  return std::nullopt;
}

// One cost evaluation of the golden-section search of level level_ (the least cost over w0);
// the same operations in the same order as the search run in one go.
void CoastDetector::eval_once() {
  const LevelParams& p = kLevels[level_];
  const Coast c{cap_.intervals.data(), 0, cap_.k, step_rad_, cap_.w0_ref};
  Search& s = search_;
  if (s.eval == 0) {
    s.lo = c.w0_ref * (1.0F - kSearchWidth * kPriorTol);
    s.hi = c.w0_ref * (1.0F + kSearchWidth * kPriorTol);
    s.x1 = s.hi - kGolden * (s.hi - s.lo);
    s.x2 = s.lo + kGolden * (s.hi - s.lo);
    s.f1 = cost(p, s.x1, c);
  } else if (s.eval == 1) {
    s.f2 = cost(p, s.x2, c);
  } else if (s.f1 < s.f2) {
    s.hi = s.x2;
    s.x2 = s.x1;
    s.f2 = s.f1;
    s.x1 = s.hi - kGolden * (s.hi - s.lo);
    s.f1 = cost(p, s.x1, c);
  } else {
    s.lo = s.x1;
    s.x1 = s.x2;
    s.f1 = s.f2;
    s.x2 = s.lo + kGolden * (s.hi - s.lo);
    s.f2 = cost(p, s.x2, c);
  }
  ++s.eval;
  ++evals_;
  ops_ += static_cast<std::uint32_t>(kSpeedSteps + c.k + 1);
  if (s.eval == kEvalsPerLevel) {
    costs_[level_] = std::min(s.f1, s.f2);
    if (costs_[level_] < costs_[best_]) {
      best_ = level_;
    }
    ++level_;
    s = Search{};
  }
}

CoastResult CoastDetector::finish() {
  CoastResult r;
  const std::size_t best = best_;
  std::size_t lo = kNumLevels;
  std::size_t hi = 0;
  for (std::size_t l = 0; l < kNumLevels; ++l) {
    if (costs_[l] <= costs_[best] + kBracketCost) {
      lo = std::min(lo, l);
      hi = l;
    }
  }
  ops_ += kNumLevels;
  const int k = cap_.k;
  r.level = static_cast<std::uint8_t>(best + 1);
  r.level_lo = static_cast<std::uint8_t>(lo + 1);
  r.level_hi = static_cast<std::uint8_t>(hi + 1);
  r.intervals_used = static_cast<std::uint8_t>(k);
  r.quality = costs_[best] / static_cast<float>(k + 1);
  r.start_rpm = cap_.w0_ref * 60.0F / kTwoPi;
  const bool fits = r.quality <= kMaxQuality;
  if (k >= config_.min_intervals) {
    if (fits) {
      r.kind = CoastKind::kEstimate;
      r.reason = CoastReason::kOk;
    } else {
      r.reason = (best == 0 || best == kNumLevels - 1) ? CoastReason::kNotPlausible
                                                       : CoastReason::kInconsistent;
    }
  } else if (fits && r.level_lo >= config_.heavy_level && cap_.steady) {
    r.kind = CoastKind::kHeavyOnly;
    r.reason = CoastReason::kOk;
  }
  return r;
}

}  // namespace xbike
