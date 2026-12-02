// AppCore scenario tests (docs/firmware-architecture.md 8.2 item 4). Every scenario also checks
// the cadence-never-blocked property with Sim::cadence_never_blocked().
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include <power_table.h>

#include "scenario.h"
#include "third_party/doctest.h"
#include "xbike/home_level_map.h"
#include "xbike/power_model.h"

using namespace scn;

namespace {

bool all_within(const std::vector<double>& v, double lo, double hi) {
  return !v.empty() && std::all_of(v.begin(), v.end(), [&](double x) { return x >= lo && x <= hi; });
}
bool all_within(const std::vector<int>& v, int lo, int hi) {
  return !v.empty() && std::all_of(v.begin(), v.end(), [&](int x) { return x >= lo && x <= hi; });
}

// Idle -> two pulses -> ACTIVE; Watch 1 connects and subscribes to CSC + CPS.
void start_ride(Sim& s, std::uint16_t conn = 1) {
  s.pulse(s.now + 1 * kSec);
  s.pulse(s.now + 750 * kSec / 1000);
  s.connect(conn);
}

// Pedal steadily, then let the crank coast to a stop on the given level, then wait for the result.
void pedal_then_coast(Sim& s, int level, double rpm) {
  s.pedal(rpm, 20);
  const std::uint64_t t0 = s.last_pulse_ticks;
  for (double ts : coast_pulses(level, rpm, s.ppr)) {
    s.pulse(t0 + static_cast<std::uint64_t>(std::llround(ts * kSec)), false);
  }
  s.idle(6 * kSec);
}

}  // namespace

TEST_CASE("app_core: events before Boot are ignored and counted") {
  Sim s;
  s.send(ReedEdge{true});
  s.send(Tick{});
  CHECK(s.core.events_before_boot() == 2);
  CHECK(s.log.empty());
  CHECK(s.core.state() == DeviceState::Booting);
}

TEST_CASE("app_core: normal boot starts BLE side first, then Matter, and restores the level") {
  Sim s;
  Boot b = default_boot();
  b.restored_level = 8;
  s.boot(b);
  REQUIRE(s.log.size() >= 4);
  CHECK(s.core.state() == DeviceState::Idle);
  CHECK(s.log[0].c.type == CommandType::Led);
  CHECK(s.log[0].c.led.pattern == LedPattern::BootFlash);
  const Logged* batt = s.first(CommandType::SetBatteryLevel);
  const Logged* matter = s.first(CommandType::StartMatter);
  REQUIRE(batt != nullptr);
  REQUIRE(matter != nullptr);
  CHECK(batt < matter);  // BLE services before Matter (architecture appendix A.2 start order)
  CHECK(batt->c.battery_level.percent == Battery::percent_from_millivolts(3900));
  // M4: the restored level is reported back to Home.
  REQUIRE(s.last(CommandType::ReportHomeSetpoint) != nullptr);
  CHECK(s.last(CommandType::ReportHomeSetpoint)->c.home_setpoint.centi_degrees == 800);
  CHECK(s.last(CommandType::ReportHomeLocalTemperature)->c.home_local_temperature.centi_degrees == 800);
  CHECK(s.last(CommandType::ReportHomeMode)->c.home_mode.mode == kHomeModeHeat);
  CHECK(s.core.trust().state() == TrustState::ASSUMED);
  CHECK(s.core.persisted_level() == 8);
  CHECK(s.count(CommandType::AdvStart) == 0);  // IDLE: no advertising
  CHECK(s.count(CommandType::PersistLevel) == 0);
  CHECK(s.journal_count(JournalType::Boot) == 1);
  CHECK(s.core.journal().at(0).arg8 == static_cast<std::uint8_t>(ResetReason::PowerOn));
  // IDLE needs a timer for the next battery sample (once the boot mark is over).
  s.idle(2 * kSec);
  REQUIRE(s.last(CommandType::ArmTimer) != nullptr);
  const Logged* arm = s.last(CommandType::ArmTimer);
  CHECK(arm->t + arm->c.arm_timer.delay_ticks == 3600 * kSec);
  CHECK(s.core.next_deadline() == 3600 * kSec);
  // Without a stored level the default level 1 is reported to Home (owner, 2026-12-02).
  Sim n;
  n.boot();
  REQUIRE(n.last(CommandType::ReportHomeSetpoint) != nullptr);
  CHECK(n.last(CommandType::ReportHomeSetpoint)->c.home_setpoint.centi_degrees == 100);
  CHECK(n.count(CommandType::StartMatter) == 1);
  CHECK(n.core.trust().state() == TrustState::ASSUMED);
  CHECK(n.core.trust().level() == 1);
}

TEST_CASE("app_core: boot below 3.30 V enters LOW_BATTERY before anything radio-related (E5)") {
  Sim s;
  Boot b = default_boot();
  b.battery_mv = 3250;
  b.restored_level = 8;
  s.boot(b);
  REQUIRE(s.log.size() == 1);
  CHECK(s.log[0].c.type == CommandType::EnterLowBattery);
  CHECK(s.core.state() == DeviceState::LowBattery);
  CHECK(s.journal_count(JournalType::LowBatteryShutdown) == 1);
  // The device is off: nothing it is handed changes that.
  CommandQueue q;
  s.core.handle(Event::of(10 * kSec, ReedEdge{true}), q);
  s.core.handle(Event::of(11 * kSec, Tick{}), q);
  CHECK(q.size() == 0);
  // On USB the same voltage is not a reason to stay off (E2).
  Sim u;
  b.usb_present = true;
  u.boot(b);
  CHECK(u.core.state() == DeviceState::Idle);
  CHECK(u.count(CommandType::StartMatter) == 1);
}

