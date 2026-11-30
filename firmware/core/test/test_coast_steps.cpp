// The coast fit in bounded steps (docs/firmware-architecture.md 5.3, "the coast check in steps").
// (1) Equivalence: the stepped CoastDetector gives bit-identical results to the monolithic detector
//     it replaced (coast_reference.h, a verbatim copy of the old code), on the 95 recorded coasts
//     and on randomly generated pulse streams, for many step sizes, with pulses arriving between
//     the steps. (2) The work of one step is bounded, counted in operations (not timed). (3) What
//     happens when the world changes while a fit is in progress.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include <power_table.h>

#include "coast_reference.h"
#include "third_party/doctest.h"
#include "xbike/coast.h"

using namespace xbike;
using xbike::ref_coast::MonolithicCoast;

namespace {
constexpr std::uint64_t kS = kTicksPerSecond;
constexpr double kPi = 3.14159265358979323846;

bool same(const CoastResult& a, const CoastResult& b) {
  return a.kind == b.kind && a.reason == b.reason && a.level == b.level && a.level_lo == b.level_lo &&
         a.level_hi == b.level_hi && a.intervals_used == b.intervals_used &&
         std::memcmp(&a.quality, &b.quality, sizeof a.quality) == 0 &&
         std::memcmp(&a.start_rpm, &b.start_rpm, sizeof a.start_rpm) == 0;
}

std::string show(const CoastResult& r) {
  char b[160];
  std::snprintf(b, sizeof b, "kind %d reason %d level %d [%d..%d] k %d q %.9g rpm %.9g",
                static_cast<int>(r.kind), static_cast<int>(r.reason), r.level, r.level_lo, r.level_hi,
                r.intervals_used, static_cast<double>(r.quality), static_cast<double>(r.start_rpm));
  return b;
}

// Polls a captured analysis to completion in steps of `budget` evaluations, checking the bound of
// every step. Returns the result and the number of poll() calls it took.
struct Stepped {
  std::optional<CoastResult> result;
  int calls = 0;
};
Stepped drain(CoastDetector& d, std::uint64_t now, std::uint16_t budget) {
  Stepped s;
  for (int i = 0; i < 1000 && !s.result; ++i) {
    s.result = d.poll(now, budget);
    ++s.calls;
    CHECK(d.last_poll_ops() <= CoastDetector::max_ops_per_poll(budget));
    if (budget != 0) CHECK(d.last_poll_evals() <= budget);
    if (!s.result) CHECK(d.busy());
  }
  CHECK_FALSE(d.busy());
  return s;
}

int calls_for(std::uint16_t budget) {
  return budget == 0 ? 1 : (CoastDetector::kEvalsPerAnalysis + budget - 1) / budget;
}

// ---- the recorded coasts (same files and replay as test_coast.cpp) ----------------------------
struct Rec {
  std::string file;
  double rpm;
  std::vector<std::uint64_t> ticks;
};

std::vector<Rec> load_coasts() {
  const std::string dir = XBIKE_TEST_DATA_DIR "/coast";
  std::vector<Rec> out;
  std::FILE* f = std::fopen((dir + "/index.csv").c_str(), "r");
  REQUIRE(f != nullptr);
  char line[256];
  REQUIRE(std::fgets(line, sizeof line, f) != nullptr);  // header
  while (std::fgets(line, sizeof line, f) != nullptr) {
    char name[64], run[8], mode[16];
    int level = 0, tr = 0, n = 0;
    double rpm = 0;
    if (std::sscanf(line, "%63[^,],%d,%7[^,],%d,%15[^,],%lf,%d", name, &level, run, &tr, mode, &rpm, &n) != 7) {
      continue;
    }
    Rec r{name, rpm, {}};
    std::FILE* g = std::fopen((dir + "/" + name).c_str(), "r");
    REQUIRE(g != nullptr);
    char l2[512];
    while (std::fgets(l2, sizeof l2, g) != nullptr) {
      if (l2[0] != '#') r.ticks.push_back(std::strtoull(l2, nullptr, 10));
    }
    std::fclose(g);
    out.push_back(r);
  }
  std::fclose(f);
  return out;
}

template <typename D>
void feed_record(D& d, const Rec& r, int ppr, double bias, std::uint64_t t0) {
  const std::uint64_t step = static_cast<std::uint64_t>(std::llround(60.0 / (r.rpm * (1.0 + bias) * ppr) * kS));
  for (std::uint64_t i = 0; i < 10; ++i) d.on_pulse(t0 - (10 - i) * step);
  for (std::uint64_t t : r.ticks) d.on_pulse(t0 + t);
}

// ---- random pulse streams ---------------------------------------------------------------------
struct Rng {
  std::uint64_t s;
  std::uint32_t next() {
    s = s * 6364136223846793005ULL + 1442695040888963407ULL;
    return static_cast<std::uint32_t>(s >> 33);
  }
  double uniform() { return next() / 2147483648.0; }  // [0, 1)
  int range(int lo, int hi) { return lo + static_cast<int>(next() % static_cast<std::uint32_t>(hi - lo + 1)); }
};

// Pulse times of a free coast from rpm0 on `level` (friction scaled), by Euler steps in double.
void coast_into(std::vector<std::uint64_t>& out, std::uint64_t t0, double rpm0, int level, double a_scale,
                int ppr) {
  const auto& p = kLevels[static_cast<std::size_t>(level - 1)];
  const double wc = static_cast<double>(kWcRadS);
  const double step = 2.0 * kPi / ppr;
  double w = rpm0 * 2.0 * kPi / 60.0, th = 0.0, t = 0.0, next = step;
  const double dt = 1e-3;
  while (w > 0.0 && t < 30.0) {
    const double dw = static_cast<double>(p.a) * a_scale + static_cast<double>(p.b) * w / (1.0 + (w / wc) * (w / wc));
    const double w2 = std::max(0.0, w - dw * dt);
    th += 0.5 * (w + w2) * dt;
    t += dt;
    w = w2;
    while (th >= next) {
      out.push_back(t0 + static_cast<std::uint64_t>(t * kS));
      next += step;
    }
  }
}

struct Stream {
  CoastConfig cfg;
  std::vector<std::uint64_t> pulses;  // in feeding order (a few go backwards)
};

Stream make_stream(Rng& g) {
  Stream s;
  s.cfg.pulses_per_rev = static_cast<std::uint8_t>(g.range(0, 8));
  const int ppr = s.cfg.pulses_per_rev == 0 ? 1 : s.cfg.pulses_per_rev;
  s.cfg.stop_timeout_ticks = static_cast<std::uint64_t>(g.range(2, 8)) * kS / 2 + static_cast<std::uint64_t>(g.range(0, 999));
  s.cfg.min_intervals = static_cast<std::uint8_t>(g.range(0, 6));
  s.cfg.heavy_level = static_cast<std::uint8_t>(g.range(8, 16));
  std::uint64_t t = static_cast<std::uint64_t>(g.range(0, 1 << 20));
  const int segments = g.range(3, 7);
  double rpm = 80.0;
  for (int k = 0; k < segments; ++k) {
    switch (g.range(0, 5)) {
      case 0:
      case 1:
      case 2: {  // pedal, then coast to a stop
        rpm = 30.0 + 100.0 * g.uniform();
        const double jitter = 0.08 * g.uniform();
        const int n = g.range(0, 30);
        const double period = 60.0 / (rpm * ppr);
        for (int i = 0; i < n; ++i) {
          t += static_cast<std::uint64_t>(period * (1.0 + jitter * (2.0 * g.uniform() - 1.0)) * kS);
          s.pulses.push_back(t);
        }
        if (g.range(0, 4) != 0) {
          coast_into(s.pulses, t, rpm, g.range(1, 16), 0.8 + 0.6 * g.uniform(), ppr);
          t = s.pulses.back();
        }
        break;
      }
      case 3: {  // arbitrary intervals, some backwards or repeated
        const int n = g.range(1, 40);
        for (int i = 0; i < n; ++i) {
          const std::uint32_t x = g.next();
          if (x % 11 == 0) {
            s.pulses.push_back(t - std::min<std::uint64_t>(t, x % 5000));
          } else {
            t += x % 20000;
            s.pulses.push_back(t);
          }
        }
        break;
      }
      case 4: {  // a long ride that wraps the ring
        const int n = g.range(100, 300);
        for (int i = 0; i < n; ++i) {
          t += static_cast<std::uint64_t>(60.0 / (rpm * ppr) * kS);
          s.pulses.push_back(t);
        }
        break;
      }
      default:  // a pause, maybe longer than the stop timeout
        t += static_cast<std::uint64_t>(g.range(0, 12)) * kS;
        break;
    }
  }
  return s;
}

// Feeds a stream to the reference and to the stepped detector the way the app runs them: every
// pulse is followed by a poll, a 1 Hz poll runs throughout, and while the stepped detector is
// busy it is polled every `gap` ticks, interleaved with the pulses that keep coming. Returns the
// number of results compared.
int compare_stream(const Stream& s, std::uint16_t budget, std::uint64_t gap, std::vector<int>& kinds) {
  MonolithicCoast ref(s.cfg);
  CoastDetector d(s.cfg);
  std::vector<CoastResult> a, b;
  auto poll_both = [&](std::uint64_t now) {
    if (auto r = ref.poll(now)) a.push_back(*r);
    if (auto r = d.poll(now, budget)) b.push_back(*r);
    CHECK(d.last_poll_ops() <= CoastDetector::max_ops_per_poll(budget));
    CHECK(d.last_poll_evals() <= budget);
  };
  std::uint64_t clock = 0;  // the latest time seen (pulses may go backwards)
  std::uint64_t next_tick = s.pulses.empty() ? 0 : s.pulses.front() + kS;
  std::uint64_t next_step = 0;
  auto run_until = [&](std::uint64_t t) {  // 1 Hz polls and step polls before t
    for (;;) {
      const std::uint64_t step_at = d.busy() ? next_step : UINT64_MAX;
      const std::uint64_t at = std::min(next_tick, step_at);
      if (at >= t) break;
      clock = std::max(clock, at);
      if (at == next_tick) next_tick += kS;
      if (d.busy() && at == next_step) {
        if (auto r = d.poll(clock, budget)) b.push_back(*r);
        CHECK(d.last_poll_ops() <= CoastDetector::max_ops_per_poll(budget));
        if (auto r = ref.poll(clock)) a.push_back(*r);
      } else {
        poll_both(clock);
      }
      next_step = clock + gap;
    }
  };
  for (std::uint64_t p : s.pulses) {
    run_until(p);
    ref.on_pulse(p);
    d.on_pulse(p);
    clock = std::max(clock, p);
    poll_both(p);
    if (d.busy()) next_step = p + gap;
  }
  run_until(clock + 60 * kS);
  const std::uint64_t end = clock + 60 * kS;
  poll_both(end);
  while (d.busy()) {
    if (auto r = d.poll(end, budget)) b.push_back(*r);
  }
  REQUIRE(a.size() == b.size());
  for (std::size_t i = 0; i < a.size(); ++i) {
    CAPTURE(i);
    CHECK_MESSAGE(same(a[i], b[i]), show(a[i]) << " vs " << show(b[i]));
    ++kinds[static_cast<std::size_t>(a[i].kind)];
  }
  return static_cast<int>(a.size());
}
}  // namespace

