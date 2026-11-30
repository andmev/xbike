#include <cstdint>
#include <set>
#include <utility>
#include <vector>

#include "third_party/doctest.h"
#include "xbike/ui_model.h"

using namespace xbike;

namespace {
constexpr std::uint64_t sec(std::uint64_t v) { return v * kTicksPerSecond; }
constexpr std::uint64_t ms(std::uint64_t v) { return v * kTicksPerSecond / 1000; }
constexpr std::uint64_t kT0 = 5000;

constexpr ButtonId kUp = ButtonId::Up;
constexpr ButtonId kDown = ButtonId::Down;

ButtonEvent press(ButtonId id, std::uint64_t at) { return {ButtonEventKind::Press, id, at}; }
ButtonEvent repeat(ButtonId id, std::uint64_t at) { return {ButtonEventKind::Repeat, id, at}; }
ButtonEvent both(ButtonEventKind kind, std::uint64_t at) { return {kind, ButtonId::Up, at}; }

UiStatus riding_status(std::uint8_t level = 5) {
  UiStatus s;
  s.level = level;
  s.trust = level == 0 ? TrustState::NO_LEVEL : TrustState::ASSUMED;
  s.battery_percent = 80;
  return s;
}

void check_invariants(const UiView& v) {
  CHECK(v.level <= kMaxLevel);
  CHECK((v.brightness == UiBrightness::Off) == (v.screen == UiScreen::Off));
  CHECK(v.shift_x <= 1);
  CHECK(v.shift_y <= 1);
  CHECK(v.bootloader_countdown_s <= 5);
  if (v.bootloader_countdown_s > 0) CHECK(v.screen == UiScreen::Info);
  CHECK(v.boot_step < kBootSteps);
  if (v.boot_step > 0) CHECK(v.screen == UiScreen::Boot);
  if (v.screen == UiScreen::Boot) CHECK(v.brightness == UiBrightness::Dim);
  CHECK(v.celebrate_step < kCelebrateSteps);
  if (v.celebrate_step > 0) CHECK(v.screen == UiScreen::Celebrate);
  CHECK(v.connected_step <= kConnectedSteps);
  if (v.connected_step > 0) {
    CHECK((v.screen == UiScreen::Ride || v.screen == UiScreen::LevelPrompt || v.screen == UiScreen::CheckLevel));
  }
}

// Drives a UiModel like the app: inputs at their times, polls at every deadline in between.
struct Rig {
  UiModel m;
  UiStatus status = riding_status();
  std::uint64_t now = 0;
  std::vector<UiResult> results;

  explicit Rig(const UiConfig& cfg = UiConfig()) : m(cfg) { set(status, kT0); }

  UiResult take(const UiResult& r) {
    results.push_back(r);
    check_invariants(m.view());
    return r;
  }
  void run_until(std::uint64_t t) {
    for (;;) {
      const std::uint64_t d = m.ticks_until_deadline(now);
      if (d == kNoDeadline || now + d > t) break;
      now += d;
      take(m.poll(now));
    }
    if (now < t) {
      now = t;
      take(m.poll(now));
    }
  }
  UiResult button(const ButtonEvent& e) {
    run_until(e.at);
    return take(m.on_button(e));
  }
  UiResult pulse(std::uint64_t t) {
    run_until(t);
    return take(m.on_pulse(t));
  }
  UiResult celebrate(std::uint64_t t) {
    run_until(t);
    return take(m.on_celebrate(t));
  }
  UiResult activity(ActivityEvent e, std::uint64_t t) {
    run_until(t);
    return take(m.on_activity(e, t));
  }
  UiResult set(const UiStatus& s, std::uint64_t t) {
    run_until(t);
    status = s;
    return take(m.set_status(s, t));
  }
  // The app's side of a level edit: apply it, report it back.
  UiResult apply(const UiResult& r, std::uint64_t t) {
    if (r.command == UiCommand::SetLevel) {
      status.level = r.level;
      status.trust = TrustState::ASSUMED;
    } else if (r.command == UiCommand::ConfirmLevel && status.trust == TrustState::CONFLICT) {
      status.trust = TrustState::ASSUMED;
    }
    return set(status, t);
  }
  UiScreen screen() const { return m.view().screen; }
  UiBrightness brightness() const { return m.view().brightness; }
};

bool is_set_level(const UiResult& r, std::uint8_t level) {
  return r.command == UiCommand::SetLevel && r.level == level;
}
}  // namespace

// ---------------------------------------------------------------------------------------------
// Every input in every state (FW3.2 acceptance): a table of start state x input -> screen, command.