TEST_CASE("app_core: a single bump does not wake advertising; two pulses within 10 s do (R8)") {
  Sim s;
  s.boot();
  s.pulse(5 * kSec);
  s.idle(20 * kSec);
  CHECK(s.count(CommandType::AdvStart) == 0);
  CHECK(s.core.state() == DeviceState::Idle);
  s.pulse(s.now + 1 * kSec);
  s.pulse(s.now + 3 * kSec);
  CHECK(s.core.state() == DeviceState::Active);
  REQUIRE(s.last(CommandType::AdvStart) != nullptr);
  CHECK(s.last(CommandType::AdvStart)->c.adv_start.interval_units == 32);
  CHECK(s.last(CommandType::ArmTick)->c.arm_tick.on);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_core scenario (a): full workout") {
  Sim s;
  s.boot();
  // Level 8 set in Home before the ride (architecture appendix A.2: Home must accept the level
  // before the first turn).
  const std::size_t boot_reports = s.count(CommandType::ReportHomeSetpoint);  // the default level 1, at boot
  s.at(5 * kSec, HomeSetpointWritten{800, LevelSource::Home});
  CHECK(s.count(CommandType::ReportHomeSetpoint) == boot_reports);  // exact value: no write-back
  REQUIRE(s.last(CommandType::ReportHomeLocalTemperature) != nullptr);
  CHECK(s.last(CommandType::ReportHomeLocalTemperature)->c.home_local_temperature.centi_degrees == 800);
  s.idle(30 * kSec);
  REQUIRE(s.count(CommandType::PersistLevel) == 1);  // 10 s after the change, from the IDLE timer
  CHECK(s.last(CommandType::PersistLevel)->t == 15 * kSec);
  CHECK(s.last(CommandType::PersistLevel)->c.persist_level.level == 8);
  CHECK(s.count(CommandType::AdvStart) == 0);

  // Two pulses: ACTIVE, fast advertising, 1 Hz ticks, a fresh battery sample.
  const std::size_t m0 = s.mark();
  s.pulse(60 * kSec);
  s.pulse(62 * kSec);
  CHECK(s.core.state() == DeviceState::Active);
  REQUIRE(s.first(CommandType::AdvStart, m0) != nullptr);
  CHECK(s.first(CommandType::AdvStart, m0)->c.adv_start.interval_units == 32);
  CHECK(s.first(CommandType::ArmTick, m0)->c.arm_tick.on);
  CHECK(s.count(CommandType::SampleBattery, m0) == 1);
  // After 30 s: slow advertising.
  s.idle(31 * kSec);
  REQUIRE(s.last(CommandType::AdvStart) != nullptr);
  CHECK(s.last(CommandType::AdvStart)->c.adv_start.interval_units == 1636);
  CHECK(s.last(CommandType::AdvStart)->t == 92 * kSec);

  // Watch connects and subscribes; 20 minutes at 80 rpm.
  s.connect(1);
  const std::uint64_t ride_start = s.now;
  s.pedal(80, 20 * 60);
  const std::uint64_t ride_end = s.now;
  const auto rpm = s.rpm_between(ride_start + 5 * kSec, ride_end);
  const auto watts = s.watts_between(ride_start + 5 * kSec, ride_end);
  CHECK(rpm.size() > 1190);
  CHECK(all_within(rpm, 79.0, 81.0));
  CHECK(watts.size() > 1190);
  CHECK(all_within(watts, 57, 61));  // table value for level 8 at 80 rpm: 59 W
  // Battery every 5 minutes while ACTIVE.
  CHECK(s.count(CommandType::SampleBattery, m0) >= 4);

  // Stop: unchanged counters, the receiver sees 0 rpm; then 10 minutes of silence.
  const std::size_t m1 = s.mark();
  s.idle(30 * kSec);
  const auto stopped = s.rpm_between(ride_end + 2 * kSec, s.now);
  CHECK(all_within(stopped, 0.0, 0.0));
  s.idle(10 * kMin);
  const Logged* drop = s.first(CommandType::DisconnectAll, m1);
  const Logged* stop = s.first(CommandType::AdvStop, m1);
  const Logged* untick = s.first(CommandType::ArmTick, m1);
  REQUIRE(drop != nullptr);
  REQUIRE(stop != nullptr);
  REQUIRE(untick != nullptr);
  CHECK_FALSE(untick->c.arm_tick.on);
  CHECK(drop->t >= s.last_pulse_ticks + 10 * kMin);  // at the first Tick after 10 minutes
  CHECK(drop->t <= s.last_pulse_ticks + 10 * kMin + kSec);
  CHECK(stop->t == drop->t);
  CHECK(untick->t == drop->t);
  CHECK(s.core.state() == DeviceState::Idle);
  CHECK(s.links.empty());
  // The coast at the stop was evaluated and journaled (tuning data, shadow mode). An abrupt stop
  // is no coast: refused, and the level byte carries the reason.
  CHECK(s.journal_count(JournalType::CoastEstimate) >= 1);
  bool refused = false;
  for (std::size_t i = 0; i < s.core.journal().size(); ++i) {
    const JournalRecord r = s.core.journal().at(i);
    if (r.type == static_cast<std::uint8_t>(JournalType::CoastEstimate) && coast_estimate_kind(r.arg16) == 0) {
      refused = true;
      CHECK(r.arg8 == 8);  // the level the rider had set
      CHECK(coast_estimate_level(r.arg16) != static_cast<std::uint8_t>(CoastReason::kOk));
    }
  }
  CHECK(refused);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
  CHECK(s.csc_packets > 1200);
  CHECK(s.q.overflows() == 0);
}

