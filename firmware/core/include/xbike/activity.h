#pragma once
// Workout detector: IDLE <-> ACTIVE from accepted reed pulses (architecture 3.4, edge case R8).
#include <cstdint>

#include "xbike/ticks.h"

namespace xbike {

enum class ActivityState : std::uint8_t { Idle, Active };

// Edge-triggered result of a call: the caller issues commands exactly once per non-None value.
enum class ActivityEvent : std::uint8_t { None, BecameActive, BecameIdle };

struct ActivityConfig {
  std::uint64_t start_window_ticks = 10ULL * kTicksPerSecond;   // 2 pulses within this -> ACTIVE
  std::uint64_t idle_timeout_ticks = 600ULL * kTicksPerSecond;  // silence in ACTIVE -> IDLE
  // How long past the idle timeout poll() waits before it ends the ride. The reed adapter posts a
  // pulse stamped with its first edge only once the line has settled (reed_gpio.cpp: the settle
  // time, at most the burst cap, CONFIG_XBIKE_EDGE_SETTLE_MAX_BURST_US), so a Tick queued in between
  // carries a later time than the pulse handled after it. Without the margin a Tick just past the
  // timeout would end the ride (and disconnect) before a closure from just before it arrived.
  // DECISION: 250 ms. More than eight times the default burst cap (30 ms) and more than twice its
  // largest Kconfig value (100 ms; reed_gpio.cpp has a static_assert), and nothing against a
  // 10-minute timeout: the ride ends 0.25 s later.
  std::uint64_t late_pulse_ticks = kTicksPerSecond / 4;
};

class Activity {
 public:
  explicit Activity(const ActivityConfig& config = ActivityConfig()) : cfg_(config) {}

  // An accepted reed pulse. A pulse stamped at or after the idle timeout (no poll in between)
  // reports BecameIdle and itself counts as the first pulse of the next start attempt. A pulse
  // stamped before the timeout of a ride a poll has already ended belonged to that ride: it is
  // ignored (it neither restarts the ride nor counts towards the next start).
  ActivityEvent on_pulse(std::uint64_t ticks);
  // Ends the ride once `now_ticks` is late_pulse_ticks past the idle timeout (ActivityConfig).
  ActivityEvent poll(std::uint64_t now_ticks);

  ActivityState state() const { return active_ ? ActivityState::Active : ActivityState::Idle; }

  // Ticks from `now_ticks` until poll() could change state (0 if already due), or kNoDeadline.
  std::uint64_t ticks_until_deadline(std::uint64_t now_ticks) const;

 private:
  // The idle timeout of the ride in progress: the newest pulse plus idle_timeout_ticks.
  std::uint64_t timeout_at() const;
  void end_ride();

  ActivityConfig cfg_;
  bool active_ = false;
  bool have_first_ = false;
  std::uint64_t first_pulse_ = 0;  // the lone pending pulse while idle
  std::uint64_t last_pulse_ = 0;   // newest pulse while active
  std::uint64_t ended_at_ = 0;     // the timeout of the last ride ended; older pulses are ignored
};

}  // namespace xbike
