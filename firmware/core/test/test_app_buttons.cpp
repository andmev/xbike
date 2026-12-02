// AppCore with the buttons and the display (tasks/todo.md FW3.4, docs/firmware-architecture.md
// 3.4.1, 5.3, 5.4, 8.2 item 4). Every scenario also checks Sim::cadence_never_blocked(), which
// includes "no frame while the display is told Off" and "at most one frame per event".
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "scenario.h"
#include "third_party/doctest.h"
#include "xbike/power_model.h"
#include "xbike/screen_render.h"

using namespace scn;

namespace {

bool all_within(const std::vector<int>& v, int lo, int hi) {
  return !v.empty() && std::all_of(v.begin(), v.end(), [&](int x) { return x >= lo && x <= hi; });
}
bool all_within(const std::vector<double>& v, double lo, double hi) {
  return !v.empty() && std::all_of(v.begin(), v.end(), [&](double x) { return x >= lo && x <= hi; });
}

// Pedalling starts (two pulses make ACTIVE), the Watch connects and subscribes.
void start_riding(Sim& s, double rpm = 80, std::uint16_t conn = 1) {
  s.start_pedalling(rpm);
  s.idle(2 * kSec);
  REQUIRE(s.core.state() == DeviceState::Active);
  s.connect(conn);
}

std::size_t level_sets(const Sim& s, LevelSetOrigin origin) {
  std::size_t n = 0;
  for (std::size_t i = 0; i < s.core.journal().size(); ++i) {
    const JournalRecord r = s.core.journal().at(i);
    n += r.type == static_cast<std::uint8_t>(JournalType::LevelSet) && r.arg16 == static_cast<std::uint16_t>(origin);
  }
  return n;
}

// The watts of the first CPS notification at or after t.
int first_watts_from(const Sim& s, std::uint64_t t) {
  for (const CpsSample& c : s.rx_watts) {
    if (c.t >= t) return c.watts;
  }
  return -1;
}

bool frame_is(const Sim& s, const UiView& view) {
  Framebuffer fb{};
  render(view, fb);
  return fb == s.last_frame;
}

}  // namespace