TEST_CASE("app_core scenario (b): a 12-minute pause in the middle") {
  Sim s;
  Boot b = default_boot();
  b.restored_level = 8;
  s.boot(b);
  start_ride(s);
  s.pedal(80, 10 * 60);
  const std::uint32_t revs_before = s.core.crank().total_revolutions();
  const std::size_t m = s.mark();
  s.idle(12 * kMin);
  CHECK(s.count(CommandType::DisconnectAll, m) == 1);
  CHECK(s.core.state() == DeviceState::Idle);
  // Back on the bike: advertising again, the Watch reconnects, counters continue (B3, B6).
  const std::size_t m2 = s.mark();
  s.pulse(s.now + kSec);
  s.pulse(s.now + 750 * kSec / 1000);
  REQUIRE(s.first(CommandType::AdvStart, m2) != nullptr);
  CHECK(s.first(CommandType::AdvStart, m2)->c.adv_start.interval_units == 32);
  s.connect(2);
  const std::uint64_t t = s.now;
  s.pedal(80, 5 * 60);
  CHECK(s.core.crank().total_revolutions() == revs_before + 2 + 400);
  CHECK(all_within(s.rpm_between(t + 5 * kSec, s.now), 79.0, 81.0));
  CHECK(all_within(s.watts_between(t + 5 * kSec, s.now), 57, 61));
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_core: a disconnect mid-ride restarts fast advertising, counters untouched (B3)") {
  Sim s;
  s.boot();
  start_ride(s);
  s.pedal(80, 60);
  const std::size_t m = s.mark();
  s.send(BleDisconnected{1});
  REQUIRE(s.first(CommandType::AdvStart, m) != nullptr);
  CHECK(s.first(CommandType::AdvStart, m)->c.adv_start.interval_units == 32);
  s.pedal(80, 10);
  s.connect(1);
  s.pedal(80, 60);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
  // Second Watch: at the connection limit advertising stops (B11), a CSC-only Watch is fine (B2).
  const std::size_t m2 = s.mark();
  s.connect(2, true, false);
  CHECK(s.count(CommandType::AdvStop, m2) == 1);
  s.send(BleSubscribed{2, BleCharacteristic::Battery, true});
  s.send(BleSubscribed{9, BleCharacteristic::Csc, true});  // unknown link: ignored
  s.send(BleDisconnected{9});                              // unknown link: ignored by the table
  s.pedal(80, 30);
  s.send(BleSubscribed{1, BleCharacteristic::Csc, false});
  s.send(BleSubscribed{1, BleCharacteristic::Cps, false});
  s.pedal(80, 30);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_core scenario (c): level change mid-ride, half step, own write-back does not loop") {
  Sim s;
  Boot b = default_boot();
  b.restored_level = 8;
  s.boot(b);
  start_ride(s);
  s.pedal(80, 120);
  const std::size_t m = s.mark();
  s.home(1200);
  const std::uint64_t t12 = s.now;
  s.pedal(80, 3);
  // P4: the new table from the next notification on.
  const auto w12 = s.watts_between(t12 + 1, s.now + 1);
  REQUIRE(!w12.empty());
  CHECK(w12.front() == power_watts(12, 80.0F));
  // Half step from the Home dial: 950 -> level 10, written back as 1000 (architecture appendix A.2).
  const std::size_t mh = s.mark();
  s.home(950);
  const std::uint64_t t10 = s.now;
  REQUIRE(s.last(CommandType::ReportHomeSetpoint, mh) != nullptr);
  CHECK(s.last(CommandType::ReportHomeSetpoint, mh)->c.home_setpoint.centi_degrees == 1000);
  CHECK(s.last(CommandType::ReportHomeLocalTemperature, mh)->c.home_local_temperature.centi_degrees == 1000);
  CHECK(s.core.trust().level() == 10);
  // Our own write-back comes back from Home with source Device: no command, no level change.
  const std::size_t me = s.mark();
  s.home(1000, LevelSource::Device);
  CHECK(s.mark() == me);
  s.pedal(80, 30);
  CHECK(all_within(s.watts_between(t10 + 1, s.now), power_watts(10, 80.0F), power_watts(10, 80.0F)));
  // One flash write, 10 s after the LAST change, with the final level (M5).
  CHECK(s.count(CommandType::PersistLevel, m) == 1);
  const Logged* p = s.last(CommandType::PersistLevel);
  REQUIRE(p != nullptr);
  CHECK(p->c.persist_level.level == 10);
  CHECK(p->t >= t10 + 10 * kSec);
  CHECK(p->t <= t10 + 11 * kSec);
  CHECK(s.journal_count(JournalType::LevelSet) == 2);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
  // Setting the stored level again before the write is due: nothing to write (wear, S9).
  const std::size_t m3 = s.mark();
  s.home(1100);
  s.pedal(80, 2);
  s.home(1000);
  s.pedal(80, 20);
  CHECK(s.count(CommandType::PersistLevel, m3) == 0);
}

TEST_CASE("app_core: SystemMode writes are refused, the level stays (M2)") {
  Sim s;
  Boot b = default_boot();
  b.restored_level = 8;
  s.boot(b);
  const std::size_t m = s.mark();
  s.send(HomeModeWritten{kHomeModeOff});
  REQUIRE(s.count(CommandType::ReportHomeMode, m) == 1);
  CHECK(s.last(CommandType::ReportHomeMode)->c.home_mode.mode == kHomeModeHeat);
  CHECK(s.core.trust().level() == 8);
  const std::size_t m2 = s.mark();
  s.send(HomeModeWritten{kHomeModeHeat});
  CHECK(s.mark() == m2);
}

TEST_CASE("app_core scenario (d): battery drains during the ride") {
  Sim s;
  Boot b = default_boot();
  b.restored_level = 8;
  s.boot(b);
  start_ride(s);
  s.pedal(80, 60);
  // 3.48 V: warning (Battery Service level, LED), everything else goes on.
  const std::size_t mw = s.mark();
  for (int i = 0; i < 5; ++i) {
    s.battery(3480);
    s.pedal(80, 10);
  }
  CHECK(s.core.battery().state() == BatteryState::WARNING);
  REQUIRE(s.first(CommandType::Led, mw) != nullptr);
  CHECK(s.first(CommandType::Led, mw)->c.led.pattern == LedPattern::BatteryWarning);
  CHECK(s.count(CommandType::SetBatteryLevel, mw) >= 1);
  CHECK(s.journal_count(JournalType::BatteryState) >= 1);
  // 3.38 V: flash writes forbidden; a level change is kept in RAM and the write deferred (E6).
  for (int i = 0; i < 5; ++i) {
    s.battery(3380);
    s.pedal(80, 10);
  }
  CHECK_FALSE(s.core.battery().flash_writes_allowed());
  const std::size_t ml = s.mark();
  s.home(1000);
  s.pedal(80, 60);
  CHECK(s.count(CommandType::PersistLevel, ml) == 0);
  CHECK(s.count(CommandType::JournalPersist, ml) == 0);
  CHECK(s.core.level_persist_pending());
  CHECK(s.journal_count(JournalType::FlashWriteDeferred) == 1);  // once, not every tick
  CHECK(all_within(s.watts_between(s.now - 50 * kSec, s.now), power_watts(10, 80.0F), power_watts(10, 80.0F)));
  // 3.28 V: shutdown sequence; cadence went on right up to it.
  const std::size_t ms = s.mark();
  std::uint64_t t_off = 0;
  for (int i = 0; i < 5 && !s.off; ++i) {
    s.battery(3280);
    t_off = s.now;
    s.pedal(80, 10);
  }
  CHECK(s.off);
  CHECK(s.core.state() == DeviceState::LowBattery);
  const Logged* drop = s.first(CommandType::DisconnectAll, ms);
  const Logged* stop = s.first(CommandType::AdvStop, ms);
  const Logged* low = s.first(CommandType::EnterLowBattery, ms);
  REQUIRE(drop != nullptr);
  REQUIRE(stop != nullptr);
  REQUIRE(low != nullptr);
  CHECK(drop < stop);
  CHECK(stop < low);
  CHECK(low->t == t_off);
  CHECK(s.journal_count(JournalType::LowBatteryShutdown) == 1);
  CHECK(s.last_csc_t != kNever);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
  // Nothing after EnterLowBattery.
  CHECK(&s.log.back() == low);
}

