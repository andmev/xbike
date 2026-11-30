#include "sessions.h"

#include <algorithm>
#include <cmath>
#include <map>

#include "display/panel_control.h"
#include "recording_panel.h"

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

app::display::ControlConfig product_panel_config() {
  app::display::ControlConfig c{255, 16};
  c.full_refresh_ms = 60000;
  c.promote_permille = 750;
  c.max_write_bytes = 256;
  return c;
}

SessionResult run_session(Session s, const app::display::ControlConfig& panel_config) {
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
  // The product's panel logic with the product's configuration, brought up as the display thread
  // does at boot (blank, clear).
  RecordingPanel panel;
  panel.max_write_bytes = panel_config.max_write_bytes;  // the board fails a larger write
  app::display::PanelControl control(panel, panel_config);
  control.bring_up();
  UiBrightness target = UiBrightness::Off;
  EngineTraffic& et = r.engine;
  std::uint64_t last_full = s.window_from;
  const auto ms = [](std::uint64_t ticks) { return static_cast<std::int64_t>(ticks * 1000 / kSec); };
  replay.set_power_sink([&](std::uint64_t, UiBrightness level) {
    target = level;
    const std::size_t before = panel.calls.size();
    (void)control.apply_power(level);
    if (!in_window) return;
    for (std::size_t i = before; i < panel.calls.size(); ++i) {
      ++et.power_calls;
      et.power_bytes += panel.calls[i].op == RecordingPanel::Op::Contrast ? app::display::kContrastBusBytes
                                                                           : app::display::kBlankBusBytes;
    }
  });
  replay.set_frame_sink([&](const FrameRecord& f) {
    if (in_window) {
      FrameStat st;
      st.ticks = f.ticks;
      st.kind = transition_kind(prev_view, f.view);
      st.diff = diff_frames(prev, f.pages);
      const ChangeMask mask(prev, f.pages);
      for (int i = 0; i < kStrategies; ++i) st.strategy[static_cast<std::size_t>(i)] = cost_of(plan(static_cast<Strategy>(i), mask));
      r.frames.push_back(st);
    }
    prev = f.pages;
    prev_view = f.view;
    // The display thread: a frame for a panel that is to be blank is dropped.
    const std::uint64_t bytes0 = panel.bus_bytes, tx0 = panel.transactions, writes0 = panel.writes_ok;
    app::display::Shown shown = app::display::Shown::Failed;
    bool dropped = target == UiBrightness::Off;
    if (!dropped) {
      Framebuffer scratch = f.frame;  // the engine's mailbox slot, clobbered by show()
      shown = control.show(scratch, ms(f.ticks));
      if (shown != app::display::Shown::Failed && !panel.shows(f.pages)) ++et.mismatches;
    }
    if (!in_window) return;
    ++et.frames;
    const std::uint64_t bytes = panel.bus_bytes - bytes0;
    const std::uint64_t tx = panel.transactions - tx0;
    et.bus_bytes += bytes;
    et.transactions += tx;
    et.writes += panel.writes_ok - writes0;
    et.wire_us += wire_us(BusCost{static_cast<int>(bytes), static_cast<int>(tx)});
    et.bytes_per_frame.push_back(static_cast<double>(bytes));
    et.writes_per_frame.push_back(static_cast<double>(panel.writes_ok - writes0));
    if (dropped) {
      ++et.dropped_off;
      return;
    }
    if (shown == app::display::Shown::Full) {
      const double gap = static_cast<double>(f.ticks - last_full) / kSec;
      if (gap > et.max_full_gap_s) et.max_full_gap_s = gap;
      last_full = f.ticks;
    }
    switch (shown) {
      case app::display::Shown::Full: ++et.full; break;
      case app::display::Shown::Partial: ++et.partial; break;
      case app::display::Shown::Skipped: ++et.skipped; break;
      case app::display::Shown::Failed: ++et.failed; break;
    }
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
  if (et.frames > 0 && s.window_to > last_full) {
    et.max_full_gap_s = std::max(et.max_full_gap_s, static_cast<double>(s.window_to - last_full) / kSec);
  }
  r.counters = replay.counters() - before;
  r.power_commands = replay.counters().commands[static_cast<std::size_t>(CommandType::DisplayPower)] - power_before;
  return r;
}

double BusTotals::seconds_per_hour(double minutes, double tx_overhead_us) const {
  if (minutes <= 0) return 0;
  return (wire_us + transactions * tx_overhead_us) / 1e6 * 60.0 / minutes;
}

Summary summarize(const SessionResult& r) {
  Summary s;
  s.name = r.name;
  s.what = r.what;
  s.minutes = r.minutes;
  s.frames = r.frames.size();
  s.power_commands = r.power_commands;
  const Counters& c = r.counters;
  std::vector<double> pages, changed, span, bbox, runs, pp, bb;
  std::map<std::string, std::vector<const FrameStat*>> kinds;
  const BusCost full = cost_full();
  for (const FrameStat& f : r.frames) {
    pages.push_back(f.diff.pages);
    changed.push_back(f.diff.changed_bytes);
    span.push_back(f.diff.span_bytes);
    bbox.push_back(f.diff.bbox_bytes);
    runs.push_back(f.diff.runs);
    const BusCost cp = cost_per_page(f.diff), cb = cost_bbox(f.diff);
    pp.push_back(cp.bytes);
    bb.push_back(cb.bytes);
    if (f.diff.pages == 0) ++s.identical;
    kinds[f.kind].push_back(&f);
    s.full.bytes += full.bytes;
    s.full.transactions += full.transactions;
    s.full.wire_us += wire_us(full);
    s.per_page.bytes += cp.bytes;
    s.per_page.transactions += cp.transactions;
    s.per_page.wire_us += wire_us(cp);
    s.bbox.bytes += cb.bytes;
    s.bbox.transactions += cb.transactions;
    s.bbox.wire_us += wire_us(cb);
  }
  s.pages = dist(pages);
  s.changed_bytes = dist(changed);
  s.span_bytes = dist(span);
  s.bbox_bytes = dist(bbox);
  s.runs = dist(runs);
  s.per_page_bus_bytes = dist(pp);
  s.bbox_bus_bytes = dist(bb);
  for (std::size_t i = 0; i < static_cast<std::size_t>(kStrategies); ++i) {
    std::vector<double> sb, sw;
    for (const FrameStat& f : r.frames) {
      const BusCost& c = f.strategy[i];
      s.strategy[i].bytes += c.bytes;
      s.strategy[i].transactions += c.transactions;
      s.strategy[i].wire_us += wire_us(c);
      sb.push_back(c.bytes);
      sw.push_back(c.transactions / 2);
    }
    s.strategy_bytes[i] = dist(sb);
    s.strategy_writes[i] = dist(sw);
  }
  s.engine.bytes = static_cast<double>(r.engine.bus_bytes);
  s.engine.transactions = static_cast<double>(r.engine.transactions);
  s.engine.wire_us = r.engine.wire_us;
  s.engine_bytes_per_frame = dist(r.engine.bytes_per_frame);
  s.engine_writes_per_frame = dist(r.engine.writes_per_frame);
  for (const auto& [kind, list] : kinds) {
    Summary::Kind k;
    k.n = list.size();
    std::vector<double> kp, ks, kb;
    for (const FrameStat* f : list) {
      kp.push_back(f->diff.pages);
      ks.push_back(cost_per_page(f->diff).bytes);
      kb.push_back(cost_bbox(f->diff).bytes);
    }
    k.pages = dist(kp);
    k.per_page_bus_bytes = dist(ks);
    k.bbox_bus_bytes = dist(kb);
    s.by_kind.emplace_back(kind, k);
  }
  if (r.minutes <= 0) return s;
  const double per_min = 1.0 / r.minutes;
  const double secs = r.minutes * 60.0;
  s.events_per_s = static_cast<double>(c.handled) / secs;
  s.commands_per_s = static_cast<double>(c.commands_total()) / secs;
  s.frames_per_min = static_cast<double>(s.frames) * per_min;
  s.core_ticks_periodic_per_min = static_cast<double>(c.ticks_periodic) * per_min;
  s.core_ticks_deadline_per_min = static_cast<double>(c.ticks_deadline) * per_min;
  s.arm_timer_per_min = static_cast<double>(c.commands[static_cast<std::size_t>(CommandType::ArmTimer)]) * per_min;
  s.wake_core_timers = s.core_ticks_periodic_per_min + s.core_ticks_deadline_per_min;
  s.wake_wdt_feed = static_cast<double>(c.feed_wakes) * per_min;
  s.wake_reed_irq = static_cast<double>(c.events[static_cast<std::size_t>(EventType::ReedEdge)]) * per_min;
  s.wake_button_irq = static_cast<double>(c.events[static_cast<std::size_t>(EventType::ButtonEdge)]) * per_min;
  s.wake_battery = 5.0 * static_cast<double>(c.commands[static_cast<std::size_t>(CommandType::SampleBattery)]) * per_min;
  // The display thread's pass itself runs in the app thread's wake-up (it is woken by the command);
  // what wakes the CPU again is the end of each I2C transaction. Since R4 counted from what the
  // product's panel logic actually sent (frame writes: 2 transactions each; power calls: 1 each),
  // R2 modelled 2 per DisplayFrame and 1 per DisplayPower command.
  s.wake_i2c = static_cast<double>(r.engine.transactions + r.engine.power_calls) * per_min;
  s.wake_total = s.wake_core_timers + s.wake_wdt_feed + s.wake_reed_irq + s.wake_button_irq + s.wake_battery +
                 s.wake_i2c;
  return s;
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
  d.min = v.front();
  d.median = rank(0.5);
  d.p95 = rank(0.95);
  d.max = v.back();
  double sum = 0;
  for (double x : v) sum += x;
  d.mean = sum / static_cast<double>(v.size());
  return d;
}

}  // namespace xbike::perf
