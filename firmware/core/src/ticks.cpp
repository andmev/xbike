#include "xbike/ticks.h"

namespace xbike {

std::uint16_t ticks_to_bt_event_time(std::uint64_t ticks) {
  return static_cast<std::uint16_t>((ticks / kTicksPerBtUnit) & 0xFFFFU);
}

std::uint64_t elapsed_ticks(std::uint64_t now, std::uint64_t then) {
  return now < then ? 0 : now - then;
}

}  // namespace xbike