TEST_CASE("coast steps: the constants match the fit") {
  CHECK(CoastDetector::kLevelsFitted == kNumLevels);
  CHECK(CoastDetector::kEvalsPerAnalysis == 416);
  CHECK(CoastDetector::kMaxOpsPerEval == 384);
  // The application's step (AppConfig::coast_evals_per_step = 8): at most 3 488 operations, about
  // 8 / 416 of the 128 ms measured for the whole fit on the board: about 2.5 ms (docs/perf-ledger.md).
  CHECK(CoastDetector::max_ops_per_poll(8) == 8 * 384 + 3 * 128 + 32);
  CHECK(CoastDetector::max_ops_per_poll(0) == 416 * 384 + 3 * 128 + 32);
}

TEST_CASE("coast steps: bit-identical to the monolithic fit on the 95 recorded coasts, any step size") {
  const std::vector<Rec> recs = load_coasts();
  REQUIRE(recs.size() == 95);
  int compared = 0, fitted = 0;
  for (const Rec& r : recs) {
    for (double bias : {0.0, 0.05, -0.05}) {
      MonolithicCoast ref;
      const std::uint64_t t0 = 1000 * kS;
      feed_record(ref, r, 1, bias, t0);
      const std::uint64_t stop = t0 + r.ticks.back() + CoastConfig{}.stop_timeout_ticks;
      const std::optional<CoastResult> want = ref.poll(stop);
      REQUIRE(want.has_value());
      for (int b : {0, 1, 7, 8, 25, 26, 27, 415, 416, 417}) {
        const auto budget = static_cast<std::uint16_t>(b);
        CAPTURE(r.file);
        CAPTURE(bias);
        CAPTURE(budget);
        CoastDetector d;
        feed_record(d, r, 1, bias, t0);
        CHECK_FALSE(d.poll(stop - 1, budget).has_value());
        CHECK_FALSE(d.busy());
        const Stepped got = drain(d, stop, budget);
        REQUIRE(got.result.has_value());
        CHECK_MESSAGE(same(*want, *got.result), show(*want) << " vs " << show(*got.result));
        // A fitted stop takes ceil(416 / budget) calls (the first one at the stop itself).
        if (got.result->level != 0) {
          CHECK(got.calls == calls_for(budget));
        }
        CHECK_FALSE(d.poll(stop + 1, budget).has_value());  // once per stop
        ++compared;
      }
      fitted += want->level != 0 ? 1 : 0;
    }
  }
  CHECK(compared == 95 * 3 * 10);
  CHECK(fitted > 200);  // almost every record is fitted (the rest are refused before the fit)
}

