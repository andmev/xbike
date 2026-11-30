#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include <power_table.h>

#include "third_party/doctest.h"
#include "xbike/coast.h"

using namespace xbike;

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr std::uint64_t kS = kTicksPerSecond;

// Independent reference: the coast ODE integrated in time with RK4 in double.
// dw/dt = -(a * a_scale + b * g(w)), level switches from `level` to `level2` at `switch_s`.
struct CoastSpec {
  int level = 1;
  double rpm0 = 80.0;
  int ppr = 1;
  double a_scale = 1.0;       // 1.3 = constant friction +30 %
  int level2 = 0;             // 0: no switch
  double switch_s = 1e9;
  double decel_scale = 1.0;   // whole deceleration scaled (implausibility tests)
};

double decel(const CoastSpec& s, double t, double w) {
  const int lvl = (s.level2 != 0 && t >= s.switch_s) ? s.level2 : s.level;
  const auto& p = kLevels[static_cast<std::size_t>(lvl - 1)];
  const double wc = static_cast<double>(kWcRadS);
  const double g = w / (1.0 + (w / wc) * (w / wc));
  return s.decel_scale * (static_cast<double>(p.a) * s.a_scale + static_cast<double>(p.b) * g);
}

// Pulse times (s, after the coast start) of a coast that starts on a pulse.
std::vector<double> coast_pulses(const CoastSpec& s) {
  const double step = 2.0 * kPi / s.ppr;
  const double dt = 2e-4;
  double t = 0.0, w = s.rpm0 * 2.0 * kPi / 60.0, th = 0.0;
  std::vector<double> out;
  double next = step;
  while (w > 0.0 && t < 60.0) {
    auto f = [&](double tt, double ww) { return -decel(s, tt, ww); };
    const double k1 = f(t, w), k2 = f(t + dt / 2, w + dt / 2 * k1);
    const double k3 = f(t + dt / 2, w + dt / 2 * k2), k4 = f(t + dt, w + dt * k3);
    double w2 = w + dt / 6 * (k1 + 2 * k2 + 2 * k3 + k4);
    double h = dt;
    if (w2 <= 0.0) {  // stops inside this step: shorten it (linear)
      h = dt * w / (w - w2);
      w2 = 0.0;
    }
    const double th2 = th + 0.5 * (w + w2) * h;
    while (th2 >= next) {
      out.push_back(t + h * (next - th) / (th2 - th));
      next += step;
    }
    t += h;
    th = th2;
    w = w2;
  }
  return out;
}

std::uint64_t to_ticks(double s) { return static_cast<std::uint64_t>(std::llround(s * kS)); }

// Pedal `pedal` pulses at `rpm` (relative jitter pattern optional) ending at t0 + the coast
// start; returns the time of the last pulse fed.
std::uint64_t feed(CoastDetector& d, std::uint64_t t0, double rpm, int ppr, int pedal,
                   const std::vector<double>& coast, double jitter = 0.0) {
  const double step_s = 60.0 / (rpm * ppr);
  std::uint64_t t = t0;
  static constexpr double kPattern[] = {0.0, 1.0, -0.5, 0.7, -1.0, 0.3, -0.8, 0.9};
  for (int i = 0; i < pedal; ++i) {
    if (i > 0) {
      t += to_ticks(step_s * (1.0 + jitter * kPattern[i % 8]));
    }
    d.on_pulse(t);
  }
  const std::uint64_t start = t;
  for (double c : coast) {
    t = start + to_ticks(c);
    d.on_pulse(t);
  }
  return t;
}

// Feed, check nothing comes before the timeout, then poll once at the timeout.
CoastResult run(CoastDetector& d, std::uint64_t t0, double rpm, int ppr, int pedal,
                const std::vector<double>& coast, double jitter = 0.0,
                std::uint64_t timeout = CoastConfig{}.stop_timeout_ticks) {
  const std::uint64_t last = feed(d, t0, rpm, ppr, pedal, coast, jitter);
  REQUIRE_FALSE(d.poll(last + timeout - 1).has_value());
  const auto r = d.poll(last + timeout);
  REQUIRE(r.has_value());
  CHECK_FALSE(d.poll(last + timeout + 1).has_value());  // once per stop
  return *r;
}

