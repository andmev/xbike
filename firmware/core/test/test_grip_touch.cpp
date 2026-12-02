// grip_touch: the grip board's O line (D6) in, "hands on" / "hands off" and the celebration out.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <type_traits>
#include <vector>

#include "third_party/doctest.h"
#include "xbike/grip_touch.h"

using namespace xbike;

namespace {
constexpr std::uint64_t sec(std::uint64_t v) { return v * kTicksPerSecond; }
constexpr std::uint64_t ms(std::uint64_t v) { return v * kTicksPerSecond / 1000; }
constexpr std::uint64_t kPeriod = 3282;  // 100.15 ms, the board's train
constexpr std::uint64_t kWidth = ms(2);  // the low part of one pulse

struct Seen {
  std::uint64_t at;
  GripEvent event;
  bool celebrate;
};

// Drives GripTouch the way the app does: edges as they come, a poll at every deadline, and celebrated()
// for every celebration it is asked for while `shown` (the app's display shows it).
struct Rig {
  Rig() = default;
  explicit Rig(const GripConfig& cfg) : g(cfg) {}

  GripTouch g;
  std::uint64_t now = 0;
  bool shown = true;
  std::vector<Seen> log;

  void take(std::uint64_t at, GripResult r) {
    if (r.event == GripEvent::None) {
      CHECK_FALSE(r.celebrate);
      return;
    }
    log.push_back({at, r.event, r.celebrate});
    if (r.celebrate && shown) g.celebrated(at);
  }
  // Polls at every deadline up to and including `t`, then sets the clock to `t`.
  void run_until(std::uint64_t t) {
    for (;;) {
      const std::uint64_t d = g.ticks_until_deadline(now);
      if (d == kNoDeadline || now + d > t) break;
      now += d;
      take(now, g.poll(now));
    }
    if (t > now) now = t;
    take(now, g.poll(now));
  }
  void edge(bool low, std::uint64_t t) {
    run_until(t);
    take(t, g.on_edge(low, t));
  }
  // `n` pulses of a train, the first falling at `start`. Returns the last fall.
  std::uint64_t hold(std::uint64_t start, std::uint64_t n, std::uint64_t period = kPeriod) {
    std::uint64_t t = start;
    for (std::uint64_t i = 0; i < n; ++i) {
      t = start + i * period;
      edge(true, t);
      edge(false, t + kWidth);
    }
    return t;
  }
  std::size_t count(GripEvent e) const {
    std::size_t n = 0;
    for (const Seen& s : log) n += s.event == e ? 1 : 0;
    return n;
  }
  std::size_t celebrations() const {
    std::size_t n = 0;
    for (const Seen& s : log) n += s.celebrate ? 1 : 0;
    return n;
  }
};

const GripConfig kCfg{};

// The committed bench recording: every `pulse:` line as (unwrapped ticks, line low after the edge).
struct Edge {
  std::uint64_t ticks;
  bool low;
};
std::vector<Edge> load_recording() {
  std::vector<Edge> out;
  std::FILE* f =
      std::fopen(XBIKE_TEST_DATA_DIR "/../../../../tools/hil/data/pulse-2026-11-30-board-only.log", "r");
  REQUIRE(f != nullptr);
  char line[512];
  std::uint64_t wraps = 0;
  std::uint64_t prev = 0;
  while (std::fgets(line, sizeof line, f) != nullptr) {
    const char* p = std::strstr(line, "pulse: t=");
    if (p == nullptr) continue;
    const char* lv = std::strstr(p, "level=");
    const char* tk = std::strstr(p, "ticks=");
    REQUIRE(lv != nullptr);
    REQUIRE(tk != nullptr);
    const std::uint64_t raw = std::strtoull(tk + 6, nullptr, 10);  // the uint32 counter
    if (!out.empty() && raw < prev) wraps += 1ULL << 32U;
    prev = raw;
    out.push_back({raw + wraps, lv[6] == '0'});
  }
  std::fclose(f);
  return out;
}
}  // namespace