namespace {
enum class Start { Off, RideFull, RideDim, Prompt, Info, LowBattery, CheckLevel };
enum class Input {
  PressUp, PressDown, RepeatUp, Both2s, Both10s, BothReleased,
  BecameActive, BecameIdle, Pulse, BatteryLow, Conflict, Poll,
};

// Each start state is entered at kT0 + 1 s with level 5 (ASSUMED, battery OK).
Rig enter(Start start) {
  Rig r;
  const std::uint64_t t = kT0 + sec(1);
  UiStatus s = r.status;
  switch (start) {
    case Start::Off: r.run_until(t); break;
    case Start::RideFull: r.button(press(kUp, t)); break;  // a wake press: its hold is consumed
    case Start::RideDim: r.pulse(t); break;
    case Start::Prompt:
      r.pulse(t);
      r.activity(ActivityEvent::BecameActive, t);
      break;
    case Start::Info:
      r.pulse(t);
      r.button(both(ButtonEventKind::BothHeld2s, t));
      break;
    case Start::LowBattery:
      r.pulse(t);
      s.battery = BatteryState::WARNING;
      r.set(s, t);
      break;
    case Start::CheckLevel:
      r.pulse(t);
      s.trust = TrustState::CONFLICT;
      r.set(s, t);
      break;
  }
  return r;
}

UiResult apply_input(Rig& r, Input input) {
  const std::uint64_t t = r.now + 1;
  UiStatus s = r.status;
  switch (input) {
    case Input::PressUp: return r.button(press(kUp, t));
    case Input::PressDown: return r.button(press(kDown, t));
    case Input::RepeatUp: return r.button(repeat(kUp, t));
    case Input::Both2s: return r.button(both(ButtonEventKind::BothHeld2s, t));
    case Input::Both10s: return r.button(both(ButtonEventKind::BothHeld10s, t));
    case Input::BothReleased: return r.button(both(ButtonEventKind::BothReleased, t));
    case Input::BecameActive: return r.activity(ActivityEvent::BecameActive, t);
    case Input::BecameIdle: return r.activity(ActivityEvent::BecameIdle, t);
    case Input::Pulse: return r.pulse(t);
    case Input::BatteryLow: s.battery = BatteryState::WARNING; return r.set(s, t);
    case Input::Conflict: s.trust = TrustState::CONFLICT; return r.set(s, t);
    case Input::Poll: r.run_until(t); return r.results.back();
  }
  return {};
}

struct Row {
  Start start;
  Input input;
  UiScreen screen;
  UiCommand command;
  std::uint8_t level;  // SetLevel only
};

using S = UiScreen;
using C = UiCommand;
using I = Input;
// clang-format off
const Row kTable[] = {
  // Display off: the first press only wakes (U7); a repeat of it too; messages wait for a wake.
  {Start::Off, I::PressUp, S::Ride, C::None, 0},
  {Start::Off, I::PressDown, S::Ride, C::None, 0},
  {Start::Off, I::RepeatUp, S::Ride, C::None, 0},
  {Start::Off, I::Both2s, S::Info, C::None, 0},
  {Start::Off, I::Both10s, S::Off, C::EnterBootloader, 0},
  {Start::Off, I::BothReleased, S::Ride, C::None, 0},
  {Start::Off, I::BecameActive, S::LevelPrompt, C::None, 0},
  {Start::Off, I::BecameIdle, S::Off, C::None, 0},
  {Start::Off, I::Pulse, S::Ride, C::None, 0},
  {Start::Off, I::BatteryLow, S::Off, C::None, 0},
  {Start::Off, I::Conflict, S::Off, C::None, 0},
  {Start::Off, I::Poll, S::Off, C::None, 0},
  // Ride, right after a wake press (its hold is consumed: U8).
  {Start::RideFull, I::PressUp, S::Ride, C::SetLevel, 6},
  {Start::RideFull, I::PressDown, S::Ride, C::SetLevel, 4},
  {Start::RideFull, I::RepeatUp, S::Ride, C::None, 0},
  {Start::RideFull, I::Both2s, S::Info, C::None, 0},
  {Start::RideFull, I::Both10s, S::Off, C::EnterBootloader, 0},
  {Start::RideFull, I::BothReleased, S::Ride, C::None, 0},
  {Start::RideFull, I::BecameActive, S::LevelPrompt, C::None, 0},
  {Start::RideFull, I::BecameIdle, S::Ride, C::None, 0},
  {Start::RideFull, I::Pulse, S::Ride, C::None, 0},
  {Start::RideFull, I::BatteryLow, S::LowBattery, C::None, 0},
  {Start::RideFull, I::Conflict, S::CheckLevel, C::None, 0},
  {Start::RideFull, I::Poll, S::Ride, C::None, 0},
  // Ride, woken by a pulse (U3).
  {Start::RideDim, I::PressUp, S::Ride, C::SetLevel, 6},
  {Start::RideDim, I::PressDown, S::Ride, C::SetLevel, 4},
  {Start::RideDim, I::RepeatUp, S::Ride, C::SetLevel, 6},
  {Start::RideDim, I::Both2s, S::Info, C::None, 0},
  {Start::RideDim, I::Both10s, S::Off, C::EnterBootloader, 0},
  {Start::RideDim, I::BothReleased, S::Ride, C::None, 0},
  {Start::RideDim, I::BecameActive, S::LevelPrompt, C::None, 0},
  {Start::RideDim, I::BecameIdle, S::Ride, C::None, 0},
  {Start::RideDim, I::Pulse, S::Ride, C::None, 0},
  {Start::RideDim, I::BatteryLow, S::LowBattery, C::None, 0},
  {Start::RideDim, I::Conflict, S::CheckLevel, C::None, 0},
  {Start::RideDim, I::Poll, S::Ride, C::None, 0},
  // LEVEL?: the first press confirms (decided 2026-11-29, replaces U18's +-1).
  {Start::Prompt, I::PressUp, S::Ride, C::ConfirmLevel, 0},
  {Start::Prompt, I::PressDown, S::Ride, C::ConfirmLevel, 0},
  {Start::Prompt, I::RepeatUp, S::LevelPrompt, C::None, 0},  // a repeat never acts on a message
  {Start::Prompt, I::Both2s, S::Info, C::None, 0},
  {Start::Prompt, I::Both10s, S::Off, C::EnterBootloader, 0},
  {Start::Prompt, I::BothReleased, S::LevelPrompt, C::None, 0},
  {Start::Prompt, I::BecameActive, S::LevelPrompt, C::None, 0},
  {Start::Prompt, I::BecameIdle, S::Ride, C::None, 0},
  {Start::Prompt, I::Pulse, S::LevelPrompt, C::None, 0},
  {Start::Prompt, I::BatteryLow, S::LowBattery, C::None, 0},
  {Start::Prompt, I::Conflict, S::CheckLevel, C::None, 0},
  {Start::Prompt, I::Poll, S::LevelPrompt, C::None, 0},
  // INFO: a press closes it without a step; it covers every other message.
  {Start::Info, I::PressUp, S::Ride, C::None, 0},
  {Start::Info, I::PressDown, S::Ride, C::None, 0},
  {Start::Info, I::RepeatUp, S::Info, C::None, 0},
  {Start::Info, I::Both2s, S::Info, C::None, 0},
  {Start::Info, I::Both10s, S::Off, C::EnterBootloader, 0},
  {Start::Info, I::BothReleased, S::Info, C::None, 0},
  {Start::Info, I::BecameActive, S::Info, C::None, 0},
  {Start::Info, I::BecameIdle, S::Info, C::None, 0},
  {Start::Info, I::Pulse, S::Info, C::None, 0},
  {Start::Info, I::BatteryLow, S::Info, C::None, 0},
  {Start::Info, I::Conflict, S::Info, C::None, 0},
  {Start::Info, I::Poll, S::Info, C::None, 0},
  // LOW BATTERY: a press dismisses it and changes nothing (U23).
  {Start::LowBattery, I::PressUp, S::Ride, C::None, 0},
  {Start::LowBattery, I::PressDown, S::Ride, C::None, 0},
  {Start::LowBattery, I::RepeatUp, S::LowBattery, C::None, 0},
  {Start::LowBattery, I::Both2s, S::Info, C::None, 0},
  {Start::LowBattery, I::Both10s, S::Off, C::EnterBootloader, 0},
  {Start::LowBattery, I::BothReleased, S::LowBattery, C::None, 0},
  {Start::LowBattery, I::BecameActive, S::LowBattery, C::None, 0},
  {Start::LowBattery, I::BecameIdle, S::LowBattery, C::None, 0},
  {Start::LowBattery, I::Pulse, S::LowBattery, C::None, 0},
  {Start::LowBattery, I::BatteryLow, S::LowBattery, C::None, 0},
  {Start::LowBattery, I::Conflict, S::LowBattery, C::None, 0},
  {Start::LowBattery, I::Poll, S::LowBattery, C::None, 0},
  // CHECK LEVEL: the first press confirms (decided 2026-11-29, replaces U33's +-1).
  {Start::CheckLevel, I::PressUp, S::Ride, C::ConfirmLevel, 0},
  {Start::CheckLevel, I::PressDown, S::Ride, C::ConfirmLevel, 0},
  {Start::CheckLevel, I::RepeatUp, S::CheckLevel, C::None, 0},
  {Start::CheckLevel, I::Both2s, S::Info, C::None, 0},
  {Start::CheckLevel, I::Both10s, S::Off, C::EnterBootloader, 0},
  {Start::CheckLevel, I::BothReleased, S::CheckLevel, C::None, 0},
  {Start::CheckLevel, I::BecameActive, S::CheckLevel, C::None, 0},
  {Start::CheckLevel, I::BecameIdle, S::CheckLevel, C::None, 0},
  {Start::CheckLevel, I::Pulse, S::CheckLevel, C::None, 0},
  {Start::CheckLevel, I::BatteryLow, S::LowBattery, C::None, 0},
  {Start::CheckLevel, I::Conflict, S::CheckLevel, C::None, 0},
  {Start::CheckLevel, I::Poll, S::CheckLevel, C::None, 0},
};
// clang-format on

UiScreen start_screen(Start s) {
  switch (s) {
    case Start::Off: return UiScreen::Off;
    case Start::RideFull:
    case Start::RideDim: return UiScreen::Ride;
    case Start::Prompt: return UiScreen::LevelPrompt;
    case Start::Info: return UiScreen::Info;
    case Start::LowBattery: return UiScreen::LowBattery;
    case Start::CheckLevel: return UiScreen::CheckLevel;
  }
  return UiScreen::Off;
}
}  // namespace

TEST_CASE("ui: every input in every state has the defined result, and every screen is reached") {
  constexpr std::size_t kStarts = 7;
  constexpr std::size_t kInputs = 12;
  static_assert(sizeof(kTable) / sizeof(kTable[0]) == kStarts * kInputs, "one row per pair");
  std::set<std::pair<int, int>> pairs;
  std::set<UiScreen> reached;
  for (const Row& row : kTable) {
    CAPTURE(static_cast<int>(row.start));
    CAPTURE(static_cast<int>(row.input));
    pairs.insert({static_cast<int>(row.start), static_cast<int>(row.input)});
    Rig r = enter(row.start);
    REQUIRE(r.screen() == start_screen(row.start));
    const UiResult res = apply_input(r, row.input);
    CHECK(r.screen() == row.screen);
    CHECK(res.command == row.command);
    if (row.command == UiCommand::SetLevel) CHECK(res.level == row.level);
    reached.insert(r.screen());
  }
  CHECK(pairs.size() == kStarts * kInputs);
  CHECK(reached.size() == 6);  // Off, Ride, LevelPrompt, Info, LowBattery, CheckLevel
}

// ---------------------------------------------------------------------------------------------
// Level editing.

TEST_CASE("ui: U3 presses step the level by one; the view follows at once") {
  Rig r;
  r.pulse(kT0 + sec(1));
  UiResult res = r.button(press(kUp, kT0 + sec(2)));
  CHECK(is_set_level(res, 6));
  CHECK(res.view_changed);
  CHECK(r.m.view().level == 6);  // before the app echoes it
  res = r.button(press(kDown, kT0 + sec(3)));
  CHECK(is_set_level(res, 5));
}

TEST_CASE("ui: U4 UP at 16 and DOWN at 1 keep the level, propose nothing, but refresh") {
  Rig r;
  r.set(riding_status(16), kT0 + 1);
  r.pulse(kT0 + sec(1));
  UiResult res = r.button(press(kUp, kT0 + sec(2)));
  CHECK(res.command == UiCommand::None);
  CHECK(res.view_changed);
  CHECK(r.m.view().level == 16);
  r.set(riding_status(1), kT0 + sec(3));
  res = r.button(press(kDown, kT0 + sec(4)));
  CHECK(res.command == UiCommand::None);
  CHECK(res.view_changed);
  CHECK(r.m.view().level == 1);
}

TEST_CASE("ui: U5 repeats walk the level and stop at the limit") {
  Rig r;
  r.set(riding_status(14), kT0 + 1);
  r.pulse(kT0 + sec(1));
  std::uint64_t t = kT0 + sec(2);
  CHECK(is_set_level(r.button(press(kUp, t)), 15));
  CHECK(is_set_level(r.button(repeat(kUp, t + ms(450))), 16));
  CHECK(r.button(repeat(kUp, t + ms(700))).command == UiCommand::None);
  CHECK(r.m.view().level == 16);
}

TEST_CASE("ui: U7 U8 a press with the display off wakes it at full brightness; its repeats are ignored") {
  Rig r;
  UiResult res = r.button(press(kUp, kT0 + sec(1)));
  CHECK(res.command == UiCommand::None);
  CHECK(res.view_changed);
  CHECK(res.brightness_changed);
  CHECK(r.screen() == UiScreen::Ride);
  CHECK(r.brightness() == UiBrightness::Full);
  CHECK(r.m.view().level == 5);
  for (int i = 0; i < 20; ++i) {
    CHECK(r.button(repeat(kUp, kT0 + sec(2) + ms(250) * static_cast<std::uint64_t>(i))).command ==
          UiCommand::None);
  }
  CHECK(r.m.view().level == 5);
  CHECK(is_set_level(r.button(press(kUp, kT0 + sec(10))), 6));  // the next press steps
}

TEST_CASE("ui: U17 no stored level shows 0 (\"--\"); the first press selects 1, then normal steps") {
  Rig r;
  r.set(riding_status(0), kT0 + 1);
  r.pulse(kT0 + sec(1));
  CHECK(r.m.view().level == 0);
  CHECK(is_set_level(r.button(press(kDown, kT0 + sec(2))), 1));
  CHECK(is_set_level(r.button(press(kUp, kT0 + sec(3))), 2));
}