CoastResult simulate(const CoastSpec& s, int pedal = 10, double jitter = 0.0,
                     std::uint64_t t0 = 1000) {
  CoastConfig cfg;
  cfg.pulses_per_rev = static_cast<std::uint8_t>(s.ppr);
  CoastDetector d(cfg);
  return run(d, t0, s.rpm0, s.ppr, pedal, coast_pulses(s), jitter);
}
}  // namespace

TEST_CASE("coast: reference generator sanity (level 1 from 120 rpm coasts ~7 revolutions)") {
  CoastSpec s;
  s.level = 1;
  s.rpm0 = 120.0;
  const auto p = coast_pulses(s);
  CHECK(p.size() >= 6);
  CHECK(p.size() <= 9);
}

TEST_CASE("coast: nothing without pulses, nothing before the timeout") {
  CoastDetector d;
  CHECK_FALSE(d.poll(0).has_value());
  CHECK_FALSE(d.poll(100 * kS).has_value());
  d.on_pulse(10 * kS);
  CHECK_FALSE(d.poll(10 * kS + CoastConfig{}.stop_timeout_ticks - 1).has_value());
  const auto r = d.poll(10 * kS + CoastConfig{}.stop_timeout_ticks);
  REQUIRE(r.has_value());
  CHECK(r->kind == CoastKind::kNone);
  CHECK_FALSE(d.poll(200 * kS).has_value());
}

TEST_CASE("coast: exact-model coasts, all levels, 60/80/100 rpm, 8 pulses per revolution") {
  int exact = 0, total = 0;
  for (int lvl = 1; lvl <= 16; ++lvl) {
    for (double rpm : {60.0, 80.0, 100.0}) {
      CoastSpec s;
      s.level = lvl;
      s.rpm0 = rpm;
      s.ppr = 8;
      const auto r = simulate(s);
      CAPTURE(lvl);
      CAPTURE(rpm);
      CAPTURE(static_cast<int>(r.intervals_used));
      REQUIRE(r.kind == CoastKind::kEstimate);
      CHECK(r.level == lvl);
      CHECK(r.level_lo <= lvl);
      CHECK(r.level_hi >= lvl);
      CHECK(r.quality < 0.01F);
      exact += r.level == lvl ? 1 : 0;
      ++total;
    }
  }
  CHECK(exact == total);
}

TEST_CASE("coast: exact-model coasts at 1 pulse per revolution: exact or honest refusal") {
  // With one pulse per revolution, levels >= 9 from <= 100 rpm give fewer than 3 intervals.
  int estimates = 0, heavy = 0;
  for (int lvl = 1; lvl <= 16; ++lvl) {
    for (double rpm : {60.0, 80.0, 100.0}) {
      CoastSpec s;
      s.level = lvl;
      s.rpm0 = rpm;
      const auto r = simulate(s);
      CAPTURE(lvl);
      CAPTURE(rpm);
      CAPTURE(static_cast<int>(r.intervals_used));
      if (r.kind == CoastKind::kEstimate) {
        CHECK(r.level == lvl);
        CHECK(r.intervals_used >= 3);
        ++estimates;
      } else if (r.kind == CoastKind::kHeavyOnly) {
        CHECK(r.level_lo >= 12);
        CHECK(lvl >= r.level_lo);
        ++heavy;
      } else {
        CHECK(r.reason == CoastReason::kTooFewIntervals);
        CHECK(r.intervals_used < 3);
      }
    }
  }
  MESSAGE("1 ppr exact model: " << estimates << " estimates, " << heavy << " heavy-only of 48");
  CHECK(estimates >= 10);
  CHECK(heavy >= 3);
}

