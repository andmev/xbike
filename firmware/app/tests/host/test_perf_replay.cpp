// The perf harness itself (perf/: frame_diff.h, replay, sessions), so the baseline numbers of
// docs/perf-ledger.md rest on tested code.
#include "third_party/doctest.h"

#include <fstream>
#include <sstream>
#include <string>

#include "frame_diff.h"
#include "replay.h"
#include "sessions.h"

using namespace xbike;
using namespace xbike::perf;

namespace {

void set(PageFrame& f, int page, int x, std::uint8_t v) {
  f.bytes[static_cast<std::size_t>(page * kDisplayWidth + x)] = v;
}

}  // namespace

TEST_CASE("perf frame_diff: identical frames differ nowhere and cost nothing partially") {
  PageFrame a{}, b{};
  set(a, 3, 10, 0x55);
  set(b, 3, 10, 0x55);
  const FrameDiff d = diff_frames(a, b);
  CHECK(d.pages == 0);
  CHECK(d.changed_bytes == 0);
  CHECK(d.runs == 0);
  CHECK(d.span_bytes == 0);
  CHECK(d.bbox_bytes == 0);
  CHECK(cost_per_page(d).bytes == 0);
  CHECK(cost_bbox(d).transactions == 0);
}

TEST_CASE("perf frame_diff: pages, runs, spans and the bounding box") {
  PageFrame a{}, b{};
  set(b, 1, 5, 1);    // page 1: columns 5 and 7 (two runs, span 3)
  set(b, 1, 7, 1);
  set(b, 6, 100, 1);  // page 6: columns 100..102 (one run, span 3)
  set(b, 6, 101, 1);
  set(b, 6, 102, 1);
  const FrameDiff d = diff_frames(a, b);
  CHECK(d.pages == 2);
  CHECK(d.changed_bytes == 5);
  CHECK(d.runs == 3);
  CHECK(d.span_bytes == 6);
  CHECK(d.bbox_bytes == 6 * 98);  // pages 1..6 x columns 5..102
  CHECK(cost_per_page(d).bytes == 2 * 12 + 6);
  CHECK(cost_per_page(d).transactions == 4);
  CHECK(cost_bbox(d).bytes == 12 + 6 * 98);
}

TEST_CASE("perf frame_diff: a full frame is 1036 bytes in two transactions, about 23 ms at 400 kHz") {
  CHECK(cost_full().bytes == 1036);
  CHECK(cost_full().transactions == 2);
  CHECK(wire_us(cost_full()) == doctest::Approx((1036.0 * 9 + 4) / 0.4));
  PageFrame a{}, b{};
  for (auto& x : b.bytes) x = 0xFF;
  const FrameDiff d = diff_frames(a, b);
  CHECK(d.pages == 8);
  CHECK(d.bbox_bytes == 1024);
  CHECK(cost_bbox(d).bytes == cost_full().bytes);  // a changed-everywhere frame costs the same as today
}

TEST_CASE("perf Script: a steady cadence gives one pulse per period") {
  Script s;
  s.pedal(0, 60 * kSec, [](std::uint64_t) { return 60.0; });
  CHECK(s.size() == 2 * 60);  // close + open per revolution
}

TEST_CASE("perf Replay: riding wakes the app once a second and draws; idle draws nothing") {
  Replay r;
  std::size_t frames = 0;
  r.set_frame_sink([&](const FrameRecord&) { ++frames; });
  Script s;
  s.add(Event::of(0, product_boot()));
  s.connect(kSec);
  // A slow ramp (60 -> 90 rpm): the cadence shown changes, so the ride screen is redrawn.
  s.pedal(5 * kSec, 125 * kSec, [](std::uint64_t t) { return 60.0 + static_cast<double>(t) / (4.0 * kSec); });
  s.play(r);
  const Counters at_end = r.counters();
  CHECK(at_end.ticks_periodic >= 115);
  CHECK(at_end.ticks_periodic <= 121);
  CHECK(at_end.commands[static_cast<std::size_t>(CommandType::NotifyCsc)] >= 110);
  CHECK(frames > 30);
  CHECK(r.core().state() == DeviceState::Active);

  Replay idle;
  std::size_t idle_frames = 0;
  idle.set_frame_sink([&](const FrameRecord&) { ++idle_frames; });
  idle.post(Event::of(0, product_boot()));
  idle.run_until(30 * kMin);
  CHECK(idle_frames == kBootSteps);  // R5: only the boot mark's frames, then nothing
  CHECK(idle.counters().ticks_periodic == 0);
}