TEST_CASE("ui: no stored level under LEVEL?: the first press selects 1, not a confirmation") {
  Rig r;
  r.set(riding_status(0), kT0 + 1);
  r.pulse(kT0 + sec(1));
  r.activity(ActivityEvent::BecameActive, kT0 + sec(1));
  CHECK(r.screen() == UiScreen::LevelPrompt);
  CHECK(is_set_level(r.button(press(kUp, kT0 + sec(2))), 1));
  CHECK(r.screen() == UiScreen::Ride);
}

TEST_CASE("ui: the app's level wins over the mirror at the next set_status") {
  Rig r;
  r.pulse(kT0 + sec(1));
  CHECK(is_set_level(r.button(press(kUp, kT0 + sec(2))), 6));
  r.set(riding_status(9), kT0 + sec(3));  // the app decided otherwise
  CHECK(r.m.view().level == 9);
  CHECK(is_set_level(r.button(press(kUp, kT0 + sec(4))), 10));
}

// ---------------------------------------------------------------------------------------------
// Prompts and messages.

TEST_CASE("ui: LEVEL? confirms on the first press; further presses change the level") {
  Rig r;
  r.pulse(kT0 + sec(1));
  r.activity(ActivityEvent::BecameActive, kT0 + sec(1));
  UiResult res = r.button(press(kUp, kT0 + sec(3)));
  CHECK(res.command == UiCommand::ConfirmLevel);
  CHECK(r.m.view().level == 5);
  CHECK(r.screen() == UiScreen::Ride);
  // The rest of that hold is consumed; a new press steps.
  CHECK(r.button(repeat(kUp, kT0 + sec(3) + ms(450))).command == UiCommand::None);
  CHECK(is_set_level(r.button(press(kUp, kT0 + sec(5))), 6));
}

TEST_CASE("ui: U19 LEVEL? closes 15 s after it is shown, not a tick earlier") {
  Rig r;
  r.pulse(kT0 + sec(1));
  r.activity(ActivityEvent::BecameActive, kT0 + sec(1));
  r.run_until(kT0 + sec(16) - 1);
  CHECK(r.screen() == UiScreen::LevelPrompt);
  r.run_until(kT0 + sec(16));
  CHECK(r.screen() == UiScreen::Ride);
  CHECK(r.results.back().view_changed);
}

TEST_CASE("ui: a ride that ends drops a LEVEL? not yet seen") {
  UiConfig cfg;
  cfg.on_while_riding = false;
  Rig r(cfg);
  r.activity(ActivityEvent::BecameActive, kT0 + sec(1));  // display stays off in this mode
  CHECK(r.screen() == UiScreen::Off);
  r.activity(ActivityEvent::BecameIdle, kT0 + sec(700));
  r.button(press(kUp, kT0 + sec(800)));  // wakes: no prompt left
  CHECK(r.screen() == UiScreen::Ride);
}

TEST_CASE("ui: U33 CHECK LEVEL: the first press confirms; it returns only on a new CONFLICT") {
  Rig r;
  r.pulse(kT0 + sec(1));
  UiStatus s = r.status;
  s.trust = TrustState::CONFLICT;
  r.set(s, kT0 + sec(2));
  CHECK(r.screen() == UiScreen::CheckLevel);
  r.run_until(kT0 + sec(50));  // no timeout
  r.pulse(kT0 + sec(50));
  CHECK(r.screen() == UiScreen::CheckLevel);
  UiResult res = r.button(press(kDown, kT0 + sec(51)));
  CHECK(res.command == UiCommand::ConfirmLevel);
  CHECK(r.screen() == UiScreen::Ride);
  r.set(s, kT0 + sec(52));  // the app has not acted yet: still CONFLICT, no edge
  CHECK(r.screen() == UiScreen::Ride);
  r.apply(res, kT0 + sec(53));  // ASSUMED
  s.trust = TrustState::CONFLICT;
  r.set(s, kT0 + sec(54));  // a new conflict
  CHECK(r.screen() == UiScreen::CheckLevel);
}

TEST_CASE("ui: CHECK LEVEL leaves when the trust leaves CONFLICT by itself") {
  Rig r;
  r.pulse(kT0 + sec(1));
  UiStatus s = r.status;
  s.trust = TrustState::CONFLICT;
  r.set(s, kT0 + sec(2));
  s.trust = TrustState::ASSUMED;
  r.set(s, kT0 + sec(3));
  CHECK(r.screen() == UiScreen::Ride);
}

TEST_CASE("ui: U19 LOW BATTERY shows for 5 s when the state reaches WARNING") {
  Rig r;
  r.pulse(kT0 + sec(1));
  UiStatus s = r.status;
  s.battery = BatteryState::WARNING;
  r.set(s, kT0 + sec(2));
  CHECK(r.screen() == UiScreen::LowBattery);
  r.run_until(kT0 + sec(7) - 1);
  CHECK(r.screen() == UiScreen::LowBattery);
  r.run_until(kT0 + sec(7));
  CHECK(r.screen() == UiScreen::Ride);
  s.battery = BatteryState::NO_FLASH_WRITES;  // still low: no new edge
  r.set(s, kT0 + sec(8));
  CHECK(r.screen() == UiScreen::Ride);
}

TEST_CASE("ui: LOW BATTERY reached while off waits; every wake while low shows it again") {
  Rig r;
  UiStatus s = r.status;
  s.battery = BatteryState::WARNING;
  UiResult res = r.set(s, kT0 + sec(1));
  CHECK(r.screen() == UiScreen::Off);
  CHECK_FALSE(res.view_changed);
  r.pulse(kT0 + sec(2));
  CHECK(r.screen() == UiScreen::LowBattery);
  r.run_until(kT0 + sec(7));
  CHECK(r.screen() == UiScreen::Ride);
  r.run_until(kT0 + sec(200));  // off
  CHECK(r.screen() == UiScreen::Off);
  r.button(press(kUp, kT0 + sec(201)));
  CHECK(r.screen() == UiScreen::LowBattery);
}

TEST_CASE("ui: LOW BATTERY goes away when the battery is OK again (charging)") {
  Rig r;
  r.pulse(kT0 + sec(1));
  UiStatus s = r.status;
  s.battery = BatteryState::WARNING;
  r.set(s, kT0 + sec(2));
  s.battery = BatteryState::OK;
  s.charging = true;
  r.set(s, kT0 + sec(3));
  CHECK(r.screen() == UiScreen::Ride);
  CHECK(r.m.view().charging);
}

TEST_CASE("ui: U23 a press on LOW BATTERY dismisses it and changes nothing") {
  Rig r;
  r.pulse(kT0 + sec(1));
  UiStatus s = r.status;
  s.battery = BatteryState::WARNING;
  r.set(s, kT0 + sec(2));
  UiResult res = r.button(press(kUp, kT0 + sec(3)));
  CHECK(res.command == UiCommand::None);
  CHECK(r.m.view().level == 5);
  CHECK(r.screen() == UiScreen::Ride);
}

TEST_CASE("ui: messages due together follow one another: LOW BATTERY, CHECK LEVEL, LEVEL?") {
  Rig r;
  UiStatus s = r.status;
  s.battery = BatteryState::WARNING;
  s.trust = TrustState::CONFLICT;
  r.set(s, kT0 + sec(1));
  r.activity(ActivityEvent::BecameActive, kT0 + sec(2));  // wakes (a ride start is a pulse)
  CHECK(r.screen() == UiScreen::LowBattery);
  r.run_until(kT0 + sec(7));
  CHECK(r.screen() == UiScreen::CheckLevel);
  UiResult res = r.button(press(kUp, kT0 + sec(10)));
  CHECK(res.command == UiCommand::ConfirmLevel);
  r.apply(res, kT0 + sec(10));
  CHECK(r.screen() == UiScreen::LevelPrompt);  // its 15 s start now
  r.run_until(kT0 + sec(25) - 1);
  CHECK(r.screen() == UiScreen::LevelPrompt);
  r.run_until(kT0 + sec(25));
  CHECK(r.screen() == UiScreen::Ride);
}

// ---------------------------------------------------------------------------------------------
// Both buttons: INFO, countdown, bootloader.

TEST_CASE("ui: U9 U12 INFO at 2 s, countdown over the last 5 s, then EnterBootloader with the display off") {
  Rig r;
  r.pulse(kT0 + sec(1));
  const std::uint64_t t2 = kT0 + sec(2);  // BothHeld2s
  r.button(both(ButtonEventKind::BothHeld2s, t2));
  CHECK(r.screen() == UiScreen::Info);
  CHECK(r.brightness() == UiBrightness::Full);
  const std::uint64_t boot = t2 + sec(8);
  r.run_until(boot - sec(5) - 1);
  CHECK(r.m.view().bootloader_countdown_s == 0);
  r.run_until(boot - sec(5));
  CHECK(r.m.view().bootloader_countdown_s == 5);
  CHECK(r.results.back().view_changed);
  r.run_until(boot - sec(4) - 1);
  CHECK(r.m.view().bootloader_countdown_s == 5);
  r.run_until(boot - sec(4));
  CHECK(r.m.view().bootloader_countdown_s == 4);
  r.run_until(boot - 1);
  CHECK(r.m.view().bootloader_countdown_s == 1);
  UiResult res = r.button(both(ButtonEventKind::BothHeld10s, boot));
  CHECK(res.command == UiCommand::EnterBootloader);
  CHECK(res.brightness_changed);
  CHECK(r.screen() == UiScreen::Off);
  CHECK(r.m.view().bootloader_countdown_s == 0);
}

