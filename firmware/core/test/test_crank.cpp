#include <cstdint>

#include "third_party/doctest.h"
#include "xbike/crank.h"
#include "xbike/ticks.h"

using namespace xbike;

namespace {

constexpr std::uint64_t secs(std::uint64_t s) { return s * kTicksPerSecond; }

// Computes cadence like a Bluetooth CSC collector: both deltas with uint16 wraparound.
struct ReferenceReceiver {
  std::uint16_t revs;
  std::uint16_t time;
  explicit ReferenceReceiver(const Crank& c) : revs(c.revolutions()), time(c.last_event_time()) {}
  // Returns rpm x 1000 (integer), or -1 when the event time did not change.
  long update(const Crank& c) {
    const auto dr = static_cast<std::uint16_t>(c.revolutions() - revs);
    const auto dt = static_cast<std::uint16_t>(c.last_event_time() - time);
    revs = c.revolutions();
    time = c.last_event_time();
    if (dt == 0) return -1;
    return static_cast<long>(static_cast<std::uint64_t>(dr) * 1024 * 60 * 1000 / dt);
  }
};

}  // namespace

TEST_CASE("crank: starts at zero") {
  Crank c;
  CHECK(c.revolutions() == 0);
  CHECK(c.last_event_time() == 0);
  CHECK(c.total_revolutions() == 0);
  CHECK(c.last_revolution_ticks() == 0);
}

TEST_CASE("crank: each pulse is a revolution with default ppr") {
  Crank c;
  CHECK(c.on_pulse(secs(1)));
  CHECK(c.revolutions() == 1);
  CHECK(c.last_event_time() == 1024);
  CHECK(c.last_revolution_ticks() == secs(1));
  CHECK(c.on_pulse(secs(2) + 31));
  CHECK(c.revolutions() == 2);
  CHECK(c.last_event_time() == 2048);
  CHECK(c.total_revolutions() == 2);
}

TEST_CASE("crank R11: pulses_per_rev = 3 counts every third pulse with its time") {
  Crank c(3);
  CHECK_FALSE(c.on_pulse(secs(1)));
  CHECK_FALSE(c.on_pulse(secs(2)));
  CHECK(c.revolutions() == 0);
  CHECK(c.last_event_time() == 0);
  CHECK(c.on_pulse(secs(3)));
  CHECK(c.revolutions() == 1);
  CHECK(c.last_event_time() == 3072);
  CHECK(c.last_revolution_ticks() == secs(3));
  c.on_pulse(secs(4));
  c.on_pulse(secs(5));
  c.on_pulse(secs(6));
  CHECK(c.revolutions() == 2);
  CHECK(c.last_event_time() == 6144);
}

TEST_CASE("crank: pulses_per_rev 0 behaves as 1") {
  Crank c(0);
  CHECK(c.on_pulse(secs(1)));
  CHECK(c.revolutions() == 1);
}

TEST_CASE("crank R6: receiver cadence is right across uint16 revolution wrap") {
  Crank c;
  std::uint64_t t = 100;
  for (int i = 0; i < 65530; ++i) c.on_pulse(t += 100);  // fast-forward
  CHECK(c.revolutions() == 65530);
  t = secs(2000);
  c.on_pulse(t);
  ReferenceReceiver rx(c);
  bool wrapped = false;
  for (int i = 0; i < 20; ++i) {
    t += secs(1);  // 60 rpm
    c.on_pulse(t);
    if (c.revolutions() == 0) wrapped = true;
    CHECK(rx.update(c) == 60000);
  }
  CHECK(wrapped);
  CHECK(c.total_revolutions() == 65530 + 1 + 20);
}

TEST_CASE("crank R6: receiver cadence is right across the 64 s event-time wrap") {
  Crank c;
  std::uint64_t t = secs(60);
  c.on_pulse(t);
  ReferenceReceiver rx(c);
  bool wrapped = false;
  std::uint16_t prev = c.last_event_time();
  for (int i = 0; i < 20; ++i) {
    t += secs(1) / 2;  // 120 rpm
    c.on_pulse(t);
    if (c.last_event_time() < prev) wrapped = true;
    prev = c.last_event_time();
    CHECK(rx.update(c) == 120000);
  }
  CHECK(wrapped);
}

TEST_CASE("crank R7: pause longer than 64 s still updates fields (receiver ambiguous)") {
  Crank c;
  c.on_pulse(secs(10));
  const std::uint16_t before = c.last_event_time();
  // 70 s pause: event time aliases to a 6 s delta for any receiver; fields stay exact.
  c.on_pulse(secs(80));
  CHECK(c.revolutions() == 2);
  CHECK(c.total_revolutions() == 2);
  CHECK(c.last_revolution_ticks() == secs(80));
  CHECK(c.last_event_time() == ticks_to_bt_event_time(secs(80)));
  CHECK(static_cast<std::uint16_t>(c.last_event_time() - before) == 6 * 1024);
  // Exactly 64 s: delta time aliases to 0, a receiver sees no new event.
  ReferenceReceiver rx(c);
  c.on_pulse(secs(80) + secs(64));
  CHECK(c.revolutions() == 3);
  CHECK(rx.update(c) == -1);
}

TEST_CASE("crank: 32-bit total keeps counting past 65536") {
  Crank c;
  for (std::uint32_t i = 0; i < 70000; ++i) c.on_pulse(i);
  CHECK(c.total_revolutions() == 70000);
  CHECK(c.revolutions() == 70000 - 65536);
}