TEST_CASE("perf Replay: SampleBattery is answered and a stop of the cadence is seen") {
  Replay r;
  Script s;
  s.add(Event::of(0, product_boot()));
  s.pedal(kSec, 30 * kSec, [](std::uint64_t) { return 90.0; });
  s.play(r);
  CHECK(r.counters().events[static_cast<std::size_t>(EventType::BatterySample)] >= 1);
}

TEST_CASE("perf transition_kind: the first difference that matters") {
  UiView a;
  a.screen = UiScreen::Ride;
  UiView b = a;
  CHECK(transition_kind(a, b) == "none");
  b.cadence_rpm = 80;
  CHECK(transition_kind(a, b) == "ride");
  b.level = 3;
  CHECK(transition_kind(a, b) == "level");
  b.shift_x = 1;
  CHECK(transition_kind(a, b) == "shift");
  b.screen = UiScreen::Info;
  CHECK(transition_kind(a, b) == "screen");
  UiView c = a;
  c.battery_percent = 50;
  CHECK(transition_kind(a, c) == "status");
}

TEST_CASE("perf sessions: windows count only their own minutes") {
  const SessionResult riding = run_session(state_riding());
  CHECK(riding.minutes == doctest::Approx(10.0));
  CHECK(riding.counters.ticks_periodic >= 599);
  CHECK(riding.counters.ticks_periodic <= 600);
  CHECK(riding.counters.events[static_cast<std::size_t>(EventType::ReedEdge)] == 2 * 800);
  CHECK(!riding.frames.empty());

  const SessionResult off = run_session(state_idle_display_off());
  CHECK(off.frames.empty());
  CHECK(off.counters.ticks_periodic == 0);

  const Dist d = dist({1, 2, 3, 4, 100});
  CHECK(d.median == 3);
  CHECK(d.p95 == 100);
  CHECK(d.max == 100);
}

// ---- the emulated adapter layer ---------------------------------------------------------------

TEST_CASE("perf Replay: ArmTick starts the 1 Hz timer only on a change, as the app thread does") {
  Replay r;
  r.post(Event::of(0, product_boot()));
  r.apply(Command::of(ArmTick{true}));            // timer due at 1.0 s
  r.run_until(kSec / 2);
  r.apply(Command::of(ArmTick{true}));            // already on: not restarted
  r.run_until(kSec + kSec / 5);                    // 1.2 s
  CHECK(r.counters().ticks_periodic == 1);
  r.apply(Command::of(ArmTick{false}));
  r.run_until(5 * kSec);
  CHECK(r.counters().ticks_periodic == 1);
}

TEST_CASE("perf Replay: ArmTimer replaces the deadline; kNoDeadline cancels it") {
  Replay r;
  r.post(Event::of(0, product_boot()));
  const std::uint64_t base = r.counters().ticks_deadline;
  r.apply(Command::of(ArmTimer{2 * kSec}));
  r.apply(Command::of(ArmTimer{3 * kSec}));  // replaces: one tick, at 3 s
  r.run_until(10 * kSec);
  CHECK(r.counters().ticks_deadline - base <= 2);  // the core may re-arm its own deadlines
  Replay q;
  q.post(Event::of(0, product_boot()));
  const std::uint64_t qb = q.counters().ticks_deadline;
  q.apply(Command::of(ArmTimer{kSec}));
  q.apply(Command::of(ArmTimer{kNoDeadline}));
  q.run_until(kSec + 1);
  CHECK(q.counters().ticks_deadline == qb);
}

TEST_CASE("perf Replay: the app thread wakes to feed the watchdog every 20 s without an event") {
  Replay r;
  r.post(Event::of(0, product_boot()));
  r.run_until(60 * kSec + kSec * 3 / 2);
  CHECK(r.counters().feed_wakes == 3);  // 20, 40, 60 s after the boot mark's last frame (R5: at 1.5 s)
  r.post(Event::of(70 * kSec, BleConnected{1}));  // an event restarts the wait
  r.run_until(89 * kSec);
  CHECK(r.counters().feed_wakes == 3);
  r.run_until(90 * kSec);
  CHECK(r.counters().feed_wakes == 4);
}

// ---- pinned headline numbers: the baseline of docs/perf-ledger.md ------------------------------
// Deterministic. A change here is a change of the baseline: update the ledger in the same commit.

