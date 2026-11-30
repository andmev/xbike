#include <cstdint>
#include <initializer_list>

#include "third_party/doctest.h"
#include "xbike/activity.h"

using namespace xbike;

namespace {
constexpr std::uint64_t sec(std::uint64_t v) { return v * kTicksPerSecond; }
constexpr std::uint64_t ms(std::uint64_t v) { return v * kTicksPerSecond / 1000; }
constexpr std::uint64_t kBase = 1000;
// 10.001 s, rounded up to whole ticks.
constexpr std::uint64_t kTenAndABit = sec(10) + 33;
}  // namespace

TEST_CASE("activity: starts idle with nothing pending") {
  Activity a;
  CHECK(a.state() == ActivityState::Idle);
  CHECK(a.ticks_until_deadline(kBase) == kNoDeadline);
}

TEST_CASE("activity: a single stray pulse never starts activity") {
  Activity a;
  CHECK(a.on_pulse(kBase) == ActivityEvent::None);
  CHECK(a.poll(kBase + sec(60)) == ActivityEvent::None);
  CHECK(a.state() == ActivityState::Idle);
  CHECK(a.ticks_until_deadline(kBase + sec(60)) == kNoDeadline);
}

TEST_CASE("activity: two pulses exactly 10.0 s apart start activity") {
  Activity a;
  a.on_pulse(kBase);
  CHECK(a.on_pulse(kBase + sec(10)) == ActivityEvent::BecameActive);
  CHECK(a.state() == ActivityState::Active);
}

TEST_CASE("activity: two pulses 10.001 s apart do not, the second becomes the first") {
  Activity a;
  a.on_pulse(kBase);
  CHECK(a.on_pulse(kBase + kTenAndABit) == ActivityEvent::None);
  CHECK(a.state() == ActivityState::Idle);
  // The second pulse counts as a first one: a third within 10 s of it starts activity.
  CHECK(a.on_pulse(kBase + kTenAndABit + sec(3)) == ActivityEvent::BecameActive);
}

TEST_CASE("activity: steady pulses for an hour stay active with no spurious transitions") {
  Activity a;
  int transitions = 0;
  for (std::uint64_t t = 0; t <= 3600; ++t) {
    if (a.on_pulse(kBase + sec(t)) != ActivityEvent::None) ++transitions;
    if (a.poll(kBase + sec(t)) != ActivityEvent::None) ++transitions;
  }
  CHECK(transitions == 1);
  CHECK(a.state() == ActivityState::Active);
}

TEST_CASE("activity: 10 minutes without a pulse go idle, exactly at the boundary") {
  Activity a;
  a.on_pulse(kBase);
  a.on_pulse(kBase + sec(1));
  const std::uint64_t last = kBase + sec(1);
  CHECK(a.poll(last + sec(600) - 1) == ActivityEvent::None);
  CHECK(a.state() == ActivityState::Active);
  CHECK(a.poll(last + sec(600)) == ActivityEvent::BecameIdle);
  CHECK(a.state() == ActivityState::Idle);
  // Edge-triggered: asking again reports nothing.
  CHECK(a.poll(last + sec(601)) == ActivityEvent::None);
  CHECK(a.poll(last + sec(600)) == ActivityEvent::None);
}

TEST_CASE("activity: deadline counts down from the last pulse") {
  Activity a;
  a.on_pulse(kBase);
  a.on_pulse(kBase + sec(2));
  CHECK(a.ticks_until_deadline(kBase + sec(2)) == sec(600));
  CHECK(a.ticks_until_deadline(kBase + sec(102)) == sec(500));
  a.on_pulse(kBase + sec(102));
  CHECK(a.ticks_until_deadline(kBase + sec(102)) == sec(600));
  CHECK(a.ticks_until_deadline(kBase + sec(702)) == 0);
  CHECK(a.ticks_until_deadline(kBase + sec(900)) == 0);
  // now before the last pulse: no underflow, full timeout plus the gap.
  CHECK(a.ticks_until_deadline(kBase) == sec(600) + sec(102));
}

TEST_CASE("activity: restart after idle needs two fresh pulses") {
  Activity a;
  a.on_pulse(kBase);
  a.on_pulse(kBase + sec(1));
  const std::uint64_t t_idle = kBase + sec(1) + sec(600);
  REQUIRE(a.poll(t_idle) == ActivityEvent::BecameIdle);
  // A pulse that arrived before the timeout does not count towards the next start.
  CHECK(a.on_pulse(t_idle + sec(5)) == ActivityEvent::None);
  CHECK(a.state() == ActivityState::Idle);
  CHECK(a.on_pulse(t_idle + sec(8)) == ActivityEvent::BecameActive);
}

