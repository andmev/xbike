#pragma once
// Reed-switch debouncer: raw edges in, exactly one accepted pulse per magnet pass out.
#include <cstdint>

#include "xbike/ticks.h"

namespace xbike {

// 100 ms: nothing faster than 600 rpm is physically possible, 250 rpm (240 ms) must pass.
constexpr std::uint64_t kDefaultDeadTimeTicks = 100ULL * kTicksPerSecond / 1000;

class Debounce {
 public:
  explicit Debounce(std::uint64_t dead_time_ticks = kDefaultDeadTimeTicks)
      : dead_time_(dead_time_ticks) {}

  // `closed` is the logical contact state (polarity already translated by the adapter).
  // Returns true when this edge is an accepted pulse (always a closing edge).
  bool on_edge(bool closed, std::uint64_t ticks);

 private:
  std::uint64_t dead_time_;
  std::uint64_t last_pulse_ = 0;
  bool have_pulse_ = false;
  bool awaiting_open_ = false;  // accepted a closing, line has not been seen open since
};

}  // namespace xbike