TEST_CASE("coast: steady pedalling at 80 rpm with jitter, then a free coast") {
  for (int lvl : {2, 5, 8}) {
    CoastSpec s;
    s.level = lvl;
    s.rpm0 = 80.0;
    s.ppr = 2;
    const auto r = simulate(s, 40, 0.01);
    CAPTURE(lvl);
    REQUIRE(r.kind == CoastKind::kEstimate);
    CHECK(std::abs(static_cast<int>(r.level) - lvl) <= 1);
    CHECK(r.start_rpm == doctest::Approx(80.0).epsilon(0.05));
  }
}

TEST_CASE("coast: resuming pedalling before the stop discards the coast") {
  CoastSpec s;
  s.level = 2;
  s.rpm0 = 110.0;
  auto c = coast_pulses(s);
  REQUIRE(c.size() >= 5);
  c.resize(4);  // 4 coasting revolutions, then a short (pushed) one
  c.push_back(c.back() + 0.6 * (c[3] - c[2]));
  CoastDetector d;
  const auto r = run(d, 0, s.rpm0, 1, 10, c);
  CHECK(r.kind == CoastKind::kNone);
  CHECK(r.reason == CoastReason::kTooFewIntervals);
}

TEST_CASE("coast: knob turned from 3 to 9 mid-coast is refused") {
  CoastSpec s;
  s.level = 3;
  s.level2 = 9;
  s.rpm0 = 100.0;
  s.switch_s = 1.6;
  for (int ppr : {1, 2, 4, 8}) {
    s.ppr = ppr;
    const auto r = simulate(s);
    CAPTURE(ppr);
    CAPTURE(static_cast<int>(r.level));
    CAPTURE(r.quality);
    CHECK(r.kind == CoastKind::kNone);
    CHECK(r.reason == CoastReason::kInconsistent);
  }
}

TEST_CASE("coast: a deceleration below level 1 (still pushing) is not plausible") {
  CoastSpec s;
  s.level = 1;
  s.rpm0 = 100.0;
  s.decel_scale = 0.5;
  const auto r = simulate(s);
  CHECK(r.kind == CoastKind::kNone);
  CHECK(r.reason == CoastReason::kNotPlausible);
  CHECK(r.level == 1);
}

TEST_CASE("coast: a deceleration far above level 16 is not plausible") {
  CoastSpec s;
  s.level = 16;
  s.rpm0 = 150.0;
  s.ppr = 8;
  s.decel_scale = 1.5;
  const auto r = simulate(s);
  CHECK(r.kind == CoastKind::kNone);
  CHECK(r.reason == CoastReason::kNotPlausible);
  CHECK(r.level == 16);
}

TEST_CASE("coast: feet resting on the pedals (+30 % constant friction) over-estimate the level") {
  // Pinned behaviour, not a requirement: extra friction looks like a stronger brake.
  int over = 0, n = 0;
  for (int lvl : {2, 4, 6, 8, 10}) {
    CoastSpec s;
    s.level = lvl;
    s.rpm0 = 90.0;
    s.ppr = 4;
    s.a_scale = 1.3;
    const auto r = simulate(s);
    CAPTURE(lvl);
    CAPTURE(static_cast<int>(r.level));
    REQUIRE(r.kind == CoastKind::kEstimate);
    CHECK(r.level >= lvl);
    over += r.level - lvl;
    ++n;
  }
  MESSAGE("+30 % friction: mean over-estimate " << static_cast<double>(over) / n << " levels");
  CHECK(over >= n);  // on average at least one level too high
}

TEST_CASE("coast: timestamps near 2^40 give the same result") {
  CoastSpec s;
  s.level = 6;
  s.rpm0 = 100.0;
  const auto a = simulate(s, 10, 0.0, 1000);
  const auto b = simulate(s, 10, 0.0, (1ULL << 40) - 12345);
  REQUIRE(a.kind == CoastKind::kEstimate);
  CHECK(b.kind == a.kind);
  CHECK(b.level == a.level);
  CHECK(b.intervals_used == a.intervals_used);
  CHECK(b.quality == doctest::Approx(a.quality).epsilon(0.01));
}

