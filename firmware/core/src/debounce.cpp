#include "xbike/debounce.h"

namespace xbike {

bool Debounce::on_edge(bool closed, std::uint64_t ticks) {
  if (!closed) {
    awaiting_open_ = false;
    return false;
  }
  if (awaiting_open_) {
    return false;  // magnet parked on the reed, or bounce without a clean open
  }
  // Also rejects timestamps older than the last pulse (ticks < last_pulse_).
  if (have_pulse_ && (ticks < last_pulse_ || ticks - last_pulse_ < dead_time_)) {
    return false;
  }
  have_pulse_ = true;
  last_pulse_ = ticks;
  awaiting_open_ = true;
  return true;
}

}  // namespace xbike
