#include <cstdint>
#include <initializer_list>

#include "third_party/doctest.h"
#include "xbike/cadence.h"

using namespace xbike;

namespace {
constexpr std::uint64_t kS = kTicksPerSecond;

// Feed n revolutions at `rpm` starting at t0; returns time of the last one.
std::uint64_t feed(Cadence& c, std::uint64_t t0, double rpm, int n) {
  const double step = 60.0 * kS / rpm;
  std::uint64_t t = t0;
  for (int i = 0; i < n; ++i) {
    t = t0 + static_cast<std::uint64_t>(step * i + 0.5);
    c.on_revolution(t);
  }
  return t;
}
}  // namespace

TEST_CASE("cadence: nothing before any revolution") {
  Cadence c;
  CHECK(c.rpm(0) == 0.0F);
  CHECK(c.rpm(100 * kS) == 0.0F);
}

TEST_CASE("cadence: steady rates are exact within 0.5 rpm") {
  for (double rpm : {30.0, 60.0, 90.0, 120.0}) {
    Cadence c;
    const std::uint64_t t = feed(c, kS, rpm, 6);
    CHECK(static_cast<double>(c.rpm(t)) == doctest::Approx(rpm).epsilon(0.5 / rpm));
  }
}

TEST_CASE("cadence: first revolution gives no cadence, second does") {
  Cadence c;
  c.on_revolution(5 * kS);
  CHECK(c.rpm(5 * kS) == 0.0F);
  CHECK(c.rpm(5 * kS + kS / 2) == 0.0F);
  c.on_revolution(6 * kS);
  CHECK(c.rpm(6 * kS) == doctest::Approx(60.0F).epsilon(0.001));
}

TEST_CASE("cadence: no spike after a 10 s pause") {
  Cadence c;
  const std::uint64_t t = feed(c, kS, 60.0, 5);
  const std::uint64_t t2 = t + 10 * kS;
  CHECK(c.rpm(t2 - 1) == 0.0F);
  c.on_revolution(t2);
  CHECK(c.rpm(t2) == 0.0F);  // interval spans the stop: unused
  c.on_revolution(t2 + kS / 2);
  CHECK(c.rpm(t2 + kS / 2) == doctest::Approx(120.0F).epsilon(0.001));
}

TEST_CASE("cadence: step 60 -> 90 rpm settles within one revolution") {
  Cadence c;
  const std::uint64_t t = feed(c, kS, 60.0, 5);
  const std::uint64_t step = kS * 2 / 3;  // 90 rpm
  c.on_revolution(t + step);
  CHECK(c.rpm(t + step) == doctest::Approx(90.0F).epsilon(0.005));
}

TEST_CASE("cadence: predictive decay while the next revolution is late") {
  Cadence c;
  const std::uint64_t t = feed(c, kS, 60.0, 4);
  CHECK(c.rpm(t + kS / 2) == doctest::Approx(60.0F).epsilon(0.001));  // not late yet
  CHECK(c.rpm(t + kS) == doctest::Approx(60.0F).epsilon(0.001));
  CHECK(c.rpm(t + 2 * kS) == doctest::Approx(30.0F).epsilon(0.001));
  CHECK(c.rpm(t + kS * 3 / 2) == doctest::Approx(40.0F).epsilon(0.001));
  CHECK(c.rpm(t + kS * 5 / 2) == doctest::Approx(24.0F).epsilon(0.001));
  // monotonic non-increasing
  float prev = c.rpm(t + kS);
  for (std::uint64_t d = kS; d < 3 * kS; d += 997) {
    const float v = c.rpm(t + d);
    CHECK(v <= prev);
    prev = v;
  }
}

TEST_CASE("cadence: zero at exactly 3 s, then stopped state") {
  Cadence c;
  const std::uint64_t t = feed(c, kS, 60.0, 4);
  CHECK(c.rpm(t + 3 * kS - 1) > 0.0F);
  CHECK(c.rpm(t + 3 * kS) == 0.0F);
  CHECK(c.rpm(t + 100 * kS) == 0.0F);
  // revolution exactly 3 s after the last: interval spans the stop, unused
  c.on_revolution(t + 3 * kS);
  CHECK(c.rpm(t + 3 * kS) == 0.0F);
  c.on_revolution(t + 4 * kS);
  CHECK(c.rpm(t + 4 * kS) == doctest::Approx(60.0F).epsilon(0.001));
}

