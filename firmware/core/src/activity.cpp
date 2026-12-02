#include "xbike/activity.h"

namespace xbike {

std::uint64_t Activity::timeout_at() const { return add_sat(last_pulse_, cfg_.idle_timeout_ticks); }

void Activity::end_ride() {
  ended_at_ = timeout_at();
  active_ = false;
  have_first_ = false;
}

ActivityEvent Activity::on_pulse(std::uint64_t ticks) {
  ActivityEvent result = ActivityEvent::None;
  if (active_ && ticks >= timeout_at()) {
    end_ride();
    result = ActivityEvent::BecameIdle;
  }
  if (active_) {
    if (ticks > last_pulse_) last_pulse_ = ticks;
    return result;
  }
  // A pulse of a ride already ended (posted late, activity.h): neither a restart nor a first pulse.
  if (ticks < ended_at_) return result;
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
  if (!active_ || now_ticks < add_sat(timeout_at(), cfg_.late_pulse_ticks)) return ActivityEvent::None;
  end_ride();
  return ActivityEvent::BecameIdle;
}

std::uint64_t Activity::ticks_until_deadline(std::uint64_t now_ticks) const {
  if (!active_) return kNoDeadline;
  const std::uint64_t deadline = add_sat(timeout_at(), cfg_.late_pulse_ticks);
  return deadline > now_ticks ? deadline - now_ticks : 0;
}

}  // namespace xbike
