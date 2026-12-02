// AppCore edge cases found by the mutation campaign (docs/mutation-report.md): each test pins a
// branch or a value the scenario tests in test_app_core.cpp exercised without checking.
#include <cstdint>
#include <initializer_list>

#include "scenario.h"
#include "third_party/doctest.h"

using namespace scn;

namespace {

void start_ride(Sim& s, std::uint16_t conn = 1, bool csc = true, bool cps = true) {
  s.pulse(s.now + 1 * kSec);
  s.pulse(s.now + 750 * kSec / 1000);
  s.connect(conn, csc, cps);
}

// Which journal arguments each record type carries; the others must be 0 (docs/firmware-architecture.md
// 5.7 and the comments of JournalType).
struct Uses {
  JournalType type;
  bool arg8;
  bool arg16;
};
constexpr Uses kUses[] = {
    {JournalType::Boot, true, true},
    {JournalType::SafeModeEntered, true, false},
    {JournalType::LowBatteryShutdown, false, true},
    {JournalType::FlashWriteDeferred, false, true},
    {JournalType::ThreadState, true, false},
    {JournalType::MatterState, true, false},
    {JournalType::PowerClampHigh, false, true},
    {JournalType::WatchdogReset, false, false},
    {JournalType::SettingsProblem, true, false},
    {JournalType::JournalSuppressed, false, true},
    {JournalType::BootloaderRequested, false, false},
};

void check_unused_args(const Journal& j) {
  for (std::size_t i = 0; i < j.size(); ++i) {
    const JournalRecord r = j.at(i);
    for (const Uses& u : kUses) {
      if (r.type != static_cast<std::uint8_t>(u.type)) continue;
      CAPTURE(static_cast<int>(r.type));
      if (!u.arg8) CHECK(r.arg8 == 0);
      if (!u.arg16) CHECK(r.arg16 == 0);
    }
  }
}

std::size_t count_led(const Sim& s, LedPattern p, std::size_t from = 0) {
  std::size_t n = 0;
  for (std::size_t i = from; i < s.log.size(); ++i) {
    n += s.log[i].c.type == CommandType::Led && s.log[i].c.led.pattern == p ? 1 : 0;
  }
  return n;
}

}  // namespace

TEST_CASE("app_core edges: journal records leave their unused arguments at 0") {
  {  // Watchdog reset into safe mode with a settings problem; Thread; a cadence above the model.
    Sim s;
    Boot b = default_boot();
    b.reset_reason = ResetReason::Watchdog;
    b.previous_uptime_s = 30;
    for (std::size_t i = 0; i < 4; ++i) b.crash_uptimes[i] = 10;
    b.crash_count = 4;
    b.store_flags = 1;
    b.restored_level = 8;
    s.boot(b);
    REQUIRE(s.core.safe_mode());
    s.send(ThreadState{ThreadLink::Attached});
    start_ride(s);
    s.pedal(140, 5);
    CHECK(s.journal_count(JournalType::PowerClampHigh) == 1);
    CHECK(s.journal_count(JournalType::WatchdogReset) == 1);
    CHECK(s.journal_count(JournalType::SettingsProblem) == 1);
    check_unused_args(s.core.journal());
  }
  {  // A level change that cannot be written (E6): FlashWriteDeferred.
    Sim s;
    s.boot(product_boot(8));
    for (int i = 0; i < 5; ++i) s.battery(3350);  // the median of five follows
    s.press(ButtonId::Up);  // wakes the display: LOW BATTERY
    s.press(ButtonId::Up);  // closes LOW BATTERY (U23)
    s.press(ButtonId::Up);  // 9
    REQUIRE_FALSE(s.core.battery().flash_writes_allowed());
    REQUIRE(s.core.trust().level() == 9);
    s.idle(15 * kSec);
    CHECK(s.core.level_persist_pending());
    CHECK(s.journal_count(JournalType::FlashWriteDeferred) == 1);
    // The settled level is journaled once, even though its write keeps waiting (S9).
    for (int i = 0; i < 3; ++i) s.battery(3350);
    s.idle(30 * kSec);
    std::size_t button_sets = 0;
    for (std::size_t i = 0; i < s.core.journal().size(); ++i) {
      const JournalRecord r = s.core.journal().at(i);
      button_sets += r.type == static_cast<std::uint8_t>(JournalType::LevelSet) &&
                             r.arg16 == static_cast<std::uint16_t>(LevelSetOrigin::Button)
                         ? 1
                         : 0;
    }
    CHECK(button_sets == 1);
    check_unused_args(s.core.journal());
  }
}