TEST_CASE("cadence: interval just under the timeout is used") {
  Cadence c;
  c.on_revolution(kS);
  c.on_revolution(kS + 3 * kS - 1);
  CHECK(c.rpm(kS + 3 * kS - 1) == doctest::Approx(20.0F).epsilon(0.001));
}

TEST_CASE("cadence: configurable timeout") {
  Cadence c(kS);  // 1 s
  c.on_revolution(kS);
  c.on_revolution(kS + kS / 2);
  CHECK(c.rpm(kS + kS / 2) == doctest::Approx(120.0F).epsilon(0.001));
  CHECK(c.rpm(kS + kS / 2 + kS) == 0.0F);
}

TEST_CASE("cadence: too-short intervals are ignored") {
  Cadence c;
  c.on_revolution(kS);
  c.on_revolution(kS + 100);  // ~ 19000 rpm
  CHECK(c.rpm(kS + 100) == 0.0F);
  c.on_revolution(kS);  // duplicate timestamp, dt == 0
  CHECK(c.rpm(kS) == 0.0F);
  c.on_revolution(2 * kS);  // measured against the first revolution
  CHECK(c.rpm(2 * kS) == doctest::Approx(60.0F).epsilon(0.001));
}

TEST_CASE("cadence: 250 rpm accepted, 300 rpm ignored") {
  Cadence c;
  c.on_revolution(kS);
  c.on_revolution(kS + 7864);  // ~250 rpm
  CHECK(c.rpm(kS + 7864) <= 250.0F);
  CHECK(c.rpm(kS + 7864) > 249.0F);
  Cadence d;
  d.on_revolution(kS);
  d.on_revolution(kS + kS / 5);  // 300 rpm
  CHECK(d.rpm(kS + kS / 5) == 0.0F);
}

TEST_CASE("cadence: now earlier than the last event is safe") {
  Cadence c;
  const std::uint64_t t = feed(c, 10 * kS, 60.0, 4);
  CHECK(c.rpm(t - 1) == doctest::Approx(60.0F).epsilon(0.001));
  CHECK(c.rpm(0) == doctest::Approx(60.0F).epsilon(0.001));
  c.on_revolution(t - kS);  // timestamp going backwards: ignored
  CHECK(c.rpm(t) == doctest::Approx(60.0F).epsilon(0.001));
  c.on_revolution(t + kS);
  CHECK(c.rpm(t + kS) == doctest::Approx(60.0F).epsilon(0.001));
}

TEST_CASE("cadence: jittered intervals stay within 3 %") {
  Cadence c;
  const double base = 60.0 * kS / 90.0;
  const double jit[] = {1.02, 0.98, 1.01, 0.99, 1.02, 0.98, 1.0, 1.02, 0.98};
  std::uint64_t t = kS;
  c.on_revolution(t);
  for (double j : jit) {
    t += static_cast<std::uint64_t>(base * j);
    c.on_revolution(t);
    CHECK(c.rpm(t) == doctest::Approx(90.0F / static_cast<float>(j)).epsilon(0.001));
    CHECK(c.rpm(t) == doctest::Approx(90.0F).epsilon(0.03));
  }
}

TEST_CASE("cadence: 64-bit times near 2^40 behave the same") {
  const std::uint64_t base = 1ULL << 40;
  Cadence c;
  const std::uint64_t t = feed(c, base, 90.0, 5);
  CHECK(c.rpm(t) == doctest::Approx(90.0F).epsilon(0.005));
  CHECK(c.rpm(t + kS) == doctest::Approx(60.0F).epsilon(0.005));
  CHECK(c.rpm(t + 3 * kS) == 0.0F);
  // and at the very top of the range
  Cadence d;
  const std::uint64_t top = ~0ULL - 10 * kS;
  d.on_revolution(top);
  d.on_revolution(top + kS);
  CHECK(d.rpm(top + kS) == doctest::Approx(60.0F).epsilon(0.001));
}

// Mutation campaign (R4): the limit is exactly 60/250 s rounded down to 7864 ticks; one tick less is
// faster than 250 rpm and is ignored (the old interval stays in use).
TEST_CASE("cadence: an interval one tick shorter than 250 rpm is ignored") {
  Cadence c;
  c.on_revolution(kS);
  c.on_revolution(2 * kS);  // 60 rpm
  c.on_revolution(2 * kS + 7863);
  CHECK(c.rpm(2 * kS + 7863) == doctest::Approx(60.0).epsilon(0.001));
}
