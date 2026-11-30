// AppCore with the grips (FW3.14): GripEdge -> GripTouch -> the celebration on the ride screen; GripPower follows
// ACTIVE. The performance budget of tasks/todo.md (FW3.18 work order) is pinned here: one frame per animation step
// and none between, no frame for a grip edge that starts no celebration, no deadline or wake-up while IDLE or with
// the display off. And nothing about the grips leaves the device: the notifications and the journal are the same
// byte for byte with and without grip activity.
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

#include "scenario.h"
#include "third_party/doctest.h"

using namespace scn;

namespace {

constexpr std::uint64_t kStep = kSec / 4;  // UiConfig::celebrate_step_ticks

// A ride with a stored level: pedalling at 80 rpm, the Watch subscribed, LEVEL? confirmed by a press, so the ride
// screen is on top.
void ride_on_screen(Sim& s) {
  s.boot(product_boot(8));
  s.start_pedalling(80);
  s.idle(2 * kSec);
  REQUIRE(s.core.state() == DeviceState::Active);
  s.connect(1);
  s.press(ButtonId::Up);
  REQUIRE(s.core.ui_view().screen == UiScreen::Ride);
}

// Celebrations whose first frame was sent at or after frames_seen[from].
std::vector<std::uint64_t> celebrations(const Sim& s, std::size_t from = 0) {
  std::vector<std::uint64_t> starts;
  for (std::size_t i = from; i < s.frames_seen.size(); ++i) {
    const bool shown = s.frames_seen[i].screen == UiScreen::Celebrate;
    const bool before = i > 0 && s.frames_seen[i - 1].screen == UiScreen::Celebrate;
    if (shown && !before) starts.push_back(s.frames_seen[i].t);
  }
  return starts;
}

// What leaves the device or is stored: every command except the display, the timer and the grip board's power.
std::vector<Logged> outside(const Sim& s) {
  std::vector<Logged> v;
  for (const Logged& l : s.log) {
    switch (l.c.type) {
      case CommandType::DisplayFrame:
      case CommandType::DisplayPower:
      case CommandType::ArmTimer:
      case CommandType::GripPower:
        break;
      default:
        v.push_back(l);
    }
  }
  return v;
}

bool same_bytes(const std::vector<Logged>& a, const std::vector<Logged>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (a[i].t != b[i].t || std::memcmp(&a[i].c, &b[i].c, sizeof(Command)) != 0) return false;
  }
  return true;
}

}  // namespace

TEST_CASE("app_grip: a 10 Hz pulse train during a ride shows the animation once, one frame per step") {
  Sim s;
  ride_on_screen(s);
  const std::size_t f0 = s.frames_seen.size();
  const std::uint64_t t0 = s.now;
  s.grip_train(30);  // both hands on for 3 s
  s.idle(3 * kSec);
  const std::vector<std::uint64_t> shown = celebrations(s, f0);
  REQUIRE(shown.size() == 1);
  const std::uint64_t tc = shown[0];
  // Touched on the 8th pulse: 0.8 s after the first edge was due (one spacing after t0).
  CHECK(tc == t0 + 8 * 100 * kMs);
  // Exactly one frame per step, at the step's time, none in between, then the ride screen at 2.0 s.
  std::vector<Sim::FrameSeen> during;
  for (std::size_t i = f0; i < s.frames_seen.size(); ++i) {
    if (s.frames_seen[i].t >= tc && s.frames_seen[i].t <= tc + 2 * kSec) during.push_back(s.frames_seen[i]);
  }
  REQUIRE(during.size() == kCelebrateSteps + 1);
  for (std::uint8_t k = 0; k < kCelebrateSteps; ++k) {
    CHECK(during[k].screen == UiScreen::Celebrate);
    CHECK(during[k].celebrate_step == k);
    CHECK(during[k].t == tc + k * kStep);
  }
  CHECK(during.back().screen == UiScreen::Ride);
  CHECK(during.back().t == tc + 2 * kSec);
  // The grip edges cost one frame in all: the one that started the celebration.
  CHECK(s.grip_frames == 1);
  CHECK(s.display == UiBrightness::Full);  // the brightness it had: not changed by the celebration
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_grip: a second hold within 10 minutes shows nothing and costs no frame; at 11 minutes it shows") {
  Sim s;
  ride_on_screen(s);
  const std::size_t f0 = s.frames_seen.size();
  s.grip_train(20);
  s.idle(5 * kSec);
  REQUIRE(celebrations(s, f0).size() == 1);
  const std::uint64_t first = celebrations(s, f0)[0];
  // Hands off, then on again 2 minutes later: no celebration, and the edges draw nothing.
  s.idle(2 * kMin);
  const std::size_t f1 = s.frames_seen.size();
  const std::uint32_t grip_frames = s.grip_frames;
  s.grip_train(30);
  s.idle(3 * kSec);
  CHECK(celebrations(s, f1).empty());
  CHECK(s.grip_frames == grip_frames);
  CHECK(s.core.ui_view().screen == UiScreen::Ride);
  // 11 minutes after the first one: shown again, once.
  s.advance_to(first + 11 * kMin);
  REQUIRE(s.core.state() == DeviceState::Active);
  const std::size_t f2 = s.frames_seen.size();
  s.grip_train(20);
  s.idle(3 * kSec);
  CHECK(celebrations(s, f2).size() == 1);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_grip: hands off shows nothing, and a line that only goes high or stays low is no touch") {
  Sim s;
  ride_on_screen(s);
  const std::size_t f0 = s.frames_seen.size();
  s.idle(30 * kSec);
  s.send(GripEdge{false});
  s.idle(5 * kSec);
  s.send(GripEdge{true});  // stuck low for 5 s: one pulse, no run
  s.idle(5 * kSec);
  s.send(GripEdge{false});
  s.idle(5 * kSec);
  CHECK(celebrations(s, f0).empty());
  CHECK(s.grip_frames == 0);
  CHECK_FALSE(s.core.grip().touched());
}