TEST_CASE("ui: U11 U32 both released before 10 s: INFO stays without countdown, closes 10 s after it opened") {
  Rig r;
  r.pulse(kT0 + sec(1));
  const std::uint64_t t2 = kT0 + sec(2);
  r.button(both(ButtonEventKind::BothHeld2s, t2));
  r.run_until(t2 + sec(3));
  CHECK(r.m.view().bootloader_countdown_s == 5);
  r.button(both(ButtonEventKind::BothReleased, t2 + sec(4)));
  CHECK(r.screen() == UiScreen::Info);
  CHECK(r.m.view().bootloader_countdown_s == 0);
  r.run_until(t2 + sec(10) - 1);
  CHECK(r.screen() == UiScreen::Info);
  r.run_until(t2 + sec(10));
  CHECK(r.screen() == UiScreen::Ride);
}

// ---------------------------------------------------------------------------------------------
// Brightness, sleep, pixel shift.

TEST_CASE("ui: U19 Full for 30 s after a press, then Dim; U27 Off 60 s after the last press") {
  Rig r;
  const std::uint64_t t = kT0 + sec(1);
  r.button(press(kUp, t));
  r.run_until(t + sec(30) - 1);
  CHECK(r.brightness() == UiBrightness::Full);
  r.run_until(t + sec(30));
  CHECK(r.brightness() == UiBrightness::Dim);
  CHECK(r.results.back().brightness_changed);
  r.run_until(t + sec(60) - 1);
  CHECK(r.screen() == UiScreen::Ride);
  r.run_until(t + sec(60));
  CHECK(r.screen() == UiScreen::Off);
  CHECK(r.brightness() == UiBrightness::Off);
  CHECK(r.results.back().brightness_changed);
  CHECK(r.m.ticks_until_deadline(r.now) == kNoDeadline);
}

TEST_CASE("ui: U19 a pulse wakes Dim; Off 60 s after the last pulse, not a tick earlier") {
  Rig r;
  UiResult res = r.pulse(kT0 + sec(1));
  CHECK(res.brightness_changed);
  CHECK(r.brightness() == UiBrightness::Dim);
  r.pulse(kT0 + sec(20));
  r.run_until(kT0 + sec(80) - 1);
  CHECK(r.screen() == UiScreen::Ride);
  r.run_until(kT0 + sec(80));
  CHECK(r.screen() == UiScreen::Off);
}

TEST_CASE("ui: Off waits for the later of the last press and the last pulse") {
  Rig r;
  r.pulse(kT0 + sec(1));
  r.button(press(kUp, kT0 + sec(30)));  // wake press? no: already on, steps
  r.run_until(kT0 + sec(89));
  CHECK(r.screen() == UiScreen::Ride);
  r.run_until(kT0 + sec(90));
  CHECK(r.screen() == UiScreen::Off);
}

TEST_CASE("ui: U36 a hold across the 30 s dim timeout keeps Full: each repeat counts") {
  Rig r;
  r.pulse(kT0 + sec(1));
  r.button(press(kUp, kT0 + sec(2)));
  for (std::uint64_t i = 1; i <= 200; ++i) r.button(repeat(kUp, kT0 + sec(2) + ms(250) * i));
  CHECK(r.brightness() == UiBrightness::Full);
  CHECK(r.m.view().level == 16);
}

TEST_CASE("ui: riding keeps the display on, dimmed, for an hour") {
  Rig r;
  for (std::uint64_t s = 1; s <= 3600; ++s) {
    r.pulse(kT0 + sec(s));
    CHECK(r.screen() != UiScreen::Off);
  }
  CHECK(r.brightness() == UiBrightness::Dim);
}

TEST_CASE("ui: Q10 alternative: off 30 s after the last press, pedalling neither wakes nor holds it") {
  UiConfig cfg;
  cfg.on_while_riding = false;
  Rig r(cfg);
  CHECK_FALSE(r.pulse(kT0 + sec(1)).view_changed);
  CHECK(r.screen() == UiScreen::Off);
  r.button(press(kUp, kT0 + sec(2)));
  for (std::uint64_t s = 3; s < 60; ++s) r.pulse(kT0 + sec(s));
  CHECK(r.screen() == UiScreen::Off);
  r.button(press(kUp, kT0 + sec(100)));
  r.run_until(kT0 + sec(130) - 1);
  CHECK(r.brightness() == UiBrightness::Full);
  r.run_until(kT0 + sec(130));
  CHECK(r.screen() == UiScreen::Off);
}

TEST_CASE("ui: U19 U28 the picture shifts every 60 s through 4 offsets and wraps over a month") {
  Rig r;
  const std::uint8_t xs[] = {0, 1, 1, 0};
  const std::uint8_t ys[] = {0, 0, 1, 1};
  const std::uint64_t t = kT0 + sec(1);
  r.pulse(t);
  CHECK(r.m.view().shift_x == 0);
  CHECK(r.m.view().shift_y == 0);
  r.pulse(t + sec(59));
  r.run_until(t + sec(60) - 1);
  CHECK(r.m.view().shift_x == 0);
  r.run_until(t + sec(60));
  CHECK(r.m.view().shift_x == 1);
  CHECK(r.m.view().shift_y == 0);
  CHECK(r.results.back().view_changed);
  // A month of riding with a pulse every 50 s.
  const std::uint64_t month = sec(30ULL * 24 * 3600);
  for (std::uint64_t s = t + sec(100); s <= t + month; s += sec(50)) r.pulse(s);
  const std::uint64_t minutes = month / sec(60);
  CHECK(r.m.view().shift_x == xs[minutes % 4]);
  CHECK(r.m.view().shift_y == ys[minutes % 4]);
}

TEST_CASE("ui: the shift continues where it stopped after the display was off") {
  Rig r;
  r.pulse(kT0 + sec(1));
  r.pulse(kT0 + sec(59));
  r.run_until(kT0 + sec(61));
  CHECK(r.m.view().shift_x == 1);
  r.run_until(kT0 + sec(200));
  CHECK(r.screen() == UiScreen::Off);
  r.pulse(kT0 + sec(300));
  CHECK(r.m.view().shift_x == 1);  // not back to 0
  r.pulse(kT0 + sec(359));
  r.run_until(kT0 + sec(360));
  CHECK(r.m.view().shift_y == 1);
}

// ---------------------------------------------------------------------------------------------
// The view and the result flags.

TEST_CASE("ui: the status is passed through; changes while Off are not redraws") {
  Rig r;
  UiStatus s = r.status;
  s.cadence_rpm = 90;
  s.power_w = 210;
  s.power_valid = true;
  s.safe_mode = true;
  s.ble_connected = true;
  s.battery_mv = 3900;
  s.reset_reason = 4;
  s.address_tail = 0xBEEF;
  s.fw_version = {'0', '.', '1'};
  CHECK_FALSE(r.set(s, kT0 + sec(1)).view_changed);
  UiResult res = r.pulse(kT0 + sec(2));
  CHECK(res.view_changed);
  const UiView& v = r.m.view();
  CHECK(v.cadence_rpm == 90);
  CHECK(v.power_w == 210);
  CHECK(v.power_valid);
  CHECK(v.safe_mode);
  CHECK(v.ble_connected);
  CHECK(v.battery_percent == 80);
  CHECK(v.battery_mv == 3900);
  CHECK(v.reset_reason == 4);
  CHECK(v.address_tail == 0xBEEF);
  CHECK(v.fw_version[2] == '1');
  s.cadence_rpm = 91;
  res = r.set(s, kT0 + sec(3));
  CHECK(res.view_changed);
  CHECK_FALSE(res.brightness_changed);
  CHECK_FALSE(r.set(s, kT0 + sec(4)).view_changed);  // nothing new
}

TEST_CASE("ui: deadlines: none while off; the nearest timer while on") {
  Rig r;
  CHECK(r.m.ticks_until_deadline(kT0) == kNoDeadline);
  r.button(press(kUp, kT0 + sec(1)));
  CHECK(r.m.ticks_until_deadline(kT0 + sec(1)) == sec(30));       // dim
  CHECK(r.m.ticks_until_deadline(kT0 + sec(31)) == 0);            // overdue
  r.run_until(kT0 + sec(31));
  CHECK(r.m.ticks_until_deadline(kT0 + sec(31)) == sec(30));      // off and shift both at 61 s
}

TEST_CASE("ui: equal and backward timestamps change nothing and never crash") {
  Rig r;
  r.pulse(kT0 + sec(10));
  const UiView before = r.m.view();
  UiResult res = r.m.poll(kT0 + sec(10));
  CHECK_FALSE(res.view_changed);
  CHECK_FALSE(res.brightness_changed);
  res = r.m.poll(kT0);  // backwards
  CHECK_FALSE(res.view_changed);
  CHECK(r.m.view().screen == before.screen);
  // A backward press is taken at the newest time.
  res = r.m.on_button(press(kUp, kT0));
  CHECK(is_set_level(res, 6));
  r.run_until(kT0 + sec(10) + sec(30) - 1);
  CHECK(r.brightness() == UiBrightness::Full);
  r.run_until(kT0 + sec(10) + sec(30));
  CHECK(r.brightness() == UiBrightness::Dim);
}