TEST_CASE("app_buttons: level changed by buttons mid-ride, power follows from the next notification") {
  Sim s;
  s.boot(product_boot(8));
  start_riding(s);
  s.idle(8 * kSec);
  CHECK(s.core.ui_view().screen == UiScreen::LevelPrompt);
  CHECK(all_within(s.watts_between(s.now - 4 * kSec, s.now), 57, 61));  // level 8 at 80 rpm: 59 W
  // The first press only confirms the prompt (the level stays 8); the next four step to 12.
  s.press(ButtonId::Up);
  CHECK(s.core.trust().level() == 8);
  CHECK(s.core.ui_view().screen == UiScreen::Ride);
  for (int i = 0; i < 4; ++i) s.press(ButtonId::Up);
  CHECK(s.core.trust().level() == 12);
  CHECK(s.core.ui_view().level == 12);
  const std::uint64_t t12 = s.now;
  s.idle(30 * kSec);
  const int first = first_watts_from(s, t12);
  CHECK(first >= 102);  // level 12 at 80 rpm: 104 W
  CHECK(first <= 106);
  CHECK(all_within(s.watts_between(t12, s.now), 102, 106));
  // Level memory unchanged: one write, 10 s after the last change; one journal record for the
  // settled button change, one for the confirmation.
  REQUIRE(s.count(CommandType::PersistLevel) == 1);
  const Logged* p = s.last(CommandType::PersistLevel);
  CHECK(p->c.persist_level.level == 12);
  CHECK(p->t >= t12 + 10 * kSec - kSec);
  CHECK(p->t <= t12 + 11 * kSec);
  CHECK(level_sets(s, LevelSetOrigin::Button) == 1);
  CHECK(level_sets(s, LevelSetOrigin::Confirm) == 1);
  CHECK(s.home_commands() == 0);
  CHECK(s.frames > 0);
  CHECK(s.display == UiBrightness::Dim);  // 30 s after the last press, still riding
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_buttons: ride start with a stored level: power from the first second, LEVEL? is the frame") {
  Sim s;
  s.boot(product_boot(8));
  s.idle(2 * kSec);  // the boot mark: its frames, then dark
  CHECK(s.display == UiBrightness::Off);
  CHECK(s.frames == kBootSteps);
  s.start_pedalling(80);
  s.idle(1600 * kMs);
  REQUIRE(s.core.state() == DeviceState::Active);
  s.connect(1);
  const std::uint64_t t = s.now;
  s.idle(3 * kSec);
  // Power from the first notification with the remembered level (ASSUMED).
  CHECK(s.core.trust().state() == TrustState::ASSUMED);
  CHECK(first_watts_from(s, t) > 0);
  CHECK(first_watts_from(s, t) == s.watts_between(t, t + kSec + 1).front());  // within a second
  CHECK(s.watts_between(t, s.now).size() >= 2);
  // The prompt is what the display shows: the core's view, and the last frame it was sent.
  const UiView& v = s.core.ui_view();
  CHECK(v.screen == UiScreen::LevelPrompt);
  CHECK(v.level == 8);
  CHECK(v.brightness == UiBrightness::Dim);  // woken by pedalling, not by a press
  CHECK(s.display == UiBrightness::Dim);
  REQUIRE(s.frames > 0);
  CHECK(frame_is(s, v));
  // 15 s later the prompt lapses to the ride screen, with cadence and power on it.
  s.idle(15 * kSec);
  CHECK(s.core.ui_view().screen == UiScreen::Ride);
  CHECK(s.core.ui_view().cadence_rpm == 80);
  CHECK(s.core.ui_view().power_valid);
  CHECK(s.core.ui_view().power_w >= 57);
  CHECK(s.core.ui_view().power_w <= 61);
  CHECK(frame_is(s, s.core.ui_view()));
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_buttons: first boot with no level: level 1 ASSUMED, watts from the first pulse (owner, 2026-12-02)") {
  Sim s;
  s.boot(product_boot(0));
  CHECK(s.core.trust().level() == 1);
  CHECK(s.core.trust().state() == TrustState::ASSUMED);
  start_riding(s);
  const std::uint64_t t0 = s.now;
  s.idle(10 * kSec);
  CHECK(s.count(CommandType::NotifyCps) > 0);
  CHECK(all_within(s.watts_between(t0 + 3 * kSec, s.now), power_watts(1, 80.0F) - 1, power_watts(1, 80.0F) + 1));
  CHECK(s.core.ui_view().level == 1);
  CHECK(s.core.ui_view().screen == UiScreen::LevelPrompt);  // still a reminder to set the level
  CHECK(s.core.ui_view().power_valid);
  s.press(ButtonId::Down);  // the prompt: a press confirms level 1
  CHECK(s.core.trust().level() == 1);
  CHECK(s.core.trust().state() == TrustState::ASSUMED);
  const std::uint64_t t = s.now;
  s.idle(5 * kSec);
  CHECK(all_within(s.watts_between(t, s.now), power_watts(1, 80.0F) - 1, power_watts(1, 80.0F) + 1));
  s.press(ButtonId::Up);
  CHECK(s.core.trust().level() == 2);  // the first "+" from the default gives 2
  CHECK(s.core.trust().level() == 2);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_buttons: a press while the display is off only wakes it") {
  Sim s;
  s.boot(product_boot(8));
  s.idle(2 * kSec);  // after the boot mark
  const std::size_t m = s.mark();
  s.press(ButtonId::Up);
  CHECK(s.core.trust().level() == 8);
  REQUIRE(s.first(CommandType::DisplayPower, m) != nullptr);
  CHECK(s.first(CommandType::DisplayPower, m)->c.display_power.level == UiBrightness::Full);
  const Logged* power = s.first(CommandType::DisplayPower, m);
  const Logged* frame = s.first(CommandType::DisplayFrame, m);
  REQUIRE(frame != nullptr);
  CHECK(power < frame);  // the panel is switched on, then given the picture
  CHECK(s.core.ui_view().screen == UiScreen::Ride);
  CHECK(frame_is(s, s.core.ui_view()));
  CHECK(s.core.state() == DeviceState::Idle);  // U27: Bluetooth stays off
  CHECK(s.count(CommandType::AdvStart) == 0);
  // Now on: a press steps.
  s.press(ButtonId::Up);
  CHECK(s.core.trust().level() == 9);
  // Full 30 s after the last press, then dim, then off 60 s after it; no frame while off.
  const std::uint64_t t = s.now;
  s.idle(31 * kSec);
  CHECK(s.display == UiBrightness::Dim);
  s.idle(30 * kSec);
  CHECK(s.display == UiBrightness::Off);
  CHECK(s.core.ui_view().screen == UiScreen::Off);
  const std::uint32_t frames = s.frames;
  s.idle(3600 * kSec);
  CHECK(s.frames == frames);
  CHECK(t > 0);
  CHECK(s.count(CommandType::PersistLevel) == 1);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_buttons: the buttons' and the display's deadlines arm the timer, nothing polls") {
  Sim s;
  s.boot(product_boot(8));
  s.idle(2 * kSec);  // after the boot mark
  // IDLE, display off: only the hourly battery sample is armed.
  REQUIRE(s.last(CommandType::ArmTimer) != nullptr);
  const Logged* hourly = s.last(CommandType::ArmTimer);
  CHECK(hourly->t + hourly->c.arm_timer.delay_ticks == 3600 * kSec);
  // A press arms the debounce / chord deadlines, then the dim deadline 30 s after the press.
  s.press(ButtonId::Up);
  REQUIRE(s.last(CommandType::ArmTimer) != nullptr);
  const Logged* arm = s.last(CommandType::ArmTimer);
  CHECK(arm->t + arm->c.arm_timer.delay_ticks <= s.now + 30 * kSec);
  // Five idle minutes with the display on, then off, cost a handful of wake-ups.
  const std::uint32_t wakes = s.deadline_ticks;
  s.idle(5 * kMin);
  CHECK(s.deadline_ticks - wakes <= 4);
  CHECK(s.display == UiBrightness::Off);
  CHECK(s.core.next_deadline() == 3600 * kSec);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_buttons: CHECK LEVEL after the cap trips; one press confirms and power resumes (P8, P12)") {
  Sim s;
  s.boot(product_boot(16));
  REQUIRE(power_watts_f(16, 130.0F) > 500.0F);
  start_riding(s, 130);
  s.press(ButtonId::Up);  // closes LEVEL? (confirms 16)
  s.idle(40 * kSec);
  CHECK(s.core.trust().state() == TrustState::CONFLICT);
  CHECK(s.core.ui_view().screen == UiScreen::CheckLevel);
  CHECK_FALSE(s.core.ui_view().power_valid);
  const std::uint64_t t = s.now;
  s.idle(5 * kSec);
  CHECK(s.watts_between(t, s.now).empty());
  CHECK(frame_is(s, s.core.ui_view()));
  // One press: the same level, confirmed; power resumes from the next notification.
  s.press(ButtonId::Down);
  CHECK(s.core.trust().level() == 16);
  CHECK(s.core.trust().state() == TrustState::ASSUMED);
  CHECK(s.core.ui_view().screen == UiScreen::Ride);
  const std::uint64_t t2 = s.now;
  s.idle(5 * kSec);
  CHECK(all_within(s.watts_between(t2, s.now), 500, 600));
  CHECK(level_sets(s, LevelSetOrigin::Confirm) == 2);
  CHECK(s.count(CommandType::PersistLevel) == 0);  // nothing changed
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_buttons: both buttons 10 s: INFO, countdown, DisplayPower{Off}, then EnterBootloader") {
  Sim s;
  s.boot(product_boot(8));
  start_riding(s);
  s.idle(20 * kSec);  // LEVEL? lapsed (a covered prompt would come back after INFO)
  const std::uint8_t level = s.core.trust().level();
  // Both held 4 s: INFO with the firmware version and the address tail; released: INFO stays.
  s.press_both(4);
  CHECK(s.core.ui_view().screen == UiScreen::Info);
  CHECK(std::strcmp(s.core.ui_view().fw_version.data(), "1.2.3") == 0);
  CHECK(s.core.ui_view().address_tail == 0xBEEF);
  CHECK(frame_is(s, s.core.ui_view()));
  CHECK(s.core.trust().level() == level);
  CHECK_FALSE(s.bootloader);
  s.idle(11 * kSec);
  CHECK(s.core.ui_view().screen == UiScreen::Ride);  // INFO closes after 10 s (U32)
  // Held 10 s: the countdown, then the display goes off and the device restarts.
  const std::size_t m = s.mark();
  s.bounce(ButtonId::Up, true);
  s.idle(30 * kMs);
  s.bounce(ButtonId::Down, true);
  s.idle(7 * kSec);
  CHECK(s.core.ui_view().screen == UiScreen::Info);
  CHECK(s.core.ui_view().bootloader_countdown_s >= 3);  // about 3 s left, rounded up
  CHECK(s.core.ui_view().bootloader_countdown_s <= 4);
  s.idle(4 * kSec);
  REQUIRE(s.bootloader);
  const Logged* off = s.last(CommandType::DisplayPower, m);
  const Logged* boot = s.first(CommandType::EnterBootloader, m);
  REQUIRE(off != nullptr);
  REQUIRE(boot != nullptr);
  CHECK(off->c.display_power.level == UiBrightness::Off);
  CHECK(off < boot);
  CHECK(&s.log.back() == boot);  // the last command of all
  CHECK(s.journal_count(JournalType::BootloaderRequested) == 1);
  CHECK(s.core.trust().level() == level);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_buttons: both buttons held at boot never start the bootloader (U15, U16)") {
  Sim s;
  Boot b = product_boot(8);
  b.up_held = true;
  b.down_held = true;
  s.boot(b);
  s.idle(30 * kSec);
  CHECK_FALSE(s.bootloader);
  CHECK(s.count(CommandType::EnterBootloader) == 0);
  CHECK(s.display == UiBrightness::Off);  // a held button is silent: no wake either
  // Released and pressed again, a button works normally.
  s.bounce(ButtonId::Up, false);
  s.bounce(ButtonId::Down, false);
  s.idle(kSec);
  CHECK(s.display == UiBrightness::Off);
  s.press(ButtonId::Up);
  CHECK(s.display == UiBrightness::Full);
  CHECK(s.core.trust().level() == 8);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_buttons: LOW BATTERY: shown, dismissed by a press, display off before System OFF") {
  Sim s;
  s.boot(product_boot(8));
  start_riding(s);
  s.idle(5 * kSec);
  s.press(ButtonId::Up);  // confirm LEVEL?
  for (int i = 0; i < 5; ++i) {
    s.battery(3480);
    s.idle(kSec);
  }
  CHECK(s.core.battery().state() == BatteryState::WARNING);
  CHECK(s.core.ui_view().screen == UiScreen::LowBattery);
  s.press(ButtonId::Up);  // dismisses it, the level does not change (U23)
  CHECK(s.core.ui_view().screen == UiScreen::Ride);
  CHECK(s.core.trust().level() == 8);
  // U25: below 3.40 V a press changes the level at once; the write waits (E6).
  for (int i = 0; i < 5; ++i) {
    s.battery(3380);
    s.idle(kSec);
  }
  s.press(ButtonId::Up);
  CHECK(s.core.trust().level() == 9);
  const std::uint64_t t = s.now;
  s.idle(20 * kSec);
  CHECK(all_within(s.watts_between(t, s.now), power_watts(9, 80.0F) - 2, power_watts(9, 80.0F) + 2));
  CHECK(s.count(CommandType::PersistLevel) == 0);
  CHECK(s.core.level_persist_pending());
  // Shutdown: the panel is put to sleep before System OFF (E11, D14).
  CHECK(s.display != UiBrightness::Off);
  const std::size_t m = s.mark();
  for (int i = 0; i < 5 && !s.off; ++i) {
    s.battery(3280);
    s.idle(kSec);
  }
  REQUIRE(s.off);
  const Logged* off = s.first(CommandType::DisplayPower, m);
  const Logged* low = s.first(CommandType::EnterLowBattery, m);
  REQUIRE(off != nullptr);
  REQUIRE(low != nullptr);
  CHECK(off->c.display_power.level == UiBrightness::Off);
  CHECK(off < low);
  CHECK(&s.log.back() == low);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_buttons: a 12-minute pause: display off 60 s after the last pulse, ride resumes") {
  Sim s;
  s.boot(product_boot(8));
  start_riding(s);
  s.ride(80, 5 * 60);
  s.stop_pedalling();
  const std::uint64_t stop = s.now;
  s.idle(59 * kSec);
  CHECK(s.display == UiBrightness::Dim);
  s.idle(2 * kSec);
  CHECK(s.display == UiBrightness::Off);
  s.idle(12 * kMin - 61 * kSec);
  CHECK(s.core.state() == DeviceState::Idle);
  CHECK(s.count(CommandType::DisconnectAll) == 1);
  CHECK(s.now - stop == 12 * kMin);
  start_riding(s, 80, 2);
  s.idle(5 * kSec);
  CHECK(s.core.ui_view().screen == UiScreen::LevelPrompt);  // every ride start asks again
  s.ride(80, 60);
  CHECK(all_within(s.watts_between(s.now - 50 * kSec, s.now), 57, 61));
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_buttons: crash loop -> safe mode: cadence only, SAFE on the ride screen, no level edits") {
  Sim s;
  Boot b = product_boot(8);
  b.reset_reason = ResetReason::Watchdog;
  b.previous_uptime_s = 30;
  for (std::uint32_t i = 0; i < 4; ++i) b.crash_uptimes[i] = 20;
  b.crash_count = 4;
  s.boot(b);
  REQUIRE(s.core.safe_mode());
  start_riding(s);
  s.idle(5 * kSec);
  s.press(ButtonId::Up);  // closes LEVEL?
  s.press(ButtonId::Up);
  s.press(ButtonId::Down);
  s.press(ButtonId::Down);
  s.idle(20 * kSec);
  CHECK(s.core.trust().level() == 8);
  CHECK(s.core.ui_view().level == 8);
  CHECK(s.count(CommandType::NotifyCps) == 0);
  CHECK(s.count(CommandType::PersistLevel) == 0);
  CHECK(s.journal_count(JournalType::LevelSet) == 0);
  const UiView& v = s.core.ui_view();
  CHECK(v.screen == UiScreen::Ride);
  CHECK(v.safe_mode);
  CHECK_FALSE(v.power_valid);
  CHECK(v.cadence_rpm == 80);
  CHECK(frame_is(s, v));
  CHECK(s.display == UiBrightness::Full);  // the presses woke it
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_buttons: 30 days idle, then a ride") {
  Sim s;
  s.boot(product_boot(0));
  s.press(ButtonId::Up);  // wakes
  s.press(ButtonId::Up);  // level 2 (the default is 1)
  CHECK(s.core.trust().level() == 2);
  const std::uint32_t wakes = s.deadline_ticks;
  s.idle(30ULL * 24 * 3600 * kSec);
  // Sparse: the hourly battery sample, the level write and the display's own few deadlines.
  CHECK(s.deadline_ticks - wakes <= 30 * 24 + 10);
  CHECK(s.count(CommandType::PersistLevel) == 1);
  CHECK(s.display == UiBrightness::Off);
  CHECK(s.q.overflows() == 0);
  start_riding(s);
  const std::uint64_t t = s.now;
  s.idle(60 * kSec);
  CHECK(s.core.ui_view().screen != UiScreen::Off);
  CHECK(all_within(s.watts_between(t, s.now), power_watts(2, 80.0F) - 1, power_watts(2, 80.0F) + 1));
  CHECK(all_within(s.rpm_between(t + 5 * kSec, s.now), 79.0, 81.0));
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_buttons: the optional Home track hears about a button level") {
  Sim s;
  Boot b = default_boot();  // matter_enabled
  b.restored_level = 8;
  s.boot(b);
  s.press(ButtonId::Up);  // wakes
  const std::size_t m = s.mark();
  s.press(ButtonId::Up);
  CHECK(s.core.trust().level() == 9);
  REQUIRE(s.last(CommandType::ReportHomeSetpoint, m) != nullptr);
  CHECK(s.last(CommandType::ReportHomeSetpoint, m)->c.home_setpoint.centi_degrees == 900);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_buttons: a press during a coast discards the coast result (P11, U22)") {
  // The rides of "agreeing coasts verify the level", once without and once with a press while
  // the crank coasts (the rider may have turned the knob).
  auto agreements = [](bool press) {
    Sim s;
    Boot b = product_boot(6);
    b.pulses_per_rev = 4;
    s.boot(b);
    for (int i = 0; i < 2; ++i) {
      s.pedal(80, 20);
      const std::uint64_t t0 = s.last_pulse_ticks;
      const std::vector<double> coast = coast_pulses(6, 80, s.ppr);
      for (std::size_t k = 0; k < coast.size(); ++k) {
        const std::uint64_t tp = t0 + static_cast<std::uint64_t>(std::llround(coast[k] * kSec));
        s.pulse(tp, false);
        if (press && k == 1) {
          s.at(tp + 50 * kMs, ButtonEdge{ButtonId::Up, true});
          s.at(tp + 100 * kMs, ButtonEdge{ButtonId::Up, false});
        }
      }
      s.idle(6 * kSec);
    }
    CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
    return s.core.trust().agreements();
  };
  CHECK(agreements(false) == 2);
  CHECK(agreements(true) == 0);
}