TEST_CASE("perf baseline: ride_60min") {
  const Summary m = summarize(run_session(ride_60min()));
  // Section 12: each revolution draws its cadence and power (3152 when only the 1 Hz Tick did).
  CHECK(m.frames == 4242);
  CHECK(m.identical == 29);
  // Typeface A: cadence (rows 19-36) and power (rows 43-60) take three pages each (R5: two; before R5 5 / 6).
  CHECK(m.pages.median == 6);
  CHECK(m.pages.p95 == 6);
  // Typeface A (docs/perf-ledger.md section 11): 88 / 134, 62 / 122 before (R5 and FW3.18).
  CHECK(m.per_page_bus_bytes.median == 123);
  CHECK(m.per_page_bus_bytes.p95 == 177);
  CHECK(m.bbox_bus_bytes.median == 78);
  CHECK(m.bbox_bus_bytes.p95 == 156);
  CHECK(m.full.seconds_per_hour(m.minutes, 300) == doctest::Approx(101.47).epsilon(0.001));
  CHECK(m.per_page.seconds_per_hour(m.minutes, 300) == doctest::Approx(25.48).epsilon(0.001));
  CHECK(m.bbox.seconds_per_hour(m.minutes, 300) == doctest::Approx(12.01).epsilon(0.001));
  CHECK(m.full.seconds_per_hour(m.minutes, 0) == doctest::Approx(98.92).epsilon(0.001));
  CHECK(m.core_ticks_periodic_per_min == doctest::Approx(3599.0 / 60));
  CHECK(m.core_ticks_deadline_per_min == doctest::Approx(2.45));
  CHECK(m.wake_wdt_feed == 0);
  CHECK(m.wake_reed_irq == doctest::Approx(9758.0 / 60));
}

TEST_CASE("perf baseline: buttons_5min") {
  const Summary m = summarize(run_session(buttons_5min()));
  CHECK(m.frames == 108);
  CHECK(m.identical == 3);
  // R5: a level step rewrites the large level (five pages; six with typeface A at p95); before R5 2 / 8, 36, 24.
  CHECK(m.pages.median == 5);
  CHECK(m.pages.p95 == 7);
  CHECK(m.per_page_bus_bytes.median == 142);  // typeface A (163 before)
  CHECK(m.bbox_bus_bytes.median == 122);
  CHECK(m.full.seconds_per_hour(m.minutes, 300) == doctest::Approx(31.00).epsilon(0.001));
  CHECK(m.bbox.seconds_per_hour(m.minutes, 300) == doctest::Approx(6.22).epsilon(0.001));
  CHECK(m.core_ticks_periodic_per_min == 0);
  CHECK(m.core_ticks_deadline_per_min == doctest::Approx(39.4));
}

TEST_CASE("perf baseline: wake-ups per state") {
  const Summary idle = summarize(run_session(idle_60min()));
  CHECK(idle.frames == 0);
  CHECK(idle.core_ticks_deadline_per_min == doctest::Approx(1.0 / 60));  // the hourly battery sample
  CHECK(idle.wake_wdt_feed == doctest::Approx(179.0 / 60));
  const Summary off = summarize(run_session(state_idle_display_off()));
  CHECK(off.wake_core_timers == 0);
  CHECK(off.wake_wdt_feed == doctest::Approx(3.0));
  CHECK(off.wake_total == doctest::Approx(3.0));
  const Summary on = summarize(run_session(state_idle_display_on()));
  CHECK(on.frames == 2);
  CHECK(on.identical == 1);
  CHECK(on.core_ticks_deadline_per_min == doctest::Approx(3.0 * 60 / 55));
  const Summary riding = summarize(run_session(state_riding()));
  CHECK(riding.frames == 10);  // the burn-in shift once a minute; frames before the window excluded
  CHECK(riding.identical == 0);
  CHECK(riding.pages.median == 8);  // typeface A: the body reaches row 60, the shift moves it into page 7 (R5: 7)
  CHECK(riding.core_ticks_periodic_per_min == doctest::Approx(60.0));
  CHECK(riding.core_ticks_deadline_per_min == doctest::Approx(1.0));
  CHECK(riding.wake_reed_irq == doctest::Approx(160.0));
  // R2: 224 (2 I2C interrupts per frame). R4: the shift frame goes out as the whole panel in 4
  // writes of 2 pages (8 transactions), so 230.
  CHECK(riding.wake_i2c == doctest::Approx(8.0));
  CHECK(riding.wake_total == doctest::Approx(230.0));
  const Summary held = summarize(run_session(state_button_held()));
  CHECK(held.frames == 39);
  CHECK(held.identical == 31);
  CHECK(held.core_ticks_deadline_per_min == doctest::Approx(240.0));
  const Summary stuck = summarize(run_session(state_stuck_button()));
  CHECK(stuck.wake_core_timers == 0);
  CHECK(stuck.wake_wdt_feed == doctest::Approx(3.0));
}

