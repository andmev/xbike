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
//          --json FILE (also write the JSON there), --tx-overhead-us X (driver time per I2C
//          transaction for the bus model, default 0 = wire time only).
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
      named("info_countdown_1", info(), [](UiView& v) { v.bootloader_countdown_s = 1; }),
      named("info_countdown_9", info(), [](UiView& v) { v.bootloader_countdown_s = 9; }),
      named("off", ride(), [](UiView& v) { v.screen = UiScreen::Off; }),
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
  double tx_overhead_us = 0.0;
  std::string json_path;
};

volatile std::uint32_t g_sink = 0;  // keeps the timed work from being optimised away

using Clock = std::chrono::steady_clock;

// Nanoseconds per call of `f`: median, min and max over the repeats.
template <typename F>
Dist time_ns(const Options& o, F&& f) {
  std::vector<double> per_call;
  for (int r = 0; r < o.repeats; ++r) {
    const auto t0 = Clock::now();
    for (int i = 0; i < o.iterations; ++i) f();
    const auto t1 = Clock::now();
    per_call.push_back(std::chrono::duration<double, std::nano>(t1 - t0).count() / o.iterations);
  }
  Dist d = dist(per_call);
  d.mean = *std::min_element(per_call.begin(), per_call.end());  // reused as "min" below
  return d;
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

struct StrategyTotals {
  double bytes = 0, transactions = 0, wire_us = 0;
};

}  // namespace