TEST_CASE("app_core: a deferred level write is retried once flash writes are allowed again") {
  Sim s;
  s.boot();
  for (int i = 0; i < 5; ++i) s.battery(3380);
  s.home(700);
  s.idle(30 * kSec);
  CHECK(s.count(CommandType::PersistLevel) == 0);
  CHECK(s.journal_count(JournalType::FlashWriteDeferred) == 1);
  // Nothing to wait for but the next battery sample: the timer is the battery schedule.
  CHECK(s.core.next_deadline() == 3600 * kSec);
  s.usb = true;
  s.charging = true;
  for (int i = 0; i < 3; ++i) s.battery(4100);
  REQUIRE(s.count(CommandType::PersistLevel) == 1);
  CHECK(s.last(CommandType::PersistLevel)->c.persist_level.level == 7);
  CHECK_FALSE(s.core.level_persist_pending());
  CHECK(s.core.persisted_level() == 7);
  CHECK(s.count(CommandType::Led) >= 2);  // warning on, then off once OK again
  CHECK(s.last(CommandType::Led)->c.led.pattern == LedPattern::Off);
}

TEST_CASE("app_core scenario (d'): battery shutdown while IDLE, from the hourly sample") {
  Sim s;
  s.boot();
  s.battery_mv = 3200;
  s.idle(5 * 3600 * kSec);
  CHECK(s.off);
  CHECK(s.core.state() == DeviceState::LowBattery);
  CHECK(s.count(CommandType::DisconnectAll) == 0);  // no links
  CHECK(s.count(CommandType::EnterLowBattery) == 1);
}

TEST_CASE("app_core scenario (e): Thread detaches and Matter changes state mid-ride") {
  Sim s;
  Boot b = default_boot();
  b.restored_level = 8;
  s.boot(b);
  s.send(MatterState{MatterPhase::Commissioned});
  s.send(ThreadState{ThreadLink::Attached});
  start_ride(s);
  s.pedal(80, 60);
  const std::uint64_t t = s.now;
  const std::size_t m = s.mark();
  s.send(ThreadState{ThreadLink::Detached});
  s.pedal(80, 60);
  s.send(MatterState{MatterPhase::Commissioning});
  s.pedal(80, 60);
  s.send(ThreadState{ThreadLink::Attached});
  s.send(MatterState{MatterPhase::Commissioned});
  s.pedal(80, 60);
  // M8: cadence and watts (last level) unaffected; no Home traffic caused by the link state.
  CHECK(s.home_commands(m) == 0);
  CHECK(all_within(s.watts_between(t, s.now), 57, 61));
  CHECK(all_within(s.rpm_between(t, s.now), 79.0, 81.0));
  CHECK(s.count(CommandType::NotifyCps, m) >= 179);  // three minutes, one per second
  CHECK(s.journal_count(JournalType::ThreadState) == 3);
  CHECK(s.journal_count(JournalType::MatterState) == 3);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_core scenario (f): Matter factory reset resets the level to the default 1 (7.3 M7, 5.3)") {
  // docs/firmware-architecture.md 7.3 M7: after removal from Home / 5 slow RESETs Matter is erased
  // and the level is the default 1, ASSUMED (owner, 2026-12-02; it was NO_LEVEL before); appendix A.3: the reset
  // does not touch the BLE address, the power table or the journal.
  Sim s;
  Boot b = default_boot();
  b.restored_level = 8;
  s.boot(b);
  start_ride(s);
  s.pedal(80, 60);
  CHECK(!s.watts_between(s.now - 10 * kSec, s.now).empty());
  const std::size_t journal_before = s.core.journal().size();
  const std::size_t m = s.mark();
  s.send(MatterState{MatterPhase::FactoryReset});
  CHECK(s.core.trust().state() == TrustState::ASSUMED);
  CHECK(s.core.trust().level() == 1);
  // The stored level is erased at once: the stack reboots right after a factory reset.
  REQUIRE(s.first(CommandType::PersistLevel, m) != nullptr);
  CHECK(s.first(CommandType::PersistLevel, m)->c.persist_level.level == 0);
  CHECK(s.first(CommandType::PersistLevel, m)->t == s.now);
  CHECK(s.core.persisted_level() == 0);
  CHECK(s.core.journal().size() > journal_before);  // journal kept
  const std::uint64_t t = s.now;
  s.pedal(80, 60);
  CHECK(all_within(s.watts_between(t + 1, s.now), power_watts(1, 80.0F) - 1, power_watts(1, 80.0F) + 1));  // level 1
  CHECK(all_within(s.rpm_between(t + 1, s.now), 79.0, 81.0));
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
  // Re-commissioned, a new level from Home brings the watts back.
  s.send(MatterState{MatterPhase::Commissioned});
  s.home(600);
  const std::uint64_t t2 = s.now;
  s.pedal(80, 10);
  CHECK(all_within(s.watts_between(t2 + 1, s.now), power_watts(6, 80.0F), power_watts(6, 80.0F)));
}

TEST_CASE("app_core scenario (g): 30 days idle, then a normal ride") {
  Sim s;
  s.boot();
  s.home(800);
  // A month with sparse events: only the hourly IDLE battery timer fires (no per-second loop).
  s.idle(30ULL * 24 * 3600 * kSec);
  CHECK(s.count(CommandType::SampleBattery) >= 719);
  CHECK(s.count(CommandType::NotifyCsc) == 0);
  CHECK(s.count(CommandType::PersistLevel) == 1);
  CHECK(s.core.state() == DeviceState::Idle);
  // Journal persistence stayed within budget; nothing overflowed.
  CHECK(s.core.journal().dropped() == 0);
  CHECK(s.q.overflows() == 0);
  const std::size_t m = s.mark();
  start_ride(s);
  const std::uint64_t t = s.now;
  s.pedal(80, 5 * 60);
  CHECK(all_within(s.rpm_between(t + 5 * kSec, s.now), 79.0, 81.0));
  CHECK(all_within(s.watts_between(t + 5 * kSec, s.now), 57, 61));
  CHECK(s.count(CommandType::AdvStart, m) >= 1);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
  CHECK(s.q.overflows() == 0);
}

