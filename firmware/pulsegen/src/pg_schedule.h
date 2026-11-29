#pragma once
// Pulse schedule of the pulse generator. Plain C++ with no Zephyr includes: unit-tested on the host.
// Time unit: tick = 1/32768 s, relative to the moment RUN started.
#include <cstddef>
#include <cstdint>

namespace pg {

constexpr std::uint32_t kTicksPerSec = 32768;
// Pulse buffer. 16384 x 4 B = 64 kB of the 256 kB RAM; the "10 000 revolutions" scenario fits with margin.
constexpr std::uint32_t kMaxPulses = 16384;
constexpr std::uint32_t kBounceTicks = 10;   // 10 / 32768 s = 0.305 ms per chatter edge
constexpr std::uint32_t kMinHighTicks = 10;  // line stays released at least this long between pulses
constexpr std::uint32_t kDefaultWidthMs = 20;
constexpr std::uint32_t kMaxWidthMs = 1000;

// One line transition. low = true: pull the line to ground; false: release it (high impedance).
struct Edge {
  std::uint32_t tick;
  bool low;
  bool first_of_pulse;  // true for the first falling edge of a pulse: this is what a receiver counts
};

class Schedule {
 public:
  void clear();
  // Append one pulse start time. Returns false if the buffer is full or the time is not strictly increasing.
  bool push(std::uint32_t tick);
  std::uint32_t size() const { return count_; }

  void set_width_ms(std::uint32_t ms) { width_ms_ = ms; }
  std::uint32_t width_ms() const { return width_ms_; }
  void set_bounce(bool on) { bounce_ = on; }
  bool bounce() const { return bounce_; }
  std::uint32_t width_ticks() const;

  // -1 if every pulse (with the current width and bounce) fits before the next one; otherwise the index of the
  // first pulse that is too long for its gap.
  std::int32_t first_conflict() const;

  // Edge iteration, in time order. rewind() then next() until it returns false.
  void rewind();
  bool next(Edge& e);

 private:
  std::uint32_t t_[kMaxPulses];
  std::uint32_t count_ = 0;
  std::uint32_t width_ms_ = kDefaultWidthMs;
  bool bounce_ = false;
  std::uint32_t idx_ = 0;
  std::uint32_t phase_ = 0;
};

}  // namespace pg
