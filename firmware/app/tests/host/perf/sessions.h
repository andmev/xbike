#pragma once
// The replayed sessions of docs/perf-ledger.md and their analysis: display traffic (frames, what
// changed between consecutive frames, bus bytes per strategy) and the core's work (events,
// commands, timer wake-ups) inside a measurement window. Deterministic: the same build gives the
// same numbers on every host. Measurement only; never in the product image.
#include <cstdint>
#include <string>
#include <vector>

#include "display/panel_control.h"
#include "frame_diff.h"
#include "region_strategies.h"
#include "replay.h"

namespace xbike::perf {

struct Session {
  std::string name;
  std::string what;  // one line for the report
  Script script;
  std::uint64_t window_from = 0;
  std::uint64_t window_to = 0;
  AppConfig config{};
};

// The three sessions of the brief, and the five wake-up states.
Session ride_60min();
Session buttons_5min();
Session idle_60min();
Session state_idle_display_off();
Session state_idle_display_on();
Session state_riding();
Session state_button_held();
Session state_stuck_button();
std::vector<Session> all_sessions();

// The kind of change between two consecutive frames, by what differs in the views (first match):
// screen, shift (burn-in offset), level, ride (cadence/power), status (battery/connection), info,
// none (same view drawn again).
std::string transition_kind(const UiView& before, const UiView& after);

struct FrameStat {
  std::uint64_t ticks = 0;
  std::string kind;
  FrameDiff diff;
  std::array<BusCost, kStrategies> strategy{};  // region_strategies.h, against the previous frame
};

// What the product's panel logic (display/panel_control.h, the code the display thread runs) sent
// for the session's DisplayPower and DisplayFrame commands, against a RecordingPanel: actual device
// calls, not a model. The display thread's mailbox is not emulated: at most one frame a second
// comes in these sessions, far slower than a write, so it never replaces a frame.
struct EngineTraffic {
  std::uint64_t frames = 0;       // DisplayFrame commands in the window
  std::uint64_t full = 0;         // ... written as a whole panel
  std::uint64_t partial = 0;      // ... written as regions
  std::uint64_t skipped = 0;      // ... identical to the panel: nothing sent
  std::uint64_t failed = 0;
  std::uint64_t dropped_off = 0;  // ... arrived for a panel that is to be blank
  std::uint64_t writes = 0, bus_bytes = 0, transactions = 0;  // frame writes
  double wire_us = 0;                                          // their wire time
  std::uint64_t power_calls = 0, power_bytes = 0;             // blank, unblank, contrast
  std::uint64_t mismatches = 0;  // the modelled panel RAM differed from the frame (must be 0)
  double max_full_gap_s = 0;     // longest time without a write of the whole panel (window)
  std::vector<double> bytes_per_frame;  // per DisplayFrame (0 when skipped or dropped)
  std::vector<double> writes_per_frame;
};

struct SessionResult {
  std::string name;
  std::string what;
  double minutes = 0;
  Counters counters;            // inside the window
  std::vector<FrameStat> frames;  // DisplayFrame commands inside the window
  std::uint64_t power_commands = 0;
  EngineTraffic engine;
};

// The display adapter's configuration in the product image (Kconfig.xbike defaults:
// CONFIG_XBIKE_DISPLAY_CONTRAST_FULL / _DIM, _FULL_REFRESH_S, _PROMOTE_PERMILLE; the largest write
// from i2c1's zephyr,concat-buf-size in boards/xiao_ble.overlay); test_perf_replay.cpp checks it.
app::display::ControlConfig product_panel_config();

SessionResult run_session(Session s, const app::display::ControlConfig& panel = product_panel_config());

// Order statistics of a sample (nearest-rank percentiles); all 0 for an empty sample.
struct Dist {
  double median = 0, p95 = 0, max = 0, mean = 0, min = 0;
  std::size_t n = 0;
};
Dist dist(std::vector<double> v);

// Bus totals of one strategy over a window.
struct BusTotals {
  double bytes = 0;
  double transactions = 0;
  double wire_us = 0;  // wire time only (frame_diff.h)
  // Bus-active seconds per hour of this window with `tx_overhead_us` of driver time per transaction.
  double seconds_per_hour(double minutes, double tx_overhead_us) const;
};

// Bluetooth radio events per minute, a MODEL from the configuration (prj.conf, adv_policy.h), not
// a measurement: a connection event every 90-105 ms (CONFIG_BT_PERIPHERAL_PREF_MIN/MAX_INT 72/84 x
// 1.25 ms, latency 0) while a Watch is connected; slow advertising every 1022.5 ms otherwise.
inline constexpr double kBleConnEventsPerMinMin = 60000.0 / 105.0;  // 571
inline constexpr double kBleConnEventsPerMinMax = 60000.0 / 90.0;   // 667
inline constexpr double kBleSlowAdvEventsPerMin = 60000.0 / 1022.5;  // 58.7

// The headline numbers of a session (perf_host prints them; test_perf_replay.cpp pins them).
struct Summary {
  std::string name, what;
  double minutes = 0;
  std::size_t frames = 0, identical = 0;
  std::uint64_t power_commands = 0;
  Dist pages, changed_bytes, span_bytes, bbox_bytes, runs, per_page_bus_bytes, bbox_bus_bytes;
  BusTotals full, per_page, bbox;
  BusTotals engine;  // what the product's panel logic actually sent (frame writes)
  std::array<BusTotals, kStrategies> strategy{};
  std::array<Dist, kStrategies> strategy_bytes{}, strategy_writes{};
  Dist engine_bytes_per_frame, engine_writes_per_frame;
  double events_per_s = 0, commands_per_s = 0, frames_per_min = 0;
  // Core timer ticks per minute: the expiries of the core's ArmTick and ArmTimer timers.
  double core_ticks_periodic_per_min = 0, core_ticks_deadline_per_min = 0, arm_timer_per_min = 0;
  // All CPU wake-ups per minute, modelled from the replay (Bluetooth not included, see above):
  double wake_core_timers = 0;     // = the two core timer tick rates
  double wake_wdt_feed = 0;        // app thread take() timeouts (every 20 s without an event)
  double wake_reed_irq = 0;        // GPIO interrupt per reed edge (2 per revolution)
  double wake_button_irq = 0;      // GPIO interrupt per button edge
  double wake_battery = 0;         // SampleBattery: 5 SAADC conversions on the work queue
  double wake_i2c = 0;             // TWIM end-of-transaction interrupts while the display thread
                                   // waits in WFI: the transactions the panel logic sent (2 per
                                   // device write, 1 per power call)
  double wake_total = 0;
  struct Kind {
    std::size_t n = 0;
    Dist pages, per_page_bus_bytes, bbox_bus_bytes;
  };
  std::vector<std::pair<std::string, Kind>> by_kind;  // sorted by name
};

Summary summarize(const SessionResult& r);

}  // namespace xbike::perf