TEST_CASE("app_core scenario (h): crash loop -> safe mode: cadence only") {
  Sim s;
  Boot b = default_boot();
  b.reset_reason = ResetReason::Watchdog;
  b.previous_uptime_s = 30;
  b.crash_uptimes[0] = 40;
  b.crash_uptimes[1] = 20;
  b.crash_uptimes[2] = 50;
  b.crash_uptimes[3] = 10;
  b.crash_count = 4;
  b.restored_level = 8;
  s.boot(b);
  CHECK(s.core.safe_mode());
  CHECK(s.count(CommandType::StartMatter) == 0);
  CHECK(s.home_commands() == 0);
  CHECK(s.journal_count(JournalType::SafeModeEntered) == 1);
  CHECK(s.journal_count(JournalType::WatchdogReset) == 1);
  const Logged* crash = s.last(CommandType::PersistCrashLoop);
  REQUIRE(crash != nullptr);
  CHECK(crash->c.persist_crash_loop.count == 5);
  CHECK(crash->c.persist_crash_loop.uptimes[4] == 30);
  // Home events are ignored; no CPS even with a stored level.
  s.home(1200);
  s.send(HomeModeWritten{kHomeModeOff});
  s.send(MatterState{MatterPhase::Commissioned});
  CHECK(s.home_commands() == 0);
  start_ride(s);
  const std::uint64_t t = s.now;
  s.pedal(80, 120);
  CHECK(s.count(CommandType::NotifyCps) == 0);
  CHECK(all_within(s.rpm_between(t + 5 * kSec, s.now), 79.0, 81.0));
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_core: RESET-button and clean resets never count towards the crash loop") {
  Sim s;
  Boot b = default_boot();
  b.reset_reason = ResetReason::Pin;  // 5 slow RESETs (Matter reset gesture) must not look like a crash
  b.previous_uptime_s = 2;
  b.crash_uptimes[0] = 40;
  b.crash_uptimes[1] = 20;
  b.crash_uptimes[2] = 50;
  b.crash_uptimes[3] = 10;
  b.crash_count = 4;
  s.boot(b);
  CHECK_FALSE(s.core.safe_mode());
  CHECK(s.count(CommandType::StartMatter) == 1);
  REQUIRE(s.last(CommandType::PersistCrashLoop) != nullptr);
  CHECK(s.last(CommandType::PersistCrashLoop)->c.persist_crash_loop.count == 0);
  // A fault reset counts, but four are not a loop yet.
  Sim f;
  b.reset_reason = ResetReason::Fault;
  b.crash_count = 3;
  f.boot(b);
  CHECK_FALSE(f.core.safe_mode());
  CHECK(f.last(CommandType::PersistCrashLoop)->c.persist_crash_loop.count == 4);
  CHECK(f.journal_count(JournalType::WatchdogReset) == 0);
}

TEST_CASE("app_core: crash history is not written while flash writes are forbidden, then retried") {
  Sim s;
  Boot b = default_boot();
  b.reset_reason = ResetReason::Fault;
  b.battery_mv = 3350;  // above shutdown, below the flash limit
  s.boot(b);
  CHECK(s.core.state() == DeviceState::Idle);
  CHECK(s.count(CommandType::PersistCrashLoop) == 0);
  CHECK(s.count(CommandType::JournalPersist) == 0);
  CHECK(s.journal_count(JournalType::FlashWriteDeferred) == 1);
  for (int i = 0; i < 3; ++i) s.battery(3700);
  CHECK(s.count(CommandType::PersistCrashLoop) == 1);
  CHECK(s.last(CommandType::PersistCrashLoop)->c.persist_crash_loop.count == 1);
}

TEST_CASE("app_core P1: no level ever set -> level 1, watts from the level-1 power table (owner, 2026-12-02)") {
  Sim s;
  s.boot();
  CHECK(s.core.trust().level() == 1);
  CHECK(s.core.trust().state() == TrustState::ASSUMED);
  start_ride(s);
  const std::uint64_t t = s.now;
  s.pedal(60, 60);
  CHECK(s.count(CommandType::NotifyCps) > 0);
  const auto w = s.watts_between(t + 5 * kSec, s.now);
  REQUIRE(!w.empty());
  CHECK(all_within(w, power_watts(1, 60.0F) - 1, power_watts(1, 60.0F) + 1));
  CHECK(s.count(CommandType::NotifyCsc) >= 55);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_core: CPS policies while watts are not allowed (X3 alternatives)") {
  AppConfig zero;
  zero.cps_policy = CpsPolicy::ZeroWatts;
  Sim z(zero);
  Boot zb = default_boot();
  zb.restored_level = 16;
  z.boot(zb);
  start_ride(z);
  z.pedal(140, 45);  // implausible watts for long: CONFLICT (P8), the only way to "power unknown" now
  REQUIRE(z.core.trust().state() == TrustState::CONFLICT);
  z.pedal(80, 10);
  const Logged* c = z.last(CommandType::NotifyCps);
  REQUIRE(c != nullptr);
  CHECK(c->c.cps.len == kCpsPowerOnlySize);
  CHECK(c->c.cps.bytes[0] == 0);
  CHECK(c->c.cps.bytes[1] == 0);
  CHECK(c->c.cps.bytes[2] == 0);
  CHECK(c->c.cps.bytes[3] == 0);

  AppConfig cad;
  cad.cps_policy = CpsPolicy::CadenceOnly;
  Sim k(cad);
  Boot kb = default_boot();
  kb.restored_level = 16;
  k.boot(kb);
  start_ride(k);
  k.pedal(140, 45);
  REQUIRE(k.core.trust().state() == TrustState::CONFLICT);
  k.pedal(80, 10);
  const Logged* p = k.last(CommandType::NotifyCps);
  const Logged* q = k.last(CommandType::NotifyCsc);
  REQUIRE(p != nullptr);
  REQUIRE(q != nullptr);
  CHECK(p->c.cps.len == kCpsMeasurementSize);
  CHECK(ref::decode_cps(p->c.cps.bytes).revs == ref::decode_csc(q->c.csc.bytes).revs);
  CHECK(ref::decode_cps(p->c.cps.bytes).time == ref::decode_csc(q->c.csc.bytes).time);
  CHECK(p->c.cps.bytes[2] == 0);
  CHECK(p->c.cps.bytes[3] == 0);
  CHECK_MESSAGE(k.cadence_never_blocked(), k.diag());
}