TEST_CASE("coast: a very long ride overflows the buffer without harm") {
  CoastSpec s;
  s.level = 4;
  s.rpm0 = 90.0;
  CoastDetector d;
  const auto r = run(d, 5, s.rpm0, 1, 20000, coast_pulses(s));
  REQUIRE(r.kind == CoastKind::kEstimate);
  CHECK(r.level == 4);
}

TEST_CASE("coast: a coast longer than the buffer has no reference and is refused") {
  // Spaced so every interval is longer than the one before: no pedalling interval survives.
  CoastConfig cfg;
  cfg.pulses_per_rev = 8;
  CoastDetector d(cfg);
  std::uint64_t t = 0;
  std::uint64_t dt = 2000;
  for (int i = 0; i < 300; ++i) {
    d.on_pulse(t);
    t += dt;
    dt += 10;
  }
  const auto r = d.poll(t + 10 * kS);
  REQUIRE(r.has_value());
  CHECK(r->kind == CoastKind::kNone);
  CHECK(r->reason == CoastReason::kNoReference);
}

TEST_CASE("coast: poll earlier than the last pulse returns nothing and keeps the state") {
  CoastSpec s;
  s.level = 5;
  s.rpm0 = 100.0;
  CoastDetector d;
  const std::uint64_t last = feed(d, 50 * kS, s.rpm0, 1, 10, coast_pulses(s));
  CHECK_FALSE(d.poll(last - 3 * kS).has_value());
  CHECK_FALSE(d.poll(0).has_value());
  const auto r = d.poll(last + CoastConfig{}.stop_timeout_ticks);
  REQUIRE(r.has_value());
  CHECK(r->kind == CoastKind::kEstimate);
  CHECK(r->level == 5);
}

TEST_CASE("coast: out-of-order pulses are ignored, 0 pulses per revolution means 1") {
  CoastSpec s;
  s.level = 2;
  s.rpm0 = 110.0;
  CoastConfig cfg;
  cfg.pulses_per_rev = 0;
  CoastDetector d(cfg);
  const auto c = coast_pulses(s);
  const std::uint64_t last = feed(d, 100 * kS, s.rpm0, 1, 10, c);
  d.on_pulse(last);       // duplicate
  d.on_pulse(last - 99);  // backwards
  const auto r = d.poll(last + CoastConfig{}.stop_timeout_ticks);
  REQUIRE(r.has_value());
  REQUIRE(r->kind == CoastKind::kEstimate);
  CHECK(r->level == 2);
}

TEST_CASE("coast: a gap of a stop timeout without poll starts a fresh history") {
  CoastSpec s;
  s.level = 5;
  s.rpm0 = 100.0;
  CoastDetector d;
  const std::uint64_t last = feed(d, 0, s.rpm0, 1, 10, coast_pulses(s));
  // No poll: the next pulse comes long after; the old coast is gone, only one pulse is known.
  d.on_pulse(last + 30 * kS);
  const auto r = d.poll(last + 30 * kS + CoastConfig{}.stop_timeout_ticks);
  REQUIRE(r.has_value());
  CHECK(r->kind == CoastKind::kNone);
  CHECK(r->intervals_used == 0);
}

TEST_CASE("coast: stopping within a revolution from a fast cadence reads as heavy") {
  // Level 16 from 100 rpm at 1 pulse per revolution: the crank stops before the next pulse.
  CoastSpec s;
  s.level = 16;
  s.rpm0 = 100.0;
  const auto r = simulate(s);
  CHECK(r.kind == CoastKind::kHeavyOnly);
  CHECK(r.reason == CoastReason::kOk);
  CHECK(r.level_lo >= 12);
  CHECK(r.level_hi == 16);
}