TEST_CASE("ui: a late poll walks the timers in order") {
  UiModel m;
  m.set_status(riding_status(), kT0);
  m.on_activity(ActivityEvent::BecameActive, kT0 + sec(1));  // wakes, LEVEL? for 15 s
  UiStatus s = riding_status();
  s.battery = BatteryState::WARNING;
  m.set_status(s, kT0 + sec(1));  // LOW BATTERY covers LEVEL?, whose 15 s already run
  CHECK(m.view().screen == UiScreen::LowBattery);
  UiResult res = m.poll(kT0 + sec(100));  // 5 s + 15 s + off at 61 s, all passed
  CHECK(res.view_changed);
  CHECK(res.brightness_changed);
  CHECK(m.view().screen == UiScreen::Off);
}

TEST_CASE("ui: 64-bit time near 2^40 works the same") {
  Rig r;
  const std::uint64_t t = (1ULL << 40) + 7;
  r.pulse(t);
  r.activity(ActivityEvent::BecameActive, t);
  r.run_until(t + sec(15) - 1);
  CHECK(r.screen() == UiScreen::LevelPrompt);
  r.run_until(t + sec(15));
  CHECK(r.screen() == UiScreen::Ride);
  r.run_until(t + sec(60));
  CHECK(r.screen() == UiScreen::Off);
}

TEST_CASE("ui: an hour of random inputs keeps every invariant after every step") {
  Rig r;
  std::uint32_t seed = 4242;
  auto next = [&seed](std::uint32_t n) {
    seed = seed * 1103515245u + 12345u;
    return ((seed >> 16) & 0x7fff) % n;
  };
  std::uint64_t t = kT0 + 1;
  std::set<UiScreen> seen;
  while (t < kT0 + sec(3600)) {
    t += ms(next(4000)) + 1;
    if (next(40) == 0) t += sec(90);  // now and then a pause long enough to go dark
    UiStatus s = r.status;
    switch (next(12)) {
      case 0: r.apply(r.button(press(next(2) ? kUp : kDown, t)), t); break;
      case 1: r.apply(r.button(repeat(next(2) ? kUp : kDown, t)), t); break;
      case 2: r.button(both(ButtonEventKind::BothHeld2s, t)); break;
      case 3: r.button(both(ButtonEventKind::BothReleased, t)); break;
      case 4: r.activity(next(2) ? ActivityEvent::BecameActive : ActivityEvent::BecameIdle, t); break;
      case 5:
        s.battery = next(3) == 0 ? BatteryState::WARNING : BatteryState::OK;
        r.set(s, t);
        break;
      case 6:
        s.trust = next(3) == 0 ? TrustState::CONFLICT : TrustState::ASSUMED;
        r.set(s, t);
        break;
      case 7:
        s.level = static_cast<std::uint8_t>(next(17));
        r.set(s, t);
        break;
      default: r.pulse(t); break;
    }
    seen.insert(r.screen());
    r.run_until(t + sec(1) + 1);  // and what the timers make of it
    t = r.now;
    seen.insert(r.screen());
  }
  r.button(both(ButtonEventKind::BothHeld10s, t + 1));
  CHECK(r.screen() == UiScreen::Off);
  CHECK(seen.size() == 6);
}

TEST_CASE("ui: a poll at the end of time returns; CHECK LEVEL has no timeout to reach") {
  UiModel m;
  m.on_pulse(kT0);
  UiStatus s = riding_status();
  s.trust = TrustState::CONFLICT;
  m.set_status(s, kT0);
  CHECK(m.view().screen == UiScreen::CheckLevel);
  m.poll(UINT64_MAX);
  CHECK(m.view().screen == UiScreen::Off);
}

// ---------------------------------------------------------------------------------------------
// Review fixes.

TEST_CASE("ui: a garbage status is clamped at the boundary: level, percent, cadence, enums") {
  Rig r;
  UiStatus s;
  s.level = 200;
  s.battery_percent = 250;
  s.cadence_rpm = 9999;
  s.trust = static_cast<TrustState>(77);
  s.battery = static_cast<BatteryState>(99);
  r.set(s, kT0 + sec(1));
  r.pulse(kT0 + sec(2));
  const UiView& v = r.m.view();
  CHECK(v.level == 0);  // out of range = no level
  CHECK(v.battery_percent == 100);
  CHECK(v.cadence_rpm == 250);
  CHECK(r.screen() == UiScreen::LowBattery);  // an unknown battery state counts as low
  r.button(press(kUp, kT0 + sec(3)));          // dismisses LOW BATTERY
  CHECK(is_set_level(r.button(press(kUp, kT0 + sec(4))), 1));
  s.level = 17;
  r.set(s, kT0 + sec(5));
  CHECK(r.m.view().level == 0);
  s.level = 16;
  r.set(s, kT0 + sec(6));
  CHECK(r.m.view().level == 16);
}

TEST_CASE("ui: a repeat never acts on LEVEL? that appeared mid-hold") {
  Rig r;
  r.pulse(kT0 + sec(1));
  const std::uint64_t t = kT0 + sec(2);
  CHECK(is_set_level(r.button(press(kUp, t)), 6));
  CHECK(is_set_level(r.button(repeat(kUp, t + ms(600))), 7));
  r.activity(ActivityEvent::BecameActive, t + ms(700));
  CHECK(r.screen() == UiScreen::LevelPrompt);
  CHECK(r.button(repeat(kUp, t + ms(850))).command == UiCommand::None);
  CHECK(r.button(repeat(kUp, t + ms(1100))).command == UiCommand::None);
  CHECK(r.screen() == UiScreen::LevelPrompt);
  CHECK(r.m.view().level == 7);
  CHECK(r.button(press(kUp, t + sec(2))).command == UiCommand::ConfirmLevel);  // a new press does
}

TEST_CASE("ui: a repeat never acts on CHECK LEVEL that appeared mid-hold") {
  Rig r;
  r.pulse(kT0 + sec(1));
  const std::uint64_t t = kT0 + sec(2);
  r.button(press(kDown, t));
  UiStatus s = r.status;
  s.trust = TrustState::CONFLICT;
  r.set(s, t + ms(300));
  CHECK(r.button(repeat(kDown, t + ms(600))).command == UiCommand::None);
  CHECK(r.screen() == UiScreen::CheckLevel);
}

TEST_CASE("ui: a repeat never dismisses LOW BATTERY that appeared mid-hold") {
  Rig r;
  r.pulse(kT0 + sec(1));
  const std::uint64_t t = kT0 + sec(2);
  r.button(press(kDown, t));
  UiStatus s = r.status;
  s.battery = BatteryState::WARNING;
  r.set(s, t + ms(300));
  CHECK(r.button(repeat(kDown, t + ms(600))).command == UiCommand::None);
  CHECK(r.screen() == UiScreen::LowBattery);
  CHECK(r.brightness() == UiBrightness::Full);
}

TEST_CASE("ui: a rejected SetLevel heals at the next set_status") {
  Rig r;
  r.pulse(kT0 + sec(1));
  CHECK(is_set_level(r.button(press(kUp, kT0 + sec(2))), 6));
  CHECK(r.m.view().level == 6);
  UiResult res = r.set(r.status, kT0 + sec(2));  // the app rejected it: still level 5
  CHECK(r.m.view().level == 5);
  CHECK(res.view_changed);
  CHECK(is_set_level(r.button(press(kUp, kT0 + sec(3))), 6));
}

TEST_CASE("ui: LOW BATTERY covered by INFO still shows its full 5 s afterwards") {
  Rig r;
  r.pulse(kT0);
  const std::uint64_t t = kT0 + sec(1);
  r.button(both(ButtonEventKind::BothHeld2s, t));  // INFO until t + 10 s
  UiStatus s = r.status;
  s.battery = BatteryState::WARNING;
  r.set(s, t + sec(1));
  r.button(both(ButtonEventKind::BothReleased, t + sec(2)));
  r.run_until(t + sec(10) - 1);
  CHECK(r.screen() == UiScreen::Info);
  r.run_until(t + sec(10));
  CHECK(r.screen() == UiScreen::LowBattery);
  r.run_until(t + sec(15) - 1);
  CHECK(r.screen() == UiScreen::LowBattery);
  r.run_until(t + sec(15));
  CHECK(r.screen() == UiScreen::Ride);
}

TEST_CASE("ui: LEVEL? covered by LOW BATTERY pauses and is shown 15 s in all") {
  Rig r;
  const std::uint64_t t = kT0 + sec(1);
  r.pulse(t);
  r.activity(ActivityEvent::BecameActive, t);  // LEVEL? from t
  UiStatus s = r.status;
  s.battery = BatteryState::WARNING;
  r.set(s, t + sec(3));  // covers it after 3 s, for 5 s
  r.run_until(t + sec(8) - 1);
  CHECK(r.screen() == UiScreen::LowBattery);
  r.run_until(t + sec(8));
  CHECK(r.screen() == UiScreen::LevelPrompt);  // 12 s left
  r.run_until(t + sec(20) - 1);
  CHECK(r.screen() == UiScreen::LevelPrompt);
  r.run_until(t + sec(20));
  CHECK(r.screen() == UiScreen::Ride);
}

TEST_CASE("ui: near 2^64 deadlines saturate: Full stays Full, a poll at the end returns") {
  Rig r;
  const std::uint64_t end = UINT64_MAX;
  r.now = end - 6000;
  r.button(press(kUp, end - 5000));
  CHECK(r.brightness() == UiBrightness::Full);
  r.button(press(kUp, end - 4000));
  CHECK(r.brightness() == UiBrightness::Full);
  r.m.poll(end);
  check_invariants(r.m.view());
  CHECK(r.screen() == UiScreen::Ride);
  CHECK(r.m.ticks_until_deadline(end) == kNoDeadline);
}