TEST_CASE("app_core edges: E5 a boot below 3.30 V journals Boot and LowBatteryShutdown in RAM, writes nothing") {
  Sim s;
  Boot b = product_boot(8);
  b.battery_mv = 3200;
  s.boot(b);
  CHECK(s.core.state() == DeviceState::LowBattery);
  const Journal& j = s.core.journal();
  REQUIRE(j.size() == 2);
  CHECK(j.at(0).type == static_cast<std::uint8_t>(JournalType::Boot));
  CHECK(j.at(0).arg16 == 3200);
  CHECK(j.at(1).type == static_cast<std::uint8_t>(JournalType::LowBatteryShutdown));
  CHECK(j.at(1).arg8 == 0);
  CHECK(j.at(1).arg16 == 3200);
  CHECK(s.count(CommandType::JournalPersist) == 0);  // flash writes are forbidden below 3.40 V
  CHECK(s.count(CommandType::EnterLowBattery) == 1);
}

TEST_CASE("app_core edges: the suppressed-records note saturates at 0xFFFF and is the record persisted") {
  Sim s;
  Boot b = product_boot(8);
  b.journal_suppressed = 0x10000;
  s.boot(b);
  const Journal& j = s.core.journal();
  REQUIRE(j.size() >= 2);
  const JournalRecord note = j.at(1);
  CHECK(note.type == static_cast<std::uint8_t>(JournalType::JournalSuppressed));
  CHECK(note.arg8 == 0);
  CHECK(note.arg16 == 0xFFFF);
  const Logged* p = s.last(CommandType::JournalPersist);
  REQUIRE(p != nullptr);
  CHECK(p->c.journal_persist.record.type == static_cast<std::uint8_t>(JournalType::JournalSuppressed));
  CHECK(p->c.journal_persist.record.arg16 == 0xFFFF);
}

TEST_CASE("app_core edges: level 1 is a valid stored level") {
  Sim s;
  s.boot(product_boot(1));
  CHECK(s.core.trust().level() == 1);
  CHECK(s.core.trust().state() == TrustState::ASSUMED);
}

TEST_CASE("app_core edges: level 16 is a valid stored level; 17 is not and gives the default 1") {
  Sim s;
  s.boot(product_boot(16));
  CHECK(s.core.trust().level() == 16);
  CHECK(s.core.trust().state() == TrustState::ASSUMED);
  Sim t;
  t.boot(product_boot(17));
  CHECK(t.core.trust().level() == 1);
}

TEST_CASE("app_core edges: a heavy-only coast agrees with a heavy level (P5)") {
  Sim s;
  s.boot(product_boot(16));
  for (int ride = 0; ride < 2; ++ride) {
    s.pedal(100, 20);  // then the crank stops within a revolution (level 16 from 100 rpm)
    s.idle(10 * kSec);
  }
  CHECK(s.core.trust().agreements() == 2);
  CHECK(s.core.trust().state() == TrustState::VERIFIED);
}

TEST_CASE("app_core edges: after a ride ends the ride screen shows 0 rpm and 0 W, and the display goes off") {
  Sim s;
  s.boot(product_boot(8));
  start_ride(s);
  s.pedal(80, 60);
  s.idle(11 * kMin);
  REQUIRE(s.core.state() == DeviceState::Idle);
  s.idle(61 * kSec);
  CHECK(s.core.ui_view().screen == UiScreen::Off);
  s.press(ButtonId::Up);  // wakes the display; the level does not change (U7)
  CHECK(s.core.ui_view().screen != UiScreen::Off);
  CHECK(s.core.ui_view().cadence_rpm == 0);
  CHECK(s.core.ui_view().power_w == 0);
}

TEST_CASE("app_core edges: after a ride the battery is sampled on the idle schedule (an hour), not sooner") {
  Sim s;
  s.boot(product_boot(8));
  start_ride(s);
  s.pedal(80, 400);  // samples every 300 s while riding
  s.stop_pedalling();
  while (s.core.state() == DeviceState::Active) s.idle(kSec);
  const std::size_t m = s.mark();
  s.idle(3590 * kSec);
  CHECK(s.count(CommandType::SampleBattery, m) == 0);
  s.idle(20 * kSec);
  CHECK(s.count(CommandType::SampleBattery, m) == 1);
}

