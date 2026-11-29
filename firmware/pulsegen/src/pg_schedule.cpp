#include "pg_schedule.h"

namespace pg {

void Schedule::clear() {
  count_ = 0;
  idx_ = 0;
  phase_ = 0;
}

bool Schedule::push(std::uint32_t tick) {
  if (count_ >= kMaxPulses) return false;
  if (count_ > 0 && tick <= t_[count_ - 1]) return false;
  t_[count_++] = tick;
  return true;
}

std::uint32_t Schedule::width_ticks() const {
  return static_cast<std::uint32_t>((static_cast<std::uint64_t>(width_ms_) * kTicksPerSec + 500) / 1000);
}

std::int32_t Schedule::first_conflict() const {
  // Release edges (with bounce: chatter) end 2 * kBounceTicks after the nominal end; then the line must stay
  // released for kMinHighTicks before the next pulse starts.
  const std::uint64_t span =
      static_cast<std::uint64_t>(width_ticks()) + (bounce_ ? 2U * kBounceTicks : 0U) + kMinHighTicks;
  for (std::uint32_t i = 0; i + 1 < count_; ++i) {
    if (static_cast<std::uint64_t>(t_[i + 1] - t_[i]) < span) return static_cast<std::int32_t>(i);
  }
  return -1;
}

void Schedule::rewind() {
  idx_ = 0;
  phase_ = 0;
}

// Edges of one pulse starting at t, width w, chatter step b:
//   plain:  LOW@t, HIGH@t+w
//   bounce: LOW@t HIGH@t+b LOW@t+2b (3 chatter edges, then stable low), HIGH@t+w LOW@t+w+b HIGH@t+w+2b
bool Schedule::next(Edge& e) {
  if (idx_ >= count_) return false;
  const std::uint32_t t = t_[idx_];
  const std::uint32_t w = width_ticks();
  const std::uint32_t b = kBounceTicks;
  const std::uint32_t n = bounce_ ? 6U : 2U;
  e.first_of_pulse = (phase_ == 0);
  if (bounce_) {
    const std::uint32_t off[6] = {0, b, 2 * b, w, w + b, w + 2 * b};
    e.tick = t + off[phase_];
    e.low = (phase_ == 0 || phase_ == 2 || phase_ == 4);
  } else {
    e.tick = phase_ == 0 ? t : t + w;
    e.low = (phase_ == 0);
  }
  if (++phase_ >= n) {
    phase_ = 0;
    ++idx_;
  }
  return true;
}

}  // namespace pg
