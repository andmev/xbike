#include "xbike/crank.h"

#include "xbike/ticks.h"

namespace xbike {

bool Crank::on_pulse(std::uint64_t ticks) {
  ++pending_;
  if (pending_ < pulses_per_rev_) {
    return false;
  }
  pending_ = 0;
  ++revs16_;
  ++revs32_;
  last_ticks_ = ticks;
  event_time_ = ticks_to_bt_event_time(ticks);
  return true;
}

}  // namespace xbike