TEST_CASE("coast steps: bit-identical to the monolithic fit on random pulse streams, pulses between the steps") {
  Rng g{20261130};
  int streams = 0, results = 0;
  std::vector<int> kinds(3, 0);
  for (int i = 0; i < 160; ++i) {
    const Stream s = make_stream(g);
    const std::uint16_t budget = static_cast<std::uint16_t>(g.range(1, 40));
    // The fit must end well within a stop timeout, as in the app (52 steps 7.8 ms apart, 4 s):
    // a fit left unfinished for longer is the separate "second stop" case below.
    const std::uint64_t max_gap = s.cfg.stop_timeout_ticks / (2U * static_cast<std::uint64_t>(calls_for(budget)));
    const std::uint64_t gap = static_cast<std::uint64_t>(g.range(1, static_cast<int>(std::max<std::uint64_t>(1, max_gap))));
    CAPTURE(i);
    results += compare_stream(s, budget, gap, kinds);
    ++streams;
  }
  std::printf("coast steps: %d random streams, %d results identical (estimate %d, heavy-only %d, none %d)\n",
              streams, results, kinds[1], kinds[2], kinds[0]);
  CHECK(results >= 400);
  CHECK(kinds[static_cast<std::size_t>(CoastKind::kEstimate)] >= 20);
  CHECK(kinds[static_cast<std::size_t>(CoastKind::kHeavyOnly)] >= 5);
  CHECK(kinds[static_cast<std::size_t>(CoastKind::kNone)] >= 100);
}

