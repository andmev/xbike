#include "third_party/doctest.h"
#include "xbike/battery.h"

using namespace xbike;

namespace {
void feed(Battery& b, std::uint16_t mv, int n, bool charging = false) {
  for (int i = 0; i < n; ++i) b.on_sample(mv, charging);
}
}  // namespace

TEST_CASE("battery: empty state is safe") {
  Battery b;
  CHECK(b.millivolts() == 0);
  CHECK(b.percent() == 0);
  CHECK(b.state() == BatteryState::OK);
  CHECK_FALSE(b.flash_writes_allowed());
  CHECK_FALSE(b.should_shut_down());
  CHECK_FALSE(b.is_charging());
  CHECK(b.invalid_samples() == 0);
}

TEST_CASE("battery: median of fewer than five samples") {
  Battery b;
  b.on_sample(3900, false);
  CHECK(b.millivolts() == 3900);
  b.on_sample(4000, false);
  CHECK(b.millivolts() == 3950);  // mean of the two middle values
  b.on_sample(3800, false);
  CHECK(b.millivolts() == 3900);
  b.on_sample(3700, false);
  CHECK(b.millivolts() == 3850);  // 3700 3800 3900 4000
}

TEST_CASE("battery: one outlier dip is rejected") {
  Battery b;
  feed(b, 3900, 4);
  b.on_sample(3300, false);
  CHECK(b.millivolts() == 3900);
}

TEST_CASE("battery: two dips out of five are rejected") {
  Battery b;
  feed(b, 3900, 3);
  b.on_sample(3300, false);
  b.on_sample(3350, false);
  CHECK(b.millivolts() == 3900);
}

TEST_CASE("battery: three dips out of five win") {
  Battery b;
  feed(b, 3900, 2);
  feed(b, 3300, 3);
  CHECK(b.millivolts() == 3300);
}

TEST_CASE("battery: rising and falling ramps lag by the median") {
  Battery b;
  for (std::uint16_t mv = 3600; mv <= 3700; mv += 10) b.on_sample(mv, false);
  // last five: 3660 3670 3680 3690 3700
  CHECK(b.millivolts() == 3680);
  Battery d;
  for (std::uint16_t mv = 3800; mv >= 3700; mv -= 10) d.on_sample(mv, false);
  // last five: 3740 3730 3720 3710 3700
  CHECK(d.millivolts() == 3720);
}

TEST_CASE("battery: invalid samples ignored and counted") {
  Battery b;
  feed(b, 3900, 5);
  b.on_sample(0, false);
  b.on_sample(5001, false);
  b.on_sample(65535, false);
  CHECK(b.invalid_samples() == 3);
  CHECK(b.millivolts() == 3900);
  b.on_sample(5000, false);  // boundary: valid
  CHECK(b.invalid_samples() == 3);
  CHECK(b.millivolts() == 3900);  // one high value among five
  b.on_sample(1, false);          // boundary: valid
  CHECK(b.invalid_samples() == 3);
}

TEST_CASE("battery: invalid sample does not update charging flag") {
  Battery b;
  feed(b, 3900, 1);
  b.on_sample(0, true);
  CHECK_FALSE(b.is_charging());
}

TEST_CASE("battery: percent at table points and clamping") {
  for (std::size_t i = 0; i < kBatteryTableSize; ++i) {
    CHECK(Battery::percent_from_millivolts(kBatteryTable[i].millivolts) ==
          kBatteryTable[i].percent);
  }
  CHECK(Battery::percent_from_millivolts(4200) == 100);
  CHECK(Battery::percent_from_millivolts(3300) == 0);
  CHECK(Battery::percent_from_millivolts(3000) == 0);
  CHECK(Battery::percent_from_millivolts(4500) == 100);
}

TEST_CASE("battery: percent interpolates between points") {
  for (std::size_t i = 0; i + 1 < kBatteryTableSize; ++i) {
    const auto lo = kBatteryTable[i];
    const auto hi = kBatteryTable[i + 1];
    const auto mid = static_cast<std::uint16_t>((lo.millivolts + hi.millivolts) / 2);
    const int p = Battery::percent_from_millivolts(mid);
    CHECK(p >= lo.percent);
    CHECK(p <= hi.percent);
  }
  // 3500 -> 5, 3600 -> 10: halfway is 7.5, integer math gives 7
  CHECK(Battery::percent_from_millivolts(3550) == 7);
}

TEST_CASE("battery: percent is monotonic over 3000..4300") {
  int prev = 0;
  for (int mv = 3000; mv <= 4300; ++mv) {
    const int p = Battery::percent_from_millivolts(static_cast<std::uint16_t>(mv));
    CHECK(p >= prev);
    CHECK(p >= 0);
    CHECK(p <= 100);
    prev = p;
  }
}

TEST_CASE("battery: percent follows filtered voltage") {
  Battery b;
  feed(b, 4200, 5);
  CHECK(b.percent() == 100);
  feed(b, 3300, 5);
  CHECK(b.percent() == 0);
}