TEST_CASE("app_buttons: adversarial: 10 000 button edges during a ride") {
  Sim s;
  s.boot(product_boot(8));
  start_riding(s);
  const std::uint64_t t0 = s.now;
  std::uint32_t x = 12345;
  for (int i = 0; i < 10000; ++i) {
    x = x * 1103515245u + 12345u;
    const ButtonId b = (x >> 16) & 1 ? ButtonId::Up : ButtonId::Down;
    s.at(s.now + 1 + (x >> 20) % 200, ButtonEdge{b, ((x >> 8) & 1) != 0});
  }
  s.at(s.now, ButtonEdge{ButtonId::Up, false});
  s.at(s.now, ButtonEdge{ButtonId::Down, false});
  s.idle(2 * kSec);
  CHECK(s.now - t0 < 60 * kSec);
  CHECK(s.core.trust().level() >= kMinLevel);
  CHECK(s.core.trust().level() <= kMaxLevel);
  CHECK(all_within(s.rpm_between(t0 + 2 * kSec, s.now), 79.0, 81.0));
  CHECK(s.max_frames_per_event <= 1);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_buttons: adversarial: a button stuck pressed for an hour") {
  Sim s;
  s.boot(product_boot(8));
  start_riding(s);
  s.idle(5 * kSec);
  s.press(ButtonId::Up);  // closes LEVEL?
  const std::size_t m = s.mark();
  s.bounce(ButtonId::Up, true);
  s.idle(10 * kSec);
  CHECK(s.core.trust().level() == 16);  // the repeats walked it to the limit
  s.idle(51 * kSec);  // the repeats (4 a second, each a timer wake-up) end 60 s into the hold (U14)
  const std::uint32_t wakes = s.deadline_ticks;
  const std::uint32_t frames = s.frames;
  s.idle(3540 * kSec);
  // Stuck and silent: the rest of the hour costs no polling, about one timer wake-up a minute (the
  // pixel shift), and the ride screen's one frame a second.
  CHECK(s.deadline_ticks - wakes <= 3540 / 60 + 2);
  CHECK(s.frames - frames <= 3540 + 60);
  // The other button still works; cadence and power never stopped.
  s.press(ButtonId::Down);
  CHECK(s.core.trust().level() == 15);
  CHECK(all_within(s.rpm_between(s.now - 3000 * kSec, s.now), 79.0, 81.0));
  CHECK(s.count(CommandType::NotifyCps, m) >= 3600);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_buttons: adversarial: a command queue too small for the display commands") {
  for (std::size_t capacity : {std::size_t{1}, std::size_t{2}}) {
    CAPTURE(capacity);
    Sim s(AppConfig{}, capacity);
    s.boot(product_boot(8));
    start_riding(s);
    const std::uint64_t t = s.now;
    s.idle(10 * kSec);
    s.press(ButtonId::Up);
    s.press(ButtonId::Up);
    s.idle(30 * kSec);
    CHECK(s.q.overflows() > 0);
    CHECK(s.ticks_needing_csc >= 40);
    CHECK(all_within(s.rpm_between(t + 2 * kSec, s.now), 79.0, 81.0));
    // What did not fit is sent with a later event: the display ends up told the truth.
    CHECK(s.display == s.core.ui_view().brightness);
    CHECK(s.frames > 0);
    CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
  }
}

