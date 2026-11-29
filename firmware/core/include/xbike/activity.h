#pragma once
// Workout detector: IDLE <-> ACTIVE from accepted reed pulses (architecture 3.4, edge case R8).
#include <cstdint>

#include "xbike/ticks.h"

namespace xbike {

// Returned by ticks_until_deadline() when nothing is pending.
constexpr std::uint64_t kNoDeadline = UINT64_MAX;

enum class ActivityState : std::uint8_t { Idle, Active };

// Edge-triggered result of a call: the caller issues commands exactly once per non-None value.
enum class ActivityEvent : std::uint8_t { None, BecameActive, BecameIdle };

struct ActivityConfig {
  std::uint64_t start_window_ticks = 10ULL * kTicksPerSecond;   // 2 pulses within this -> ACTIVE
  std::uint64_t idle_timeout_ticks = 600ULL * kTicksPerSecond;  // silence in ACTIVE -> IDLE
};

class Activity {
 public:
  explicit Activity(const ActivityConfig& config = ActivityConfig()) : cfg_(config) {}

  // An accepted reed pulse. A pulse arriving after the idle timeout (no poll in between) reports
  // BecameIdle and itself counts as the first pulse of the next start attempt.
  ActivityEvent on_pulse(std::uint64_t ticks);
  ActivityEvent poll(std::uint64_t now_ticks);

  ActivityState state() const { return active_ ? ActivityState::Active : ActivityState::Idle; }

  // Ticks from `now_ticks` until poll() could change state (0 if already due), or kNoDeadline.
  std::uint64_t ticks_until_deadline(std::uint64_t now_ticks) const;

 private:
  bool expired(std::uint64_t now_ticks) const;

  ActivityConfig cfg_;
  bool active_ = false;
  bool have_first_ = false;
  std::uint64_t first_pulse_ = 0;  // the lone pending pulse while idle
  std::uint64_t last_pulse_ = 0;   // newest pulse while active
};

}  // namespace xbike