int main(int argc, char** argv) {
  Options o;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--repeats" && i + 1 < argc) o.repeats = std::max(1, std::atoi(argv[++i]));
    else if (a == "--iterations" && i + 1 < argc) o.iterations = std::max(1, std::atoi(argv[++i]));
    else if (a == "--json" && i + 1 < argc) o.json_path = argv[++i];
    else if (a == "--tx-overhead-us" && i + 1 < argc) o.tx_overhead_us = std::atof(argv[++i]);
    else {
      std::fprintf(stderr, "usage: %s [--repeats N] [--iterations N] [--json FILE] [--tx-overhead-us X]\n", argv[0]);
      return 2;
    }
  }
  std::ostringstream js;
  std::ostringstream tab;
  js << "{\"schema\":1,\"tool\":\"perf_host\",\"repeats\":" << o.repeats << ",\"iterations\":" << o.iterations
     << ",\"tx_overhead_us\":" << num(o.tx_overhead_us);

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
       << ",\"fills\":" << c.fills << ",\"ns_median\":" << num(t.median) << ",\"ns_min\":" << num(t.mean)
       << ",\"ns_max\":" << num(t.max) << "}";
    first = false;
    char line[160];
    std::snprintf(line, sizeof(line), "  %-26s %7llu %6llu  %8.0f [%.0f..%.0f]\n", n.name.c_str(),
                  static_cast<unsigned long long>(c.pixels), static_cast<unsigned long long>(c.fills), t.median,
                  t.mean, t.max);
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
    js << ",\"convert\":{\"to_pages_ns_median\":" << num(conv.median) << ",\"to_pages_ns_min\":" << num(conv.mean)
       << ",\"to_pages_ns_max\":" << num(conv.max) << ",\"diff_ns_median\":" << num(dif.median)
       << ",\"diff_ns_min\":" << num(dif.mean) << ",\"diff_ns_max\":" << num(dif.max) << "}";
    char line[200];
    std::snprintf(line, sizeof(line), "  to_pages (frame conversion)        %8.0f ns [%.0f..%.0f]\n"
                  "  diff_frames (page/column diff)     %8.0f ns [%.0f..%.0f]\n",
                  conv.median, conv.mean, conv.max, dif.median, dif.mean, dif.max);
    tab << line;
  }

  // ---- 3. bus model -----------------------------------------------------------------------------
  const BusCost full = cost_full();
  const double full_wire = wire_us(full);
  js << ",\"bus\":{\"scl_hz\":400000,\"bits_per_byte\":" << kBitsPerByte << ",\"full_frame_bytes\":" << full.bytes
     << ",\"full_frame_transactions\":" << full.transactions << ",\"full_frame_wire_us\":" << num(full_wire)
     << ",\"full_frame_us_with_overhead\":" << num(full_wire + full.transactions * o.tx_overhead_us) << "}";
  {
    char line[200];
    std::snprintf(line, sizeof(line),
                  "\nBUS MODEL: full frame = %d bytes in %d transactions = %.1f us on the wire at 400 kHz "
                  "(+%.0f us per transaction assumed)\n",
                  full.bytes, full.transactions, full_wire, o.tx_overhead_us);
    tab << line;
  }

  // ---- 4. sessions ------------------------------------------------------------------------------
  js << ",\"sessions\":{";
  tab << "\nSESSIONS (deterministic: identical on every run)\n";
  tab << "  session                  min    ev/s   cmd/s  tickP/min tickD/min armT/min frames/min ident  "
         "pages med/p95/max  bytes/frame full|page med,p95|bbox med,p95   bus s/h full|page|bbox\n";
  first = true;
  for (Session& s : all_sessions()) {
    const SessionResult r = run_session(s);
    const double secs = r.minutes * 60.0;
    const Counters& c = r.counters;
    std::vector<double> pages, changed, span, bbox, runs, page_bytes, bbox_bytes;
    std::map<std::string, std::vector<const FrameStat*>> by_kind;
    StrategyTotals tf, tp, tb;
    std::size_t identical = 0;
    for (const FrameStat& f : r.frames) {
      pages.push_back(f.diff.pages);
      changed.push_back(f.diff.changed_bytes);
      span.push_back(f.diff.span_bytes);
      bbox.push_back(f.diff.bbox_bytes);
      runs.push_back(f.diff.runs);
      const BusCost cp = cost_per_page(f.diff), cb = cost_bbox(f.diff);
      page_bytes.push_back(cp.bytes);
      bbox_bytes.push_back(cb.bytes);
      if (f.diff.pages == 0) ++identical;
      by_kind[f.kind].push_back(&f);
      tf.bytes += full.bytes;
      tf.transactions += full.transactions;
      tf.wire_us += wire_us(full) + full.transactions * o.tx_overhead_us;
      tp.bytes += cp.bytes;
      tp.transactions += cp.transactions;
      tp.wire_us += wire_us(cp) + cp.transactions * o.tx_overhead_us;
      tb.bytes += cb.bytes;
      tb.transactions += cb.transactions;
      tb.wire_us += wire_us(cb) + cb.transactions * o.tx_overhead_us;
    }
    const double per_min = r.minutes > 0 ? 1.0 / r.minutes : 0;
    const double per_hour_s = r.minutes > 0 ? 60.0 / r.minutes / 1e6 : 0;  // us in window -> s per hour
    const Dist dp = dist(pages), dpb = dist(page_bytes), dbb = dist(bbox_bytes);
    js << (first ? "" : ",") << "\"" << r.name << "\":{\"what\":\"" << r.what << "\",\"minutes\":" << num(r.minutes)
       << ",\"events\":" << c.handled << ",\"events_per_s\":" << num(c.handled / secs)
       << ",\"commands\":" << c.commands_total() << ",\"commands_per_s\":" << num(c.commands_total() / secs)
       << ",\"ticks_periodic_per_min\":" << num(c.ticks_periodic * per_min)
       << ",\"ticks_deadline_per_min\":" << num(c.ticks_deadline * per_min)
       << ",\"timer_wakeups_per_min\":" << num((c.ticks_periodic + c.ticks_deadline) * per_min)
       << ",\"arm_timer_per_min\":"
       << num(c.commands[static_cast<std::size_t>(CommandType::ArmTimer)] * per_min);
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
    js << "},\"frames\":" << r.frames.size() << ",\"frames_per_min\":" << num(r.frames.size() * per_min)
       << ",\"identical_frames\":" << identical << ",\"display_power_commands\":" << r.power_commands
       << ",\"pages\":" << dist_json(dp) << ",\"changed_bytes\":" << dist_json(dist(changed))
       << ",\"span_bytes\":" << dist_json(dist(span)) << ",\"bbox_bytes\":" << dist_json(dist(bbox))
       << ",\"column_runs\":" << dist_json(dist(runs)) << ",\"bus_bytes_per_frame\":{\"full\":" << full.bytes
       << ",\"per_page\":" << dist_json(dpb) << ",\"bbox\":" << dist_json(dbb) << "}"
       << ",\"bus\":{\"full\":{\"bytes\":" << num(tf.bytes) << ",\"transactions\":" << num(tf.transactions)
       << ",\"active_s_per_hour\":" << num(tf.wire_us * per_hour_s) << "},\"per_page\":{\"bytes\":" << num(tp.bytes)
       << ",\"transactions\":" << num(tp.transactions) << ",\"active_s_per_hour\":" << num(tp.wire_us * per_hour_s)
       << "},\"bbox\":{\"bytes\":" << num(tb.bytes) << ",\"transactions\":" << num(tb.transactions)
       << ",\"active_s_per_hour\":" << num(tb.wire_us * per_hour_s) << "}}";
    js << ",\"by_transition\":{";
    f2 = true;
    for (const auto& [kind, list] : by_kind) {
      std::vector<double> kp, ks, kb;
      for (const FrameStat* f : list) {
        kp.push_back(f->diff.pages);
        ks.push_back(cost_per_page(f->diff).bytes);
        kb.push_back(cost_bbox(f->diff).bytes);
      }
      js << (f2 ? "" : ",") << "\"" << kind << "\":{\"n\":" << list.size() << ",\"pages\":" << dist_json(dist(kp))
         << ",\"per_page_bytes\":" << dist_json(dist(ks)) << ",\"bbox_bytes\":" << dist_json(dist(kb)) << "}";
      f2 = false;
    }
    js << "}}";
    first = false;
    char line[400];
    std::snprintf(line, sizeof(line),
                  "  %-23s %5.1f %6.3f %6.3f %9.2f %9.2f %8.2f %10.2f %5zu  %4.0f/%3.0f/%3.0f      %d|%4.0f,%4.0f|%4.0f,%4.0f   "
                  "%5.2f|%5.2f|%5.2f\n",
                  r.name.c_str(), r.minutes, c.handled / secs, c.commands_total() / secs, c.ticks_periodic * per_min,
                  c.ticks_deadline * per_min, c.commands[static_cast<std::size_t>(CommandType::ArmTimer)] * per_min,
                  r.frames.size() * per_min, identical, dp.median, dp.p95, dp.max, full.bytes, dpb.median, dpb.p95,
                  dbb.median, dbb.p95, tf.wire_us * per_hour_s, tp.wire_us * per_hour_s, tb.wire_us * per_hour_s);
    tab << line;
    for (const auto& [kind, list] : by_kind) {
      std::vector<double> kp, ks;
      for (const FrameStat* f : list) {
        kp.push_back(f->diff.pages);
        ks.push_back(cost_per_page(f->diff).bytes);
      }
      const Dist a = dist(kp), b = dist(ks);
      std::snprintf(line, sizeof(line), "      %-8s n=%-5zu pages med %.0f p95 %.0f max %.0f; per-page bytes med %.0f p95 %.0f\n",
                    kind.c_str(), list.size(), a.median, a.p95, a.max, b.median, b.p95);
      tab << line;
    }
  }
  js << "}}";

  std::printf("PERF-JSON-BEGIN\n%s\nPERF-JSON-END\n%s", js.str().c_str(), tab.str().c_str());
  if (!o.json_path.empty()) {
    FILE* f = std::fopen(o.json_path.c_str(), "w");
    if (f == nullptr) return 1;
    std::fprintf(f, "%s\n", js.str().c_str());
    std::fclose(f);
  }
  return static_cast<int>(g_sink & 0u);
}