TEST_CASE("app_core edges: a LEVEL? prompt the display never showed lapses when the ride ends") {
  AppConfig cfg;
  cfg.ui.on_while_riding = false;  // pedalling does not light the display: the prompt waits unseen
  Sim s(cfg);
  s.boot(product_boot(8));
  s.idle(61 * kSec);
  REQUIRE(s.core.ui_view().screen == UiScreen::Off);
  start_ride(s);
  s.pedal(80, 30);
  s.idle(11 * kMin);
  REQUIRE(s.core.state() == DeviceState::Idle);
  s.press(ButtonId::Up);  // wake
  CHECK(s.core.ui_view().screen == UiScreen::Ride);
}

TEST_CASE("app_core edges: S9 an unchanged crash history is not written again") {
  Sim s;
  Boot b = product_boot(8);
  b.reset_reason = ResetReason::Watchdog;
  b.previous_uptime_s = 5;
  for (std::size_t i = 0; i < 5; ++i) b.crash_uptimes[i] = 5;
  b.crash_count = 5;
  s.boot(b);
  CHECK(s.count(CommandType::PersistCrashLoop) == 0);
}

TEST_CASE("app_core edges: P3 PowerClampHigh once per excursion above the model, not at the limit itself") {
  {
    Sim s;
    s.boot(product_boot(8));
    start_ride(s);
    s.pedal(140, 5);
    s.pedal(100, 5);
    s.pedal(140, 5);
    CHECK(s.journal_count(JournalType::PowerClampHigh) == 2);
  }
  {
    AppConfig cfg;
    cfg.clamp_warn_rpm = 120;  // 120 rpm is exactly 16384 ticks per revolution
    Sim s(cfg);
    s.boot(product_boot(8));
    start_ride(s);
    s.pedal(120, 10, false);
    CHECK(s.journal_count(JournalType::PowerClampHigh) == 0);
  }
}

TEST_CASE("app_core edges: notifications go only to what each link subscribed to") {
  // 0: CSC only, 1: CPS only, 2: the Battery characteristic only, 3: connected, nothing subscribed.
  for (int c = 0; c < 4; ++c) {
    CAPTURE(c);
    Sim s;
    s.boot(product_boot(8));
    s.pulse(s.now + 1 * kSec);
    s.pulse(s.now + 750 * kSec / 1000);
    s.send(BleConnected{1});
    if (c == 0) s.send(BleSubscribed{1, BleCharacteristic::Csc, true});
    if (c == 1) s.send(BleSubscribed{1, BleCharacteristic::Cps, true});
    if (c == 2) s.send(BleSubscribed{1, BleCharacteristic::Battery, true});
    const std::size_t m = s.mark();
    s.pedal(80, 10);
    CHECK((s.count(CommandType::NotifyCsc, m) > 0) == (c == 0));
    CHECK((s.count(CommandType::NotifyCps, m) > 0) == (c == 1));
  }
}

TEST_CASE("app_core edges: with a trusted level the CPS policy adds nothing: one full CPS per Tick") {
  AppConfig cfg;
  cfg.cps_policy = CpsPolicy::ZeroWatts;
  Sim s(cfg);
  s.boot(product_boot(8));
  start_ride(s);
  const std::size_t m = s.mark();
  s.pedal(80, 10);
  const std::size_t cps = s.count(CommandType::NotifyCps, m);
  CHECK(cps == s.count(CommandType::NotifyCsc, m));
  for (std::size_t i = m; i < s.log.size(); ++i) {
    if (s.log[i].c.type == CommandType::NotifyCps) CHECK(s.log[i].c.cps.len == kCpsMeasurementSize);
  }
}

