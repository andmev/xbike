// perf_host: the host-side baseline of docs/perf-ledger.md. Run through firmware/scripts/perf_host.sh.
//
//   1. Render cost of every golden view (the list of core/test/test_screen_render.cpp, copied here):
//      pixel writes and fill() calls (architecture-independent operation counts) and wall time per
//      render() on this host (a proxy only: an x86/arm64 host, not the 64 MHz Cortex-M4).
//   2. Frame conversion (to_pages) and frame diff wall time.
//   3. The replayed sessions (sessions.h): display traffic, partial-update potential, bus time, and
//      the core's events, commands and timer wake-ups per state.
// Output: one JSON object between the lines "PERF-JSON-BEGIN" and "PERF-JSON-END", then a table.
// Options: --repeats N (timing repeats, default 7), --iterations N (renders per repeat, default 4000),
//          --json FILE (also write the JSON there). Bus time is given for 0, 150 and 300 us of driver
//          time per I2C transaction (unmeasured; the board's disp_wr gives the real figure).
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include <xbike/screen_render.h>

#include "canvas.h"
#include "display/frame_convert.h"
#include "frame_diff.h"
#include "screen_draw.h"
#include "sessions.h"

using namespace xbike;
using namespace xbike::perf;

namespace {

// ---- golden views (copy of core/test/test_screen_render.cpp golden_views()) ----------------------

UiView ride() {
  UiView v;
  v.screen = UiScreen::Ride;
  v.brightness = UiBrightness::Full;
  v.level = 8;
  v.cadence_rpm = 85;
  v.power_w = 152;
  v.power_valid = true;
  v.battery_percent = 76;
  v.ble_connected = true;
  return v;
}

UiView info() {
  UiView v = ride();
  v.screen = UiScreen::Info;
  const char version[] = "0.3.0-dev";
  std::memcpy(v.fw_version.data(), version, sizeof(version));
  v.battery_mv = 3912;
  v.reset_reason = 4;
  v.address_tail = 0x3C7A;
  return v;
}

struct Named {
  std::string name;
  UiView view;
};

template <typename Edit>
Named named(const char* name, UiView v, Edit edit) {
  edit(v);
  return {name, v};
}

std::vector<Named> golden_views() {
  const auto same = [](UiView&) {};
  return {
      named("ride", ride(), same),
      named("ride_level_0", ride(), [](UiView& v) { v.level = 0; }),
      named("ride_level_1", ride(), [](UiView& v) { v.level = 1; }),
      named("ride_level_9", ride(), [](UiView& v) { v.level = 9; }),
      named("ride_level_10", ride(), [](UiView& v) { v.level = 10; }),
      named("ride_level_16", ride(), [](UiView& v) { v.level = 16; }),
      named("ride_cadence_0", ride(), [](UiView& v) { v.cadence_rpm = 0; }),
      named("ride_cadence_99", ride(), [](UiView& v) { v.cadence_rpm = 99; }),
      named("ride_cadence_100", ride(), [](UiView& v) { v.cadence_rpm = 100; }),
      named("ride_cadence_199", ride(), [](UiView& v) { v.cadence_rpm = 199; }),
      named("ride_power_0", ride(), [](UiView& v) { v.power_w = 0; }),
      named("ride_power_99", ride(), [](UiView& v) { v.power_w = 99; }),
      named("ride_power_100", ride(), [](UiView& v) { v.power_w = 100; }),
      named("ride_power_999", ride(), [](UiView& v) { v.power_w = 999; }),
      named("ride_power_invalid", ride(), [](UiView& v) { v.power_valid = false; }),
      named("ride_safe_mode", ride(), [](UiView& v) { v.safe_mode = true; }),
      named("ride_battery_0", ride(), [](UiView& v) { v.battery_percent = 0; }),
      named("ride_battery_50", ride(), [](UiView& v) { v.battery_percent = 50; }),
      named("ride_battery_5", ride(), [](UiView& v) { v.battery_percent = 5; }),
      named("ride_battery_96", ride(), [](UiView& v) { v.battery_percent = 96; }),
      named("ride_battery_100", ride(), [](UiView& v) { v.battery_percent = 100; }),
      named("ride_battery_0_charging", ride(), [](UiView& v) { v.battery_percent = 0; v.charging = true; }),
      named("ride_battery_50_charging", ride(), [](UiView& v) { v.battery_percent = 50; v.charging = true; }),
      named("ride_battery_100_charging", ride(), [](UiView& v) { v.battery_percent = 100; v.charging = true; }),
      named("ride_not_connected", ride(), [](UiView& v) { v.ble_connected = false; }),
      named("ride_shift_1_1", ride(), [](UiView& v) { v.shift_x = 1; v.shift_y = 1; }),
      named("prompt", ride(), [](UiView& v) { v.screen = UiScreen::LevelPrompt; }),
      named("prompt_level_0", ride(), [](UiView& v) { v.screen = UiScreen::LevelPrompt; v.level = 0; }),
      named("prompt_level_16", ride(), [](UiView& v) { v.screen = UiScreen::LevelPrompt; v.level = 16; }),
      named("prompt_shift_1_1", ride(), [](UiView& v) { v.screen = UiScreen::LevelPrompt; v.shift_x = 1; v.shift_y = 1; }),
      named("prompt_worst_case", ride(),
            [](UiView& v) {
              v.screen = UiScreen::LevelPrompt;
              v.level = 16;
              v.cadence_rpm = 888;
              v.power_w = 888;
              v.battery_percent = 100;
              v.charging = true;
              v.ble_connected = false;
            }),
      named("check_level", ride(), [](UiView& v) { v.screen = UiScreen::CheckLevel; }),
      named("check_level_16", ride(), [](UiView& v) { v.screen = UiScreen::CheckLevel; v.level = 16; }),
      named("low_battery", ride(), [](UiView& v) { v.screen = UiScreen::LowBattery; v.battery_percent = 5; }),
      named("info", info(), same),
      named("info_countdown", info(), [](UiView& v) { v.bootloader_countdown_s = 5; }),
      named("ride_connected_2", ride(), [](UiView& v) { v.connected_step = 2; }),
      named("check_level_0", ride(), [](UiView& v) { v.screen = UiScreen::CheckLevel; v.level = 0; v.power_valid = false; }),
      named("low_battery_100", ride(), [](UiView& v) { v.screen = UiScreen::LowBattery; v.battery_percent = 100; }),
      named("boot_3", ride(), [](UiView& v) { v.screen = UiScreen::Boot; v.boot_step = 3; }),
      named("info_countdown_1", info(), [](UiView& v) { v.bootloader_countdown_s = 1; }),
      named("info_countdown_9", info(), [](UiView& v) { v.bootloader_countdown_s = 9; }),
      named("off", ride(), [](UiView& v) { v.screen = UiScreen::Off; }),
      // FW3.14: the celebration's pictures (rise, up, the two that alternate).
      named("celebrate_0", ride(), [](UiView& v) { v.screen = UiScreen::Celebrate; }),
      named("celebrate_1", ride(), [](UiView& v) { v.screen = UiScreen::Celebrate; v.celebrate_step = 1; }),
      named("celebrate_2", ride(), [](UiView& v) { v.screen = UiScreen::Celebrate; v.celebrate_step = 2; }),
      named("celebrate_3", ride(), [](UiView& v) { v.screen = UiScreen::Celebrate; v.celebrate_step = 3; }),
  };
}

class CountingCanvas : public Canvas {
 public:
  using Canvas::Canvas;
  std::uint64_t pixels = 0;
  std::uint64_t fills = 0;