TEST_CASE("grip: defaults are the measured train's window, 8 pulses to touch, 1 s release, 600 s cooldown") {
  CHECK(kCfg.min_spacing_ticks == ms(80));
  CHECK(kCfg.max_spacing_ticks == ms(130));
  CHECK(kCfg.pulses_to_touch == 8);
  CHECK(kCfg.release_ticks == sec(1));
  CHECK(kCfg.cooldown_ticks == sec(600));
  const GripTouch g;
  CHECK(g.config().max_spacing_ticks == kCfg.max_spacing_ticks);
  CHECK(g.config().release_ticks == kCfg.release_ticks);
}

TEST_CASE("grip: hands off is silent and arms no timer") {
  Rig r;
  CHECK_FALSE(r.g.touched());
  CHECK(r.g.ticks_until_deadline(0) == kNoDeadline);
  r.run_until(sec(3600));
  CHECK(r.log.empty());
}

TEST_CASE("grip: Touched on the 8th pulse of the train, celebrated the first time after boot") {
  Rig r;
  const std::uint64_t start = sec(10);
  r.hold(start, 7);
  CHECK(r.log.empty());
  CHECK_FALSE(r.g.touched());
  CHECK(r.g.ticks_until_deadline(r.now) == kNoDeadline);  // building a run needs no wake-up
  r.hold(start + 7 * kPeriod, 1);
  REQUIRE(r.log.size() == 1);
  CHECK(r.log[0].event == GripEvent::Touched);
  CHECK(r.log[0].at == start + 7 * kPeriod);
  CHECK(r.log[0].celebrate);
  CHECK(r.g.touched());
  // More of the same train: nothing new.
  r.hold(start + 8 * kPeriod, 100);
  CHECK(r.log.size() == 1);
}

TEST_CASE("grip: Released 1 s after the last pulse, not earlier") {
  Rig r;
  const std::uint64_t last = r.hold(sec(5), 20);
  CHECK(r.g.ticks_until_deadline(last) == sec(1));
  CHECK(r.g.ticks_until_deadline(last + sec(1) - 1) == 1);
  r.take(last + sec(1) - 1, r.g.poll(last + sec(1) - 1));
  CHECK(r.log.size() == 1);
  r.now = last + sec(1) - 1;
  r.run_until(last + sec(5));
  REQUIRE(r.log.size() == 2);
  CHECK(r.log[1].event == GripEvent::Released);
  CHECK(r.log[1].at == last + sec(1));
  CHECK_FALSE(r.log[1].celebrate);
  CHECK_FALSE(r.g.touched());
  CHECK(r.g.ticks_until_deadline(r.now) == kNoDeadline);
}

TEST_CASE("grip: a late poll gives the Released at once; a deadline already passed reads 0") {
  Rig r;
  const std::uint64_t last = r.hold(0, 10);
  CHECK(r.g.ticks_until_deadline(last + sec(2)) == 0);
  CHECK(r.g.poll(last + sec(2)).event == GripEvent::Released);
  CHECK(r.g.poll(last + sec(3)).event == GripEvent::None);
}

TEST_CASE("grip: an edge after the release deadline reports the Released and starts a new run") {
  GripTouch g;
  std::uint64_t t = 0;
  for (int i = 0; i < 8; ++i, t += kPeriod) {
    g.on_edge(true, t);
    g.on_edge(false, t + kWidth);
  }
  CHECK(g.touched());
  const GripResult r = g.on_edge(true, t + sec(2));
  CHECK(r.event == GripEvent::Released);
  CHECK_FALSE(r.celebrate);
  CHECK_FALSE(g.touched());
  // The fall that reported the Released is the first of a new run: 7 more make the Touched.
  t += sec(2);
  for (int i = 0; i < 6; ++i) {
    t += kPeriod;
    CHECK(g.on_edge(false, t - kPeriod + kWidth).event == GripEvent::None);
    CHECK(g.on_edge(true, t).event == GripEvent::None);
  }
  CHECK(g.on_edge(false, t + kWidth).event == GripEvent::None);
  CHECK(g.on_edge(true, t + kPeriod).event == GripEvent::Touched);
}

