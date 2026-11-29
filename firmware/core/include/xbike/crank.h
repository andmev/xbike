#pragma once
// Crank state as exposed over Bluetooth CSC: cumulative revolutions and last event time.
#include <cstdint>

namespace xbike {

class Crank {
 public:
  // With pulses_per_rev N > 1 a revolution is counted on every Nth pulse. 0 is treated as 1.
  explicit Crank(std::uint8_t pulses_per_rev = 1)
      : pulses_per_rev_(pulses_per_rev == 0 ? std::uint8_t{1} : pulses_per_rev) {}

  // Feed one accepted pulse. Returns true when it completed a revolution.
  bool on_pulse(std::uint64_t ticks);

  std::uint16_t revolutions() const { return revs16_; }          // wraps at 65536
  std::uint16_t last_event_time() const { return event_time_; }  // 1/1024 s, wraps every 64 s
  std::uint32_t total_revolutions() const { return revs32_; }
  std::uint64_t last_revolution_ticks() const { return last_ticks_; }

 private:
  std::uint8_t pulses_per_rev_;
  std::uint8_t pending_ = 0;
  std::uint16_t revs16_ = 0;
  std::uint16_t event_time_ = 0;
  std::uint32_t revs32_ = 0;
  std::uint64_t last_ticks_ = 0;
};

}  // namespace xbike