TEST_CASE("coast: stopping within a revolution from a slow cadence says nothing") {
  CoastSpec s;
  s.level = 16;
  s.rpm0 = 30.0;
  const auto r = simulate(s);
  CHECK(r.kind == CoastKind::kNone);
  CHECK(r.reason == CoastReason::kTooFewIntervals);
  CHECK(r.level_lo < 12);
}

// ---------------------------------------------------------------------------------------------
// Accuracy study on the recorded coasts (docs/coast-accuracy.md). Always replays the committed
// 1-pulse-per-revolution set; XBIKE_COAST_DIR / XBIKE_COAST_PPR / XBIKE_COAST_OUT point it at
// another set (firmware/core/test/tools/coast_ppr_study.sh makes 2, 4, 8 pulses per revolution).
// Each record is replayed after 10 pulses of steady pedalling at its start cadence (times
// `bias`), then polled at the stop timeout.
namespace {
struct Rec {
  std::string file;
  int level;
  double rpm;
  std::vector<std::uint64_t> ticks;
};

std::vector<Rec> load_coasts(const std::string& dir) {
  std::vector<Rec> out;
  std::FILE* f = std::fopen((dir + "/index.csv").c_str(), "r");
  REQUIRE(f != nullptr);
  char line[256];
  REQUIRE(std::fgets(line, sizeof line, f) != nullptr);  // header
  while (std::fgets(line, sizeof line, f) != nullptr) {
    char name[64], run[8], mode[16];
    int level = 0, tr = 0, n = 0;
    double rpm = 0;
    if (std::sscanf(line, "%63[^,],%d,%7[^,],%d,%15[^,],%lf,%d", name, &level, run, &tr, mode, &rpm,
                    &n) != 7) {
      continue;
    }
    Rec r{name, level, rpm, {}};
    std::FILE* g = std::fopen((dir + "/" + name).c_str(), "r");
    REQUIRE(g != nullptr);
    char l2[512];
    while (std::fgets(l2, sizeof l2, g) != nullptr) {
      if (l2[0] != '#') {
        r.ticks.push_back(std::strtoull(l2, nullptr, 10));
      }
    }
    std::fclose(g);
    CHECK(static_cast<int>(r.ticks.size()) == n);
    out.push_back(r);
  }
  std::fclose(f);
  return out;
}

CoastResult replay(const Rec& r, int ppr, double bias) {
  CoastConfig cfg;
  cfg.pulses_per_rev = static_cast<std::uint8_t>(ppr);
  CoastDetector d(cfg);
  const std::uint64_t step = to_ticks(60.0 / (r.rpm * (1.0 + bias) * ppr));
  const std::uint64_t t0 = 1000 * kS;
  for (std::uint64_t i = 0; i < 10; ++i) {
    d.on_pulse(t0 - (10 - i) * step);
  }
  for (std::uint64_t t : r.ticks) {
    d.on_pulse(t0 + t);
  }
  const auto res = d.poll(t0 + r.ticks.back() + cfg.stop_timeout_ticks);
  REQUIRE(res.has_value());
  return *res;
}

const char* kind_name(CoastKind k) {
  return k == CoastKind::kEstimate ? "estimate" : k == CoastKind::kHeavyOnly ? "heavy" : "none";
}

const char* reason_name(CoastReason r) {
  switch (r) {
    case CoastReason::kOk: return "ok";
    case CoastReason::kTooFewIntervals: return "too_few";
    case CoastReason::kNoReference: return "no_reference";
    case CoastReason::kNotPlausible: return "not_plausible";
    case CoastReason::kInconsistent: return "inconsistent";
  }
  return "?";
}

struct Tally {
  int n = 0, est = 0, heavy = 0, w1 = 0, w2 = 0, abs_err = 0;
};

struct Outcome {
  int level;     // true level
  int pulses;    // recorded coast pulses
  CoastResult res;
  int err() const { return static_cast<int>(res.level) - level; }
};

// Replays one set, writes the per-record CSV (if a path is given) and prints the per-level table.
std::vector<Outcome> study(const std::vector<Rec>& recs, int ppr, double bias,
                           const char* csv_path) {
  std::FILE* out = csv_path != nullptr ? std::fopen(csv_path, "w") : nullptr;
  if (out != nullptr) {
    std::fprintf(out, "file,true_level,n_pulses,start_rpm,kind,reason,level,level_lo,level_hi,"
                      "intervals,quality,error\n");
  }
  std::vector<Outcome> outcomes;
  std::vector<Tally> t(17);
  for (const auto& r : recs) {
    const Outcome o{r.level, static_cast<int>(r.ticks.size()), replay(r, ppr, bias)};
    outcomes.push_back(o);
    const int err = o.err();
    Tally& x = t[static_cast<std::size_t>(r.level)];
    ++x.n;
    if (o.res.kind == CoastKind::kEstimate) {
      ++x.est;
      x.abs_err += std::abs(err);
      x.w1 += std::abs(err) <= 1 ? 1 : 0;
      x.w2 += std::abs(err) <= 2 ? 1 : 0;
    } else if (o.res.kind == CoastKind::kHeavyOnly) {
      ++x.heavy;
    }
    if (out != nullptr) {
      std::fprintf(out, "%s,%d,%zu,%.1f,%s,%s,%d,%d,%d,%d,%.4f,%s\n", r.file.c_str(), r.level,
                   r.ticks.size(), r.rpm, kind_name(o.res.kind), reason_name(o.res.reason),
                   o.res.level, o.res.level_lo, o.res.level_hi, o.res.intervals_used,
                   static_cast<double>(o.res.quality),
                   o.res.kind == CoastKind::kEstimate ? std::to_string(err).c_str() : "");
    }
  }
  if (out != nullptr) {
    std::fclose(out);
  }
  std::printf("coast accuracy, %d pulse(s)/rev, reference cadence x%.2f\n", ppr, 1.0 + bias);
  std::printf("lvl  n est heavy  mae  +-1  +-2\n");
  Tally all;
  for (int l = 1; l <= 16; ++l) {
    const Tally& x = t[static_cast<std::size_t>(l)];
    all.n += x.n;
    all.est += x.est;
    all.heavy += x.heavy;
    all.w1 += x.w1;
    all.w2 += x.w2;
    all.abs_err += x.abs_err;
    if (x.est > 0) {
      std::printf("%3d %2d %3d %5d %4.2f %3d%% %3d%%\n", l, x.n, x.est, x.heavy,
                  static_cast<double>(x.abs_err) / x.est, 100 * x.w1 / x.est, 100 * x.w2 / x.est);
    } else {
      std::printf("%3d %2d %3d %5d    -    -    -\n", l, x.n, x.est, x.heavy);
    }
  }
  std::printf("all %2d %3d %5d %4.2f %3d%% %3d%%\n", all.n, all.est, all.heavy,
              all.est > 0 ? static_cast<double>(all.abs_err) / all.est : 0.0,
              all.est > 0 ? 100 * all.w1 / all.est : 0, all.est > 0 ? 100 * all.w2 / all.est : 0);
  return outcomes;
}

struct Floors {
  int est = 0;        // estimates, all records
  int est_ok = 0;     // estimates within +-1
  int worst = 0;      // largest |error| of an estimate
  int core = 0;       // records at levels 1-9 with >= 4 pulses
  int core_est = 0;   // ... that gave an estimate
  int core_ok = 0;    // ... within +-1
  int heavy = 0;      // heavy-only results
  int heavy_min = 99; // lowest true level of a heavy-only result
};

Floors tally(const std::vector<Outcome>& os) {
  Floors f;
  for (const auto& o : os) {
    const bool core = o.level <= 9 && o.pulses >= 4;
    f.core += core ? 1 : 0;
    if (o.res.kind == CoastKind::kEstimate) {
      ++f.est;
      f.est_ok += std::abs(o.err()) <= 1 ? 1 : 0;
      f.worst = std::max(f.worst, std::abs(o.err()));
      f.core_est += core ? 1 : 0;
      f.core_ok += core && std::abs(o.err()) <= 1 ? 1 : 0;
    } else if (o.res.kind == CoastKind::kHeavyOnly) {
      ++f.heavy;
      f.heavy_min = std::min(f.heavy_min, o.level);
    }
  }
  return f;
}
}  // namespace

