// The ride screen follows the pedals (5.4): each revolution that completes in a handled reed edge puts its cadence
// and power on the screen in that same handle, so the first value is visible right after revolution 2. The 1 Hz
// Tick still sends the notifications, and only it: CSC and CPS, their content and their timing, and the trust
// machine's power samples (P8) are as they were when the screen was refreshed once per Tick.
//
// The cost is bounded here: at most one DisplayFrame per revolution, none when the values shown did not change,
// about 5 frames a second at most at 250 rpm, Ticks included.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "scenario.h"
#include "third_party/doctest.h"
#include "xbike/power_model.h"

using namespace scn;

namespace {

// Interval jitter in permille, always longer than the nominal period, so that 250 rpm is never exceeded (a shorter
// interval would be ignored by Cadence as contact noise). Consecutive revolutions differ: the worst case for frames.
constexpr std::array<std::uint64_t, 5> kJitter = {0, 20, 10, 30, 5};

std::uint64_t period_ticks(double rpm) {
  return static_cast<std::uint64_t>(std::llround(60.0 * static_cast<double>(kSec) / rpm));
}

// What Cadence computes for an interval, and what the screen shows of it.
float rpm_of(std::uint64_t interval) {
  return 60.0F * static_cast<float>(kTicksPerSecond) / static_cast<float>(interval);
}
std::uint16_t shown_rpm(std::uint64_t interval) { return static_cast<std::uint16_t>(std::lround(rpm_of(interval))); }

// `n` revolutions (1 pulse/rev, clean edges), the k-th interval stretched by kJitter (when
// `jitter`). Returns the pulse times.
std::vector<std::uint64_t> pedal_revs(Sim& s, double rpm, int n, bool jitter = true) {
  std::vector<std::uint64_t> times;
  const std::uint64_t p = period_ticks(rpm);
  // Keep the phase of the previous call when its last pulse is less than a period ago (as Sim::pedal does).
  std::uint64_t t = (s.have_pulse && s.now - s.last_pulse_ticks < p) ? s.last_pulse_ticks : s.now;
  for (int k = 0; k < n; ++k) {
    t += jitter ? p * (1000 + kJitter[static_cast<std::size_t>(k) % kJitter.size()]) / 1000 : p;
    s.pulse(t, false);
    times.push_back(t);
  }
  return times;
}

std::size_t frames_at(const Sim& s, std::uint64_t t) {
  std::size_t n = 0;
  for (const auto& f : s.frames_seen) n += f.t == t ? 1 : 0;
  return n;
}
const Sim::FrameSeen* frame_at(const Sim& s, std::uint64_t t) {
  for (const auto& f : s.frames_seen) {
    if (f.t == t) return &f;
  }
  return nullptr;
}
std::size_t frames_between(const Sim& s, std::uint64_t from, std::uint64_t to) {
  std::size_t n = 0;
  for (const auto& f : s.frames_seen) n += (f.t >= from && f.t < to) ? 1 : 0;
  return n;
}

// Riding at 80 rpm with level 5 stored, the Watch subscribed, LEVEL? closed: the ride screen on top.
void ride_on_screen(Sim& s, std::uint8_t level = 5) {
  s.boot(product_boot(level));
  pedal_revs(s, 80, 3, false);
  REQUIRE(s.core.state() == DeviceState::Active);
  s.connect(1);
  s.press(ButtonId::Up);
  REQUIRE(s.core.ui_view().screen == UiScreen::Ride);
}

// FNV-1a over what the Watch receives (every NotifyCsc and NotifyCps with its time) and over the journal.
struct Digest {
  std::uint64_t h = 1469598103934665603ULL;
  void add(std::uint64_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) {
      h ^= (v >> (8 * i)) & 0xFF;
      h *= 1099511628211ULL;
    }
  }
};

struct BleRecord {
  std::size_t csc = 0;
  std::size_t cps = 0;
  std::uint64_t ble = 0;
  std::uint64_t journal = 0;
  std::size_t journal_records = 0;
  std::size_t clamp_records = 0;
  std::size_t frames = 0;
};

BleRecord record(const Sim& s) {
  BleRecord r;
  Digest ble;
  for (const Logged& l : s.log) {
    if (l.c.type == CommandType::NotifyCsc) {
      ++r.csc;
      ble.add(l.t, 8);
      ble.add(1, 1);
      for (std::uint8_t b : l.c.csc.bytes) ble.add(b, 1);
    } else if (l.c.type == CommandType::NotifyCps) {
      ++r.cps;
      ble.add(l.t, 8);
      ble.add(2, 1);
      ble.add(l.c.cps.len, 1);
      for (std::uint8_t b : l.c.cps.bytes) ble.add(b, 1);
    }
  }
  Digest j;
  for (std::size_t i = 0; i < s.core.journal().size(); ++i) {
    const JournalRecord x = s.core.journal().at(i);
    j.add(x.uptime_s, 4);
    j.add(x.type, 1);
    j.add(x.arg8, 1);
    j.add(x.arg16, 2);
  }
  r.ble = ble.h;
  r.journal = j.h;
  r.journal_records = s.core.journal().size();
  r.clamp_records = s.journal_count(JournalType::PowerClampHigh);
  r.frames = s.frames;
  return r;
}

}  // namespace

