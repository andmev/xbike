#include "xbike/activity.h"

namespace xbike {

bool Activity::expired(std::uint64_t now_ticks) const {
  return active_ && elapsed_ticks(now_ticks, last_pulse_) >= cfg_.idle_timeout_ticks;
}

ActivityEvent Activity::on_pulse(std::uint64_t ticks) {
  ActivityEvent result = ActivityEvent::None;
  if (expired(ticks)) {
    active_ = false;
    have_first_ = false;
    result = ActivityEvent::BecameIdle;
  }
  if (active_) {
    if (ticks > last_pulse_) last_pulse_ = ticks;
    return result;
  }
  // A pulse earlier than the pending one (clock went backwards) cannot pair with it.
  if (have_first_ && ticks >= first_pulse_ &&
      ticks - first_pulse_ <= cfg_.start_window_ticks) {
    active_ = true;
    have_first_ = false;
    last_pulse_ = ticks;
    return ActivityEvent::BecameActive;
  }
  first_pulse_ = ticks;
  have_first_ = true;
  return result;
}

ActivityEvent Activity::poll(std::uint64_t now_ticks) {
  if (!expired(now_ticks)) return ActivityEvent::None;
  active_ = false;
  have_first_ = false;
  return ActivityEvent::BecameIdle;
}

std::uint64_t Activity::ticks_until_deadline(std::uint64_t now_ticks) const {
  if (!active_) return kNoDeadline;
  const std::uint64_t deadline = last_pulse_ + cfg_.idle_timeout_ticks;
  return deadline > now_ticks ? deadline - now_ticks : 0;
}

}  // namespace xbike