TEST_CASE("app_buttons: edges before Boot are counted, a held button at boot stays silent (U15)") {
  Sim s;
  s.send(ButtonEdge{ButtonId::Up, true});
  CHECK(s.core.events_before_boot() == 1);
  Boot b = product_boot(8);
  b.up_held = true;
  s.boot(b);
  s.idle(5 * kSec);  // still held: no repeats, no wake
  CHECK(s.display == UiBrightness::Off);
  s.bounce(ButtonId::Up, false);
  s.idle(kSec);
  s.press(ButtonId::Down);
  CHECK(s.display == UiBrightness::Full);
  CHECK(s.core.trust().level() == 8);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_buttons: a lost timer Tick: the next edge settles the gesture first (U20)") {
  // The same press, once with its deadline Ticks delivered and once with all of them lost: the
  // release edge then walks the buttons through the debounce and the chord window itself.
  auto level_after_press = [](bool lose_timer) {
    Sim s;
    s.boot(product_boot(8));
    s.press(ButtonId::Up);  // wakes the display
    s.at(s.now + kSec, ButtonEdge{ButtonId::Up, true});
    if (lose_timer) s.timer_at = kNever;
    const std::uint64_t release = s.now + 300 * kMs;
    if (lose_timer) {
      s.now = release;  // nothing delivered in between
    } else {
      s.advance_to(release);
    }
    s.send(ButtonEdge{ButtonId::Up, false});
    s.idle(kSec);
    CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
    return s.core.trust().level();
  };
  CHECK(level_after_press(false) == 9);
  CHECK(level_after_press(true) == 9);
}

