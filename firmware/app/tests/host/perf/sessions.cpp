#include "sessions.h"

#include <algorithm>
#include <cmath>

namespace xbike::perf {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr std::uint64_t kMs = kSec / 1000;

Script booted(std::uint8_t level = 8) {
  Script s;
  s.add(Event::of(0, product_boot(level)));
  s.connect(2 * kSec);
  return s;
}

}  // namespace

// 60 minutes of riding at a varying cadence (about 66-96 rpm: a 7-minute swell plus a 53 s wobble,
// each period +-2 % at random), the level changed with one tap every 2 minutes (Up, Down, Up, ...),
// the default "display stays on, dimmed" setting.
Session ride_60min() {
  Session s;
  s.name = "ride_60min";
  s.what = "60 min ride, 66-96 rpm, level tap every 2 min, display on dimmed (default)";
  s.script = booted();
  const std::uint64_t t0 = 10 * kSec;
  const std::uint64_t t1 = t0 + 60 * kMin;
  s.script.pedal(t0, t1, [](std::uint64_t t) {
    const double x = static_cast<double>(t - t0) / kSec;
    return 81.0 + 9.0 * std::sin(2 * kPi * x / 420.0) + 6.0 * std::sin(2 * kPi * x / 53.0);
  }, 0.02, 7);
  int k = 0;
  for (std::uint64_t t = t0 + 2 * kMin; t < t1; t += 2 * kMin, ++k) {
    s.script.press(k % 2 == 0 ? ButtonId::Up : ButtonId::Down, t, 120 * kMs);
  }
  s.window_from = t0;
  s.window_to = t1;
  return s;
}

// 5 minutes of button use without pedalling: taps every 4 s (Up/Down alternating) for 2 min, a
// 3 s hold of each button (auto-repeat), the information screen (both held 3 s), then taps every
// 2 s to the end.
Session buttons_5min() {
  Session s;
  s.name = "buttons_5min";
  s.what = "5 min of button use: taps, two 3 s holds, info screen, fast taps; no pedalling";
  s.script = booted();
  const std::uint64_t t0 = 30 * kSec;
  int k = 0;
  for (std::uint64_t t = t0; t < t0 + 2 * kMin; t += 4 * kSec, ++k) {
    s.script.press(k % 2 == 0 ? ButtonId::Up : ButtonId::Down, t, 120 * kMs);
  }
  s.script.press(ButtonId::Up, t0 + 2 * kMin, 3 * kSec);
  s.script.press(ButtonId::Down, t0 + 2 * kMin + 10 * kSec, 3 * kSec);
  s.script.both(t0 + 3 * kMin, 3 * kSec);
  for (std::uint64_t t = t0 + 3 * kMin + 20 * kSec; t < t0 + 5 * kMin; t += 2 * kSec, ++k) {
    s.script.press(k % 2 == 0 ? ButtonId::Up : ButtonId::Down, t, 100 * kMs);
  }
  s.window_from = t0;
  s.window_to = t0 + 5 * kMin;
  return s;
}

Session idle_60min() {
  Session s;
  s.name = "idle_60min";
  s.what = "60 min idle, a Watch connected, no pulses, no presses (display off)";
  s.script = booted();
  s.window_from = 2 * kMin;
  s.window_to = 62 * kMin;
  return s;
}

Session state_idle_display_off() {
  Session s = idle_60min();
  s.name = "state_idle_display_off";
  s.what = "idle, display off (minutes 5-15 after boot)";
  s.window_from = 5 * kMin;
  s.window_to = 15 * kMin;
  return s;
}

Session state_idle_display_on() {
  Session s;
  s.name = "state_idle_display_on";
  s.what = "idle, display on after one tap (the 55 s after the tap)";
  s.script = booted();
  s.script.press(ButtonId::Up, 60 * kSec, 120 * kMs);
  s.window_from = 60 * kSec;
  s.window_to = 115 * kSec;
  return s;
}

Session state_riding() {
  Session s;
  s.name = "state_riding";
  s.what = "steady 80 rpm, no presses (minutes 3-13)";
  s.script = booted();
  s.script.pedal(10 * kSec, 15 * kMin, [](std::uint64_t) { return 80.0; });
  s.window_from = 3 * kMin;
  s.window_to = 13 * kMin;
  return s;
}

