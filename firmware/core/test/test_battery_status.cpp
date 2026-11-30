// SetBatteryStatus: the power state behind the Battery Service's Battery Level Status (BAS 1.1,
// Apple ADG R32u1 ch. 33; docs/apple-ble-compliance.md B1-B3). Package R7.
//
// Rules under test:
//   - one SetBatteryStatus at boot, right after SetBatteryLevel (both before any radio command);
//   - afterwards one SetBatteryStatus per change of external power, charging or battery state, and
//     none for a percent change alone (ADG 33.1: a level change is notified on Battery Level only);
//   - none when the boot ends in LOW_BATTERY (nothing radio-related happens then).
#include "scenario.h"
#include "third_party/doctest.h"

using namespace scn;

namespace {

const SetBatteryStatus& status_of(const Logged* l) { return l->c.battery_status; }

}  // namespace

TEST_CASE("battery_status: boot sends the power state right after the battery level") {
  Sim s;
  Boot b = product_boot();
  b.battery_mv = 3900;
  s.boot(b);
  REQUIRE(s.count(CommandType::SetBatteryStatus) == 1);
  const Logged* level = s.first(CommandType::SetBatteryLevel);
  const Logged* status = s.first(CommandType::SetBatteryStatus);
  REQUIRE(level != nullptr);
  REQUIRE(status != nullptr);
  CHECK(status == level + 1);  // the Battery Service gets both before anything else BLE
  CHECK_FALSE(status_of(status).external_power);
  CHECK_FALSE(status_of(status).charging);
  CHECK(status_of(status).state == BatteryState::OK);
}

TEST_CASE("battery_status: boot on USB, charging or not") {
  Sim s;
  Boot b = product_boot();
  b.usb_present = true;
  b.charging = true;
  s.boot(b);
  const Logged* st = s.first(CommandType::SetBatteryStatus);
  REQUIRE(st != nullptr);
  CHECK(status_of(st).external_power);
  CHECK(status_of(st).charging);

  Sim u;
  Boot c = product_boot();
  c.usb_present = true;
  c.charging = false;
  u.boot(c);
  REQUIRE(u.first(CommandType::SetBatteryStatus) != nullptr);
  CHECK(status_of(u.first(CommandType::SetBatteryStatus)).external_power);
  CHECK_FALSE(status_of(u.first(CommandType::SetBatteryStatus)).charging);

  // The charger's status alone also counts as external power (the core's own rule, E2).
  Sim w;
  Boot d = product_boot();
  d.usb_present = false;
  d.charging = true;
  w.boot(d);
  REQUIRE(w.first(CommandType::SetBatteryStatus) != nullptr);
  CHECK(status_of(w.first(CommandType::SetBatteryStatus)).external_power);
  CHECK(status_of(w.first(CommandType::SetBatteryStatus)).charging);
}

TEST_CASE("battery_status: boot below 3.30 V sends no power state (nothing radio-related)") {
  Sim s;
  Boot b = product_boot();
  b.battery_mv = 3250;
  s.boot(b);
  CHECK(s.count(CommandType::SetBatteryStatus) == 0);
  CHECK(s.count(CommandType::SetBatteryLevel) == 0);
}

TEST_CASE("battery_status: a percent change alone sends only SetBatteryLevel") {
  Sim s;
  s.boot(product_boot());
  const std::size_t m = s.mark();
  // 3900 mV -> 3800 mV: the percent drops (65 -> 40) but the state stays OK, no USB.
  for (int i = 0; i < 5; ++i) s.battery(3800);
  CHECK(s.count(CommandType::SetBatteryLevel, m) >= 1);
  CHECK(s.count(CommandType::SetBatteryStatus, m) == 0);
}

TEST_CASE("battery_status: an unchanged sample sends nothing") {
  Sim s;
  s.boot(product_boot());
  const std::size_t m = s.mark();
  for (int i = 0; i < 5; ++i) s.battery(3900);
  CHECK(s.count(CommandType::SetBatteryStatus, m) == 0);
  CHECK(s.count(CommandType::SetBatteryLevel, m) == 0);
}