TEST_CASE("ui: a zero configuration cannot hang (periods are at least one tick)") {
  UiConfig zero;
  zero.full_ticks = 0;
  zero.off_ticks = 0;
  zero.prompt_ticks = 0;
  zero.low_battery_ticks = 0;
  zero.info_ticks = 0;
  zero.info_to_bootloader_ticks = 0;
  zero.countdown_ticks = 0;
  zero.shift_ticks = 0;
  UiModel m(zero);
  m.on_pulse(kT0);
  m.on_activity(ActivityEvent::BecameActive, kT0);
  m.on_button(press(kUp, kT0 + 1));
  m.on_button(both(ButtonEventKind::BothHeld2s, kT0 + 2));
  m.poll(kT0 + 1000);
  check_invariants(m.view());
  CHECK(m.view().screen == UiScreen::Off);
}

// ---------------------------------------------------------------------------------------------
// Motion (R5): the boot mark and the "connected" confirmation.

namespace {
// The boot mark's frames as the app would draw them: every poll at a deadline and its view.
struct Frames {
  std::vector<std::uint64_t> at;
  std::vector<UiView> views;
};

Frames boot_frames(Rig& r, std::uint64_t boot_at, std::uint64_t until) {
  Frames f;
  const UiResult first = r.take(r.m.on_boot(boot_at));
  if (first.view_changed) {
    f.at.push_back(boot_at);
    f.views.push_back(r.m.view());
  }
  r.now = boot_at;
  for (;;) {
    const std::uint64_t d = r.m.ticks_until_deadline(r.now);
    if (d == kNoDeadline || r.now + d > until) break;
    r.now += d;
    if (r.take(r.m.poll(r.now)).view_changed) {
      f.at.push_back(r.now);
      f.views.push_back(r.m.view());
    }
  }
  return f;
}

UiStatus subscribed(UiStatus s, bool on = true) {
  s.ble_connected = true;
  s.ble_subscribed = on;
  return s;
}
}  // namespace

TEST_CASE("ui: the boot mark shows the name dimmed in a few frames, then the display goes dark") {
  Rig r;
  const UiConfig cfg;
  const std::uint64_t t = kT0;
  const Frames f = boot_frames(r, t, t + sec(10));
  // kBootSteps frames of the wipe, then the frame that switches it off: each a real redraw.
  REQUIRE(f.views.size() == kBootSteps + 1u);
  for (std::uint8_t i = 0; i < kBootSteps; ++i) {
    CAPTURE(i);
    CHECK(f.views[i].screen == UiScreen::Boot);
    CHECK(f.views[i].brightness == UiBrightness::Dim);
    CHECK(f.views[i].boot_step == i);
    CHECK(f.at[i] == t + i * cfg.boot_step_ticks);
  }
  CHECK(f.views.back().screen == UiScreen::Off);
  CHECK(f.views.back().brightness == UiBrightness::Off);
  CHECK(f.at.back() == t + cfg.boot_ticks);  // at the tick, not one later
  // Afterwards nothing moves while idle: no deadline at all.
  CHECK(r.m.ticks_until_deadline(r.now) == kNoDeadline);
}

TEST_CASE("ui: a press during the boot mark only wakes the display, a pulse wakes it dimmed") {
  {
    Rig r;
    r.take(r.m.on_boot(kT0));
    CHECK(r.screen() == UiScreen::Boot);
    const UiResult wake = r.button(press(kUp, kT0 + ms(500)));
    CHECK(wake.command == UiCommand::None);  // U7: the level does not change
    CHECK(wake.brightness_changed);
    CHECK(r.screen() == UiScreen::Ride);
    CHECK(r.brightness() == UiBrightness::Full);
    CHECK(r.m.view().boot_step == 0);
    // The next press steps, at once.
    CHECK(is_set_level(r.button(press(kUp, kT0 + ms(900))), 6));
    // The boot mark never returns: at its old end the ride screen stays.
    r.run_until(kT0 + sec(2));
    CHECK(r.screen() == UiScreen::Ride);
  }
  {
    Rig r;
    r.take(r.m.on_boot(kT0));
    r.pulse(kT0 + ms(100));
    CHECK(r.screen() == UiScreen::Ride);
    CHECK(r.brightness() == UiBrightness::Dim);
  }
}

TEST_CASE("ui: a boot while the display is already on shows no boot mark") {
  Rig r;
  r.pulse(kT0 + 1);
  const UiResult res = r.take(r.m.on_boot(kT0 + 2));
  CHECK_FALSE(res.view_changed);
  CHECK(r.screen() == UiScreen::Ride);
}

TEST_CASE("ui: a Watch subscribing while the display is on: check, then CONNECTED, then the marks again") {
  Rig r;
  const UiConfig cfg;
  r.pulse(kT0 + 10);
  const std::uint64_t t = kT0 + sec(1);
  const UiResult first = r.set(subscribed(r.status), t);
  CHECK(first.view_changed);
  CHECK(r.m.view().connected_step == 1);
  CHECK(r.m.ticks_until_deadline(t) == cfg.connected_step_ticks);
  r.run_until(t + cfg.connected_step_ticks);
  CHECK(r.m.view().connected_step == 2);
  r.run_until(t + cfg.connected_ticks - 1);
  CHECK(r.m.view().connected_step == 2);
  r.run_until(t + cfg.connected_ticks);
  CHECK(r.m.view().connected_step == 0);
  // Staying subscribed shows it once only; a status repeated every second changes nothing.
  CHECK_FALSE(r.set(subscribed(r.status), t + sec(3)).view_changed);
  CHECK(r.m.view().connected_step == 0);
}

TEST_CASE("ui: the confirmation never delays a level change and ends with the subscription or the display") {
  Rig r;
  const UiConfig cfg;
  r.button(press(kUp, kT0 + 10));  // wake
  r.set(subscribed(r.status), kT0 + sec(1));
  CHECK(r.m.view().connected_step == 1);
  // A press mid-confirmation steps the level in the same call; the confirmation carries on.
  const UiResult step = r.button(press(kUp, kT0 + sec(1) + ms(50)));
  CHECK(is_set_level(step, 6));
  CHECK(step.view_changed);
  CHECK(r.m.view().level == 6);
  CHECK(r.m.view().connected_step == 1);
  r.apply(step, kT0 + sec(1) + ms(50));
  // Unsubscribing ends it at once.
  CHECK(r.set(subscribed(r.status, false), kT0 + sec(1) + ms(60)).view_changed);
  CHECK(r.m.view().connected_step == 0);
  // Subscribing again shows it again.
  r.set(subscribed(r.status), kT0 + sec(2));
  CHECK(r.m.view().connected_step == 1);
  // The display going off ends it, and a later wake does not bring it back.
  Rig q;
  q.pulse(kT0 + 10);
  q.set(subscribed(q.status), kT0 + 10 + cfg.off_ticks - ms(500));
  CHECK(q.m.view().connected_step == 1);
  q.run_until(kT0 + 10 + cfg.off_ticks);
  CHECK(q.screen() == UiScreen::Off);
  q.pulse(kT0 + 10 + cfg.off_ticks + ms(100));
  CHECK(q.screen() == UiScreen::Ride);
  CHECK(q.m.view().connected_step == 0);
}

TEST_CASE("ui: a Watch subscribing while the display is off shows nothing, then or at the next wake") {
  Rig r;
  const UiResult res = r.set(subscribed(r.status), kT0 + sec(1));
  CHECK_FALSE(res.view_changed);
  CHECK(r.m.ticks_until_deadline(r.now) == kNoDeadline);
  r.pulse(kT0 + sec(1) + ms(10));
  CHECK(r.screen() == UiScreen::Ride);
  CHECK(r.m.view().connected_step == 0);
  CHECK(r.m.view().ble_connected);
}

TEST_CASE("ui: the confirmation shows only on the screens with the status marks") {
  Rig r;
  r.pulse(kT0 + 10);
  r.set(subscribed(r.status, false), kT0 + 15);  // connected, not yet subscribed
  r.button(both(ButtonEventKind::BothHeld2s, kT0 + 20));
  r.button(both(ButtonEventKind::BothReleased, kT0 + 30));
  CHECK(r.screen() == UiScreen::Info);
  const UiResult res = r.set(subscribed(r.status), kT0 + sec(1));
  CHECK_FALSE(res.view_changed);
  CHECK(r.m.view().connected_step == 0);
  // No deadline is spent on it meanwhile: the next one is INFO's end, 10 s after it began.
  const UiConfig cfg;
  CHECK(r.m.ticks_until_deadline(kT0 + sec(1)) == kT0 + 20 + cfg.info_ticks - (kT0 + sec(1)));
}

TEST_CASE("ui: zero or huge animation periods cannot hang or overflow") {
  UiConfig odd;
  odd.boot_ticks = kNoDeadline;
  odd.boot_step_ticks = 0;
  odd.connected_ticks = 0;
  odd.connected_step_ticks = kNoDeadline;
  UiModel m(odd);
  m.on_boot(kT0);
  CHECK(m.view().screen == UiScreen::Boot);
  CHECK(m.ticks_until_deadline(kT0) == 1);
  m.poll(kT0 + 3);
  CHECK(m.view().boot_step == kBootSteps - 1);
  CHECK(m.ticks_until_deadline(kT0 + 3) == kNoDeadline);  // the end of time never comes
  UiConfig big;
  big.boot_ticks = kNoDeadline;
  big.boot_step_ticks = kNoDeadline / 2;
  UiModel b(big);
  b.on_boot(kNoDeadline / 2 + 5);
  CHECK(b.ticks_until_deadline(kNoDeadline / 2 + 5) == kNoDeadline);
  UiModel z(odd);
  z.on_pulse(kT0);
  UiStatus s;
  s.ble_subscribed = true;
  z.set_status(s, kT0 + 1);
  CHECK(z.view().connected_step == 0);  // zero length: never shown
}