// The CPS policy for "power unknown" (X3) fills in only for a link that subscribed to CPS: a CSC-only link gets
// its CSC and nothing else, whatever the policy.
TEST_CASE("app_core edges: without trusted watts the CPS policy sends nothing to a link without CPS") {
  for (const CpsPolicy policy : {CpsPolicy::ZeroWatts, CpsPolicy::CadenceOnly}) {
    CAPTURE(static_cast<int>(policy));
    AppConfig cfg;
    cfg.cps_policy = policy;
    Sim s(cfg);
    Boot b = default_boot();
    b.restored_level = 16;
    s.boot(b);
    start_ride(s, 1, /*csc=*/true, /*cps=*/false);
    s.pedal(140, 45);  // implausible watts for long: CONFLICT (P8)
    REQUIRE(s.core.trust().state() == TrustState::CONFLICT);
    const std::size_t m = s.mark();
    s.pedal(80, 10);
    CHECK(s.count(CommandType::NotifyCsc, m) >= 9);
    CHECK(s.count(CommandType::NotifyCps, m) == 0);
    CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
  }
}

// The "connected" confirmation follows a subscription to cadence or to power: a Watch may subscribe to either.
TEST_CASE("app_core edges: a subscription to CSC alone or CPS alone shows the connected confirmation") {
  for (const bool csc : {true, false}) {
    CAPTURE(csc);
    Sim s;
    s.boot(product_boot(8));
    s.pulse(s.now + 1 * kSec);
    s.pulse(s.now + 750 * kSec / 1000);
    s.pedal(80, 20);  // the display is on, LEVEL? is over
    REQUIRE(s.core.ui_view().screen == UiScreen::Ride);
    s.send(BleConnected{1});
    CHECK(s.core.ui_view().connected_step == 0);
    s.send(BleSubscribed{1, csc ? BleCharacteristic::Csc : BleCharacteristic::Cps, true});
    CHECK(s.core.ui_view().connected_step > 0);
  }
}

TEST_CASE("app_core edges: the battery level goes out once per change; the LED follows the state edges") {
  Sim s;
  s.boot(product_boot(8));
  const std::size_t m0 = s.mark();
  s.battery(3900);
  s.battery(3900);
  CHECK(s.count(CommandType::SetBatteryLevel, m0) == 0);  // the boot already reported 65 %
  s.battery(3700);
  for (int i = 0; i < 4; ++i) s.battery(3700);  // the median follows; 20 %
  const std::size_t n_level = s.count(CommandType::SetBatteryLevel, m0);
  CHECK(n_level >= 1);
  s.battery(3700);
  CHECK(s.count(CommandType::SetBatteryLevel, m0) == n_level);
  const std::size_t m1 = s.mark();
  for (int i = 0; i < 5; ++i) s.battery(3450);  // WARNING
  CHECK(count_led(s, LedPattern::BatteryWarning, m1) == 1);
  CHECK(count_led(s, LedPattern::Off, m1) == 0);
  const std::size_t m2 = s.mark();
  for (int i = 0; i < 5; ++i) s.battery(3600);  // back to OK (3.55 V with the hysteresis)
  CHECK(count_led(s, LedPattern::Off, m2) == 1);
  CHECK(count_led(s, LedPattern::BatteryWarning, m2) == 0);
}

TEST_CASE("app_core edges: E10 booting straight into WARNING signals it once: red blinks, LOW BATTERY at the first wake") {
  Sim s;
  Boot b = product_boot(8);
  b.battery_mv = 3450;  // below 3.50 V: WARNING from the first measurement
  s.boot(b);
  CHECK(count_led(s, LedPattern::BatteryWarning) == 1);
  CHECK(count_led(s, LedPattern::BootFlash) == 0);  // the red blinks show the boot as well
  // The screen is unchanged by this: the boot mark first (app_buttons: "a boot at 3.30-3.50 V shows the boot
  // mark, then LOW BATTERY at the first wake").
  CHECK(s.core.ui_view().screen == UiScreen::Boot);
  // The Boot record holds the voltage; no BatteryState record for a state that did not change.
  CHECK(s.journal_count(JournalType::BatteryState) == 0);
  const std::size_t m = s.mark();
  s.battery(3450);
  s.battery(3450);
  CHECK(count_led(s, LedPattern::BatteryWarning, m) == 0);  // once, not per sample
  CHECK(s.journal_count(JournalType::BatteryState) == 0);
  s.press(ButtonId::Up);  // the first wake
  CHECK(s.core.ui_view().screen == UiScreen::LowBattery);
  CHECK(s.core.trust().level() == 8);  // the wake press does not step the level
}