TEST_CASE("app_core: the product build (no Matter) never sends Home commands, but sends power") {
  Sim s;
  Boot b = default_boot();
  b.matter_enabled = false;
  b.restored_level = 8;
  s.boot(b);
  CHECK_FALSE(s.core.matter_enabled());
  s.home(1000);  // Home events are not the product's: ignored, the level stays 8
  s.send(HomeModeWritten{kHomeModeOff});
  CHECK(s.core.trust().level() == 8);
  start_ride(s);
  const std::uint64_t t = s.now;
  s.pedal(80, 60);
  CHECK(s.home_commands() == 0);
  CHECK(all_within(s.watts_between(t + 1, s.now), 57, 61));  // a trusted level is all power needs
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_core: Matter init failure falls back to ble_only behaviour (M12)") {
  Sim s;
  Boot b = default_boot();
  b.restored_level = 8;
  s.boot(b);
  s.send(MatterState{MatterPhase::InitFailed});
  CHECK_FALSE(s.core.home_available());
  const std::size_t m = s.mark();
  s.home(1000);
  start_ride(s);
  s.pedal(80, 30);
  CHECK(s.home_commands(m) == 0);
  CHECK(s.core.trust().level() == 8);  // the Home write was ignored
  CHECK(s.count(CommandType::NotifyCps, m) >= 29);  // power does not depend on Matter
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_core: command-queue overflow is counted and the next Tick still emits CSC first") {
  Sim s(AppConfig{}, 1);
  Boot b = default_boot();
  b.restored_level = 8;
  s.boot(b);  // many boot commands, one slot
  CHECK(s.q.overflows() > 0);
  start_ride(s);
  const std::uint32_t before = s.q.overflows();
  s.pedal(80, 60);
  CHECK(s.q.overflows() > before);  // CPS etc. did not fit
  CHECK(s.ticks_needing_csc >= 59);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_core: uptime near 2^40 ticks") {
  Sim s;
  const std::uint64_t t0 = (1ULL << 40) - 5 * kMin;
  Boot b = default_boot();
  b.restored_level = 8;
  s.boot(b, t0);
  start_ride(s);
  const std::uint64_t t = s.now;
  s.pedal(80, 10 * 60);
  CHECK(s.now > (1ULL << 40));
  CHECK(all_within(s.rpm_between(t + 5 * kSec, s.now), 79.0, 81.0));
  CHECK(all_within(s.watts_between(t + 5 * kSec, s.now), 57, 61));
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_core: pulses per revolution from the Boot config (R11)") {
  Sim s;
  Boot b = default_boot();
  b.pulses_per_rev = 4;
  b.restored_level = 8;
  s.boot(b);
  start_ride(s);
  const std::uint64_t t = s.now;
  s.pedal(80, 60);
  CHECK(all_within(s.rpm_between(t + 5 * kSec, s.now), 79.0, 81.0));
  CHECK(all_within(s.watts_between(t + 5 * kSec, s.now), 57, 61));
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_core: every coast result is journaled; agreeing coasts verify the level") {
  Sim s;
  Boot b = default_boot();
  b.pulses_per_rev = 4;
  b.restored_level = 6;
  s.boot(b);
  start_ride(s);
  pedal_then_coast(s, 6, 80);
  pedal_then_coast(s, 6, 80);
  CHECK(s.journal_count(JournalType::CoastEstimate) >= 2);
  bool saw_estimate = false;
  for (std::size_t i = 0; i < s.core.journal().size(); ++i) {
    const JournalRecord r = s.core.journal().at(i);
    if (r.type != static_cast<std::uint8_t>(JournalType::CoastEstimate)) continue;
    if (coast_estimate_kind(r.arg16) == static_cast<std::uint8_t>(xbike::CoastKind::kEstimate)) {
      saw_estimate = true;
      CHECK(r.arg8 == 6);
      CHECK(coast_estimate_level(r.arg16) >= 5);
      CHECK(coast_estimate_level(r.arg16) <= 7);
    }
  }
  CHECK(saw_estimate);
  CHECK(s.core.trust().state() == TrustState::VERIFIED);
  CHECK(s.journal_count(JournalType::TrustStateChanged) >= 1);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_core: disagreeing coasts stay in shadow mode; watts keep going") {
  Sim s;
  Boot b = default_boot();
  b.pulses_per_rev = 4;
  b.restored_level = 2;
  s.boot(b);
  start_ride(s);
  pedal_then_coast(s, 11, 80);
  pedal_then_coast(s, 11, 80);
  pedal_then_coast(s, 16, 80);
  CHECK(s.core.trust().disagreements() >= 2);
  CHECK(s.core.trust().would_conflict());
  CHECK(s.core.trust().state() == TrustState::ASSUMED);
  const std::uint64_t t = s.now;
  s.pedal(80, 10);
  CHECK(!s.watts_between(t + 1, s.now).empty());
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_core: a heavy-only coast at 1 pulse/rev is passed to level trust") {
  Sim s;
  Boot b = default_boot();
  b.restored_level = 16;
  s.boot(b);
  start_ride(s);
  for (int i = 0; i < 3; ++i) pedal_then_coast(s, 16, 90);
  bool heavy = false;
  bool none_with_reason = false;
  for (std::size_t i = 0; i < s.core.journal().size(); ++i) {
    const JournalRecord r = s.core.journal().at(i);
    if (r.type != static_cast<std::uint8_t>(JournalType::CoastEstimate)) continue;
    const std::uint8_t kind = coast_estimate_kind(r.arg16);
    heavy = heavy || kind == static_cast<std::uint8_t>(xbike::CoastKind::kHeavyOnly);
    none_with_reason = none_with_reason || (kind == 0 && coast_estimate_level(r.arg16) != 0);
  }
  CHECK(heavy);
  CHECK_FALSE(none_with_reason);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_core: implausible watts for long -> CONFLICT, CPS stops, cadence goes on (P8, P3)") {
  Sim s;
  Boot b = default_boot();
  b.restored_level = 16;
  s.boot(b);
  start_ride(s);
  const float watts = power_watts_f(16, 140.0F);
  MESSAGE("level 16 at the 130 rpm clamp: " << watts << " W");
  REQUIRE(watts > 500.0F);  // above the plausibility cap (plan 9)
  s.pedal(140, 45);
  CHECK(s.core.trust().state() == TrustState::CONFLICT);
  CHECK(s.journal_count(JournalType::PowerClampHigh) == 1);
  CHECK(s.journal_count(JournalType::TrustStateChanged) == 1);
  const std::uint64_t t = s.now;
  s.pedal(140, 10);
  CHECK(s.watts_between(t + 1, s.now).empty());
  s.pedal(80, 10);  // back under the clamp; a new level from Home leaves CONFLICT
  s.home(800);
  const std::uint64_t t2 = s.now;
  s.pedal(80, 10);
  CHECK(!s.watts_between(t2 + 1, s.now).empty());
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_core: the journal is restored at boot and persisted within budget") {
  Journal old;
  old.append(JournalType::LevelSet, 5, 0, 100 * kSec);
  old.append(JournalType::ThreadState, 1, 0, 200 * kSec);
  std::uint8_t bytes[kJournalHeaderSize + 2 * kJournalRecordSize];
  const std::size_t n = old.serialize(bytes, sizeof bytes);
  Boot b = default_boot();
  b.journal_bytes = bytes;
  b.journal_len = n;
  b.journal_suppressed = 7;
  Sim s;
  s.boot(b);
  CHECK(s.core.journal().size() == 4);
  CHECK(s.core.journal().at(0).type == static_cast<std::uint8_t>(JournalType::LevelSet));
  CHECK(s.core.journal().at(2).type == static_cast<std::uint8_t>(JournalType::Boot));
  // The restored counter is written out as a record when the first window opens, then reset.
  CHECK(s.core.journal().at(3).type == static_cast<std::uint8_t>(JournalType::JournalSuppressed));
  CHECK(s.core.journal().at(3).arg16 == 7);
  CHECK(s.core.journal_budget().suppressed() == 0);
  const Logged* jp = s.first(CommandType::JournalPersist);
  REQUIRE(jp != nullptr);
  CHECK(jp->c.journal_persist.record.type == static_cast<std::uint8_t>(JournalType::Boot));
  // Many records in a day: at most 50 persisted (S9), all kept in RAM.
  for (int i = 0; i < 60; ++i) s.send(ThreadState{i % 2 == 0 ? ThreadLink::Detached : ThreadLink::Attached});
  CHECK(s.count(CommandType::JournalPersist) == JournalBudget::kMaxPerWindow);
  CHECK(s.core.journal_budget().suppressed() > 0);
}