TEST_CASE("ui: the confirmation's timing in absolute terms: second frame at 120 ms, gone at 2.0 s") {
  // Pinned in seconds, not through UiConfig, so a change of the defaults is a visible change of the look.
  Rig r;
  r.pulse(kT0 + 10);
  const std::uint64_t t = kT0 + sec(1);
  r.set(subscribed(r.status), t);
  r.run_until(t + ms(119));
  CHECK(r.m.view().connected_step == 1);  // the check alone
  r.run_until(t + ms(120));
  CHECK(r.m.view().connected_step == 2);  // the check and "CONNECTED"
  r.run_until(t + ms(1900));
  CHECK(r.m.view().connected_step == 2);
  r.run_until(t + sec(2) - 1);
  CHECK(r.m.view().connected_step == 2);
  r.run_until(t + sec(2));
  CHECK(r.m.view().connected_step == 0);  // the status marks again, at 2.0 s exactly
}

TEST_CASE("ui: the boot mark's timing in absolute terms: steps 80 ms apart, dark at 1.5 s") {
  Rig r;
  r.take(r.m.on_boot(kT0));
  r.now = kT0;
  r.run_until(kT0 + ms(80) - 1);
  CHECK(r.m.view().boot_step == 0);
  r.run_until(kT0 + ms(80));
  CHECK(r.m.view().boot_step == 1);
  r.run_until(kT0 + sec(1) + ms(500) - 1);
  CHECK(r.screen() == UiScreen::Boot);
  CHECK(r.m.view().boot_step == kBootSteps - 1);
  r.run_until(kT0 + sec(1) + ms(500));
  CHECK(r.screen() == UiScreen::Off);
}

// ---- Mutation campaign (docs/mutation-report.md) ---------------------------------------------------

// Architecture 3.4.1 "Pixel shift": one pixel once per minute while on, cycling through the 4 offsets
// of a 2 x 2 square and wrapping. The order of the offsets is not specified, so it is not pinned.
TEST_CASE("ui_model: D15 the pixel shift moves one pixel per minute, visits all four offsets and wraps") {
  Rig r;
  r.button(press(kUp, kT0 + 1));  // wake
  const std::uint64_t t0 = kT0 + 1;
  std::vector<std::pair<int, int>> seen;
  for (int step = 0; step < 9; ++step) {
    for (int p = 0; p < 6; ++p) {  // pulses keep the display on
      r.pulse(t0 + sec(60) * static_cast<std::uint64_t>(step) + sec(10) * static_cast<std::uint64_t>(p));
    }
    seen.emplace_back(r.m.view().shift_x, r.m.view().shift_y);
  }
  CHECK(seen[0] == std::make_pair(0, 0));
  std::set<std::pair<int, int>> first_cycle(seen.begin(), seen.begin() + 4);
  CHECK(first_cycle.size() == 4);  // all four offsets of the square
  for (std::size_t k = 1; k < seen.size(); ++k) {
    CAPTURE(k);
    const int dx = seen[k].first - seen[k - 1].first;
    const int dy = seen[k].second - seen[k - 1].second;
    CHECK(dx * dx + dy * dy == 1);  // one pixel per step
    if (k >= 4) CHECK(seen[k] == seen[k - 4]);  // a cycle of four, wrapping
  }
}

TEST_CASE("ui_model: D15 the shift does not step at the moment the display goes off") {
  Rig r;
  r.button(press(kUp, kT0));  // wake: off and the next shift both fall due 60 s later
  r.run_until(kT0 + sec(61));
  REQUIRE(r.m.view().screen == UiScreen::Off);
  r.button(press(kUp, kT0 + sec(70)));
  CHECK(r.m.view().shift_x == 0);
  CHECK(r.m.view().shift_y == 0);
}

TEST_CASE("ui_model: a shift period of 0 is treated as one tick (no endless loop)") {
  UiConfig cfg;
  cfg.shift_ticks = 0;
  UiModel m(cfg);
  m.set_status(riding_status(), kT0);
  m.on_button(press(kUp, kT0));
  m.poll(kT0 + 100);
  CHECK(m.view().screen != UiScreen::Off);
  check_invariants(m.view());
}

TEST_CASE("ui_model: U32 an INFO timeout that spans a pixel shift in one poll still ends on time") {
  UiModel m;
  m.set_status(riding_status(), kT0);
  m.on_button(press(kUp, kT0));                                 // wake; first shift at +60 s
  m.on_button(both(ButtonEventKind::BothHeld2s, kT0 + sec(53)));   // INFO for 10 s
  m.on_button(both(ButtonEventKind::BothReleased, kT0 + sec(55)));
  m.poll(kT0 + sec(64));  // one poll across the shift (60 s) and the end of INFO (63 s)
  CHECK(m.view().screen == UiScreen::Ride);
}

TEST_CASE("ui_model: U12 the countdown's deadlines: it starts 5 s before the restart, then every second") {
  UiModel m;
  m.set_status(riding_status(), kT0);
  m.on_button(press(kUp, kT0));
  const std::uint64_t t = kT0 + sec(1);
  m.on_button(both(ButtonEventKind::BothHeld2s, t));  // the restart is due 8 s later
  CHECK(m.ticks_until_deadline(t) == sec(3));
  m.poll(t + sec(3));
  CHECK(m.view().bootloader_countdown_s == 5);
  CHECK(m.ticks_until_deadline(t + sec(3)) == sec(1));
}

TEST_CASE("ui_model: U36 a message that appears mid-hold consumes the rest of it; each repeat keeps it bright") {
  Rig r;
  r.button(press(kUp, kT0));  // wake
  const std::uint64_t t1 = kT0 + sec(1);
  REQUIRE(r.button(press(kDown, t1)).command == UiCommand::SetLevel);
  REQUIRE(r.button(repeat(kDown, t1 + ms(600))).command == UiCommand::SetLevel);
  UiStatus low = r.status;
  low.battery = BatteryState::WARNING;  // LOW BATTERY appears in the middle of the hold
  r.set(low, t1 + ms(700));
  REQUIRE(r.m.view().screen == UiScreen::LowBattery);
  int steps = 0;
  for (std::uint64_t t = t1 + ms(850); t < t1 + sec(40); t += ms(250)) {
    steps += r.button(repeat(kDown, t)).command == UiCommand::SetLevel ? 1 : 0;
  }
  CHECK(steps == 0);  // also after the message has gone (5 s)
  CHECK(r.m.view().brightness == UiBrightness::Full);
}

// ---- Mutation campaign (after the screens redesign): boot mark and confirmation edges ------------------------------

TEST_CASE("ui: the confirmation shows on LEVEL? and CHECK LEVEL as on the ride screen") {
  {
    Rig r;
    r.pulse(kT0 + 10);
    r.activity(ActivityEvent::BecameActive, kT0 + 20);
    CHECK(r.screen() == UiScreen::LevelPrompt);
    r.set(subscribed(r.status), kT0 + sec(1));
    CHECK(r.screen() == UiScreen::LevelPrompt);
    CHECK(r.m.view().connected_step == 1);
  }
  {
    Rig r;
    r.pulse(kT0 + 10);
    UiStatus s = r.status;
    s.trust = TrustState::CONFLICT;
    r.set(s, kT0 + 20);
    CHECK(r.screen() == UiScreen::CheckLevel);
    r.set(subscribed(s), kT0 + sec(1));
    CHECK(r.screen() == UiScreen::CheckLevel);
    CHECK(r.m.view().connected_step == 1);
  }
}

TEST_CASE("ui: nothing is confirmed at tick 0 without a subscription (a wake or an unsubscribe at the first tick)") {
  UiModel m{UiConfig()};
  m.on_pulse(0);
  CHECK(m.view().screen == UiScreen::Ride);
  CHECK(m.view().connected_step == 0);
  UiStatus s;
  s.ble_connected = true;
  m.set_status(s, 0);
  CHECK(m.view().connected_step == 0);
  s.ble_subscribed = true;
  m.set_status(s, 0);
  CHECK(m.view().connected_step == 1);  // a real subscription at tick 0 is shown
}

TEST_CASE("ui: a wake ends the boot mark for good, even when the display goes dark before the mark would have") {
  UiConfig cfg;
  cfg.full_ticks = ms(100);
  cfg.off_ticks = ms(200);  // shorter than the 1.5 s boot mark
  Rig r(cfg);
  r.take(r.m.on_boot(kT0));
  CHECK(r.screen() == UiScreen::Boot);
  r.button(press(kUp, kT0 + ms(50)));  // wake
  CHECK(r.screen() == UiScreen::Ride);
  r.run_until(kT0 + ms(50) + cfg.off_ticks);
  CHECK(r.screen() == UiScreen::Off);
  r.run_until(kT0 + ms(600));  // still inside the old boot mark
  CHECK(r.screen() == UiScreen::Off);
  CHECK(r.m.ticks_until_deadline(r.now) == kNoDeadline);
}

TEST_CASE("ui: a confirmation step of zero ticks is one tick, never a division by zero") {
  UiConfig cfg;
  cfg.connected_ticks = sec(1);
  cfg.connected_step_ticks = 0;
  Rig r(cfg);
  r.pulse(kT0 + 10);
  const std::uint64_t t = kT0 + 100;
  r.set(subscribed(r.status), t);
  CHECK(r.m.view().connected_step == 1);
  CHECK(r.m.ticks_until_deadline(t) == 1);
  r.run_until(t + 1);
  CHECK(r.m.view().connected_step == 2);
  r.run_until(t + sec(1));
  CHECK(r.m.view().connected_step == 0);
}