TEST_CASE("app_core edges: a healthy boot flashes green and no warning") {
  Sim s;
  s.boot(product_boot(8));
  CHECK(count_led(s, LedPattern::BootFlash) == 1);
  CHECK(count_led(s, LedPattern::BatteryWarning) == 0);
}

TEST_CASE("app_core edges: E11 shutdown: the tick stops only if it ran; EnterLowBattery is the last command") {
  for (const bool active : {true, false}) {
    CAPTURE(active);
    Sim s;
    s.boot(product_boot(8));
    if (active) start_ride(s);
    s.press(ButtonId::Up);
    s.press(ButtonId::Up);  // a level write is pending
    const std::size_t m = s.mark();
    s.battery(3200);
    for (int i = 0; i < 4 && !s.off; ++i) s.battery(3200);
    REQUIRE(s.off);
    REQUIRE(!s.log.empty());
    CHECK(s.log.back().c.type == CommandType::EnterLowBattery);
    std::size_t ticks_off = 0, ticks_on = 0;
    for (std::size_t i = m; i < s.log.size(); ++i) {
      if (s.log[i].c.type != CommandType::ArmTick) continue;
      (s.log[i].c.arm_tick.on ? ticks_on : ticks_off) += 1;
    }
    CHECK(ticks_off == (active ? 1u : 0u));
    CHECK(ticks_on == 0);
    CHECK(s.journal_count(JournalType::LowBatteryShutdown) == 1);
    check_unused_args(s.core.journal());
  }
}

TEST_CASE("app_core edges: S2 the crash history is written again when only some entries changed") {
  struct Case {
    std::uint32_t stored[5];
    std::uint32_t want[5];
  };
  const Case cases[] = {
      {{5, 5, 5, 5, 9}, {5, 5, 5, 9, 5}},  // only the later entries differ
      {{1, 5, 5, 5, 5}, {5, 5, 5, 5, 5}},  // only the first entry differs
  };
  for (const Case& c : cases) {
    Sim s;
    Boot b = product_boot(8);
    b.reset_reason = ResetReason::Watchdog;
    b.previous_uptime_s = 5;
    for (std::size_t i = 0; i < 5; ++i) b.crash_uptimes[i] = c.stored[i];
    b.crash_count = 5;
    s.boot(b);
    const Logged* p = s.last(CommandType::PersistCrashLoop);
    REQUIRE(p != nullptr);
    CHECK(p->c.persist_crash_loop.count == 5);
    for (std::size_t i = 0; i < 5; ++i) {
      CAPTURE(i);
      CHECK(p->c.persist_crash_loop.uptimes[i] == c.want[i]);
    }
  }
}

TEST_CASE("app_core edges: the boot measurement counts: the next battery sample is an hour later when idle") {
  Sim s;
  s.boot(product_boot(8));
  s.idle(3599 * kSec);
  CHECK(s.count(CommandType::SampleBattery) == 0);
  s.idle(2 * kSec);
  CHECK(s.count(CommandType::SampleBattery) == 1);
}

TEST_CASE("app_core edges: S9 a button change is journaled once; stepping back to the stored level writes nothing") {
  {
    Sim s;
    s.boot(product_boot(8));
    s.press(ButtonId::Up);  // wake
    s.press(ButtonId::Up);  // 9
    s.idle(60 * kSec);
    std::size_t button_sets = 0;
    const Journal& j = s.core.journal();
    for (std::size_t i = 0; i < j.size(); ++i) {
      const JournalRecord r = j.at(i);
      button_sets += r.type == static_cast<std::uint8_t>(JournalType::LevelSet) &&
                             r.arg16 == static_cast<std::uint16_t>(LevelSetOrigin::Button)
                         ? 1
                         : 0;
    }
    CHECK(button_sets == 1);
    CHECK(s.count(CommandType::PersistLevel) == 1);
  }
  {
    Sim s;
    s.boot(product_boot(8));
    s.press(ButtonId::Up);    // wake
    s.press(ButtonId::Up);    // 9
    s.press(ButtonId::Down);  // 8 again
    s.idle(30 * kSec);
    CHECK(s.count(CommandType::PersistLevel) == 0);
    CHECK_FALSE(s.core.level_persist_pending());
  }
}