TEST_CASE("coast steps: a fit of the longest coast stays within the bound in every step") {
  // 126 coast intervals, the most there can be (128 kept, one reference and the one before it):
  // the costliest evaluations.
  CoastConfig cfg;
  cfg.pulses_per_rev = 8;
  CoastDetector d(cfg);
  MonolithicCoast ref(cfg);
  std::uint64_t t = 1000;
  std::uint64_t dt = 2000;
  d.on_pulse(t);
  ref.on_pulse(t);
  t += dt;
  d.on_pulse(t);  // the reference interval follows a longer one
  ref.on_pulse(t);
  dt = 1500;
  for (int i = 0; i < 127; ++i) {
    t += dt;
    d.on_pulse(t);
    ref.on_pulse(t);
    dt += 5;
  }
  const std::uint64_t stop = t + 10 * kS;
  const auto want = ref.poll(stop);
  REQUIRE(want.has_value());
  std::uint32_t worst = 0;
  std::optional<CoastResult> got;
  int calls = 0;
  // Exact counts: an evaluation is 256 speed steps + 126 intervals + 1; the first step also
  // captures (126 passes back over the run, 1 trim check, 126 copies), the last also brackets (16).
  constexpr std::uint32_t kEval = 256 + 126 + 1;
  while (!got) {
    got = d.poll(stop, 8);
    ++calls;
    CHECK(d.last_poll_evals() == 8);
    const std::uint32_t extra = calls == 1 ? 126 + 1 + 126 : (got ? 16U : 0U);
    CHECK(d.last_poll_ops() == 8 * kEval + extra);
    worst = std::max(worst, d.last_poll_ops());
  }
  CHECK(want->intervals_used == 126);
  CHECK(same(*want, *got));
  CHECK(calls == 52);
  CHECK(worst <= CoastDetector::max_ops_per_poll(8));
  CHECK(worst >= 8 * (256 + 126));  // the bound is tight: no step is much cheaper than it allows
}