TEST_CASE("coast: accuracy study on the recorded coasts") {
  const char* env_dir = std::getenv("XBIKE_COAST_DIR");
  const char* env_ppr = std::getenv("XBIKE_COAST_PPR");
  const char* env_out = std::getenv("XBIKE_COAST_OUT");
  if (env_dir != nullptr) {
    // Study mode for other pulse rates: report only, no floors.
    const int ppr = env_ppr != nullptr ? std::atoi(env_ppr) : 1;
    const auto recs = load_coasts(env_dir);
    study(recs, ppr, 0.0, env_out);
    study(recs, ppr, 0.05, nullptr);
    study(recs, ppr, -0.05, nullptr);
    return;
  }
  const auto recs = load_coasts(XBIKE_TEST_DATA_DIR "/coast");
  REQUIRE(recs.size() == 95);
  // Regression floors, a little below what is observed (2026-11-29, 1 pulse per revolution).
  // CAUTION: runs B and C are the data the level table was fitted on; only run A is unseen,
  // and no run-A record has >= 4 pulses at 1 pulse per revolution.
  {
    const Floors f =
        tally(study(recs, 1, 0.0, XBIKE_TEST_DATA_DIR "/../../build/coast_accuracy.csv"));
    // Observed: 18 records at levels 1-9 have >= 4 pulses; 18 estimates, all exact (error 0).
    CHECK(f.core == 18);
    CHECK(f.core_est >= 17);
    CHECK(f.core_ok >= 16);  // >= 90 % within +-1
    CHECK(f.est >= 17);
    CHECK(f.worst <= 2);
    // Observed: 9 heavy-only results, true levels 14-16; none below 14.
    CHECK(f.heavy >= 7);
    CHECK(f.heavy_min >= 12);
  }
  for (double bias : {0.05, -0.05}) {
    // Reference cadence off by 5 %. Observed: +5 %: 18 estimates, all within +-1 (mae 0.61),
    // 8 heavy-only (true >= 14); -5 %: 9 estimates within +-1, 5 heavy-only (true >= 14).
    CAPTURE(bias);
    const Floors f = tally(study(recs, 1, bias, nullptr));
    CHECK(f.est >= 8);
    CHECK(f.est_ok * 10 >= f.est * 9);
    CHECK(f.worst <= 2);
    CHECK(f.heavy_min >= 12);
  }
}