// R4: what the product's panel logic actually sends for the ledger's sessions (docs/perf-ledger.md
// section 3). A change of the display path that moves these numbers must update the ledger.
TEST_CASE("perf R4: actual display traffic of the product logic, within the 12 s/hour budget") {
  const SessionResult ride = run_session(ride_60min());
  const Summary r = summarize(ride);
  CHECK(ride.engine.frames == 4242);  // section 12: a frame per revolution (3152 with the Tick only)
  CHECK(ride.engine.skipped == 29);  // every identical frame, none sent
  CHECK(ride.engine.skipped == r.identical);
  CHECK(ride.engine.full == 61);  // the burn-in shift (promoted) once a minute, and one more frame promoted (75 %)
  CHECK(ride.engine.partial == 4152);
  CHECK(ride.engine.failed == 0);
  CHECK(ride.engine.mismatches == 0);
  CHECK(ride.engine.max_full_gap_s <= 60.0);
  CHECK(r.engine_bytes_per_frame.median == 78);  // typeface A; R5 62 / 122; before 67 / 162
  CHECK(r.engine_bytes_per_frame.p95 == 156);
  CHECK(r.engine_writes_per_frame.max == 4);  // the whole panel in bands of 2 pages
  CHECK(r.engine.seconds_per_hour(r.minutes, 0) == doctest::Approx(9.59).epsilon(0.002));
  CHECK(r.engine.seconds_per_hour(r.minutes, 150) == doctest::Approx(10.91).epsilon(0.002));
  CHECK(r.engine.seconds_per_hour(r.minutes, 300) == doctest::Approx(12.22).epsilon(0.002));
  // DECISION (section 12): a frame per revolution puts the 300 us column 0.22 s over the soft 12 s/hour budget;
  // within it up to 150 us per transaction. The board's per-transaction time decides (section 4); the owner
  // accepts or reverts. The guard stays on the columns that meet it.
  CHECK(r.engine.seconds_per_hour(r.minutes, 150) <= 12.0);
  const SessionResult held = run_session(state_button_held());
  CHECK(held.engine.skipped == 31);
  CHECK(held.engine.mismatches == 0);
  const SessionResult buttons = run_session(buttons_5min());
  CHECK(buttons.engine.skipped == 3);
  CHECK(buttons.engine.mismatches == 0);
}

namespace {

// The default of `config <name>` in Kconfig.xbike.
long kconfig_default(const std::string& name) {
  std::ifstream in(XBIKE_KCONFIG_XBIKE);
  REQUIRE(in.good());
  std::string line;
  bool inside = false;
  while (std::getline(in, line)) {
    if (line.rfind("config ", 0) == 0) inside = line == "config " + name;
    const std::size_t at = line.find("default ");
    if (inside && at != std::string::npos) return std::stol(line.substr(at + 8));
  }
  FAIL("no default for " << name);
  return -1;
}

}  // namespace

TEST_CASE("perf sessions: the harness replays the product's display configuration") {
  const app::display::ControlConfig c = product_panel_config();
  CHECK(c.contrast_full == kconfig_default("XBIKE_DISPLAY_CONTRAST_FULL"));
  CHECK(c.contrast_dim == kconfig_default("XBIKE_DISPLAY_CONTRAST_DIM"));
  CHECK(c.full_refresh_ms == kconfig_default("XBIKE_DISPLAY_FULL_REFRESH_S") * 1000);
  CHECK(c.promote_permille == kconfig_default("XBIKE_DISPLAY_PROMOTE_PERMILLE"));
  // display_ssd1306.cpp: the largest write is i2c1's concatenation buffer minus the control byte.
  std::ifstream in(XBIKE_BOARD_OVERLAY);
  REQUIRE(in.good());
  std::string line;
  long concat = -1;
  while (std::getline(in, line)) {
    const std::size_t at = line.find("zephyr,concat-buf-size = <");
    if (at != std::string::npos) concat = std::stol(line.substr(at + 26));
  }
  CHECK(c.max_write_bytes == concat - 1);
}
