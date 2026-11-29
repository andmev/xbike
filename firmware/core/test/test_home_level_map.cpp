#include <cstdint>

#include "third_party/doctest.h"
#include "xbike/home_level_map.h"

using namespace xbike;

TEST_CASE("home_level_map: constants") {
  CHECK(kHomeMinSetpoint == 100);
  CHECK(kHomeMaxSetpoint == 1600);
  CHECK(kHomeModeHeat == 4);
  CHECK(kHomeModeOff == 0);
}

TEST_CASE("home_level_map: round trip for levels 1..16") {
  for (int level = 1; level <= 16; ++level) {
    const std::int16_t sp = setpoint_from_level(static_cast<std::uint8_t>(level));
    CHECK(sp == level * 100);
    CHECK(local_temperature_for_level(static_cast<std::uint8_t>(level)) == sp);
    const SetpointResult r = level_from_setpoint(sp);
    CHECK(r.level == level);
    CHECK(r.report_setpoint == sp);
    CHECK_FALSE(r.write_back);
  }
}

TEST_CASE("home_level_map: every value 100..1600 in steps of 50") {
  for (int v = 100; v <= 1600; v += 50) {
    const SetpointResult r = level_from_setpoint(static_cast<std::int16_t>(v));
    const bool whole = (v % 100) == 0;
    const int expected = whole ? v / 100 : (v + 50) / 100;  // half steps round up
    CHECK(r.level == expected);
    CHECK(r.report_setpoint == expected * 100);
    CHECK(r.write_back == !whole);
  }
}

TEST_CASE("home_level_map: Home half steps from the experiment") {
  CHECK(level_from_setpoint(950).level == 10);
  CHECK(level_from_setpoint(1350).level == 14);
  CHECK(level_from_setpoint(1200).level == 12);
  CHECK_FALSE(level_from_setpoint(1200).write_back);
}

TEST_CASE("home_level_map: arbitrary values pin the rounding") {
  CHECK(level_from_setpoint(101).level == 1);
  CHECK(level_from_setpoint(149).level == 1);
  CHECK(level_from_setpoint(150).level == 2);
  CHECK(level_from_setpoint(151).level == 2);
  CHECK(level_from_setpoint(1649).level == 16);
  CHECK(level_from_setpoint(101).write_back);
  CHECK(level_from_setpoint(1649).write_back);
  CHECK(level_from_setpoint(1649).report_setpoint == 1600);
}

TEST_CASE("home_level_map: out-of-range values are clamped") {
  const std::int16_t lows[] = {-32768, -1, 0, 99};
  for (std::int16_t v : lows) {
    const SetpointResult r = level_from_setpoint(v);
    CHECK(r.level == 1);
    CHECK(r.report_setpoint == 100);
    CHECK(r.write_back);
  }
  const std::int16_t highs[] = {1601, 32767};
  for (std::int16_t v : highs) {
    const SetpointResult r = level_from_setpoint(v);
    CHECK(r.level == 16);
    CHECK(r.report_setpoint == 1600);
    CHECK(r.write_back);
  }
}

TEST_CASE("home_level_map: write_back false exactly for the 16 whole levels") {
  int count = 0;
  for (int v = -32768; v <= 32767; ++v) {
    if (!level_from_setpoint(static_cast<std::int16_t>(v)).write_back) {
      ++count;
      CHECK(v >= 100);
      CHECK(v <= 1600);
      CHECK(v % 100 == 0);
    }
  }
  CHECK(count == 16);
}

TEST_CASE("home_level_map: level clamp in setpoint_from_level") {
  CHECK(setpoint_from_level(0) == 100);
  CHECK(setpoint_from_level(17) == 1600);
  CHECK(setpoint_from_level(255) == 1600);
  CHECK(local_temperature_for_level(0) == 100);
  CHECK(local_temperature_for_level(255) == 1600);
}

TEST_CASE("home_level_map: system mode policy") {
  const std::uint8_t modes[] = {0, 1, 3, 5, 255};
  for (std::uint8_t m : modes) {
    const SystemModeResult r = on_system_mode_write(m);
    CHECK(r.report_mode == kHomeModeHeat);
    CHECK(r.write_back);
  }
  const SystemModeResult heat = on_system_mode_write(4);
  CHECK(heat.report_mode == kHomeModeHeat);
  CHECK_FALSE(heat.write_back);
}