TEST_CASE("app_buttons: a contact glitch on both buttons held since boot starts no gesture (U16)") {
  // The buttons held at power-up are known to be down (Boot): a glitch (released for 5 ms, then
  // down again) is not a fresh press of both, so no INFO and no bootloader 10 s later.
  Sim s;
  Boot b = product_boot(8);
  b.up_held = true;
  b.down_held = true;
  s.boot(b);
  s.at(kSec, ButtonEdge{ButtonId::Up, false});
  s.at(kSec, ButtonEdge{ButtonId::Down, false});
  s.at(kSec + 5 * kMs, ButtonEdge{ButtonId::Up, true});
  s.at(kSec + 5 * kMs, ButtonEdge{ButtonId::Down, true});
  s.idle(15 * kSec);
  CHECK_FALSE(s.bootloader);
  CHECK(s.display == UiBrightness::Off);
  CHECK(s.journal_count(JournalType::BootloaderRequested) == 0);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

// ---- review follow-ups ------------------------------------------------------------------------

TEST_CASE("app_buttons: bootloader under queue pressure: dark first, bounded retries, cadence first") {
  for (std::size_t capacity : {std::size_t{1}, std::size_t{2}, std::size_t{3}}) {
    CAPTURE(capacity);
    Sim s(AppConfig{}, capacity);
    s.boot(product_boot(8));
    start_riding(s);
    s.idle(20 * kSec);
    const std::size_t m = s.mark();
    const std::uint32_t wakes = s.deadline_ticks;
    s.bounce(ButtonId::Up, true);
    s.idle(30 * kMs);
    s.bounce(ButtonId::Down, true);
    s.idle(11 * kSec);
    REQUIRE(s.bootloader);
    // The command before EnterBootloader that touched the display switched it off.
    const Logged* boot = s.first(CommandType::EnterBootloader, m);
    REQUIRE(boot != nullptr);
    const Logged* power = nullptr;
    for (const Logged* l = boot; l > &s.log[m]; --l) {
      if ((l - 1)->c.type == CommandType::DisplayPower) {
        power = l - 1;
        break;
      }
    }
    REQUIRE(power != nullptr);
    CHECK(power->c.display_power.level == UiBrightness::Off);
    CHECK(s.display == UiBrightness::Off);
    // The retry is a timer wake-up, not a spin: the 10 s hold costs a bounded number of them.
    CHECK(s.deadline_ticks - wakes <= 30);
    CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
  }
}

// While IDLE no 1 Hz Tick comes: a restart whose EnterBootloader did not fit the queue must arm its own retry
// (a deadline Tick at once), or the device would wait for the next unrelated event (an hour's battery sample).
TEST_CASE("app_buttons: bootloader under queue pressure while idle: the retry is a timer, not the next event") {
  for (std::size_t capacity : {std::size_t{1}, std::size_t{2}, std::size_t{3}}) {
    CAPTURE(capacity);
    Sim s(AppConfig{}, capacity);
    s.boot(product_boot(8));
    s.idle(5 * kSec);
    REQUIRE(s.core.state() == DeviceState::Idle);
    s.bounce(ButtonId::Up, true);
    s.idle(30 * kMs);
    s.bounce(ButtonId::Down, true);
    s.idle(10 * kSec + 500 * kMs);
    CHECK(s.bootloader);
    CHECK(s.display == UiBrightness::Off);
  }
}

TEST_CASE("app_buttons: confirming a VERIFIED level at ride start keeps it VERIFIED (5.3)") {
  AppConfig cfg;
  cfg.trust.shadow_mode = false;
  Sim s(cfg);
  Boot b = product_boot(6);
  b.pulses_per_rev = 4;
  s.boot(b);
  for (int i = 0; i < 2; ++i) {
    s.pedal(80, 20);
    const std::uint64_t t0 = s.last_pulse_ticks;
    for (double ts : coast_pulses(6, 80, s.ppr)) s.pulse(t0 + static_cast<std::uint64_t>(std::llround(ts * kSec)), false);
    s.idle(6 * kSec);
  }
  REQUIRE(s.core.trust().state() == TrustState::VERIFIED);
  s.idle(11 * kMin);  // the ride ends
  REQUIRE(s.core.state() == DeviceState::Idle);
  start_riding(s);
  REQUIRE(s.core.ui_view().screen == UiScreen::LevelPrompt);
  s.press(ButtonId::Up);  // confirms 6
  CHECK(s.core.ui_view().screen == UiScreen::Ride);
  CHECK(s.core.trust().level() == 6);
  CHECK(s.core.trust().state() == TrustState::VERIFIED);
  CHECK(level_sets(s, LevelSetOrigin::Confirm) == 1);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_buttons: the notification on which the cap trips carries no power (P8)") {
  Sim s;
  s.boot(product_boot(16));
  start_riding(s, 130);
  std::uint64_t before = 0;
  while (s.core.trust().state() != TrustState::CONFLICT && s.now < 60 * kSec) {
    before = s.now;
    s.idle(kSec / 8);
  }
  REQUIRE(s.core.trust().state() == TrustState::CONFLICT);
  CHECK_FALSE(s.watts_between(before - 2 * kSec, before + 1).empty());  // power until then
  CHECK(s.watts_between(before + 1, s.now + 1).empty());                // not on the tripping tick
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_buttons: a level from Home during a coast discards it too (P11, optional track)") {
  auto agreements = [](bool home) {
    Sim s;
    Boot b = default_boot();  // matter_enabled
    b.restored_level = 6;
    b.pulses_per_rev = 4;
    s.boot(b);
    for (int i = 0; i < 2; ++i) {
      s.pedal(80, 20);
      const std::uint64_t t0 = s.last_pulse_ticks;
      const std::vector<double> coast = coast_pulses(6, 80, s.ppr);
      for (std::size_t k = 0; k < coast.size(); ++k) {
        const std::uint64_t tp = t0 + static_cast<std::uint64_t>(std::llround(coast[k] * kSec));
        s.pulse(tp, false);
        if (home && k == 1) s.at(tp + 50 * kMs, HomeSetpointWritten{600, LevelSource::Home});
      }
      s.idle(6 * kSec);
    }
    CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
    return s.core.trust().agreements();
  };
  CHECK(agreements(false) == 2);
  CHECK(agreements(true) == 0);
}

TEST_CASE("app_buttons: default level 1: a press on LEVEL? confirms it with a Confirm record") {
  Sim s;
  s.boot(product_boot(0));
  start_riding(s);
  s.press(ButtonId::Up);
  CHECK(s.core.trust().level() == 1);
  CHECK(s.core.trust().state() == TrustState::ASSUMED);
  CHECK(level_sets(s, LevelSetOrigin::Confirm) == 1);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_buttons: a Matter factory reset drops a pending button LevelSet record (optional track)") {
  Sim s;
  Boot b = default_boot();  // matter_enabled
  b.restored_level = 8;
  s.boot(b);
  s.press(ButtonId::Up);  // wakes
  s.press(ButtonId::Up);  // 9, journaled when it settles
  s.send(MatterState{MatterPhase::FactoryReset});
  s.idle(20 * kSec);
  CHECK(s.core.trust().level() == 1);  // reset: the default level
  CHECK(level_sets(s, LevelSetOrigin::Button) == 0);
  CHECK(s.core.persisted_level() == 0);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_buttons: the first pulse wakes the display at once; pulses then never redraw it") {
  Sim s;
  s.boot(product_boot(8));
  s.idle(2 * kSec);  // after the boot mark
  const std::size_t m = s.mark();
  const std::uint64_t t = 5 * kSec;
  s.pulse(t, false);
  REQUIRE(s.first(CommandType::DisplayPower, m) != nullptr);
  CHECK(s.first(CommandType::DisplayPower, m)->t == t);
  CHECK(s.first(CommandType::DisplayPower, m)->c.display_power.level == UiBrightness::Dim);
  REQUIRE(s.first(CommandType::DisplayFrame, m) != nullptr);
  CHECK(s.first(CommandType::DisplayFrame, m)->t == t);
  CHECK(frame_is(s, s.core.ui_view()));
  // Riding: at most one frame per Tick (the numbers refresh once a second), never one per pulse
  // (here 2 pulses a second).
  start_riding(s, 120);
  s.idle(5 * kSec);
  const std::uint32_t frames = s.frames;
  s.idle(30 * kSec);
  CHECK(s.frames - frames <= 31);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_buttons: bootloader while idle with a small queue: the retry Tick comes at once") {
  for (std::size_t capacity : {std::size_t{2}, std::size_t{3}}) {
    CAPTURE(capacity);
    Sim s(AppConfig{}, capacity);
    s.boot(product_boot(8));
    s.bounce(ButtonId::Up, true);
    s.idle(30 * kMs);
    s.bounce(ButtonId::Down, true);
    s.idle(10 * kSec);
    // Nothing else happens while the buttons stay held: only the core's own timer can finish it.
    s.idle(100 * kMs);
    CHECK(s.bootloader);
    CHECK(s.display == UiBrightness::Off);
    CHECK(s.deadline_ticks <= 20);
  }
}

TEST_CASE("app_buttons: bootloader when the hold ends on a full 1 Hz Tick: dark first (D14)") {
  // The 10 s fall due on the very Tick whose CSC fills a one-slot queue, so DisplayPower{Off} does
  // not fit; the restart must wait for it rather than reset with the panel lit.
  Sim s(AppConfig{}, 1);
  s.boot(product_boot(8));
  start_riding(s);
  s.idle(20 * kSec);
  REQUIRE(s.display != UiBrightness::Off);
  const std::uint64_t t0 = s.next_tick + kSec;  // a future 1 Hz Tick
  const std::uint64_t debounce = ButtonConfig{}.debounce_ticks;
  s.at(t0 - debounce - 50 * kMs, ButtonEdge{ButtonId::Up, true});
  s.at(t0 - debounce, ButtonEdge{ButtonId::Down, true});  // the chord starts exactly at t0
  s.idle(t0 + 11 * kSec - s.now);
  REQUIRE(s.bootloader);
  CHECK(s.display == UiBrightness::Off);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_buttons: the boot mark: the name, dimmed, a few frames, then dark; none at a shutdown boot (< 3.30 V)") {
  Sim s;
  s.boot(product_boot(8));
  CHECK(s.core.ui_view().screen == UiScreen::Boot);
  CHECK(s.display == UiBrightness::Dim);
  REQUIRE(s.frames == 1);
  CHECK(frame_is(s, s.core.ui_view()));
  s.idle(2 * kSec);
  CHECK(s.frames == kBootSteps);  // the off frame is not drawn: the panel is told Off instead
  CHECK(s.display == UiBrightness::Off);
  CHECK(s.frames_while_off == 0);
  CHECK(s.deadline_ticks == kBootSteps);  // three wipe steps and the end: the core's own timer, nothing polls
  const std::uint32_t wakes = s.deadline_ticks;
  s.idle(3000 * kSec);
  CHECK(s.deadline_ticks == wakes);  // and then nothing moves while idle

  Sim low;
  Boot b = product_boot(8);
  b.battery_mv = 3250;
  low.boot(b);
  CHECK(low.frames == 0);
  CHECK(low.count(CommandType::DisplayPower) == 0);
}

TEST_CASE("app_buttons: a Watch subscribing on a lit display: a short confirmation, the level unaffected") {
  Sim s;
  s.boot(product_boot(8));
  s.start_pedalling(80);  // no Watch yet
  s.idle(20 * kSec);
  REQUIRE(s.core.ui_view().screen == UiScreen::Ride);
  REQUIRE_FALSE(s.core.ui_view().ble_connected);
  s.connect(1);
  CHECK(s.core.ui_view().ble_connected);
  CHECK(s.core.ui_view().connected_step == 1);
  CHECK(frame_is(s, s.core.ui_view()));
  // A press mid-confirmation steps the level at once.
  s.press(ButtonId::Up);
  CHECK(s.core.trust().level() == 9);
  CHECK(s.core.ui_view().level == 9);
  CHECK(frame_is(s, s.core.ui_view()));
  s.idle(3 * kSec);
  CHECK(s.core.ui_view().connected_step == 0);
  CHECK(frame_is(s, s.core.ui_view()));
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_buttons: a boot at 3.30-3.50 V shows the boot mark, then LOW BATTERY at the first wake") {
  Sim s;
  Boot b = product_boot(8);
  b.battery_mv = 3400;
  s.battery_mv = 3400;
  s.boot(b);
  REQUIRE(s.core.state() == DeviceState::Idle);
  CHECK(s.core.ui_view().screen == UiScreen::Boot);  // the message waits for a wake; the mark is no wake
  s.idle(2 * kSec);
  CHECK(s.display == UiBrightness::Off);
  s.press(ButtonId::Up);
  CHECK(s.core.ui_view().screen == UiScreen::LowBattery);
  CHECK(s.core.trust().level() == 8);
  CHECK(frame_is(s, s.core.ui_view()));
}

TEST_CASE("app_buttons: pedalling during the boot mark: the mark ends at once, LEVEL? its full 15 s, cadence at once") {
  Sim s;
  s.boot(product_boot(8));
  REQUIRE(s.core.ui_view().screen == UiScreen::Boot);
  const std::size_t m = s.mark();
  s.start_pedalling(80);  // the first pulse comes during the mark (80 rpm: within 750 ms)
  s.idle(1000 * kMs);
  // The first pulse ended the mark: the ride picture, dimmed, well before the mark's 1.5 s.
  CHECK(s.core.ui_view().screen != UiScreen::Boot);
  REQUIRE(s.first(CommandType::DisplayFrame, m) != nullptr);
  CHECK(s.first(CommandType::DisplayFrame, m)->t < 1500 * kMs);
  // Find the start of LEVEL?, then hold it to its full 15 s.
  std::uint64_t prompt_at = 0;
  while (s.now < 10 * kSec) {
    s.idle(10 * kMs);
    if (s.core.ui_view().screen == UiScreen::LevelPrompt) {
      prompt_at = s.now;
      break;
    }
  }
  REQUIRE(prompt_at > 0);
  CHECK(prompt_at < 3 * kSec);
  // Cadence is on the screen from the first seconds, not held back by the mark.
  s.idle(1500 * kMs);
  CHECK(s.core.ui_view().cadence_rpm == 80);
  CHECK(frame_is(s, s.core.ui_view()));
  s.idle(prompt_at + 15 * kSec - 20 * kMs - s.now);
  CHECK(s.core.ui_view().screen == UiScreen::LevelPrompt);
  s.idle(40 * kMs);
  CHECK(s.core.ui_view().screen == UiScreen::Ride);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_buttons: a press during the lit boot mark only wakes the display (pinned; DECISION in ui_model)") {
  Sim s;
  s.boot(product_boot(8));
  s.idle(300 * kMs);
  REQUIRE(s.core.ui_view().screen == UiScreen::Boot);
  s.press(ButtonId::Up);
  CHECK(s.core.trust().level() == 8);  // swallowed as a wake, as with a dark display (U7)
  CHECK(s.core.ui_view().screen == UiScreen::Ride);
  CHECK(s.display == UiBrightness::Full);
  s.press(ButtonId::Up);
  CHECK(s.core.trust().level() == 9);
}
