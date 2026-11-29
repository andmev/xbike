#include <vector>

#include "pg_schedule.h"
#include "third_party/doctest.h"

using namespace pg;

static std::vector<Edge> all_edges(Schedule& s) {
  std::vector<Edge> v;
  Edge e{};
  s.rewind();
  while (s.next(e)) v.push_back(e);
  return v;
}

TEST_CASE("push enforces strictly increasing times and capacity") {
  static Schedule s;
  s.clear();
  CHECK(s.push(0));
  CHECK(s.push(5));
  CHECK_FALSE(s.push(5));
  CHECK_FALSE(s.push(4));
  CHECK(s.size() == 2);
  s.clear();
  for (std::uint32_t i = 0; i < kMaxPulses; ++i) REQUIRE(s.push(i * 1000));
  CHECK_FALSE(s.push(kMaxPulses * 1000));
  CHECK(s.size() == kMaxPulses);
  CHECK(kMaxPulses >= 12000);
}

TEST_CASE("width in ticks") {
  Schedule s;
  CHECK(s.width_ticks() == 655);  // 20 ms = 655.36 ticks
  s.set_width_ms(1);
  CHECK(s.width_ticks() == 33);
  s.set_width_ms(1000);
  CHECK(s.width_ticks() == 32768);
}

TEST_CASE("plain pulses: LOW at start, released after the width, never high-driven") {
  static Schedule s;
  s.clear();
  s.push(100);
  s.push(5000);
  auto v = all_edges(s);
  REQUIRE(v.size() == 4);
  CHECK(v[0].tick == 100);
  CHECK(v[0].low);
  CHECK(v[0].first_of_pulse);
  CHECK(v[1].tick == 100 + 655);
  CHECK_FALSE(v[1].low);
  CHECK_FALSE(v[1].first_of_pulse);
  CHECK(v[2].tick == 5000);
  CHECK(v[2].first_of_pulse);
  CHECK(v[3].tick == 5655);
}

TEST_CASE("bounce adds three chatter edges at each transition") {
  static Schedule s;
  s.clear();
  s.push(1000);
  s.set_bounce(true);
  auto v = all_edges(s);
  REQUIRE(v.size() == 6);
  const std::uint32_t w = s.width_ticks();
  const std::uint32_t expect_tick[6] = {1000, 1010, 1020, 1000 + w, 1010 + w, 1020 + w};
  const bool expect_low[6] = {true, false, true, false, true, false};
  for (int i = 0; i < 6; ++i) {
    CHECK(v[static_cast<std::size_t>(i)].tick == expect_tick[i]);
    CHECK(v[static_cast<std::size_t>(i)].low == expect_low[i]);
    CHECK(v[static_cast<std::size_t>(i)].first_of_pulse == (i == 0));
  }
}

TEST_CASE("edges are in time order and alternate; one first_of_pulse per pulse") {
  static Schedule s;
  s.clear();
  for (std::uint32_t i = 0; i < 500; ++i) s.push(i * 20000 + 7);
  for (bool bounce : {false, true}) {
    s.set_bounce(bounce);
    REQUIRE(s.first_conflict() == -1);
    auto v = all_edges(s);
    std::uint32_t firsts = 0;
    for (std::size_t i = 0; i < v.size(); ++i) {
      if (i) {
        CHECK(v[i].tick > v[i - 1].tick);
        CHECK(v[i].low != v[i - 1].low);
      }
      firsts += v[i].first_of_pulse ? 1U : 0U;
    }
    CHECK(firsts == 500);
    CHECK(v.back().low == false);  // the line ends released
  }
}

TEST_CASE("conflict check: width and bounce against the gap") {
  static Schedule s;
  s.clear();
  s.push(0);
  s.push(1000);   // gap 1000 ticks = 30.5 ms
  s.push(1500);   // gap 500 ticks = 15.3 ms
  CHECK(s.first_conflict() == 1);  // 20 ms (655) > 500 - margin
  s.set_width_ms(10);              // 328 ticks
  CHECK(s.first_conflict() == -1);
  s.set_bounce(true);
  CHECK(s.first_conflict() == -1);  // 328 + 20 + 10 = 358 <= 500
  s.set_width_ms(14);               // 459 + 30 = 489 <= 500
  CHECK(s.first_conflict() == -1);
  s.set_width_ms(15);               // 492 + 30 = 522 > 500
  CHECK(s.first_conflict() == 1);
  s.clear();
  s.push(7);
  CHECK(s.first_conflict() == -1);
}

TEST_CASE("next() past the end keeps returning false; rewind restarts") {
  static Schedule s;
  s.clear();
  s.push(3);
  Edge e{};
  s.rewind();
  CHECK(s.next(e));
  CHECK(s.next(e));
  CHECK_FALSE(s.next(e));
  CHECK_FALSE(s.next(e));
  s.rewind();
  CHECK(s.next(e));
  CHECK(e.tick == 3);
}
