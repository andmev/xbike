#pragma once
// The replayed sessions of docs/perf-ledger.md and their analysis: display traffic (frames, what
// changed between consecutive frames, bus bytes per strategy) and the core's work (events,
// commands, timer wake-ups) inside a measurement window. Deterministic: the same build gives the
// same numbers on every host. Measurement only; never in the product image.
#include <cstdint>
#include <string>
#include <vector>

#include "frame_diff.h"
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
};

struct SessionResult {
  std::string name;
  std::string what;
  double minutes = 0;
  Counters counters;            // inside the window
  std::vector<FrameStat> frames;  // DisplayFrame commands inside the window
  std::uint64_t power_commands = 0;
};

SessionResult run_session(Session s);

// Order statistics of a sample (nearest-rank percentiles); all 0 for an empty sample.
struct Dist {
  double median = 0, p95 = 0, max = 0, mean = 0;
  std::size_t n = 0;
};
Dist dist(std::vector<double> v);

}  // namespace xbike::perf