TEST_CASE("battery: thresholds going down") {
  Battery b;
  feed(b, 3600, 5);
  CHECK(b.state() == BatteryState::OK);
  CHECK(b.flash_writes_allowed());
  feed(b, 3500, 5);  // not below the threshold
  CHECK(b.state() == BatteryState::OK);
  feed(b, 3499, 5);
  CHECK(b.state() == BatteryState::WARNING);
  CHECK(b.flash_writes_allowed());
  feed(b, 3400, 5);
  CHECK(b.state() == BatteryState::WARNING);
  feed(b, 3399, 5);
  CHECK(b.state() == BatteryState::NO_FLASH_WRITES);
  CHECK_FALSE(b.flash_writes_allowed());
  CHECK_FALSE(b.should_shut_down());
  feed(b, 3300, 5);
  CHECK(b.state() == BatteryState::NO_FLASH_WRITES);
  feed(b, 3299, 5);
  CHECK(b.state() == BatteryState::LOW_BATTERY);
  CHECK_FALSE(b.flash_writes_allowed());
  CHECK(b.should_shut_down());
}

TEST_CASE("battery: thresholds going up need the hysteresis margin") {
  Battery b;
  feed(b, 3250, 5);
  REQUIRE(b.state() == BatteryState::LOW_BATTERY);
  feed(b, 3349, 5);
  CHECK(b.state() == BatteryState::LOW_BATTERY);
  feed(b, 3350, 5);
  CHECK(b.state() == BatteryState::NO_FLASH_WRITES);
  feed(b, 3449, 5);
  CHECK(b.state() == BatteryState::NO_FLASH_WRITES);
  CHECK_FALSE(b.flash_writes_allowed());
  feed(b, 3450, 5);
  CHECK(b.state() == BatteryState::WARNING);
  CHECK(b.flash_writes_allowed());
  feed(b, 3549, 5);
  CHECK(b.state() == BatteryState::WARNING);
  feed(b, 3550, 5);
  CHECK(b.state() == BatteryState::OK);
}

TEST_CASE("battery: a big jump up skips levels") {
  Battery b;
  feed(b, 3250, 5);
  REQUIRE(b.state() == BatteryState::LOW_BATTERY);
  feed(b, 4000, 5);
  CHECK(b.state() == BatteryState::OK);
}

TEST_CASE("battery: hovering around each threshold makes at most one transition") {
  // Starting levels sit in the state just above the threshold under test (or just below it).
  const int thresholds[3] = {3500, 3400, 3300};
  const int high_start[3] = {3600, 3450, 3350};
  for (int t = 0; t < 3; ++t) {
    const int thr = thresholds[t];
    for (int start_high = 0; start_high < 2; ++start_high) {
      Battery b;
      feed(b, static_cast<std::uint16_t>(start_high ? high_start[t] : thr - 100), 5);
      int transitions = 0;
      BatteryState last = b.state();
      for (int i = 0; i < 50; ++i) {
        const int mv = thr + ((i % 2) ? 10 : -10);
        b.on_sample(static_cast<std::uint16_t>(mv), false);
        if (b.state() != last) {
          ++transitions;
          last = b.state();
        }
      }
      CHECK(transitions <= 1);
    }
  }
}

TEST_CASE("battery: charging suppresses warning states") {
  Battery b;
  feed(b, 3250, 5, true);
  CHECK(b.is_charging());
  CHECK(b.state() == BatteryState::OK);
  CHECK_FALSE(b.should_shut_down());
  CHECK_FALSE(b.flash_writes_allowed());
}

TEST_CASE("battery: charging flash writes need threshold plus margin") {
  Battery b;
  feed(b, 3449, 5, true);
  CHECK_FALSE(b.flash_writes_allowed());
  feed(b, 3450, 5, true);
  CHECK(b.flash_writes_allowed());
}

TEST_CASE("battery: charging stops, thresholds apply on the next sample") {
  Battery b;
  feed(b, 3250, 5, true);
  REQUIRE(b.state() == BatteryState::OK);
  b.on_sample(3250, false);
  CHECK_FALSE(b.is_charging());
  CHECK(b.state() == BatteryState::LOW_BATTERY);
  CHECK(b.should_shut_down());
  b.on_sample(3250, true);
  CHECK(b.state() == BatteryState::OK);
  CHECK_FALSE(b.should_shut_down());
}

TEST_CASE("battery: charging never reports 100 below 4150 mV") {
  Battery b;
  feed(b, 4149, 5, true);
  CHECK(b.percent() == Battery::percent_from_millivolts(4149));
  CHECK(b.percent() <= 99);
  feed(b, 4150, 5, true);
  CHECK(b.percent() == 100);
  Battery d;
  feed(d, 4150, 5, false);
  CHECK(d.percent() < 100);
}

TEST_CASE("battery: boot voltage helper") {
  CHECK_FALSE(Battery::boot_voltage_ok(0));
  CHECK_FALSE(Battery::boot_voltage_ok(3299));
  CHECK(Battery::boot_voltage_ok(3300));
  CHECK(Battery::boot_voltage_ok(4200));
}