TEST_CASE("app_ride_screen: the first cadence and power are on the screen right after revolution 2") {
  Sim s;
  s.boot(product_boot(5));
  s.pulse(kSec, false);
  CHECK(s.core.state() == DeviceState::Idle);
  CHECK(s.core.ui_view().cadence_rpm == 0);
  const std::uint64_t t2 = kSec + period_ticks(80);
  s.pulse(t2, false);
  REQUIRE(s.core.state() == DeviceState::Active);
  // No 1 Hz Tick yet (armed at t2), but the frame of revolution 2's handle already shows 80 rpm and its power,
  // on the LEVEL? prompt the start of the ride raises.
  CHECK(s.log.end() == std::find_if(s.log.begin(), s.log.end(), [](const Logged& l) {
          return l.c.type == CommandType::NotifyCsc;
        }));
  REQUIRE(frames_at(s, t2) == 1);
  const Sim::FrameSeen* f = frame_at(s, t2);
  CHECK(f->screen == UiScreen::LevelPrompt);
  CHECK(f->view.cadence_rpm == 80);
  CHECK(f->view.power_valid);
  CHECK(f->view.power_w == power_watts(5, rpm_of(period_ticks(80))));
  CHECK(f->view.power_w > 0);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_ride_screen: an interval of 3 s or more shows nothing; the next revolution shows the cadence") {
  Sim s;
  s.boot(product_boot(5));
  s.pulse(kSec, false);
  const std::uint64_t t2 = kSec + 3 * kSec + kSec / 2;  // a very slow first stroke (Cadence's stop timeout)
  s.pulse(t2, false);
  REQUIRE(s.core.state() == DeviceState::Active);
  CHECK(s.core.ui_view().cadence_rpm == 0);
  CHECK(s.core.ui_view().power_w == 0);
  const std::uint64_t t3 = t2 + period_ticks(60);
  s.pulse(t3, false);
  REQUIRE(frames_at(s, t3) == 1);
  CHECK(frame_at(s, t3)->view.cadence_rpm == 60);
  CHECK(s.core.ui_view().cadence_rpm == 60);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_ride_screen: each revolution updates the screen in its own handle, at most one frame") {
  Sim s;
  ride_on_screen(s);
  std::uint64_t prev = s.last_pulse_ticks;
  std::uint16_t prev_shown = s.core.ui_view().cadence_rpm;
  const std::vector<std::uint64_t> times = pedal_revs(s, 90, 40);
  for (std::uint64_t t : times) {
    const std::uint16_t want = shown_rpm(t - prev);
    CAPTURE(t);
    if (want != prev_shown) {
      REQUIRE(frames_at(s, t) == 1);
      CHECK(frame_at(s, t)->view.cadence_rpm == want);
      CHECK(frame_at(s, t)->view.power_w == power_watts(5, rpm_of(t - prev)));
      CHECK(frame_at(s, t)->screen == UiScreen::Ride);
    } else {
      CHECK(frames_at(s, t) == 0);  // the same numbers: nothing is drawn
    }
    prev = t;
    prev_shown = want;
  }
  CHECK(s.max_frames_per_event <= 1);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_ride_screen: a pulse that completes no revolution changes nothing on the screen") {
  Sim s;
  Boot b = product_boot(5);
  b.pulses_per_rev = 2;
  s.boot(b);
  const std::uint64_t half = period_ticks(80) / 2;
  for (int k = 1; k <= 8; ++k) s.pulse(kSec + static_cast<std::uint64_t>(k) * half, false);
  REQUIRE(s.core.state() == DeviceState::Active);
  CHECK(s.core.ui_view().cadence_rpm == 80);
  s.idle(kSec / 2);
  // A revolution in 0.6 s (100 rpm): its middle pulse draws nothing, its last one shows 100 rpm.
  const std::uint64_t mid = s.last_pulse_ticks + period_ticks(100) / 2;
  const std::uint64_t end = s.last_pulse_ticks + period_ticks(100);
  s.pulse(mid, false);
  CHECK(frames_at(s, mid) == 0);
  CHECK(s.core.ui_view().cadence_rpm == 80);
  s.pulse(end, false);
  REQUIRE(frames_at(s, end) == 1);
  CHECK(frame_at(s, end)->view.cadence_rpm == 100);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_ride_screen: no frame when the values shown do not change") {
  Sim s;
  ride_on_screen(s);
  s.idle(12 * kSec);  // Full -> Dim after the press
  pedal_revs(s, 80, 4, false);
  const std::uint64_t from = s.now;
  const std::vector<std::uint64_t> times = pedal_revs(s, 80, 60, false);  // 45 s at exactly 80 rpm
  for (std::uint64_t t : times) CHECK(frames_at(s, t) == 0);
  for (const auto& f : s.frames_seen) {
    if (f.t >= from) CHECK(f.view.cadence_rpm == 80);
  }
  // Nothing but a change of brightness or of the burn-in shift may be drawn in between.
  for (std::size_t i = 1; i < s.frames_seen.size(); ++i) {
    const UiView& a = s.frames_seen[i - 1].view;
    const UiView& b = s.frames_seen[i].view;
    if (s.frames_seen[i].t < from) continue;
    CHECK((a.brightness != b.brightness || a.shift_x != b.shift_x || a.shift_y != b.shift_y));
  }
  CHECK(frames_between(s, from, s.now) <= 3);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_ride_screen: the frame budget at 30, 90 and 250 rpm (at most one per revolution, about 5 a second)") {
  struct Case {
    double rpm;
    int revs;
  };
  for (const Case c : {Case{30, 30}, Case{90, 90}, Case{250, 250}}) {  // 60 s each
    CAPTURE(c.rpm);
    Sim s;
    ride_on_screen(s);
    s.idle(12 * kSec);
    pedal_revs(s, c.rpm, 4);  // reach the cadence
    const std::uint64_t from = s.now;
    const std::uint32_t f0 = s.frames;
    const std::vector<std::uint64_t> times = pedal_revs(s, c.rpm, c.revs);
    const std::uint64_t to = s.now;
    const std::size_t frames = s.frames - f0;
    std::size_t on_revs = 0;
    for (std::uint64_t t : times) on_revs += frames_at(s, t);
    const double seconds = static_cast<double>(to - from) / static_cast<double>(kSec);
    CHECK(on_revs <= times.size());
    CHECK(frames <= times.size() + 2);  // + the burn-in shift and a decay seen by a Tick
    CHECK(static_cast<double>(frames) / seconds <= 5.0);
    CHECK(s.max_frames_per_event <= 1);
    CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
  }
}