TEST_CASE("app_core: missed ticks - a pulse long after the timeout ends the old ride first") {
  Sim s;
  s.boot();
  start_ride(s);
  s.pedal(80, 10);
  s.tick_armed = false;  // the adapter lost its timer: no poll at the 10-minute mark
  const std::size_t m = s.mark();
  s.pulse(s.now + 11 * kMin);
  CHECK(s.core.state() == DeviceState::Idle);
  REQUIRE(s.first(CommandType::DisconnectAll, m) != nullptr);
  CHECK(s.first(CommandType::ArmTick, m)->c.arm_tick.on == false);
  // That pulse is the first of the next start attempt.
  s.pulse(s.now + 2 * kSec);
  CHECK(s.core.state() == DeviceState::Active);
  CHECK(s.core.accepted_pulses() == s.pulses_sent);
}

TEST_CASE("app_core: boot edge cases") {
  // pulses_per_rev 0 is 1; charging alone counts as external power; a second Boot is ignored.
  Sim s;
  Boot b = default_boot();
  b.pulses_per_rev = 0;
  b.battery_mv = 3200;
  b.charging = true;
  b.restored_level = 40;  // invalid stored level: none
  s.boot(b);
  CHECK(s.core.state() == DeviceState::Idle);
  CHECK(s.core.trust().state() == TrustState::ASSUMED);  // invalid stored level: the default, 1
  CHECK(s.core.trust().level() == 1);
  CHECK(s.core.persisted_level() == 0);
  const std::size_t m = s.mark();
  s.send(default_boot());
  CHECK(s.mark() == m);
  start_ride(s);
  s.pedal(80, 10);
  CHECK(s.core.crank().total_revolutions() == s.pulses_sent);
  CHECK(s.cadence_never_blocked());

  // A crash in safe mode with a full history stays in safe mode and rewrites the history.
  Sim c;
  Boot f = default_boot();
  f.reset_reason = ResetReason::Fault;
  f.previous_uptime_s = 25;
  for (std::uint32_t i = 0; i < CrashLoop::kResets; ++i) f.crash_uptimes[i] = 10 + i;
  f.crash_count = 9;  // more than kept: clamped
  c.boot(f);
  CHECK(c.core.safe_mode());
  CHECK(c.core.crash_loop().count() == CrashLoop::kResets);
  REQUIRE(c.last(CommandType::PersistCrashLoop) != nullptr);
  CHECK(c.last(CommandType::PersistCrashLoop)->c.persist_crash_loop.uptimes[4] == 25);
  // Same history again after a clean boot with an empty history: nothing to write.
  Sim k;
  Boot clean = default_boot();
  clean.reset_reason = ResetReason::Software;
  k.boot(clean);
  CHECK(k.count(CommandType::PersistCrashLoop) == 0);
}

TEST_CASE("app_core: BLE link table limits") {
  Sim s;
  s.boot();
  start_ride(s);  // link 1
  const std::size_t m = s.mark();
  s.send(BleConnected{1});  // duplicate: ignored
  CHECK(s.mark() == m);
  for (std::uint16_t c = 2; c <= AppCore::kMaxLinks + 1; ++c) s.send(BleConnected{c});
  s.pedal(80, 5);
  CHECK(s.cadence_never_blocked());
}

TEST_CASE("app_core: rewriting the current level from Home changes nothing but the journal") {
  Sim s;
  Boot b = default_boot();
  b.restored_level = 8;
  s.boot(b);
  const std::size_t m = s.mark();
  s.home(800);
  s.idle(20 * kSec);
  CHECK(s.count(CommandType::ReportHomeLocalTemperature, m) == 0);
  CHECK(s.count(CommandType::PersistLevel, m) == 0);
  CHECK(s.journal_count(JournalType::LevelSet) == 1);
}