TEST_CASE("grip: a spacing outside 80..130 ms restarts the count") {
  for (const std::uint64_t bad : {ms(79), ms(131), ms(50), ms(200)}) {
    CAPTURE(bad);
    Rig r;
    std::uint64_t t = r.hold(0, 7);
    t = r.hold(t + bad, 7);  // the bad spacing starts a new run: 7 pulses in it
    CHECK(r.log.empty());
    r.hold(t + kPeriod, 1);
    CHECK(r.count(GripEvent::Touched) == 1);
  }
  // Both ends of the window are inside it.
  for (const std::uint64_t spacing : {ms(80), ms(130)}) {
    CAPTURE(spacing);
    Rig r;
    r.hold(0, 8, spacing);
    CHECK(r.count(GripEvent::Touched) == 1);
  }
}

TEST_CASE("grip: a contact glitch of 330-560 ms inside a hold gives no Released and no new Touched") {
  for (const std::uint64_t glitch : {ms(330), ms(450), ms(560)}) {
    CAPTURE(glitch);
    Rig r;
    std::uint64_t t = r.hold(0, 30);
    // The line goes low for the glitch (one fall), comes back high, then the train resumes.
    r.edge(true, t + kPeriod);
    r.edge(false, t + kPeriod + glitch);
    t = r.hold(t + kPeriod + glitch + kPeriod, 30);
    // And a glitch with the line high: only a gap in the train.
    t = r.hold(t + glitch, 30);
    r.run_until(t + sec(10));
    CHECK(r.count(GripEvent::Touched) == 1);
    CHECK(r.count(GripEvent::Released) == 1);
    CHECK(r.celebrations() == 1);
  }
}

TEST_CASE("grip: touches at 0, 5 and 11 minutes celebrate at 0 and 11 (cooldown from the last celebration)") {
  Rig r;
  for (const std::uint64_t minute : {0U, 5U, 11U, 16U, 21U, 22U}) {
    const std::uint64_t last = r.hold(sec(60 * minute), 15);
    r.run_until(last + sec(2));
  }
  REQUIRE(r.count(GripEvent::Touched) == 6);
  REQUIRE(r.count(GripEvent::Released) == 6);
  std::vector<std::uint64_t> celebrated;
  for (const Seen& s : r.log) {
    if (s.celebrate) celebrated.push_back(s.at / sec(60));
  }
  // 0: first after boot. 5: 300 s after 0. 11: 660 s after 0. 16: 300 s after 11 (not after 5).
  // 21: exactly 600 s after 11. 22: 60 s after 21.
  CHECK(celebrated == std::vector<std::uint64_t>{0, 11, 21});
}

TEST_CASE("grip: the cooldown is exactly 600 s: one tick short gives none") {
  for (const std::uint64_t later : {sec(600) - 1, sec(600)}) {
    CAPTURE(later);
    GripConfig cfg;
    cfg.pulses_to_touch = 2;
    Rig r(cfg);
    r.hold(0, 2);
    REQUIRE(r.log.size() == 1);
    const std::uint64_t first = r.log[0].at;
    r.run_until(sec(5));
    r.hold(first + later - kPeriod, 2);  // the Touched falls exactly `later` after the first
    REQUIRE(r.log.size() == 3);         // Touched, Released, Touched
    CHECK(r.log[2].event == GripEvent::Touched);
    CHECK(r.log[2].at == first + later);
    CHECK(r.log[2].celebrate == (later >= sec(600)));
  }
}