// ---- Mutation campaign (docs/mutation-report.md) ---------------------------------------------------

// P5: perfectly steady pedalling (identical intervals: 60 rpm is exactly 32768 ticks) is a reference;
// only strictly lengthening intervals belong to the coast. An estimate always carries reason kOk.
TEST_CASE("coast: identical pedalling intervals are a reference; an estimate's reason is kOk") {
  CoastSpec s;
  s.level = 4;
  s.rpm0 = 60.0;
  s.ppr = 8;
  CoastConfig cfg;
  cfg.pulses_per_rev = 8;
  CoastDetector d(cfg);
  std::uint64_t t = 1000;
  for (int i = 0; i < 10; ++i) {
    d.on_pulse(t);
    t += kS / 8;  // 60 rpm, 8 pulses per revolution: 4096 ticks exactly
  }
  t -= kS / 8;
  const std::uint64_t start = t;
  for (double c : coast_pulses(s)) {
    t = start + to_ticks(c);
    d.on_pulse(t);
  }
  const auto r = d.poll(t + cfg.stop_timeout_ticks);
  REQUIRE(r.has_value());
  CHECK(r->kind == CoastKind::kEstimate);
  CHECK(r->reason == CoastReason::kOk);
  CHECK(r->level >= 3);
  CHECK(r->level <= 5);
}