TEST_CASE("coast steps: a pulse during the fit starts the next history; the captured coast is not touched") {
  CoastConfig cfg;
  const std::vector<Rec> recs = load_coasts();
  const Rec& r = recs[10];
  for (int b : {1, 8, 100}) {
    const auto budget = static_cast<std::uint16_t>(b);
    CAPTURE(budget);
    MonolithicCoast ref(cfg);
    CoastDetector d(cfg);
    const std::uint64_t t0 = 1000 * kS;
    feed_record(ref, r, 1, 0.0, t0);
    feed_record(d, r, 1, 0.0, t0);
    std::uint64_t now = t0 + r.ticks.back() + cfg.stop_timeout_ticks;
    const auto want = ref.poll(now);
    REQUIRE(want.has_value());
    REQUIRE_FALSE(d.poll(now, budget).has_value());
    REQUIRE(d.busy());
    // Pedalling resumes while the fit runs: 60 pulses at 90 rpm, 8 steps between pulses.
    std::optional<CoastResult> got;
    std::uint64_t t = now;
    for (int i = 0; i < 60; ++i) {
      t += kS * 60 / 90;
      ref.on_pulse(t);
      d.on_pulse(t);
      CHECK_FALSE(ref.poll(t).has_value());
      for (int j = 0; j < 8; ++j) {
        if (auto x = d.poll(t + static_cast<std::uint64_t>(j), budget)) {
          CHECK_FALSE(got.has_value());
          got = x;
        }
      }
    }
    REQUIRE(got.has_value());
    CHECK(same(*want, *got));
    // ... and that ride, coasting out on level 3, is its own stop with the reference's result.
    std::vector<std::uint64_t> c;
    coast_into(c, t, 90.0, 3, 1.0, 1);
    for (std::uint64_t p : c) {
      ref.on_pulse(p);
      d.on_pulse(p);
    }
    now = c.back() + cfg.stop_timeout_ticks;
    const auto want2 = ref.poll(now);
    REQUIRE(want2.has_value());
    CHECK(want2->kind == CoastKind::kEstimate);
    const Stepped got2 = drain(d, now, budget);
    REQUIRE(got2.result.has_value());
    CHECK(same(*want2, *got2.result));
  }
}