TEST_CASE("app_core: on USB without charging the battery thresholds do not apply (E2)") {
  Sim s;
  s.boot();
  s.usb = true;
  for (int i = 0; i < 5; ++i) s.battery(3250);
  CHECK_FALSE(s.off);
  CHECK(s.core.state() == DeviceState::Idle);
  CHECK(s.core.battery().is_charging());
}

TEST_CASE("app_core: CommandQueue capacity and overflow counter") {
  CommandQueue big(1000);
  CHECK(big.capacity() == CommandQueue::kMaxCapacity);
  CommandQueue q(2);
  CHECK(q.push(Command::of(AdvStop{})));
  CHECK(q.push(Command::of(DisconnectAll{})));
  CHECK_FALSE(q.push(Command::of(EnterLowBattery{})));
  CHECK(q.size() == 2);
  CHECK(q.overflows() == 1);
  CHECK(q[1].type == CommandType::DisconnectAll);
  q.clear();
  CHECK(q.size() == 0);
  CHECK(q.overflows() == 1);
}

TEST_CASE("app_core: stored settings problems are journaled once, with the flags") {
  Sim s;
  Boot b = default_boot();
  b.store_flags = 0x05;  // corrupt | mount failed
  s.boot(b);
  REQUIRE(s.journal_count(JournalType::SettingsProblem) == 1);
  std::size_t i = 0;
  while (s.core.journal().at(i).type != static_cast<std::uint8_t>(JournalType::SettingsProblem)) ++i;
  CHECK(s.core.journal().at(i).arg8 == 0x05);
  bool persisted = false;
  for (const Logged& l : s.log) {
    if (l.c.type == CommandType::JournalPersist &&
        l.c.journal_persist.record.type == static_cast<std::uint8_t>(JournalType::SettingsProblem)) {
      persisted = true;
    }
  }
  CHECK(persisted);
}

TEST_CASE("app_core: clean settings add no journal record") {
  Sim s;
  s.boot();
  CHECK(s.journal_count(JournalType::SettingsProblem) == 0);
  CHECK(s.journal_count(JournalType::CrashPc) == 0);
}

TEST_CASE("app_core: a valid crash fingerprint becomes three journal records") {
  Sim s;
  Boot b = default_boot();
  b.reset_reason = ResetReason::Fault;
  b.fault_valid = true;
  b.fault_pc = 0xFFFFFFFFu;
  b.fault_lr = 0;
  b.fault_reason = 4;
  s.boot(b);
  CHECK(s.journal_count(JournalType::CrashPc) == 1);
  CHECK(s.journal_count(JournalType::CrashLr) == 1);
  CHECK(s.journal_count(JournalType::CrashFaultHigh) == 1);
  JournalArgs a[3] = {};
  std::size_t k = 0;
  for (std::size_t i = 0; i < s.core.journal().size() && k < 3; ++i) {
    const JournalRecord r = s.core.journal().at(i);
    if (r.type >= static_cast<std::uint8_t>(JournalType::CrashPc) &&
        r.type <= static_cast<std::uint8_t>(JournalType::CrashFaultHigh)) {
      CHECK(r.type == static_cast<std::uint8_t>(JournalType::CrashPc) + k);
      a[k++] = JournalArgs{r.arg8, r.arg16};
    }
  }
  REQUIRE(k == 3);
  const CrashFingerprint f = unpack_crash_fingerprint(a);
  CHECK(f.pc == 0xFFFFFFFFu);
  CHECK(f.lr == 0);
  CHECK(f.reason == 4);
  // The crash-loop logic is unchanged by the fingerprint.
  CHECK(s.last(CommandType::PersistCrashLoop)->c.persist_crash_loop.count == 1);
  CHECK_FALSE(s.core.safe_mode());
}

TEST_CASE("app_core: no fingerprint records when the fingerprint is not valid") {
  Sim s;
  Boot b = default_boot();
  b.reset_reason = ResetReason::Fault;
  b.fault_pc = 0x1234;  // ignored without fault_valid
  s.boot(b);
  CHECK(s.journal_count(JournalType::CrashPc) == 0);
}

TEST_CASE("app_core: the records suppressed by the daily budget are written when the next window starts") {
  Sim s;
  s.boot();
  const std::uint64_t day = 86400ull * kSec;
  for (int i = 0; i < 60; ++i) s.send(ThreadState{i % 2 == 0 ? ThreadLink::Detached : ThreadLink::Attached});
  CHECK(s.count(CommandType::JournalPersist) == JournalBudget::kMaxPerWindow);
  CHECK(s.journal_count(JournalType::JournalSuppressed) == 0);
  const std::size_t persisted_before = s.count(CommandType::JournalPersist);
  const std::size_t suppressed = s.core.journal_budget().suppressed();
  REQUIRE(suppressed > 0);
  s.now += day;
  s.send(ThreadState{ThreadLink::Detached});
  REQUIRE(s.journal_count(JournalType::JournalSuppressed) == 1);
  // The summary record and the record that opened the window are both persisted: two writes.
  CHECK(s.count(CommandType::JournalPersist) == persisted_before + 2);
  std::size_t i = 0;
  while (s.core.journal().at(i).type != static_cast<std::uint8_t>(JournalType::JournalSuppressed)) ++i;
  CHECK(s.core.journal().at(i).arg16 == suppressed);
  CHECK(s.core.journal_budget().suppressed() == 0);
}

TEST_CASE("app_core: a restored suppressed counter is reported in the first window") {
  Sim s;
  Boot b = default_boot();
  b.journal_suppressed = 70000;  // saturates at 65535 in the record
  s.boot(b);
  REQUIRE(s.journal_count(JournalType::JournalSuppressed) == 1);
  std::size_t i = 0;
  while (s.core.journal().at(i).type != static_cast<std::uint8_t>(JournalType::JournalSuppressed)) ++i;
  CHECK(s.core.journal().at(i).arg16 == 0xFFFF);
}

// Mutation campaign: a MatterState record holds the phase in arg8 and nothing in arg16.
TEST_CASE("app_core: a MatterState journal record is the phase, arg16 zero") {
  Sim s;
  s.boot(default_boot());
  s.send(MatterState{MatterPhase::Commissioning});
  const Journal& j = s.core.journal();
  REQUIRE(j.size() > 0);
  const JournalRecord r = j.at(j.size() - 1);
  CHECK(r.type == static_cast<std::uint8_t>(JournalType::MatterState));
  CHECK(r.arg8 == static_cast<std::uint8_t>(MatterPhase::Commissioning));
  CHECK(r.arg16 == 0);
}