TEST_CASE("activity: pulse arriving after the timeout without a poll reports idle first") {
  Activity a;
  a.on_pulse(kBase);
  a.on_pulse(kBase + sec(1));
  CHECK(a.on_pulse(kBase + sec(1) + sec(700)) == ActivityEvent::BecameIdle);
  CHECK(a.state() == ActivityState::Idle);
  // That late pulse is the first of a new start attempt.
  CHECK(a.on_pulse(kBase + sec(1) + sec(705)) == ActivityEvent::BecameActive);
}

TEST_CASE("activity: pulse at exactly the timeout boundary is already too late") {
  Activity a;
  a.on_pulse(kBase);
  a.on_pulse(kBase + sec(1));
  CHECK(a.on_pulse(kBase + sec(1) + sec(600)) == ActivityEvent::BecameIdle);
}

TEST_CASE("activity: custom config") {
  ActivityConfig c;
  c.start_window_ticks = sec(2);
  c.idle_timeout_ticks = sec(30);
  Activity a(c);
  a.on_pulse(kBase);
  CHECK(a.on_pulse(kBase + sec(3)) == ActivityEvent::None);
  CHECK(a.on_pulse(kBase + sec(5)) == ActivityEvent::BecameActive);
  CHECK(a.poll(kBase + sec(5) + sec(30)) == ActivityEvent::BecameIdle);
}

TEST_CASE("activity: 64-bit times near 2^40") {
  const std::uint64_t t0 = (1ULL << 40) - sec(5);
  Activity a;
  a.on_pulse(t0);
  CHECK(a.on_pulse(t0 + sec(4)) == ActivityEvent::BecameActive);
  CHECK(a.ticks_until_deadline(t0 + sec(4)) == sec(600));
  CHECK(a.poll(t0 + sec(4) + sec(600)) == ActivityEvent::BecameIdle);
  const std::uint64_t big = (1ULL << 40) + (1ULL << 33);
  a.on_pulse(big);
  CHECK(a.on_pulse(big + ms(9999)) == ActivityEvent::BecameActive);
}

TEST_CASE("activity: time going backwards never crashes or transitions") {
  Activity a;
  a.on_pulse(kBase + sec(100));
  // Earlier pulse while idle replaces the stale first one.
  CHECK(a.on_pulse(kBase) == ActivityEvent::None);
  CHECK(a.poll(kBase - 5) == ActivityEvent::None);
  CHECK(a.on_pulse(kBase + sec(1)) == ActivityEvent::BecameActive);
  CHECK(a.poll(kBase) == ActivityEvent::None);           // before the last pulse
  CHECK(a.on_pulse(kBase - 10) == ActivityEvent::None);  // earlier pulse while active
  CHECK(a.state() == ActivityState::Active);
  // An earlier pulse must not move the deadline back.
  CHECK(a.ticks_until_deadline(kBase + sec(1)) == sec(600));
  CHECK(a.poll(kBase + sec(1) + sec(599)) == ActivityEvent::None);
}

// Mutation campaign (docs/mutation-report.md): a configuration whose start window is longer than the
// idle timeout, so a pulse remembered from before the ride would still be "within the window".
TEST_CASE("activity: restart after idle needs two fresh pulses, even with a start window longer than the timeout") {
  ActivityConfig c;
  c.start_window_ticks = sec(100);
  c.idle_timeout_ticks = sec(5);
  for (const bool by_poll : {true, false}) {
    CAPTURE(by_poll);
    Activity a(c);
    a.on_pulse(kBase);
    REQUIRE(a.on_pulse(kBase + sec(1)) == ActivityEvent::BecameActive);
    if (by_poll) {
      REQUIRE(a.poll(kBase + sec(7)) == ActivityEvent::BecameIdle);
      CHECK(a.on_pulse(kBase + sec(8)) == ActivityEvent::None);  // a fresh first pulse
    } else {
      CHECK(a.on_pulse(kBase + sec(8)) == ActivityEvent::BecameIdle);  // too late: idle, pending
    }
    CHECK(a.state() == ActivityState::Idle);
    CHECK(a.on_pulse(kBase + sec(9)) == ActivityEvent::BecameActive);
  }
}

TEST_CASE("activity: two pulses with the same timestamp pair up (a pulse is never older than itself)") {
  Activity a;
  a.on_pulse(kBase);
  CHECK(a.on_pulse(kBase) == ActivityEvent::BecameActive);
}