 protected:
  void on_fill(int p) override {
    pixels += static_cast<std::uint64_t>(p);
    ++fills;
  }
};

struct Options {
  int repeats = 7;
  int iterations = 4000;
  std::string json_path;
};

volatile std::uint32_t g_sink = 0;  // keeps the timed work from being optimised away

using Clock = std::chrono::steady_clock;

// Nanoseconds per call of `f`: median, min and max over the repeats (Dist::min is the minimum).
template <typename F>
Dist time_ns(const Options& o, F&& f) {
  std::vector<double> per_call;
  for (int r = 0; r < o.repeats; ++r) {
    const auto t0 = Clock::now();
    for (int i = 0; i < o.iterations; ++i) f();
    const auto t1 = Clock::now();
    per_call.push_back(std::chrono::duration<double, std::nano>(t1 - t0).count() / o.iterations);
  }
  return dist(per_call);
}

std::string num(double v) {
  char b[32];
  if (v == static_cast<double>(static_cast<long long>(v)) && std::abs(v) < 1e15) {
    std::snprintf(b, sizeof(b), "%lld", static_cast<long long>(v));
  } else {
    std::snprintf(b, sizeof(b), "%.4g", v);
  }
  return b;
}

std::string dist_json(const Dist& d) {
  return "{\"median\":" + num(d.median) + ",\"p95\":" + num(d.p95) + ",\"max\":" + num(d.max) +
         ",\"mean\":" + num(d.mean) + ",\"n\":" + num(static_cast<double>(d.n)) + "}";
}

}  // namespace