TEST_CASE("ui: the last frame boundary of a boot mark with steps of half the end of time is kept") {
  UiConfig big;
  big.boot_ticks = kNoDeadline;
  big.boot_step_ticks = kNoDeadline / 2;
  UiModel m(big);
  m.on_boot(0);
  m.poll(kNoDeadline / 2);  // the second frame: the third starts 2 * (kNoDeadline / 2) = kNoDeadline - 1 later
  CHECK(m.view().boot_step == 1);
  CHECK(m.ticks_until_deadline(kNoDeadline / 2) == kNoDeadline - 1 - kNoDeadline / 2);
}

// ---- The celebration (FW3.14): two raised hands in place of the ride screen ------------------------------------

namespace {
// The display on, the ride screen on top (pedalling keeps it on, dimmed), at kT0 + 1 s.
Rig riding() {
  Rig r;
  r.pulse(kT0 + sec(1));
  REQUIRE(r.screen() == UiScreen::Ride);
  return r;
}
}  // namespace

TEST_CASE("ui: a celebration on the ride screen: one frame per step, 250 ms apart, the ride screen after 2.0 s") {
  Rig r = riding();
  const std::uint64_t t = kT0 + sec(2);
  const UiResult start = r.celebrate(t);
  CHECK(start.view_changed);
  CHECK(start.celebration_started);  // the app starts the 10-minute cooldown on this (grip_touch.h)
  CHECK_FALSE(start.brightness_changed);  // the current brightness: no wake, no change
  CHECK(r.screen() == UiScreen::Celebrate);
  CHECK(r.m.view().celebrate_step == 0);
  CHECK(r.m.ticks_until_deadline(t) == ms(250));
  const std::size_t before = r.results.size();
  r.run_until(t + sec(2) - 1);
  CHECK(r.screen() == UiScreen::Celebrate);
  CHECK(r.m.view().celebrate_step == kCelebrateSteps - 1);
  r.run_until(t + sec(2));
  CHECK(r.screen() == UiScreen::Ride);
  CHECK(r.m.view().celebrate_step == 0);
  // Pinned in absolute terms: the steps at 250, 500, ... 1750 ms, the ride screen at 2000 ms, each one redraw.
  std::size_t redraws = 0;
  for (std::size_t i = before; i < r.results.size(); ++i) redraws += r.results[i].view_changed ? 1 : 0;
  CHECK(redraws == kCelebrateSteps);  // 7 steps after the first, and the return
  // Nothing more is due for it.
  CHECK(r.m.ticks_until_deadline(r.now) > sec(10));
}

TEST_CASE("ui: between its steps the celebration is never redrawn, whatever the status does") {
  Rig r = riding();
  const std::uint64_t t = kT0 + sec(2);
  r.celebrate(t);
  UiStatus s = r.status;
  s.cadence_rpm = 77;
  s.power_w = 144;
  s.power_valid = true;
  s.battery_percent = 12;
  s.ble_connected = true;
  CHECK_FALSE(r.set(s, t + ms(100)).view_changed);
  CHECK(r.m.view().cadence_rpm == 77);  // kept in the view for the ride screen
  CHECK(r.m.ticks_until_deadline(t + ms(100)) == ms(250) - ms(100));
  r.run_until(t + ms(250));
  CHECK(r.results.back().view_changed);
  r.run_until(t + sec(2));
  CHECK(r.results.back().view_changed);
  CHECK(r.screen() == UiScreen::Ride);
}

TEST_CASE("ui: a celebration with the display off is skipped, not queued, and wakes nothing") {
  Rig r;
  const UiResult res = r.celebrate(kT0 + sec(1));
  CHECK_FALSE(res.view_changed);
  CHECK_FALSE(res.celebration_started);  // not shown: the cooldown must not start
  CHECK_FALSE(res.brightness_changed);
  CHECK(r.screen() == UiScreen::Off);
  CHECK(r.m.ticks_until_deadline(r.now) == kNoDeadline);  // no wake-up for it
  r.pulse(kT0 + sec(1) + ms(100));
  CHECK(r.screen() == UiScreen::Ride);  // the next wake shows the ride screen, not the hands
  r.run_until(kT0 + sec(5));
  for (const UiResult& x : r.results) CHECK(x.command == UiCommand::None);
  CHECK(r.screen() == UiScreen::Ride);
}

TEST_CASE("ui: a celebration under a message is skipped, not queued") {
  for (const Start start : {Start::Prompt, Start::Info, Start::LowBattery, Start::CheckLevel}) {
    CAPTURE(static_cast<int>(start));
    Rig r = enter(start);
    const UiScreen message = r.screen();
    REQUIRE(message != UiScreen::Ride);
    const UiResult res = r.celebrate(r.now + 1);
    CHECK_FALSE(res.view_changed);
    CHECK_FALSE(res.celebration_started);
    CHECK(r.screen() == message);
    // Closing the message by a press brings the ride screen back, not the hands.
    const UiResult close = r.button(press(kUp, r.now + ms(100)));
    r.apply(close, r.now);
    if (r.screen() != UiScreen::Ride) continue;  // INFO closes, LOW BATTERY may follow: not the hands either
    CHECK(r.screen() == UiScreen::Ride);
    r.run_until(r.now + ms(500));
    CHECK(r.screen() == UiScreen::Ride);
  }
}

TEST_CASE("ui: a celebration neither wakes the display nor keeps it on") {
  const UiConfig cfg;
  Rig with = riding();
  Rig without = riding();
  const std::uint64_t off_at = kT0 + sec(1) + cfg.off_ticks;
  with.celebrate(off_at - sec(3));
  with.run_until(off_at - 1);
  without.run_until(off_at - 1);
  CHECK(with.screen() == UiScreen::Ride);
  CHECK(with.brightness() == without.brightness());
  with.run_until(off_at);
  without.run_until(off_at);
  CHECK(with.screen() == UiScreen::Off);
  CHECK(without.screen() == UiScreen::Off);
}

TEST_CASE("ui: the display going off ends a celebration for good") {
  const UiConfig cfg;
  Rig r = riding();
  const std::uint64_t off_at = kT0 + sec(1) + cfg.off_ticks;
  r.celebrate(off_at - sec(1));
  CHECK(r.screen() == UiScreen::Celebrate);
  r.run_until(off_at);
  CHECK(r.screen() == UiScreen::Off);
  CHECK(r.m.ticks_until_deadline(r.now) == kNoDeadline);
  r.pulse(off_at + ms(100));
  CHECK(r.screen() == UiScreen::Ride);  // a wake does not continue it
  r.run_until(off_at + sec(2));
  CHECK(r.screen() == UiScreen::Ride);
}

TEST_CASE("ui: a press ends a celebration at once and then acts as usual") {
  Rig r = riding();
  const std::uint64_t t = kT0 + sec(2);
  r.celebrate(t);
  REQUIRE(r.screen() == UiScreen::Celebrate);
  // The display was on (dimmed by pedalling): the press steps the level, as on the ride screen.
  const UiResult up = r.button(press(kUp, t + ms(600)));
  CHECK(r.screen() == UiScreen::Ride);
  CHECK(up.view_changed);
  CHECK(is_set_level(up, 6));
  r.apply(up, t + ms(600));
  r.run_until(t + sec(3));
  CHECK(r.screen() == UiScreen::Ride);
  // Both buttons held: INFO, at once.
  Rig q = riding();
  q.celebrate(t);
  q.button(both(ButtonEventKind::BothHeld2s, t + ms(300)));
  CHECK(q.screen() == UiScreen::Info);
}

TEST_CASE("ui: a message raised during a celebration ends it; the hands do not come back after it") {
  Rig r = riding();
  const std::uint64_t t = kT0 + sec(2);
  r.celebrate(t);
  UiStatus s = r.status;
  s.battery = BatteryState::WARNING;
  CHECK(r.set(s, t + ms(300)).view_changed);
  CHECK(r.screen() == UiScreen::LowBattery);
  const UiConfig cfg;
  r.run_until(t + ms(300) + cfg.low_battery_ticks);
  CHECK(r.screen() == UiScreen::Ride);
  // A ride start (LEVEL?) does the same.
  Rig q = riding();
  q.celebrate(t);
  q.activity(ActivityEvent::BecameActive, t + ms(10));
  CHECK(q.screen() == UiScreen::LevelPrompt);
  q.button(press(kUp, t + ms(500)));
  CHECK(q.screen() == UiScreen::Ride);
}

TEST_CASE("ui: celebration periods of zero or the end of time cannot hang or overflow") {
  UiConfig odd;
  odd.celebrate_ticks = kNoDeadline;
  odd.celebrate_step_ticks = 0;
  UiModel m(odd);
  m.on_pulse(kT0);
  m.on_celebrate(kT0 + 1);
  CHECK(m.view().screen == UiScreen::Celebrate);
  CHECK(m.ticks_until_deadline(kT0 + 1) == 1);
  m.poll(kT0 + 100);
  CHECK(m.view().celebrate_step == kCelebrateSteps - 1);
  UiConfig none;
  none.celebrate_ticks = 0;
  UiModel z(none);
  z.on_pulse(kT0);
  const UiResult zero = z.on_celebrate(kT0 + 1);
  CHECK_FALSE(zero.view_changed);  // zero length: never shown
  CHECK_FALSE(zero.celebration_started);
  CHECK(z.view().screen == UiScreen::Ride);
}
