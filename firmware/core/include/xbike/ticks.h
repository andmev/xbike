#pragma once
// Time base: the firmware timestamps events with a 64-bit counter of 1/32768 s ticks.
#include <cstdint>

namespace xbike {

constexpr std::uint32_t kTicksPerSecond = 32768;
// Bluetooth event-time unit is 1/1024 s: 32 ticks each.
constexpr std::uint32_t kTicksPerBtUnit = 32;

// Returned by every ticks_until_deadline() when nothing is pending.
inline constexpr std::uint64_t kNoDeadline = UINT64_MAX;

// Floor(ticks / 32), truncated to 16 bits (wraps every 64 s).
std::uint16_t ticks_to_bt_event_time(std::uint64_t ticks);

// a + b, or UINT64_MAX (= kNoDeadline, "never") when the sum would overflow: a deadline computed
// near the end of time never wraps round to an early one.
constexpr std::uint64_t add_sat(std::uint64_t a, std::uint64_t b) {
  return b > UINT64_MAX - a ? UINT64_MAX : a + b;
}

// now - then, or 0 when now < then.
std::uint64_t elapsed_ticks(std::uint64_t now, std::uint64_t then);

}  // namespace xbike