TEST_CASE("coast steps: a second stop while a fit is in progress is taken after its result") {
  // Only possible when the steps are not driven (the app drives them every 7.8 ms): the fit is
  // left unfinished for longer than a ride and a stop.
  CoastConfig cfg;
  CoastDetector d(cfg);
  MonolithicCoast ref(cfg);
  const std::vector<Rec> recs = load_coasts();
  const std::uint64_t t0 = 1000 * kS;
  feed_record(d, recs[20], 1, 0.0, t0);
  feed_record(ref, recs[20], 1, 0.0, t0);
  const std::uint64_t stop1 = t0 + recs[20].ticks.back() + cfg.stop_timeout_ticks;
  const auto want1 = ref.poll(stop1);
  REQUIRE_FALSE(d.poll(stop1, 8).has_value());
  const std::uint64_t t1 = stop1 + 100 * kS;
  feed_record(d, recs[30], 1, 0.0, t1);
  feed_record(ref, recs[30], 1, 0.0, t1);
  const std::uint64_t stop2 = t1 + recs[30].ticks.back() + cfg.stop_timeout_ticks;
  const auto want2 = ref.poll(stop2);
  REQUIRE(want1.has_value());
  REQUIRE(want2.has_value());
  const Stepped first = drain(d, stop2, 8);  // finishes the first stop's fit
  REQUIRE(first.result.has_value());
  CHECK(same(*want1, *first.result));
  CHECK(first.calls == 52 - 1);
  const Stepped second = drain(d, stop2, 8);  // then captures the second stop
  REQUIRE(second.result.has_value());
  CHECK(same(*want2, *second.result));
  CHECK(second.calls == 52);
}

TEST_CASE("coast steps: reset drops a fit in progress; the steps do not depend on the time polled") {
  const std::vector<Rec> recs = load_coasts();
  CoastDetector d;
  MonolithicCoast ref;
  const std::uint64_t t0 = 1000 * kS;
  feed_record(d, recs[5], 1, 0.0, t0);
  feed_record(ref, recs[5], 1, 0.0, t0);
  const std::uint64_t stop = t0 + recs[5].ticks.back() + CoastConfig{}.stop_timeout_ticks;
  const auto want = ref.poll(stop);
  REQUIRE(want.has_value());
  REQUIRE_FALSE(d.poll(stop, 8).has_value());
  // Polled with an earlier time (a clock that went back) the fit still advances.
  REQUIRE_FALSE(d.poll(0, 8).has_value());
  CHECK(d.last_poll_evals() == 8);
  const Stepped rest = drain(d, 0, 8);
  REQUIRE(rest.result.has_value());
  CHECK(same(*want, *rest.result));
  CHECK(rest.calls == 52 - 2);

  // reset() in the middle of a history forgets it: no stop is found later, and the next pulse is
  // the first of a new history.
  CoastDetector h;
  feed_record(h, recs[5], 1, 0.0, t0);
  h.reset();
  CHECK_FALSE(h.poll(stop + kS, 8).has_value());
  h.on_pulse(10);
  h.on_pulse(10 + kS);
  const auto one = h.poll(10 + kS + CoastConfig{}.stop_timeout_ticks, 8);
  REQUIRE(one.has_value());
  CHECK(one->reason == CoastReason::kNoReference);  // a single interval, not a stop timeout's gap

  CoastDetector e;
  feed_record(e, recs[5], 1, 0.0, t0);
  REQUIRE_FALSE(e.poll(stop, 8).has_value());
  REQUIRE(e.busy());
  e.reset();
  CHECK_FALSE(e.busy());
  for (int i = 0; i < 100; ++i) CHECK_FALSE(e.poll(stop + static_cast<std::uint64_t>(i), 8).has_value());
  CHECK(e.last_poll_ops() == 0);
  // A reset in the middle of a level's search, then a new stop: the new fit starts from scratch.
  CoastDetector m;
  feed_record(m, recs[5], 1, 0.0, t0);
  REQUIRE_FALSE(m.poll(stop, 13).has_value());  // half of level 1
  m.reset();
  const std::uint64_t t2 = stop + 100 * kS;
  MonolithicCoast ref3;
  feed_record(m, recs[40], 1, 0.0, t2);
  feed_record(ref3, recs[40], 1, 0.0, t2);
  const std::uint64_t stop3 = t2 + recs[40].ticks.back() + CoastConfig{}.stop_timeout_ticks;
  const auto want3 = ref3.poll(stop3);
  const Stepped got3 = drain(m, stop3, 13);
  REQUIRE(want3.has_value());
  REQUIRE(got3.result.has_value());
  CHECK(same(*want3, *got3.result));
  CHECK(got3.calls == 32);

  // reset(config) takes the new configuration whole: 0 pulses per revolution count as 1, and the
  // new stop timeout applies.
  CoastConfig other;
  other.pulses_per_rev = 0;
  other.stop_timeout_ticks = 2 * kS;
  other.min_intervals = 1;
  m.reset(other);
  MonolithicCoast ref4(other);
  feed_record(m, recs[7], 1, 0.0, t0);
  feed_record(ref4, recs[7], 1, 0.0, t0);
  const std::uint64_t stop4 = t0 + recs[7].ticks.back() + 2 * kS;
  CHECK_FALSE(m.poll(stop4 - 1, 0).has_value());
  const auto want4 = ref4.poll(stop4);
  const auto got4 = m.poll(stop4, 0);
  REQUIRE(want4.has_value());
  REQUIRE(got4.has_value());
  CHECK(same(*want4, *got4));

  // 0 pulses per revolution after a reset count as 1, as in the constructor.
  CoastConfig zero;
  zero.pulses_per_rev = 0;
  m.reset(zero);
  MonolithicCoast ref5(zero);
  feed_record(m, recs[5], 1, 0.0, t0);
  feed_record(ref5, recs[5], 1, 0.0, t0);
  const auto want5 = ref5.poll(stop);
  const auto got5 = m.poll(stop, 0);
  REQUIRE(want5.has_value());
  REQUIRE(got5.has_value());
  CHECK(got5->level != 0);
  CHECK(std::isfinite(got5->start_rpm));
  CHECK(same(*want5, *got5));

  // reset(config) also takes a new configuration: 2 pulses per revolution halves the step angle.
  CoastConfig two;
  two.pulses_per_rev = 2;
  e.reset(two);
  MonolithicCoast ref2(two);
  feed_record(e, recs[5], 2, 0.0, t0);
  feed_record(ref2, recs[5], 2, 0.0, t0);
  const auto want2 = ref2.poll(stop);
  const Stepped got2 = drain(e, stop, 8);
  REQUIRE(want2.has_value());
  REQUIRE(got2.result.has_value());
  CHECK(same(*want2, *got2.result));
}