TEST_CASE("grip: a celebration the caller did not show starts no cooldown; the next Touched asks again") {
  Rig r;
  r.shown = false;  // the display was off, or a message was on top
  std::uint64_t t = r.hold(0, 10);
  r.run_until(t + sec(2));
  t = r.hold(sec(30), 10);
  r.run_until(t + sec(2));
  REQUIRE(r.count(GripEvent::Touched) == 2);
  CHECK(r.celebrations() == 2);  // asked both times: nothing was shown
  r.shown = true;
  t = r.hold(sec(60), 10);  // shown: the cooldown starts here
  r.run_until(t + sec(2));
  r.hold(sec(90), 10);
  REQUIRE(r.count(GripEvent::Touched) == 4);
  CHECK(r.celebrations() == 3);
  CHECK_FALSE(r.log.back().celebrate);  // 30 s after the one shown
}

TEST_CASE("grip: celebrated() starts the cooldown at its own tick; an older tick counts as the newest") {
  for (const std::uint64_t later : {sec(600) - 1, sec(600)}) {
    CAPTURE(later);
    GripConfig cfg;
    cfg.pulses_to_touch = 2;
    Rig r(cfg);
    r.shown = false;  // confirmed by hand below
    r.hold(0, 2);
    REQUIRE(r.log.size() == 1);
    REQUIRE(r.log[0].celebrate);
    const std::uint64_t shown_at = sec(1);  // the animation started after the Touched
    r.run_until(shown_at);
    r.g.celebrated(shown_at);
    r.g.celebrated(0);  // older than the newest tick: counts as shown_at, not earlier
    r.run_until(sec(5));
    r.hold(shown_at + later - kPeriod, 2);  // the Touched falls exactly `later` after the confirmation
    REQUIRE(r.log.size() == 3);            // Touched, Released, Touched
    CHECK(r.log[2].at == shown_at + later);
    CHECK(r.log[2].celebrate == (later >= sec(600)));
  }
}

TEST_CASE("grip: reset() forgets the hold and the run but keeps the cooldown") {
  Rig r;
  const std::uint64_t last = r.hold(0, 10);
  REQUIRE(r.g.touched());
  r.g.reset();
  CHECK_FALSE(r.g.touched());
  CHECK(r.g.ticks_until_deadline(last) == kNoDeadline);
  r.run_until(last + sec(10));
  CHECK(r.count(GripEvent::Released) == 0);  // the caller knows the ride ended
  // Seven pulses, reset, one more: the run starts again, no Touched.
  std::uint64_t t = r.hold(sec(20), 7);
  r.g.reset();
  t = r.hold(t + kPeriod, 7);
  CHECK(r.count(GripEvent::Touched) == 1);
  r.hold(t + kPeriod, 1);
  REQUIRE(r.count(GripEvent::Touched) == 2);
  CHECK_FALSE(r.log.back().celebrate);  // 20 s after the first celebration
  r.g.reset();
  r.hold(sec(700), 10);
  CHECK(r.log.back().event == GripEvent::Touched);
  CHECK(r.log.back().celebrate);
}

TEST_CASE("grip: only falling edges count: rising-only reports and a repeated low are not pulses") {
  GripTouch g;
  for (std::uint64_t i = 0; i < 1000; ++i) {
    CHECK(g.on_edge(false, i * kPeriod).event == GripEvent::None);
  }
  CHECK_FALSE(g.touched());
  // The line stuck low, its level reported again and again: one fall, never a touch.
  GripTouch s;
  for (std::uint64_t i = 0; i < 1000; ++i) {
    CHECK(s.on_edge(true, i * kPeriod).event == GripEvent::None);
  }
  CHECK_FALSE(s.touched());
  CHECK(s.ticks_until_deadline(0) == kNoDeadline);
}

TEST_CASE("grip: a stuck-low line after a hold ends it with one Released, no Touched") {
  Rig r;
  const std::uint64_t last = r.hold(0, 10);
  r.edge(true, last + kPeriod);
  for (std::uint64_t i = 2; i < 100; ++i) r.edge(true, last + i * kPeriod);  // re-reported low
  r.run_until(last + sec(3600));
  CHECK(r.count(GripEvent::Touched) == 1);
  CHECK(r.count(GripEvent::Released) == 1);
  CHECK(r.log.back().at == last + kPeriod + sec(1));
}