TEST_CASE("app_ride_screen: the predictive decay still lowers the cadence on the Tick when a revolution is late") {
  Sim s;
  ride_on_screen(s);
  pedal_revs(s, 80, 4, false);
  CHECK(s.core.ui_view().cadence_rpm == 80);
  s.idle(2 * kSec);  // no revolution: the Ticks show 60 / (time since the last one)
  CHECK(s.core.ui_view().cadence_rpm < 80);
  CHECK(s.core.ui_view().cadence_rpm > 0);
  s.idle(2 * kSec);  // past the 3 s stop timeout
  CHECK(s.core.ui_view().cadence_rpm == 0);
  CHECK(s.core.ui_view().power_w == 0);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

// The notifications and the journal over one scripted ride: slow, jittered, a level change, 250 rpm long enough
// for the plausibility check (P8) to raise CONFLICT and stop CPS, a stop with the decay, a restart. The digests were
// taken with the screen refreshed only by the 1 Hz Tick (develop 3a18542): this change must not move one byte.
TEST_CASE("app_ride_screen: BLE notifications and the journal are byte-identical to the Tick-only screen") {
  Sim s;
  s.boot(product_boot(15));
  pedal_revs(s, 80, 3, false);
  s.connect(1);
  pedal_revs(s, 30, 15);
  pedal_revs(s, 90, 60);
  s.press(ButtonId::Up);
  pedal_revs(s, 95, 40);
  pedal_revs(s, 250, 250);  // 60 s: watts over 500 at level 16 for longer than 30 s
  s.idle(5 * kSec);         // a stop: the decay, then 0
  pedal_revs(s, 70, 30);
  s.stop_pedalling();
  s.idle(11 * kMin);  // the ride ends
  const BleRecord r = record(s);
  CHECK(s.journal_count(JournalType::TrustStateChanged) >= 1);  // P8 ended the watts
  CHECK(r.clamp_records >= 1);
  CHECK(r.csc == 789);
  CHECK(r.cps == 128);  // CPS ends with the CONFLICT
  CHECK(r.ble == 9703113830830105813ULL);
  CHECK(r.journal_records == 6);
  CHECK(r.journal == 31621849541924037ULL);
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_ride_screen: a revolution during the celebration draws nothing between its steps") {
  Sim s;
  ride_on_screen(s);
  s.idle(2 * kSec);
  s.start_pedalling(95);  // the cadence shown changes during the celebration
  const std::size_t f0 = s.frames_seen.size();
  s.grip_train(30);
  s.idle(3 * kSec);
  std::size_t celebrate = 0;
  std::uint64_t first = 0;
  for (std::size_t i = f0; i < s.frames_seen.size(); ++i) {
    if (s.frames_seen[i].screen != UiScreen::Celebrate) continue;
    if (celebrate == 0) first = s.frames_seen[i].t;
    CHECK(s.frames_seen[i].celebrate_step == celebrate);
    CHECK(s.frames_seen[i].t == first + celebrate * (kSec / 4));
    ++celebrate;
  }
  CHECK(celebrate == kCelebrateSteps);
  // The first frame after it is the ride screen with the new cadence.
  for (std::size_t i = f0; i < s.frames_seen.size(); ++i) {
    if (s.frames_seen[i].t > first && s.frames_seen[i].screen == UiScreen::Ride) {
      CHECK(s.frames_seen[i].view.cadence_rpm == 95);
      break;
    }
  }
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}
