#include <cstdint>

#include "third_party/doctest.h"
#include "xbike/ticks.h"

using namespace xbike;

TEST_CASE("ticks_to_bt_event_time: floor division by 32") {
  CHECK(ticks_to_bt_event_time(0) == 0);
  CHECK(ticks_to_bt_event_time(31) == 0);
  CHECK(ticks_to_bt_event_time(32) == 1);
  CHECK(ticks_to_bt_event_time(63) == 1);
  CHECK(ticks_to_bt_event_time(64) == 2);
  CHECK(ticks_to_bt_event_time(kTicksPerSecond) == 1024);
}

TEST_CASE("ticks_to_bt_event_time: wraps every 64 s") {
  const std::uint64_t wrap = 64ULL * kTicksPerSecond;  // 2097152 ticks
  CHECK(wrap == 65536ULL * 32);
  CHECK(ticks_to_bt_event_time(wrap - 1) == 65535);
  CHECK(ticks_to_bt_event_time(wrap) == 0);
  CHECK(ticks_to_bt_event_time(wrap + 32) == 1);
  CHECK(ticks_to_bt_event_time(5 * wrap + 100 * 32 + 7) == 100);
}

TEST_CASE("ticks_to_bt_event_time: large 64-bit values") {
  CHECK(ticks_to_bt_event_time(UINT64_MAX) == 65535);
  CHECK(ticks_to_bt_event_time(UINT64_MAX - 31) == 65535);
  CHECK(ticks_to_bt_event_time((1ULL << 63) + 32) == 1);
}

TEST_CASE("elapsed_ticks") {
  CHECK(elapsed_ticks(100, 40) == 60);
  CHECK(elapsed_ticks(40, 40) == 0);
  CHECK(elapsed_ticks(40, 100) == 0);  // clock went backwards: clamp
  CHECK(elapsed_ticks(UINT64_MAX, 0) == UINT64_MAX);
  CHECK(elapsed_ticks(0, UINT64_MAX) == 0);
}

TEST_CASE("add_sat: adds, and saturates at UINT64_MAX instead of wrapping") {
  CHECK(add_sat(2, 3) == 5);
  CHECK(add_sat(UINT64_MAX - 3, 3) == UINT64_MAX);
  CHECK(add_sat(UINT64_MAX - 3, 4) == UINT64_MAX);
  CHECK(add_sat(UINT64_MAX, UINT64_MAX) == UINT64_MAX);
  CHECK(add_sat(0, UINT64_MAX) == UINT64_MAX);
}