TEST_CASE("app_grip: edges while IDLE are ignored: no touch, no frame, no wake-up, the board stays off") {
  Sim s;
  s.boot(product_boot(8));
  s.idle(3 * kSec);  // the boot mark ends: dark
  REQUIRE(s.display == UiBrightness::Off);
  const std::uint32_t frames = s.frames;
  const std::uint32_t wakes = s.deadline_ticks;
  s.grip_train(40);
  s.idle(5 * kSec);
  CHECK(s.frames == frames);
  CHECK(s.deadline_ticks == wakes);
  CHECK(s.display == UiBrightness::Off);
  CHECK_FALSE(s.core.grip().touched());
  CHECK(s.core.grip().ticks_until_deadline(s.now) == kNoDeadline);
  CHECK(s.grip_power_commands == 0);
  // With the display woken by a press, still IDLE: still ignored.
  s.press(ButtonId::Up);
  const std::size_t f0 = s.frames_seen.size();
  s.grip_train(40);
  CHECK(celebrations(s, f0).empty());
  CHECK(s.grip_frames == 0);
  CHECK_FALSE(s.core.grip().touched());
}

TEST_CASE("app_grip: the board is powered exactly while ACTIVE; the ride's end forgets a hold, keeps the cooldown") {
  AppConfig cfg;
  cfg.activity.idle_timeout_ticks = 60 * kSec;  // the ride ends a minute after the last pulse
  Sim s(cfg);
  s.boot(product_boot(8));
  CHECK_FALSE(s.core.grip_powered());
  s.start_pedalling(80);
  s.idle(2 * kSec);
  REQUIRE(s.core.state() == DeviceState::Active);
  CHECK(s.grip_power);
  CHECK(s.grip_power_commands == 1);
  CHECK(s.core.grip_powered());
  s.press(ButtonId::Up);  // close LEVEL?
  // A hold that has started (5 pulses, not yet a touch) when the ride ends.
  s.grip_train(5);
  s.stop_pedalling();
  s.idle(70 * kSec);
  REQUIRE(s.core.state() == DeviceState::Idle);
  CHECK_FALSE(s.grip_power);
  CHECK(s.grip_power_commands == 2);
  CHECK_FALSE(s.core.grip().touched());
  // The next ride: a hold celebrates (none has been shown yet)...
  s.start_pedalling(80);
  s.idle(2 * kSec);
  REQUIRE(s.core.state() == DeviceState::Active);
  CHECK(s.grip_power);
  CHECK(s.grip_power_commands == 3);
  s.press(ButtonId::Up);
  std::size_t f0 = s.frames_seen.size();
  s.grip_train(12);
  s.idle(3 * kSec);
  CHECK(celebrations(s, f0).size() == 1);
  // ... and in the ride after that, within 10 minutes, a hold shows nothing: the cooldown outlives the ride.
  s.stop_pedalling();
  s.idle(70 * kSec);
  REQUIRE(s.core.state() == DeviceState::Idle);
  s.start_pedalling(80);
  s.idle(2 * kSec);
  s.press(ButtonId::Up);
  f0 = s.frames_seen.size();
  s.grip_train(12);
  s.idle(3 * kSec);
  CHECK(celebrations(s, f0).empty());
  CHECK(s.grip_power_commands == 5);
}