Session state_button_held() {
  Session s;
  s.name = "state_button_held";
  s.what = "one button held 10 s (auto-repeat, level 8 -> 16 then the limit), display woken by a tap first";
  s.script = booted();
  s.script.press(ButtonId::Down, 55 * kSec, 120 * kMs);  // wakes the display (a waking press is consumed)
  s.script.press(ButtonId::Up, 60 * kSec, 10 * kSec);
  s.window_from = 60 * kSec;
  s.window_to = 70 * kSec;
  return s;
}

Session state_stuck_button() {
  Session s;
  s.name = "state_stuck_button";
  s.what = "one button stuck down for 20 min (minutes 3-20, after the 60 s repeat limit)";
  s.script = booted();
  s.script.press(ButtonId::Up, 60 * kSec, 20 * kMin);
  s.window_from = 3 * kMin;
  s.window_to = 20 * kMin;
  return s;
}

std::vector<Session> all_sessions() {
  return {ride_60min(),        buttons_5min(),          idle_60min(),         state_idle_display_off(),
          state_idle_display_on(), state_riding(), state_button_held(), state_stuck_button()};
}

std::string transition_kind(const UiView& a, const UiView& b) {
  if (a.screen != b.screen) return "screen";
  if (a.shift_x != b.shift_x || a.shift_y != b.shift_y) return "shift";
  if (a.level != b.level) return "level";
  if (a.cadence_rpm != b.cadence_rpm || a.power_w != b.power_w || a.power_valid != b.power_valid ||
      a.safe_mode != b.safe_mode)
    return "ride";
  if (a.battery_percent != b.battery_percent || a.charging != b.charging || a.ble_connected != b.ble_connected)
    return "status";
  if (a.bootloader_countdown_s != b.bootloader_countdown_s || a.battery_mv != b.battery_mv ||
      a.reset_reason != b.reset_reason || a.address_tail != b.address_tail || a.fw_version != b.fw_version)
    return "info";
  return "none";
}

SessionResult run_session(Session s) {
  SessionResult r;
  r.name = s.name;
  r.what = s.what;
  r.minutes = static_cast<double>(s.window_to - s.window_from) / kMin;
  Replay replay(s.config);
  // The panel RAM is cleared when the adapter starts (display_engine.cpp), so the first frame is
  // compared with a dark panel. Frames before the window still set the reference.
  PageFrame prev{};
  UiView prev_view{};
  bool in_window = false;
  replay.set_frame_sink([&](const FrameRecord& f) {
    if (in_window) {
      FrameStat st;
      st.ticks = f.ticks;
      st.kind = transition_kind(prev_view, f.view);
      st.diff = diff_frames(prev, f.pages);
      r.frames.push_back(st);
    }
    prev = f.pages;
    prev_view = f.view;
  });
  // Events exactly at the window start belong to the window.
  s.script.sort();
  Counters before;
  std::uint64_t power_before = 0;
  bool started = false;
  for (const Event& e : s.script.events()) {
    if (!started && e.ticks >= s.window_from) {
      replay.run_until(s.window_from);
      before = replay.counters();
      power_before = replay.counters().commands[static_cast<std::size_t>(CommandType::DisplayPower)];
      in_window = started = true;
    }
    if (e.ticks >= s.window_to) break;
    replay.post(e);
  }
  if (!started) {
    replay.run_until(s.window_from);
    before = replay.counters();
    power_before = replay.counters().commands[static_cast<std::size_t>(CommandType::DisplayPower)];
    in_window = true;
  }
  // Timers due exactly at the end belong to the next window.
  if (s.window_to > 0) replay.run_until(s.window_to - 1);
  r.counters = replay.counters() - before;
  r.power_commands = replay.counters().commands[static_cast<std::size_t>(CommandType::DisplayPower)] - power_before;
  return r;
}

Dist dist(std::vector<double> v) {
  Dist d;
  d.n = v.size();
  if (v.empty()) return d;
  std::sort(v.begin(), v.end());
  const auto rank = [&](double q) {
    std::size_t i = static_cast<std::size_t>(std::ceil(q * static_cast<double>(v.size())));
    return v[i == 0 ? 0 : i - 1];
  };
  d.median = rank(0.5);
  d.p95 = rank(0.95);
  d.max = v.back();
  double sum = 0;
  for (double x : v) sum += x;
  d.mean = sum / static_cast<double>(v.size());
  return d;
}

}  // namespace xbike::perf