TEST_CASE("coast steps: forget_history() keeps a fit in progress and drops only the pulses") {
  const std::vector<Rec> recs = load_coasts();
  CoastDetector d;
  MonolithicCoast ref;
  const std::uint64_t t0 = 1000 * kS;
  feed_record(d, recs[5], 1, 0.0, t0);
  feed_record(ref, recs[5], 1, 0.0, t0);
  const std::uint64_t stop = t0 + recs[5].ticks.back() + CoastConfig{}.stop_timeout_ticks;
  const auto want = ref.poll(stop);
  REQUIRE(want.has_value());
  REQUIRE_FALSE(d.poll(stop, 8).has_value());
  for (int i = 0; i < 5; ++i) d.on_pulse(stop + static_cast<std::uint64_t>(i) * kS / 2);  // a new history
  d.forget_history();
  CHECK(d.busy());
  const Stepped rest = drain(d, stop, 8);
  REQUIRE(rest.result.has_value());
  CHECK(same(*want, *rest.result));
  // The pulses before forget_history() are gone: no stop is found from them.
  CHECK_FALSE(d.poll(stop + 60 * kS, 8).has_value());
}

TEST_CASE("coast steps: refusals before the fit come at once, with no fit work") {
  CoastDetector d;
  d.on_pulse(10 * kS);  // one pulse: no interval at all
  auto r = d.poll(20 * kS, 8);
  REQUIRE(r.has_value());
  CHECK(r->reason == CoastReason::kTooFewIntervals);
  CHECK(d.last_poll_evals() == 0);
  CHECK_FALSE(d.busy());
  for (int i = 0; i < 5; ++i) d.on_pulse(30 * kS + static_cast<std::uint64_t>(i) * (kS + 100 * static_cast<std::uint64_t>(i)));
  r = d.poll(60 * kS, 8);  // only lengthening intervals: no reference
  REQUIRE(r.has_value());
  CHECK(r->reason == CoastReason::kNoReference);
  CHECK(d.last_poll_evals() == 0);
  CHECK(d.last_poll_ops() <= CoastDetector::kMaxOpsOverhead);
  CHECK_FALSE(d.busy());
}