TEST_CASE("coast: one interval alone has no reference, also right after an earlier coast was reported") {
  CoastDetector d;
  d.on_pulse(1000);
  d.on_pulse(1000 + kS / 2);
  auto r = d.poll(1000 + kS / 2 + CoastConfig{}.stop_timeout_ticks);
  REQUIRE(r.has_value());
  CHECK(r->reason == CoastReason::kNoReference);
  // A full coast, reported; then a single new interval: nothing of the old coast is left.
  CoastSpec s;
  s.level = 5;
  s.rpm0 = 100.0;
  const std::uint64_t t0 = 10 * kS * 60;
  const std::uint64_t last = feed(d, t0, s.rpm0, 1, 10, coast_pulses(s));
  REQUIRE(d.poll(last + CoastConfig{}.stop_timeout_ticks).has_value());
  const std::uint64_t t1 = last + 60 * kS;
  d.on_pulse(t1);
  d.on_pulse(t1 + kS / 4);
  r = d.poll(t1 + kS / 4 + CoastConfig{}.stop_timeout_ticks);
  REQUIRE(r.has_value());
  CHECK(r->kind == CoastKind::kNone);
  CHECK(r->reason == CoastReason::kNoReference);
  CHECK(r->intervals_used == 0);
}

TEST_CASE("coast: a pulse exactly one stop timeout after the last starts a fresh history") {
  CoastDetector d;
  std::uint64_t t = 1000;
  for (int i = 0; i < 10; ++i) {
    d.on_pulse(t);
    t += kS / 2;
  }
  t -= kS / 2;
  t += CoastConfig{}.stop_timeout_ticks;  // nobody polled in between
  d.on_pulse(t);
  const auto r = d.poll(t + CoastConfig{}.stop_timeout_ticks);
  REQUIRE(r.has_value());
  CHECK(r->kind == CoastKind::kNone);
  CHECK(r->reason == CoastReason::kTooFewIntervals);  // no interval at all
  CHECK(r->intervals_used == 0);
  CHECK(r->start_rpm == 0.0F);
}

// "Stopped from a known cadence": the reference may be up to 10 % shorter than the interval before it
// (the rider sped up a little); exactly 10 % still counts.
TEST_CASE("coast: heavy-only with a reference exactly 10 % shorter than the interval before it") {
  CoastDetector d;
  // Pedalling at ~92 rpm, then one interval at ~101 rpm, then the crank stops within a revolution.
  const std::uint64_t prev = 11 * 1787;  // 19657 ticks
  const std::uint64_t ref = 10 * 1787;   // 17870 ticks: ref * 11 == prev * 10
  std::uint64_t t = 1000;
  d.on_pulse(t);
  for (int i = 0; i < 8; ++i) d.on_pulse(t += prev);
  d.on_pulse(t += ref);
  const auto r = d.poll(t + CoastConfig{}.stop_timeout_ticks);
  REQUIRE(r.has_value());
  CHECK(r->kind == CoastKind::kHeavyOnly);
  CHECK(r->reason == CoastReason::kOk);
}

TEST_CASE("coast: a reference more than 10 % shorter than the interval before it is not steady: no heavy-only") {
  CoastDetector d;
  const std::uint64_t prev = 11 * 1787 + 1;  // 19658 ticks: just over 10 % longer than the reference
  const std::uint64_t ref = 10 * 1787;
  std::uint64_t t = 1000;
  d.on_pulse(t);
  for (int i = 0; i < 8; ++i) d.on_pulse(t += prev);
  d.on_pulse(t += ref);
  const auto r = d.poll(t + CoastConfig{}.stop_timeout_ticks);
  REQUIRE(r.has_value());
  CHECK(r->kind == CoastKind::kNone);
}
