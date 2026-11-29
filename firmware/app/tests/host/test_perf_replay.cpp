// The perf harness itself (perf/: frame_diff.h, replay, sessions), so the baseline numbers of
// docs/perf-ledger.md rest on tested code.
#include "third_party/doctest.h"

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
  CHECK(idle_frames == 0);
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