TEST_CASE("app_grip: with the display off a hold shows nothing and asks for no wake-up") {
  AppConfig cfg;
  cfg.ui.on_while_riding = false;  // the display goes off 30 s after the last press, pedalling or not
  Sim s(cfg);
  s.boot(product_boot(8));
  s.start_pedalling(80);
  s.idle(2 * kSec);
  REQUIRE(s.core.state() == DeviceState::Active);
  s.idle(60 * kSec);
  REQUIRE(s.display == UiBrightness::Off);
  const std::uint32_t frames = s.frames;
  const std::uint32_t wakes = s.deadline_ticks;
  s.grip_train(30);
  s.idle(3 * kSec);
  CHECK(s.frames == frames);
  CHECK(s.deadline_ticks == wakes);  // the 1 Hz Tick alone: no release deadline while the display is off
  CHECK(s.display == UiBrightness::Off);
  CHECK(s.core.ui_view().screen == UiScreen::Off);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

// A celebration that is not shown does not use up the cooldown (product rule, FW3.14): the cooldown starts only
// when the animation starts.
TEST_CASE("app_grip: a hold during LEVEL? shows nothing; a hold 30 s later on the ride screen shows it") {
  Sim s;
  s.boot(product_boot(8));
  s.start_pedalling(80);
  s.idle(2 * kSec);
  REQUIRE(s.core.state() == DeviceState::Active);
  REQUIRE(s.core.ui_view().screen == UiScreen::LevelPrompt);
  const std::size_t f0 = s.frames_seen.size();
  s.grip_train(20);
  s.idle(3 * kSec);
  CHECK(celebrations(s, f0).empty());
  CHECK(s.grip_frames == 0);
  CHECK(s.core.ui_view().screen == UiScreen::LevelPrompt);
  // LEVEL? ends 15 s into the ride; 30 s after the first hold the ride screen is on top.
  s.idle(30 * kSec - 3 * kSec - 20 * 100 * kMs);
  REQUIRE(s.core.ui_view().screen == UiScreen::Ride);
  const std::size_t f1 = s.frames_seen.size();
  s.grip_train(20);
  s.idle(3 * kSec);
  CHECK(celebrations(s, f1).size() == 1);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_grip: a hold with the display off shows nothing; the next hold with the display on shows it") {
  AppConfig cfg;
  cfg.ui.on_while_riding = false;  // the display goes off 30 s after the last press, pedalling or not
  Sim s(cfg);
  s.boot(product_boot(8));
  s.start_pedalling(80);
  s.idle(2 * kSec);
  REQUIRE(s.core.state() == DeviceState::Active);
  s.idle(60 * kSec);
  REQUIRE(s.display == UiBrightness::Off);
  s.grip_train(30);
  s.idle(3 * kSec);
  CHECK(s.core.ui_view().screen == UiScreen::Off);
  s.press(ButtonId::Up);  // wakes the display only: LEVEL?, which waited for a press to be seen
  REQUIRE(s.display != UiBrightness::Off);
  REQUIRE(s.core.ui_view().screen == UiScreen::LevelPrompt);
  s.press(ButtonId::Up);  // confirms the level
  REQUIRE(s.core.ui_view().screen == UiScreen::Ride);
  const std::size_t f0 = s.frames_seen.size();
  s.grip_train(20);
  s.idle(3 * kSec);
  CHECK(celebrations(s, f0).size() == 1);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_grip: after a celebration that was shown, the 10-minute rule holds even if the next one is not") {
  Sim s;
  ride_on_screen(s);
  std::size_t f0 = s.frames_seen.size();
  s.grip_train(20);
  s.idle(3 * kSec);
  REQUIRE(celebrations(s, f0).size() == 1);
  const std::uint64_t first = celebrations(s, f0)[0];
  // 9 minutes later, on the ride screen: nothing (the cooldown runs from the one shown).
  s.advance_to(first + 9 * kMin);
  REQUIRE(s.core.ui_view().screen == UiScreen::Ride);
  f0 = s.frames_seen.size();
  s.grip_train(20);
  s.idle(3 * kSec);
  CHECK(celebrations(s, f0).empty());
  // That hold did not restart the cooldown: 10 minutes after the first, it shows.
  s.advance_to(first + 10 * kMin);
  f0 = s.frames_seen.size();
  s.grip_train(20);
  s.idle(3 * kSec);
  CHECK(celebrations(s, f0).size() == 1);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_grip: the notifications and the journal are byte-identical with and without grip activity") {
  const auto run = [](bool grips) {
    auto s = std::make_unique<Sim>();
    ride_on_screen(*s);
    for (int hold = 0; hold < 3; ++hold) {
      s->idle(20 * kSec);
      if (grips) {
        s->grip_train(25);  // the first hold celebrates, the others fall in the cooldown
      } else {
        s->idle(25 * 100 * kMs + 2 * kMs);
      }
    }
    s->idle(10 * kSec);
    s->press(ButtonId::Up);  // a level change: power, the journal and a flash write follow
    s->idle(20 * kSec);
    s->stop_pedalling();
    s->idle(11 * kMin);  // the ride ends (10 min): advertising and the battery period change
    return s;
  };
  const auto with = run(true);
  const auto without = run(false);
  REQUIRE(celebrations(*with).size() == 1);
  REQUIRE(celebrations(*without).empty());
  CHECK(with->csc_packets == without->csc_packets);
  CHECK(with->csc_packets > 60);
  CHECK(same_bytes(outside(*with), outside(*without)));
  REQUIRE(with->core.journal().size() == without->core.journal().size());
  for (std::size_t i = 0; i < with->core.journal().size(); ++i) {
    const JournalRecord a = with->core.journal().at(i);
    const JournalRecord b = without->core.journal().at(i);
    CHECK(std::memcmp(&a, &b, sizeof(JournalRecord)) == 0);
  }
  CHECK_MESSAGE(with->cadence_never_blocked(), with->diag());
}