TEST_CASE("grip: equal and backward timestamps never emit, crash or underflow") {
  GripTouch g;
  // Pulses all at the same tick: spacing 0, never a run.
  for (int i = 0; i < 100; ++i) {
    CHECK(g.on_edge(true, 5000).event == GripEvent::None);
    CHECK(g.on_edge(false, 5000).event == GripEvent::None);
  }
  // Time going backwards is held at the newest tick seen.
  for (std::uint64_t i = 0; i < 100; ++i) {
    CHECK(g.on_edge(true, 4000 - i).event == GripEvent::None);
    CHECK(g.on_edge(false, 3000 - i).event == GripEvent::None);
    CHECK(g.poll(i).event == GripEvent::None);
  }
  CHECK_FALSE(g.touched());
  // While touched, a backward poll neither releases nor underflows.
  Rig r;
  const std::uint64_t last = r.hold(sec(100), 10);
  CHECK(r.g.poll(0).event == GripEvent::None);
  CHECK(r.g.ticks_until_deadline(0) == last + sec(1));
  CHECK(r.g.touched());
  CHECK(r.g.on_edge(true, 1).event == GripEvent::None);  // a fall at the newest tick seen
  CHECK(r.g.touched());
}

TEST_CASE("grip: a flood of edges never gives a Touched") {
  Rig r;
  // 1 kHz square noise: a fall every millisecond.
  for (std::uint64_t i = 0; i < 20000; ++i) r.edge(i % 2 == 0, sec(1) + i * 16);
  CHECK(r.log.empty());
  // Noise mixed into a real train breaks every spacing.
  GripTouch g;
  for (std::uint64_t i = 0; i < 2000; ++i) {
    const std::uint64_t t = i * kPeriod;
    CHECK(g.on_edge(true, t).event == GripEvent::None);
    CHECK(g.on_edge(false, t + kWidth).event == GripEvent::None);
    CHECK(g.on_edge(true, t + ms(40)).event == GripEvent::None);
    CHECK(g.on_edge(false, t + ms(41)).event == GripEvent::None);
  }
  CHECK_FALSE(g.touched());
}

TEST_CASE("grip: the end of time saturates: no wrap, no early deadline") {
  Rig r;
  const std::uint64_t end = UINT64_MAX - kPeriod * 9;
  r.hold(end, 9);  // the last fall one period before UINT64_MAX
  REQUIRE(r.g.touched());
  CHECK(r.g.ticks_until_deadline(UINT64_MAX) == kNoDeadline);
  CHECK(r.g.poll(UINT64_MAX).event == GripEvent::None);
  CHECK(r.g.touched());
}

TEST_CASE("grip: odd configurations are made safe (never a Touched and a Released in one call)") {
  GripConfig cfg;
  cfg.pulses_to_touch = 0;
  cfg.min_spacing_ticks = 500;
  cfg.max_spacing_ticks = 100;  // below the minimum
  cfg.release_ticks = 10;       // not above the maximum spacing
  const GripTouch made(cfg);
  CHECK(made.config().pulses_to_touch == 2);
  CHECK(made.config().max_spacing_ticks == 500);
  CHECK(made.config().release_ticks == 501);
  GripTouch g(cfg);
  CHECK(g.on_edge(true, 0).event == GripEvent::None);
  CHECK(g.on_edge(false, 1).event == GripEvent::None);
  CHECK(g.on_edge(true, 500).event == GripEvent::Touched);
  CHECK(g.on_edge(false, 501).event == GripEvent::None);
  // An edge at the release deadline: Released, and the new run has length 1.
  CHECK(g.on_edge(true, 1001).event == GripEvent::Released);
  CHECK(g.on_edge(false, 1002).event == GripEvent::None);
  CHECK(g.on_edge(true, 1501).event == GripEvent::Touched);
  // A release equal to the maximum spacing is raised too: a pulse at exactly the maximum spacing continues the
  // hold, it never ends it.
  GripConfig equal;
  equal.release_ticks = equal.max_spacing_ticks;
  CHECK(GripTouch(equal).config().release_ticks == equal.max_spacing_ticks + 1U);
}