TEST_CASE("app_core edges: the INFO fields come from the boot and the live state") {
  Sim s;
  Boot b = product_boot(8);
  b.reset_reason = ResetReason::Watchdog;
  b.fw_version = "1.2.3-rc.4+abcdefgh";  // longer than the 15 characters kept
  b.battery_mv = 3300;                   // 0 %, still above the shutdown threshold
  b.usb_present = true;
  b.charging = true;
  s.usb = true;
  s.charging = true;
  s.boot(b);
  s.connect(1);
  s.press(ButtonId::Up);  // wake
  const UiView& v = s.core.ui_view();
  CHECK(std::string(v.fw_version.data()) == "1.2.3-rc.4+abcd");
  CHECK(v.reset_reason == static_cast<std::uint8_t>(ResetReason::Watchdog));
  CHECK(v.battery_mv == 3300);
  CHECK(v.battery_percent == 0);
  CHECK(v.charging);
  CHECK(v.ble_connected);
  Sim t;
  Boot c = product_boot(8);
  c.fw_version = "1.2";
  t.boot(c);
  for (std::size_t i = 3; i < t.core.ui_view().fw_version.size(); ++i) CHECK(t.core.ui_view().fw_version[i] == '\0');
  t.press(ButtonId::Up);
  CHECK(t.core.ui_view().battery_percent == 65);  // 3.90 V
}

TEST_CASE("app_core edges: U17 on a fresh device '-' at 1 stays 1, the first '+' gives 2, no trust change") {
  Sim s;
  s.boot(product_boot(0));
  REQUIRE(s.core.trust().level() == 1);
  s.press(ButtonId::Up);  // wake
  s.press(ButtonId::Down);  // "-" at level 1 stays at 1
  CHECK(s.core.trust().level() == 1);
  CHECK(s.core.trust().state() == TrustState::ASSUMED);
  s.press(ButtonId::Up);  // the first "+" gives 2
  CHECK(s.core.trust().level() == 2);
  CHECK(s.core.trust().state() == TrustState::ASSUMED);
  CHECK(s.journal_count(JournalType::TrustStateChanged) == 0);  // ASSUMED before and after
}

TEST_CASE("app_core edges: confirming level 1 at the LEVEL? prompt is journaled like any other level") {
  Sim s;
  s.boot(product_boot(1));
  start_ride(s);
  REQUIRE(s.core.ui_view().screen == UiScreen::LevelPrompt);
  s.press(ButtonId::Up);  // closes the prompt: confirms level 1
  std::size_t confirms = 0;
  const Journal& j = s.core.journal();
  for (std::size_t i = 0; i < j.size(); ++i) {
    confirms += j.at(i).type == static_cast<std::uint8_t>(JournalType::LevelSet) &&
                        j.at(i).arg16 == static_cast<std::uint16_t>(LevelSetOrigin::Confirm)
                    ? 1
                    : 0;
  }
  CHECK(confirms == 1);
  CHECK(s.core.trust().level() == 1);
}

TEST_CASE("app_core edges: P11 confirming the level during a coast discards that coast") {
  Sim s;
  s.boot(product_boot(1));
  start_ride(s);
  s.pedal(120, 8);
  REQUIRE(s.core.ui_view().screen == UiScreen::LevelPrompt);
  const std::uint64_t t0 = s.last_pulse_ticks;
  const std::vector<double> coast = coast_pulses(1, 120.0, 1);
  REQUIRE(coast.size() >= 4);
  std::size_t k = 0;
  for (; k < coast.size() / 2; ++k) s.pulse(t0 + static_cast<std::uint64_t>(std::llround(coast[k] * kSec)), false);
  s.press(ButtonId::Up);  // closes LEVEL?: a rider decision (the knob may have moved)
  for (; k < coast.size(); ++k) {
    const std::uint64_t t = t0 + static_cast<std::uint64_t>(std::llround(coast[k] * kSec));
    if (t > s.now) s.pulse(t, false);
  }
  s.idle(10 * kSec);
  const Journal& j = s.core.journal();
  bool estimate = false;
  for (std::size_t i = 0; i < j.size(); ++i) {
    const JournalRecord r = j.at(i);
    if (r.type == static_cast<std::uint8_t>(JournalType::CoastEstimate) &&
        coast_estimate_kind(r.arg16) == static_cast<std::uint8_t>(CoastKind::kEstimate)) {
      estimate = true;
    }
  }
  CHECK_FALSE(estimate);
}

