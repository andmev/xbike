#pragma once
// BLE advertising schedule per Apple's accessory guidelines (architecture 3.4, 5.2, edge case B5).
#include <cstdint>

#include "xbike/activity.h"  // kNoDeadline
#include "xbike/ticks.h"

namespace xbike {

enum class AdvMode : std::uint8_t { Off, Fast, Slow };

struct AdvConfig {
  std::uint8_t max_connections = 2;                             // two Watches
  std::uint64_t fast_duration_ticks = 30ULL * kTicksPerSecond;  // Fast window after (re)start
  std::uint16_t fast_interval_units = 32;                       // 20 ms, units of 0.625 ms
  std::uint16_t slow_interval_units = 1636;                     // 1022.5 ms
};

// Result of a call. `changed` is edge-triggered: when true the caller issues AdvStart{interval}
// (mode Fast/Slow) or AdvStop (mode Off) once. `disconnect_all` is set once, on activity stop.
struct AdvUpdate {
  bool changed = false;
  AdvMode mode = AdvMode::Off;
  std::uint16_t interval_units = 0;  // 0 when Off
  bool disconnect_all = false;
};

class AdvPolicy {
 public:
  explicit AdvPolicy(const AdvConfig& config = AdvConfig()) : cfg_(config) {}

  AdvUpdate on_activity_started(std::uint64_t ticks);
  AdvUpdate on_activity_stopped(std::uint64_t ticks);
  AdvUpdate on_connected(std::uint64_t ticks);
  // After a disconnect during activity advertising restarts in Fast with a fresh window
  // (changed is true even if the mode is unchanged, so the caller re-issues AdvStart).
  AdvUpdate on_disconnected(std::uint64_t ticks);
  AdvUpdate poll(std::uint64_t now_ticks);

  AdvMode mode() const { return mode_; }
  std::uint16_t interval_units() const;
  std::uint8_t connections() const { return conns_; }

  // Ticks until poll() could change the mode (0 if due), or kNoDeadline.
  std::uint64_t ticks_until_deadline(std::uint64_t now_ticks) const;

 private:
  AdvUpdate settle(AdvMode wanted, std::uint64_t ticks, bool force);

  AdvConfig cfg_;
  AdvMode mode_ = AdvMode::Off;
  bool active_ = false;
  bool drop_requested_ = false;  // disconnect_all already reported for the current links
  std::uint8_t conns_ = 0;
  std::uint64_t fast_start_ = 0;
};

}  // namespace xbike
