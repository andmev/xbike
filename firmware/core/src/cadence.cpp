#include "xbike/cadence.h"

namespace xbike {

namespace {
constexpr float kTicksPerMinute = 60.0F * static_cast<float>(kTicksPerSecond);
// Shortest accepted interval: 60 / 250 s, rounded down (so exactly 250 rpm is accepted).
constexpr std::uint64_t kMinInterval = 60ULL * kTicksPerSecond / 250ULL;
}  // namespace

void Cadence::on_revolution(std::uint64_t ticks) {
  if (!has_last_) {
    last_ = ticks;
    has_last_ = true;
    return;
  }
  if (ticks < last_) {
    return;  // clock went backwards: ignore
  }
  const std::uint64_t dt = ticks - last_;
  if (dt >= stop_timeout_) {
    // The gap spans a stop: restart, no interval yet.
    has_interval_ = false;
    last_ = ticks;
    return;
  }
  if (dt < kMinInterval) {
    return;  // implausibly fast (contact noise): keep the old reference
  }
  interval_ = dt;
  has_interval_ = true;
  last_ = ticks;
}

float Cadence::rpm(std::uint64_t now_ticks) const {
  if (!has_interval_) {
    return 0.0F;
  }
  const std::uint64_t since = elapsed_ticks(now_ticks, last_);
  if (since >= stop_timeout_) {
    return 0.0F;
  }
  float rpm = kTicksPerMinute / static_cast<float>(interval_);
  if (since > interval_) {
    rpm = kTicksPerMinute / static_cast<float>(since);  // < interval value, as since > interval_
  }
  return rpm > kMaxRpm ? kMaxRpm : rpm;
}

}  // namespace xbike