TEST_CASE("battery_status: plugging and unplugging USB, charger starting and stopping") {
  Sim s;
  s.boot(product_boot());

  std::size_t m = s.mark();
  s.usb = true;
  s.charging = true;
  s.battery(3900);
  REQUIRE(s.count(CommandType::SetBatteryStatus, m) == 1);
  CHECK(status_of(s.last(CommandType::SetBatteryStatus)).external_power);
  CHECK(status_of(s.last(CommandType::SetBatteryStatus)).charging);

  // Charge complete: still on USB, the charger stops.
  m = s.mark();
  s.charging = false;
  s.battery(3900);
  REQUIRE(s.count(CommandType::SetBatteryStatus, m) == 1);
  CHECK(status_of(s.last(CommandType::SetBatteryStatus)).external_power);
  CHECK_FALSE(status_of(s.last(CommandType::SetBatteryStatus)).charging);

  // Same again: no change, nothing sent.
  m = s.mark();
  s.battery(3900);
  CHECK(s.count(CommandType::SetBatteryStatus, m) == 0);

  // Unplugged.
  m = s.mark();
  s.usb = false;
  s.battery(3900);
  REQUIRE(s.count(CommandType::SetBatteryStatus, m) == 1);
  CHECK_FALSE(status_of(s.last(CommandType::SetBatteryStatus)).external_power);
  CHECK_FALSE(status_of(s.last(CommandType::SetBatteryStatus)).charging);
}

TEST_CASE("battery_status: each battery state change on the battery is sent once") {
  Sim s;
  s.boot(product_boot());
  std::size_t m = s.mark();
  for (int i = 0; i < 5; ++i) s.battery(3450);  // below 3.50 V: WARNING
  REQUIRE(s.count(CommandType::SetBatteryStatus, m) == 1);
  CHECK(status_of(s.last(CommandType::SetBatteryStatus)).state == BatteryState::WARNING);

  m = s.mark();
  for (int i = 0; i < 5; ++i) s.battery(3350);  // below 3.40 V: NO_FLASH_WRITES
  REQUIRE(s.count(CommandType::SetBatteryStatus, m) == 1);
  CHECK(status_of(s.last(CommandType::SetBatteryStatus)).state == BatteryState::NO_FLASH_WRITES);

  // Back up past the threshold plus the hysteresis margin: WARNING, then OK.
  m = s.mark();
  for (int i = 0; i < 5; ++i) s.battery(3460);
  REQUIRE(s.count(CommandType::SetBatteryStatus, m) == 1);
  CHECK(status_of(s.last(CommandType::SetBatteryStatus)).state == BatteryState::WARNING);
  m = s.mark();
  for (int i = 0; i < 5; ++i) s.battery(3600);
  REQUIRE(s.count(CommandType::SetBatteryStatus, m) == 1);
  CHECK(status_of(s.last(CommandType::SetBatteryStatus)).state == BatteryState::OK);
}

TEST_CASE("battery_status: falling to LOW_BATTERY reports the state before the shutdown") {
  Sim s;
  s.boot(product_boot());
  for (int i = 0; i < 5; ++i) s.battery(3350);
  const std::size_t m = s.mark();
  for (int i = 0; i < 5 && !s.off; ++i) s.battery(3200);
  REQUIRE(s.off);
  const Logged* st = s.last(CommandType::SetBatteryStatus);
  const Logged* low = s.first(CommandType::EnterLowBattery, m);
  REQUIRE(st != nullptr);
  REQUIRE(low != nullptr);
  CHECK(st < low);
  CHECK(status_of(st).state == BatteryState::LOW_BATTERY);
  CHECK(s.count(CommandType::SetBatteryStatus, m) == 1);
}

TEST_CASE("battery_status: Command::of keeps the payload and the enum values stay stable") {
  const Command c = Command::of(SetBatteryStatus{true, false, BatteryState::WARNING});
  CHECK(c.type == CommandType::SetBatteryStatus);
  CHECK(c.battery_status.external_power);
  CHECK_FALSE(c.battery_status.charging);
  CHECK(c.battery_status.state == BatteryState::WARNING);
  // Appended after the last existing command: nothing that was there before moved.
  CHECK(static_cast<int>(CommandType::EnterBootloader) == 20);
  CHECK(static_cast<int>(CommandType::SetBatteryStatus) == 21);
  CHECK(static_cast<int>(CommandType::SetBatteryLevel) == 2);
}