TEST_CASE("app_core edges: D14 bootloader: display off, then the record, EnterBootloader last of all") {
  Sim s;
  s.boot(product_boot(8));
  s.press(ButtonId::Up);  // the display is lit
  s.press_both(11);
  REQUIRE(s.bootloader);
  REQUIRE(!s.log.empty());
  CHECK(s.log.back().c.type == CommandType::EnterBootloader);
  std::size_t off = SIZE_MAX, record = SIZE_MAX;
  for (std::size_t i = 0; i < s.log.size(); ++i) {
    const Command& c = s.log[i].c;
    if (c.type == CommandType::DisplayPower && c.display_power.level == UiBrightness::Off && off == SIZE_MAX &&
        i + 8 > s.log.size()) {
      off = i;
    }
    if (c.type == CommandType::JournalPersist &&
        c.journal_persist.record.type == static_cast<std::uint8_t>(JournalType::BootloaderRequested)) {
      record = i;
      CHECK(c.journal_persist.record.arg8 == 0);
      CHECK(c.journal_persist.record.arg16 == 0);
    }
  }
  REQUIRE(record != SIZE_MAX);
  REQUIRE(off != SIZE_MAX);
  CHECK(off < record);
}

// Fuzz finding (fuzz_app_core, crash-9e63f04c): both buttons held while pedalling restart into the
// bootloader in the middle of a pulse burst. The Sim counted the pulse whose closing edge it could no
// longer deliver, so the cadence-never-blocked checker reported a lost pulse. A test-harness defect
// (scenario.h), not one of AppCore: nothing is delivered after EnterBootloader.
TEST_CASE("app_core edges: a restart into the bootloader during a pulse burst loses no counted pulse") {
  // The artefact's input, decoded: level 5, 3.522 V, boot at tick 0xFF00, Down then Up pressed 255 ticks
  // apart (a chord, held), then bursts at 144 and 128 rpm.
  Sim s;
  Boot b = product_boot(5);
  b.battery_mv = 3522;
  s.boot(b, 0xFF00);
  s.idle(255);
  s.send(ButtonEdge{ButtonId::Down, true});
  s.idle(255);
  s.send(ButtonEdge{ButtonId::Up, true});
  s.pedal(144, 7.5);
  s.pedal(128, 7.5);
  REQUIRE(s.bootloader);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

// Review finding (reed settle, reed_gpio.cpp): the adapter posts a ReedEdge stamped with its burst's
// first edge only once the line has settled, so a Tick queued in between carries a LATER time than
// the closure that follows it in the queue. A closure from just before the idle timeout that is
// handled after a Tick from just after it must keep the ride going: no BecameIdle, no disconnect.
TEST_CASE("app_core edges: a closure from before the idle timeout, posted after a later Tick, keeps the ride") {
  Sim s;
  s.boot(product_boot(8));
  start_ride(s);
  s.pedal(80, 30);
  REQUIRE(s.core.state() == DeviceState::Active);
  const std::uint64_t timeout = AppConfig{}.activity.idle_timeout_ticks;
  const std::uint64_t deadline = s.last_pulse_ticks + timeout;
  s.idle(deadline - 10 * kMs - s.now);
  REQUIRE(s.core.state() == DeviceState::Active);
  const std::size_t m = s.mark();
  // The settle timer of a closure at deadline - 3 ms posts it at about deadline + 1 ms; a Tick
  // stamped deadline + 1 ms is queued first.
  s.at(deadline + 1 * kMs, Tick{TickKind::Deadline});
  s.at(deadline - 3 * kMs, ReedEdge{true});
  s.at(deadline + 37 * kMs, ReedEdge{false});
  CHECK(s.core.state() == DeviceState::Active);
  CHECK(s.count(CommandType::DisconnectAll, m) == 0);
  CHECK(s.count(CommandType::ArmTick, m) == 0);
  // The ride now ends a timeout after that closure, not before.
  s.idle(timeout - 1 * kSec);
  CHECK(s.core.state() == DeviceState::Active);
  s.idle(2 * kSec);
  CHECK(s.core.state() == DeviceState::Idle);
  CHECK(s.count(CommandType::DisconnectAll, m) == 1);
}
