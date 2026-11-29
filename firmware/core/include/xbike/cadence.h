#pragma once
// Current crank cadence (rpm) for the power formula. Not used for the Bluetooth cadence
// counters (the receiver computes that itself).
//
// No smoothing: the estimate is 60 / (last interval), so a step in cadence is followed
// after exactly one revolution, and +-2 % interval jitter gives +-2 % rpm.
// Predictive decay: while the next revolution is late, rpm <= 60 / (time since last).
#include <cstdint>

#include "xbike/ticks.h"

namespace xbike {

class Cadence {
 public:
  // Highest cadence reported; intervals shorter than 60 / kMaxRpm s are ignored.
  static constexpr float kMaxRpm = 250.0F;
  static constexpr std::uint64_t kDefaultStopTimeout = 3ULL * kTicksPerSecond;

  explicit Cadence(std::uint64_t stop_timeout_ticks = kDefaultStopTimeout)
      : stop_timeout_(stop_timeout_ticks) {}

  // Call for every crank revolution.
  void on_revolution(std::uint64_t ticks);

  // Cadence at time `now_ticks`: 0 until a valid interval exists, 0 once
  // now - last >= stop timeout, always in [0, kMaxRpm].
  float rpm(std::uint64_t now_ticks) const;

 private:
  std::uint64_t stop_timeout_;
  std::uint64_t last_ = 0;
  std::uint64_t interval_ = 0;  // ticks; valid only when has_interval_
  bool has_last_ = false;
  bool has_interval_ = false;
};

}  // namespace xbike