TEST_CASE("grip: after reset() with the line low, the first low report is a pulse") {
  // The board is switched off at the end of a ride (reset()) possibly in the middle of a pulse; the next ride's
  // first falling edge must count, or a hold would need one pulse more.
  Rig r;
  r.edge(true, 0);
  r.g.reset();
  r.hold(sec(1), 8);
  CHECK(r.count(GripEvent::Touched) == 1);
}

TEST_CASE("grip: performance guard: fixed small state, no history, O(1) per edge") {
  // No container and no buffer of past pulses: the state is a handful of fields, so an edge does a
  // fixed amount of work whatever came before. A history buffer would break these checks.
  static_assert(sizeof(GripTouch) <= 64, "GripTouch grew: keep it a few counters, no history");
  static_assert(std::is_trivially_copyable<GripTouch>::value, "no owned memory");
  static_assert(std::is_trivially_destructible<GripTouch>::value, "no owned memory");
  // An hour of a held train (36,000 pulses) gives one Touched and nothing more.
  Rig r;
  r.hold(0, 36000);
  CHECK(r.count(GripEvent::Touched) == 1);
  CHECK(r.count(GripEvent::Released) == 0);
}

TEST_CASE("grip: the bench recording gives one Touched per hold, none for hands off or glitches") {
  const std::vector<Edge> edges = load_recording();
  REQUIRE(edges.size() == 3130);
  const std::uint64_t t0 = edges.front().ticks;
  Rig r;
  for (const Edge& e : edges) r.edge(e.low, e.ticks);
  r.run_until(edges.back().ticks + sec(2));

  // The holds, read off the recording (seconds from its first edge; first and last fall of each):
  // hands let go for 1.1 s or more between them, hands off for 58 s before the last one. Inside
  // them are 330-560 ms contact glitches (15.3-16.8 s, 48.2-49.2 s, 132.4-133.1 s, 147.8-148.8 s,
  // 155.6-156.1 s) and a start-up glitch at the beginning of most holds.
  struct Hold {
    double from, to;
  };
  const Hold holds[] = {{0.10, 24.49},    {28.14, 36.21},   {37.33, 61.77}, {64.34, 90.42},
                        {101.70, 156.44}, {157.54, 165.15}, {223.49, 241.87}};
  const auto at_s = [&](std::uint64_t ticks) {
    return static_cast<double>(ticks - t0) / kTicksPerSecond;
  };
  std::vector<double> touched;
  std::vector<double> released;
  for (const Seen& s : r.log) {
    (s.event == GripEvent::Touched ? touched : released).push_back(at_s(s.at));
  }
  REQUIRE(touched.size() == 7);
  REQUIRE(released.size() == 7);
  for (std::size_t i = 0; i < 7; ++i) {
    CAPTURE(i);
    CAPTURE(touched[i]);
    CAPTURE(released[i]);
    // Touched within about 2 s of taking hold (8 pulses take 0.7 s; a start-up glitch may come first).
    CHECK(touched[i] >= holds[i].from + 0.7);
    CHECK(touched[i] <= holds[i].from + 2.5);
    // Released 1 s after the last fall of the hold.
    CHECK(released[i] >= holds[i].to + 0.99);
    CHECK(released[i] <= holds[i].to + 1.01);
  }
  // All seven holds lie within 600 s of the first: one celebration, at the first touch.
  CHECK(r.celebrations() == 1);
  CHECK(r.log.front().celebrate);
}