int main(int argc, char** argv) {
  Options o;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--repeats" && i + 1 < argc) o.repeats = std::max(1, std::atoi(argv[++i]));
    else if (a == "--iterations" && i + 1 < argc) o.iterations = std::max(1, std::atoi(argv[++i]));
    else if (a == "--json" && i + 1 < argc) o.json_path = argv[++i];
    else {
      std::fprintf(stderr, "usage: %s [--repeats N] [--iterations N] [--json FILE]\n", argv[0]);
      return 2;
    }
  }
  std::ostringstream js;
  std::ostringstream tab;
  js << "{\"schema\":1,\"tool\":\"perf_host\",\"repeats\":" << o.repeats << ",\"iterations\":" << o.iterations
     << "";

  // ---- 1. render cost ---------------------------------------------------------------------------
  js << ",\"render\":[";
  tab << "RENDER (host wall time is a proxy; pixel writes and fills are exact operation counts)\n";
  tab << "  view                        pixels  fills  ns/render median [min..max]\n";
  std::uint64_t worst_pixels = 0;
  std::string worst_name;
  double worst_ns = 0;
  bool first = true;
  for (const Named& n : golden_views()) {
    Framebuffer scratch{};
    CountingCanvas c(scratch, clamped_shift(n.view.shift_x), clamped_shift(n.view.shift_y));
    if (n.view.screen != UiScreen::Off) draw_screen(n.view, c);
    Framebuffer fb{};
    const Dist t = time_ns(o, [&] {
      render(n.view, fb);
      g_sink = g_sink + fb[37];
    });
    if (c.pixels > worst_pixels) {
      worst_pixels = c.pixels;
      worst_name = n.name;
    }
    worst_ns = std::max(worst_ns, t.median);
    js << (first ? "" : ",") << "{\"view\":\"" << n.name << "\",\"pixel_writes\":" << c.pixels
       << ",\"fills\":" << c.fills << ",\"ns_median\":" << num(t.median) << ",\"ns_min\":" << num(t.min)
       << ",\"ns_max\":" << num(t.max) << "}";
    first = false;
    char line[160];
    std::snprintf(line, sizeof(line), "  %-26s %7llu %6llu  %8.0f [%.0f..%.0f]\n", n.name.c_str(),
                  static_cast<unsigned long long>(c.pixels), static_cast<unsigned long long>(c.fills), t.median,
                  t.min, t.max);
    tab << line;
  }
  js << "],\"render_worst\":{\"view\":\"" << worst_name << "\",\"pixel_writes\":" << worst_pixels
     << ",\"ns_median_max_over_views\":" << num(worst_ns) << "}";

  // ---- 2. conversion and diff -------------------------------------------------------------------
  {
    Framebuffer fb{};
    render(ride(), fb);
    app::display::PageFrame a{}, b{};
    const Dist conv = time_ns(o, [&] {
      app::display::to_pages(fb, a);
      g_sink = g_sink + a.bytes[100];
    });
    UiView v2 = ride();
    v2.cadence_rpm = 86;
    Framebuffer fb2{};
    render(v2, fb2);
    app::display::to_pages(fb2, b);
    const Dist dif = time_ns(o, [&] {
      const FrameDiff d = diff_frames(a, b);
      g_sink = g_sink + static_cast<std::uint32_t>(d.pages);
    });
    js << ",\"convert\":{\"to_pages_ns_median\":" << num(conv.median) << ",\"to_pages_ns_min\":" << num(conv.min)
       << ",\"to_pages_ns_max\":" << num(conv.max) << ",\"diff_ns_median\":" << num(dif.median)
       << ",\"diff_ns_min\":" << num(dif.min) << ",\"diff_ns_max\":" << num(dif.max) << "}";
    char line[200];
    std::snprintf(line, sizeof(line), "  to_pages (frame conversion)        %8.0f ns [%.0f..%.0f]\n"
                  "  diff_frames (page/column diff)     %8.0f ns [%.0f..%.0f]\n",
                  conv.median, conv.min, conv.max, dif.median, dif.min, dif.max);
    tab << line;
    // The product's whole frame path on the display thread (R4): PanelControl::show() of a ride
    // frame that alternates between two cadences (conversion, diff, rectangle, repack), against a
    // device that does nothing; host wall time, a proxy.
    struct NullPanel final : app::display::DisplayDevice {
      int start() override { return 0; }
      int write(const app::display::Region&, const std::uint8_t* d) override { return d[0] == 0x5A ? 0 : 0; }
      int blanking_on() override { return 0; }
      int blanking_off() override { return 0; }
      int set_contrast(std::uint8_t) override { return 0; }
    } null_panel;
    app::display::PanelControl control(null_panel, product_panel_config());
    control.bring_up();
    (void)control.apply_power(UiBrightness::Dim);
    Framebuffer scratch{};
    bool odd = false;
    const Dist show = time_ns(o, [&] {
      scratch = odd ? fb2 : fb;
      odd = !odd;
      g_sink = g_sink + static_cast<std::uint32_t>(control.show(scratch, 0));
    });
    js << ",\"panel_show\":{\"ns_median\":" << num(show.median) << ",\"ns_min\":" << num(show.min)
       << ",\"ns_max\":" << num(show.max) << "}";
    std::snprintf(line, sizeof(line), "  PanelControl::show (convert, diff, rectangle) %8.0f ns [%.0f..%.0f]\n",
                  show.median, show.min, show.max);
    tab << line;
  }

  // ---- 3. bus model -----------------------------------------------------------------------------
  const BusCost full = cost_full();
  const double full_wire = wire_us(full);
  js << ",\"bus\":{\"scl_hz\":400000,\"bits_per_byte\":" << kBitsPerByte << ",\"full_frame_bytes\":" << full.bytes
     << ",\"full_frame_transactions\":" << full.transactions << ",\"full_frame_wire_us\":" << num(full_wire)
     << "}";
  {
    char line[200];
    std::snprintf(line, sizeof(line),
                  "\nBUS MODEL: full frame = %d bytes in %d transactions = %.1f us on the wire at 400 kHz "
                  "(plus the driver's time per transaction: see the sensitivity table)\n",
                  full.bytes, full.transactions, full_wire);
    tab << line;
  }

  // ---- 4. sessions ------------------------------------------------------------------------------
  js << ",\"bus_overheads_us\":[0,150,300],\"sessions\":{";
  tab << "\nSESSIONS (deterministic: identical on every run)\n";
  tab << "  session                   min    ev/s   cmd/s  coreTickP/min coreTickD/min armT/min frames/min ident  "
         "pages med/p95/max  bus bytes/frame full|page med,p95|rect med,p95\n";
  std::ostringstream bus_tab, wake_tab, engine_tab, strat_tab;
  strat_tab << "\nPARTIAL-UPDATE STRATEGIES (perf/region_strategies.h; each frame against the previous one; bands and "
               "guillotine choose at 150 us per transaction)\n"
            << "  session                  strategy    bytes/frame med  p95 | writes/frame med p95 | bus-active s/hour 0 / "
               "150 / 300 us\n";
  engine_tab << "\nACTUAL DISPLAY TRAFFIC: the product's panel logic (display/panel_control.h) against a recording panel\n"
             << "  session                  frames  full  part  skip  off  fail | bytes/frame med  p95 | writes/frame med p95"
                " | bus-active s/hour 0 / 150 / 300 us | power calls  mismatches\n";
  bus_tab << "\nBUS-ACTIVE SECONDS PER HOUR by driver time per transaction (full | per-page | rectangle)\n"
          << "  session                    0 us                    150 us                  300 us\n";
  wake_tab << "\nCPU WAKE-UPS PER MINUTE (modelled; Bluetooth radio events not included, see the ledger)\n"
           << "  session                  core-timer  wdt-feed  reed-irq  button-irq  battery  i2c(sent)   total\n";
  first = true;
  for (Session& sess : all_sessions()) {
    const SessionResult r = run_session(sess);
    const Summary m = summarize(r);
    const Counters& c = r.counters;
    js << (first ? "" : ",") << "\"" << m.name << "\":{\"what\":\"" << m.what << "\",\"minutes\":" << num(m.minutes)
       << ",\"events\":" << c.handled << ",\"events_per_s\":" << num(m.events_per_s)
       << ",\"commands\":" << c.commands_total() << ",\"commands_per_s\":" << num(m.commands_per_s)
       << ",\"core_timer_ticks_periodic_per_min\":" << num(m.core_ticks_periodic_per_min)
       << ",\"core_timer_ticks_deadline_per_min\":" << num(m.core_ticks_deadline_per_min)
       << ",\"arm_timer_per_min\":" << num(m.arm_timer_per_min)
       << ",\"cpu_wakeups_per_min_model\":{\"core_timers\":" << num(m.wake_core_timers)
       << ",\"wdt_feed\":" << num(m.wake_wdt_feed) << ",\"reed_irq\":" << num(m.wake_reed_irq)
       << ",\"button_irq\":" << num(m.wake_button_irq) << ",\"battery_saadc\":" << num(m.wake_battery)
       << ",\"i2c_transactions\":" << num(m.wake_i2c) << ",\"total_without_ble\":" << num(m.wake_total) << "}";
    js << ",\"events_by_type\":{";
    bool f2 = true;
    for (std::size_t i = 0; i < kEventTypes; ++i) {
      if (c.events[i] == 0) continue;
      js << (f2 ? "" : ",") << "\"" << event_name(static_cast<EventType>(i)) << "\":" << c.events[i];
      f2 = false;
    }
    js << "},\"commands_by_type\":{";
    f2 = true;
    for (std::size_t i = 0; i < kCommandTypes; ++i) {
      if (c.commands[i] == 0) continue;
      js << (f2 ? "" : ",") << "\"" << command_name(static_cast<CommandType>(i)) << "\":" << c.commands[i];
      f2 = false;
    }
    js << "},\"frames\":" << m.frames << ",\"frames_per_min\":" << num(m.frames_per_min)
       << ",\"identical_frames\":" << m.identical << ",\"display_power_commands\":" << m.power_commands
       << ",\"pages\":" << dist_json(m.pages) << ",\"changed_bytes\":" << dist_json(m.changed_bytes)
       << ",\"span_bytes\":" << dist_json(m.span_bytes) << ",\"bbox_bytes\":" << dist_json(m.bbox_bytes)
       << ",\"column_runs\":" << dist_json(m.runs) << ",\"bus_bytes_per_frame\":{\"full\":" << cost_full().bytes
       << ",\"per_page\":" << dist_json(m.per_page_bus_bytes) << ",\"bbox\":" << dist_json(m.bbox_bus_bytes) << "}";
    js << ",\"bus\":{";
    const std::pair<const char*, const BusTotals*> strategies[] = {{"full", &m.full}, {"per_page", &m.per_page}, {"bbox", &m.bbox}};
    f2 = true;
    for (const auto& [sname, t] : strategies) {
      js << (f2 ? "" : ",") << "\"" << sname << "\":{\"bytes\":" << num(t->bytes) << ",\"transactions\":"
         << num(t->transactions) << ",\"active_s_per_hour\":{\"0\":" << num(t->seconds_per_hour(m.minutes, 0))
         << ",\"150\":" << num(t->seconds_per_hour(m.minutes, 150)) << ",\"300\":"
         << num(t->seconds_per_hour(m.minutes, 300)) << "}}";
      f2 = false;
    }
    {
      const EngineTraffic& e = r.engine;
      js << "},\"engine\":{\"frames\":" << e.frames << ",\"full\":" << e.full << ",\"partial\":" << e.partial
         << ",\"skipped\":" << e.skipped << ",\"dropped_off\":" << e.dropped_off << ",\"failed\":" << e.failed
         << ",\"writes\":" << e.writes << ",\"bus_bytes\":" << e.bus_bytes << ",\"transactions\":" << e.transactions
         << ",\"power_calls\":" << e.power_calls << ",\"power_bytes\":" << e.power_bytes
         << ",\"mismatches\":" << e.mismatches << ",\"bytes_per_frame\":" << dist_json(m.engine_bytes_per_frame)
         << ",\"writes_per_frame\":" << dist_json(m.engine_writes_per_frame)
         << ",\"active_s_per_hour\":{\"0\":" << num(m.engine.seconds_per_hour(m.minutes, 0))
         << ",\"150\":" << num(m.engine.seconds_per_hour(m.minutes, 150))
         << ",\"300\":" << num(m.engine.seconds_per_hour(m.minutes, 300)) << "}";
    }
    js << "},\"by_transition\":{";
    f2 = true;
    for (const auto& [kind, k] : m.by_kind) {
      js << (f2 ? "" : ",") << "\"" << kind << "\":{\"n\":" << k.n << ",\"pages\":" << dist_json(k.pages)
         << ",\"per_page_bytes\":" << dist_json(k.per_page_bus_bytes) << ",\"bbox_bytes\":" << dist_json(k.bbox_bus_bytes)
         << "}";
      f2 = false;
    }
    js << "}}";
    first = false;
    char line[400];
    std::snprintf(line, sizeof(line),
                  "  %-24s %5.1f %7.3f %7.3f %13.2f %13.3f %8.2f %10.2f %5zu  %4.0f/%3.0f/%3.0f      %d|%4.0f,%4.0f|%4.0f,%4.0f\n",
                  m.name.c_str(), m.minutes, m.events_per_s, m.commands_per_s, m.core_ticks_periodic_per_min,
                  m.core_ticks_deadline_per_min, m.arm_timer_per_min, m.frames_per_min, m.identical, m.pages.median,
                  m.pages.p95, m.pages.max, cost_full().bytes, m.per_page_bus_bytes.median, m.per_page_bus_bytes.p95,
                  m.bbox_bus_bytes.median, m.bbox_bus_bytes.p95);
    tab << line;
    for (const auto& [kind, k] : m.by_kind) {
      std::snprintf(line, sizeof(line), "      %-8s n=%-5zu pages med %.0f p95 %.0f max %.0f; per-page bytes med %.0f p95 %.0f\n",
                    kind.c_str(), k.n, k.pages.median, k.pages.p95, k.pages.max, k.per_page_bus_bytes.median,
                    k.per_page_bus_bytes.p95);
      tab << line;
    }
    std::snprintf(line, sizeof(line), "  %-24s %6.2f|%6.2f|%6.2f    %6.2f|%6.2f|%6.2f    %6.2f|%6.2f|%6.2f\n", m.name.c_str(),
                  m.full.seconds_per_hour(m.minutes, 0), m.per_page.seconds_per_hour(m.minutes, 0),
                  m.bbox.seconds_per_hour(m.minutes, 0), m.full.seconds_per_hour(m.minutes, 150),
                  m.per_page.seconds_per_hour(m.minutes, 150), m.bbox.seconds_per_hour(m.minutes, 150),
                  m.full.seconds_per_hour(m.minutes, 300), m.per_page.seconds_per_hour(m.minutes, 300),
                  m.bbox.seconds_per_hour(m.minutes, 300));
    bus_tab << line;
    {
      const EngineTraffic& e = r.engine;
      std::snprintf(line, sizeof(line),
                    "  %-24s %6llu %5llu %5llu %5llu %4llu %5llu |     %6.0f %6.0f |      %4.0f %4.0f | %7.2f %7.2f %7.2f | %6llu %6llu\n",
                    m.name.c_str(), static_cast<unsigned long long>(e.frames), static_cast<unsigned long long>(e.full),
                    static_cast<unsigned long long>(e.partial), static_cast<unsigned long long>(e.skipped),
                    static_cast<unsigned long long>(e.dropped_off), static_cast<unsigned long long>(e.failed),
                    m.engine_bytes_per_frame.median, m.engine_bytes_per_frame.p95, m.engine_writes_per_frame.median,
                    m.engine_writes_per_frame.p95, m.engine.seconds_per_hour(m.minutes, 0),
                    m.engine.seconds_per_hour(m.minutes, 150), m.engine.seconds_per_hour(m.minutes, 300),
                    static_cast<unsigned long long>(e.power_calls), static_cast<unsigned long long>(e.mismatches));
      engine_tab << line;
    }
    for (std::size_t i = 0; i < static_cast<std::size_t>(kStrategies); ++i) {
      if (m.frames == 0) break;
      std::snprintf(line, sizeof(line), "  %-24s %-10s     %6.0f %6.0f |      %4.0f %4.0f | %7.2f %7.2f %7.2f\n",
                    i == 0 ? m.name.c_str() : "", kStrategyNames[i], m.strategy_bytes[i].median, m.strategy_bytes[i].p95,
                    m.strategy_writes[i].median, m.strategy_writes[i].p95, m.strategy[i].seconds_per_hour(m.minutes, 0),
                    m.strategy[i].seconds_per_hour(m.minutes, 150), m.strategy[i].seconds_per_hour(m.minutes, 300));
      strat_tab << line;
    }
    std::snprintf(line, sizeof(line), "  %-24s %10.2f %9.2f %9.2f %11.2f %8.3f %10.2f %8.2f\n", m.name.c_str(),
                  m.wake_core_timers, m.wake_wdt_feed, m.wake_reed_irq, m.wake_button_irq, m.wake_battery, m.wake_i2c,
                  m.wake_total);
    wake_tab << line;
  }
  // ---- 5. full-refresh policy (R4 step 3): the same sessions with other panel configurations -----
  {
    struct Variant {
      const char* name;
      std::uint32_t refresh_ms;
      std::uint16_t promote;
    };
    const Variant variants[] = {{"none", 0, 0},          {"every 60 s", 60000, 0},   {"every 300 s", 300000, 0},
                                {"promote 75%", 0, 750}, {"promote 75% + 60 s", 60000, 750},
                                {"promote 75% + 300 s", 300000, 750},
                                {"promote 90% + 300 s", 300000, 900}};
    tab << "\nFULL-REFRESH POLICY (the product's panel logic, other configurations; product = "
        << product_panel_config().full_refresh_ms / 1000 << " s, promote " << product_panel_config().promote_permille
        << " permille)\n  session                  policy                full  part  skip | s/hour 0 / 150 / 300 us | longest "
           "without a full write\n";
    std::vector<Session> pick;
    for (Session& sess : all_sessions())
      if (sess.name == "ride_60min" || sess.name == "buttons_5min" || sess.name == "state_riding") pick.push_back(sess);
    for (const Session& sess : pick) {
      bool first_row = true;
      for (const Variant& v : variants) {
        app::display::ControlConfig cfg = product_panel_config();
        cfg.full_refresh_ms = v.refresh_ms;
        cfg.promote_permille = v.promote;
        const SessionResult r = run_session(sess, cfg);
        const Summary m = summarize(r);
        char line[300];
        std::snprintf(line, sizeof(line), "  %-24s %-20s %5llu %5llu %5llu | %6.2f %6.2f %6.2f | %7.0f s\n",
                      first_row ? sess.name.c_str() : "", v.name, static_cast<unsigned long long>(r.engine.full),
                      static_cast<unsigned long long>(r.engine.partial), static_cast<unsigned long long>(r.engine.skipped),
                      m.engine.seconds_per_hour(m.minutes, 0), m.engine.seconds_per_hour(m.minutes, 150),
                      m.engine.seconds_per_hour(m.minutes, 300), r.engine.max_full_gap_s);
        tab << line;
        first_row = false;
      }
    }
    // ---- 6. the largest write (R4: the I2C concatenation buffer must hold 1 + this) ------------
    tab << "\nWRITE SIZE CAP (most data bytes per device write; i2c1 concat buffer = cap + 1; product = "
        << product_panel_config().max_write_bytes
        << ")\n  session                  cap    writes/frame med p95 max | bus bytes | s/hour 0 / 150 / 300 us\n";
    for (const Session& sess : pick) {
      bool first_row = true;
      for (const std::uint16_t cap : {1024, 512, 256, 128}) {
        app::display::ControlConfig cfg = product_panel_config();
        cfg.max_write_bytes = cap;
        const SessionResult r = run_session(sess, cfg);
        const Summary m = summarize(r);
        char line[300];
        std::snprintf(line, sizeof(line), "  %-24s %5u      %4.0f %4.0f %4.0f | %9llu | %6.2f %6.2f %6.2f\n",
                      first_row ? sess.name.c_str() : "", static_cast<unsigned>(cap), m.engine_writes_per_frame.median,
                      m.engine_writes_per_frame.p95, m.engine_writes_per_frame.max,
                      static_cast<unsigned long long>(r.engine.bus_bytes), m.engine.seconds_per_hour(m.minutes, 0),
                      m.engine.seconds_per_hour(m.minutes, 150), m.engine.seconds_per_hour(m.minutes, 300));
        tab << line;
        first_row = false;
      }
    }
  }
  js << "},\"ble_model_events_per_min\":{\"connected_min\":" << num(kBleConnEventsPerMinMin)
     << ",\"connected_max\":" << num(kBleConnEventsPerMinMax) << ",\"slow_advertising\":" << num(kBleSlowAdvEventsPerMin)
     << "}}";
  tab << bus_tab.str() << strat_tab.str() << engine_tab.str() << wake_tab.str();
  {
    char line[200];
    std::snprintf(line, sizeof(line),
                  "  + Bluetooth (model): %.0f-%.0f connection events/min while connected, %.1f/min slow advertising\n",
                  kBleConnEventsPerMinMin, kBleConnEventsPerMinMax, kBleSlowAdvEventsPerMin);
    tab << line;
  }

  std::printf("PERF-JSON-BEGIN\n%s\nPERF-JSON-END\n%s", js.str().c_str(), tab.str().c_str());
  if (!o.json_path.empty()) {
    FILE* f = std::fopen(o.json_path.c_str(), "w");
    if (f == nullptr) return 1;
    std::fprintf(f, "%s\n", js.str().c_str());
    std::fclose(f);
  }
  return static_cast<int>(g_sink & 0u);
}
