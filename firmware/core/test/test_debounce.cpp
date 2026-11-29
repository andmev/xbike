#include <cstdint>
#include <initializer_list>

#include "third_party/doctest.h"
#include "xbike/debounce.h"

using namespace xbike;

namespace {

constexpr std::uint64_t ms(std::uint64_t v) { return v * kTicksPerSecond / 1000; }
constexpr std::uint64_t us(std::uint64_t v) { return v * kTicksPerSecond / 1000000; }

// Counts accepted pulses among edges fed through a Debounce.
struct Rig {
  Debounce d;
  int pulses = 0;
  bool edge(bool closed, std::uint64_t t) {
    const bool p = d.on_edge(closed, t);
    pulses += p ? 1 : 0;
    return p;
  }
  // Contact bounce: `n` closings separated by opens, every `gap` ticks; ends closed.
  void bounce_close(std::uint64_t start, std::uint64_t gap, int n) {
    std::uint64_t t = start;
    for (int i = 0; i < n; ++i) {
      edge(true, t);
      t += gap;
      if (i + 1 < n) {
        edge(false, t);
        t += gap;
      }
    }
  }
};

}  // namespace

TEST_CASE("debounce: clean close is a pulse, open is not") {
  Rig r;
  CHECK(r.edge(true, ms(1000)));
  CHECK_FALSE(r.edge(false, ms(1030)));
  CHECK(r.pulses == 1);
}

TEST_CASE("debounce: opening edge alone never emits") {
  Rig r;
  CHECK_FALSE(r.edge(false, 0));
  CHECK_FALSE(r.edge(false, ms(500)));
  CHECK(r.pulses == 0);
}

TEST_CASE("debounce R1: bounce of 0.1 to 2 ms gives one pulse") {
  for (std::uint64_t gap : {us(100), us(500), ms(1), ms(2)}) {
    Rig r;
    r.bounce_close(ms(1000), gap, 6);
    r.edge(false, ms(1000) + 12 * gap + ms(30));
    CHECK(r.pulses == 1);
  }
}

TEST_CASE("debounce: bounce on opening is harmless") {
  Rig r;
  r.edge(true, ms(100));
  r.edge(false, ms(150));
  r.edge(true, ms(150) + us(300));
  r.edge(false, ms(150) + us(600));
  CHECK(r.pulses == 1);
}

TEST_CASE("debounce R2: magnet parked closed for hours gives exactly one pulse") {
  Rig r;
  CHECK(r.edge(true, ms(10)));
  for (std::uint64_t h = 1; h <= 5; ++h) {
    CHECK_FALSE(r.edge(true, ms(10) + h * 3600ULL * kTicksPerSecond));
  }
  CHECK(r.pulses == 1);
}

TEST_CASE("debounce: after parking, release and next pass pulse again") {
  Rig r;
  r.edge(true, ms(10));
  r.edge(false, 7200ULL * kTicksPerSecond);
  CHECK(r.edge(true, 7200ULL * kTicksPerSecond + ms(500)));
  CHECK(r.pulses == 2);
}

TEST_CASE("debounce R3: slow chatter inside the dead time yields one pulse") {
  for (std::uint64_t period : {ms(5), ms(10), ms(20), ms(50)}) {
    Rig r;
    std::uint64_t t = ms(1000);
    r.edge(true, t);
    bool closed = false;
    while (t + period < ms(1000) + ms(99)) {
      t += period;
      r.edge(closed, t);
      closed = !closed;
    }
    CHECK(r.pulses == 1);
  }
}

TEST_CASE("debounce: closing without a preceding open is rejected even after dead time") {
  Rig r;
  r.edge(true, ms(0));
  CHECK_FALSE(r.edge(true, ms(500)));
  CHECK(r.pulses == 1);
}

TEST_CASE("debounce R4: 250 rpm (240 ms) all pass") {
  Rig r;
  std::uint64_t t = ms(1000);
  for (int i = 0; i < 100; ++i) {
    CHECK(r.edge(true, t));
    r.edge(false, t + ms(30));
    t += ms(240);
  }
  CHECK(r.pulses == 100);
}

TEST_CASE("debounce R4: 700 rpm (86 ms): first counted, second rejected by dead time") {
  Rig r;
  CHECK(r.edge(true, ms(1000)));
  r.edge(false, ms(1020));
  CHECK_FALSE(r.edge(true, ms(1086)));
  r.edge(false, ms(1106));
  CHECK(r.pulses == 1);
  // The dead time runs from the accepted pulse only, so a sustained 86 ms train
  // passes every second closing (172 ms apart, i.e. below 350 rpm): documented limit.
  CHECK(r.edge(true, ms(1172)));
}

TEST_CASE("debounce: dead time boundary is exact") {
  Rig r;
  r.edge(true, ms(1000));
  r.edge(false, ms(1010));
  CHECK_FALSE(r.edge(true, ms(1000) + ms(100) - 1));
  r.edge(false, ms(1000) + ms(100));
  CHECK(r.edge(true, ms(1000) + ms(100)));
}

TEST_CASE("debounce: configurable dead time") {
  Debounce d(ms(300));
  CHECK(d.on_edge(true, ms(0)));
  d.on_edge(false, ms(10));
  CHECK_FALSE(d.on_edge(true, ms(240)));
  d.on_edge(false, ms(250));
  CHECK(d.on_edge(true, ms(300)));
}

TEST_CASE("debounce: equal timestamps never emit extra") {
  Rig r;
  CHECK(r.edge(true, ms(500)));
  CHECK_FALSE(r.edge(true, ms(500)));
  r.edge(false, ms(500));
  CHECK_FALSE(r.edge(true, ms(500)));
  CHECK(r.pulses == 1);
}

TEST_CASE("debounce: older timestamp is rejected, state survives") {
  Rig r;
  CHECK(r.edge(true, ms(1000)));
  r.edge(false, ms(900));
  CHECK_FALSE(r.edge(true, ms(800)));
  CHECK(r.edge(true, ms(1000) + ms(150)));
  CHECK(r.pulses == 2);
}

TEST_CASE("debounce: first edge at tick 0 and huge timestamps are fine") {
  Rig r;
  CHECK(r.edge(true, 0));
  r.edge(false, 10);
  CHECK(r.edge(true, UINT64_MAX / 2));
}
