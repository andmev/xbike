#include <cstdint>
#include <vector>

#include "third_party/doctest.h"
#include "xbike/button.h"

using namespace xbike;

namespace {
constexpr std::uint64_t sec(std::uint64_t v) { return v * kTicksPerSecond; }
constexpr std::uint64_t ms(std::uint64_t v) { return v * kTicksPerSecond / 1000; }
constexpr std::uint64_t kBase = 1000;

const ButtonConfig kCfg{};
const std::uint64_t kDebounce = kCfg.debounce_ticks;
const std::uint64_t kWindow = kCfg.chord_window_ticks;
const std::uint64_t kRepeatDelay = kCfg.repeat_delay_ticks;
const std::uint64_t kPeriod = kCfg.repeat_period_ticks;

constexpr ButtonId kUp = ButtonId::Up;
constexpr ButtonId kDown = ButtonId::Down;

// Drives Buttons the way the app does: edges as they come, and a poll at every deadline.
struct Rig {
  Rig() = default;
  explicit Rig(const ButtonConfig& cfg) : b(cfg) {}

  Buttons b;
  std::uint64_t now = 0;
  std::vector<ButtonEvent> log;

  void take(const ButtonEvents& events) {
    CHECK(events.count <= ButtonEvents::kCapacity);
    for (const ButtonEvent& e : events) log.push_back(e);
  }
  // Polls at every deadline up to and including `t`, then sets the clock to `t`.
  void run_until(std::uint64_t t) {
    for (;;) {
      const std::uint64_t d = b.ticks_until_deadline(now);
      if (d == kNoDeadline || now + d > t) break;
      now += d;
      take(b.poll(now));
    }
    now = t;
    take(b.poll(now));
  }
  void edge(ButtonId id, bool pressed, std::uint64_t t) {
    run_until(t);
    take(b.on_edge(id, pressed, t));
  }
  std::size_t count(ButtonEventKind kind) const {
    std::size_t n = 0;
    for (const ButtonEvent& e : log) n += e.kind == kind ? 1 : 0;
    return n;
  }
};

bool is(const ButtonEvent& e, ButtonEventKind kind, ButtonId id, std::uint64_t at) {
  return e.kind == kind && e.id == id && e.at == at;
}
bool is(const ButtonEvent& e, ButtonEventKind kind, std::uint64_t at) {
  return e.kind == kind && e.at == at;
}
}  // namespace

TEST_CASE("button: nothing pending at start, a poll emits nothing") {
  Buttons b;
  CHECK(b.ticks_until_deadline(kBase) == kNoDeadline);
  CHECK(b.poll(kBase).empty());
}

TEST_CASE("button: a quick tap is reported when its release is debounced") {
  Rig r;
  r.edge(kUp, true, kBase);
  r.edge(kUp, false, kBase + ms(80));
  r.run_until(kBase + sec(2));
  REQUIRE(r.log.size() == 1);
  CHECK(is(r.log[0], ButtonEventKind::Press, kUp, kBase + ms(80) + kDebounce));
}

TEST_CASE("button: a held press is reported at debounce + chord window, not one tick earlier (U19)") {
  Rig r;
  r.edge(kDown, true, kBase);
  const std::uint64_t due = kBase + kDebounce + kWindow;
  r.run_until(due - 1);
  CHECK(r.log.empty());
  r.run_until(due);
  REQUIRE(r.log.size() == 1);
  CHECK(is(r.log[0], ButtonEventKind::Press, kDown, due));
}

TEST_CASE("button: a press shorter than the debounce is noise") {
  Rig r;
  r.edge(kUp, true, kBase);
  r.edge(kUp, false, kBase + kDebounce - 1);
  r.run_until(kBase + sec(5));
  CHECK(r.log.empty());
}

TEST_CASE("button: U1 bounce bursts of 0.1-5 ms on press and release give exactly one press") {
  Rig r;
  std::uint64_t t = kBase;
  // Press: closes, then 6 bounces with gaps from 0.1 ms to 5 ms, ending closed.
  const std::uint64_t gaps[] = {4, 33, 98, 164, 3, 131};  // ticks: 0.1 .. 5 ms
  bool level = true;
  r.edge(kUp, level, t);
  for (std::uint64_t g : gaps) {
    t += g;
    level = !level;
    r.edge(kUp, level, t);
  }
  t += 1;
  if (!level) r.edge(kUp, true, t);  // settle closed
  r.edge(kUp, false, t + ms(300));
  t += ms(300);
  level = false;
  for (std::uint64_t g : gaps) {
    t += g;
    level = !level;
    r.edge(kUp, level, t);
  }
  if (level) r.edge(kUp, false, t + 1);
  r.run_until(t + sec(5));
  CHECK(r.count(ButtonEventKind::Press) == 1);
  CHECK(r.count(ButtonEventKind::Repeat) == 0);
  CHECK(r.log.size() == 1);
}

TEST_CASE("button: U5 one button held repeats at 0.6 s, then every 250 ms, and stops at release") {
  Rig r;
  r.edge(kUp, true, kBase);
  const std::uint64_t pressed = kBase + kDebounce;
  r.run_until(pressed + kRepeatDelay - 1);
  CHECK(r.log.size() == 1);  // the press itself
  r.run_until(pressed + kRepeatDelay);
  REQUIRE(r.log.size() == 2);
  CHECK(is(r.log[1], ButtonEventKind::Repeat, kUp, pressed + kRepeatDelay));
  r.run_until(pressed + kRepeatDelay + kPeriod - 1);
  CHECK(r.log.size() == 2);
  r.run_until(pressed + kRepeatDelay + kPeriod);
  REQUIRE(r.log.size() == 3);
  CHECK(is(r.log[2], ButtonEventKind::Repeat, kUp, pressed + kRepeatDelay + kPeriod));
  r.run_until(pressed + kRepeatDelay + 4 * kPeriod);
  CHECK(r.count(ButtonEventKind::Repeat) == 5);
  r.edge(kUp, false, pressed + kRepeatDelay + 4 * kPeriod + 1);
  r.run_until(pressed + sec(10));
  CHECK(r.count(ButtonEventKind::Repeat) == 5);
  CHECK(r.b.ticks_until_deadline(r.now) == kNoDeadline);
}

TEST_CASE("button: U2 a release glitch shorter than the debounce does not end a hold") {
  Rig r;
  r.edge(kUp, true, kBase);
  const std::uint64_t pressed = kBase + kDebounce;
  r.edge(kUp, false, pressed + ms(300));
  r.edge(kUp, true, pressed + ms(300) + kDebounce - 1);
  r.run_until(pressed + kRepeatDelay);
  REQUIRE(r.log.size() == 2);
  CHECK(r.log[0].kind == ButtonEventKind::Press);
  CHECK(is(r.log[1], ButtonEventKind::Repeat, kUp, pressed + kRepeatDelay));
}

TEST_CASE("button: a release of exactly the debounce time does end the hold") {
  Rig r;
  r.edge(kUp, true, kBase);
  r.edge(kUp, false, kBase + ms(300));
  r.edge(kUp, true, kBase + ms(300) + kDebounce);
  r.run_until(kBase + sec(1));
  CHECK(r.count(ButtonEventKind::Press) == 2);
}

TEST_CASE("button: U14 a stuck button stops repeating after the maximum hold; the other still works") {
  Rig r;
  r.edge(kUp, true, kBase);
  const std::uint64_t pressed = kBase + kDebounce;
  r.run_until(pressed + sec(3600));  // an hour
  // Repeats at 0.6 s + k * 0.25 s strictly before 60 s.
  const std::uint64_t repeats = (kCfg.max_hold_ticks - kRepeatDelay + kPeriod - 1) / kPeriod;
  CHECK(r.count(ButtonEventKind::Repeat) == repeats);
  REQUIRE(!r.log.empty());
  CHECK(r.log.back().at < pressed + kCfg.max_hold_ticks);
  CHECK(r.b.ticks_until_deadline(r.now) == kNoDeadline);
  // The other button: a normal press, no chord with a stuck button.
  const std::size_t before = r.log.size();
  r.edge(kDown, true, r.now + 1);
  r.edge(kDown, false, r.now + ms(100));
  r.run_until(r.now + sec(1));
  REQUIRE(r.log.size() == before + 1);
  CHECK(r.log.back().kind == ButtonEventKind::Press);
  CHECK(r.log.back().id == kDown);
  // Released and pressed again: the stuck button works again.
  r.edge(kUp, false, r.now + 1);
  r.edge(kUp, true, r.now + ms(100));
  r.edge(kUp, false, r.now + ms(100));
  r.run_until(r.now + sec(1));
  REQUIRE(r.log.size() == before + 2);
  CHECK(r.log.back().kind == ButtonEventKind::Press);
  CHECK(r.log.back().id == kUp);
}

TEST_CASE("button: U9 both down within the chord window: no single step, 2 s and 10 s at their exact ticks") {
  Rig r;
  r.edge(kUp, true, kBase);
  r.edge(kDown, true, kBase + ms(100));
  const std::uint64_t both = kBase + ms(100) + kDebounce;
  r.run_until(both + sec(2) - 1);
  CHECK(r.log.empty());
  r.run_until(both + sec(2));
  REQUIRE(r.log.size() == 1);
  CHECK(is(r.log[0], ButtonEventKind::BothHeld2s, both + sec(2)));
  r.run_until(both + sec(10) - 1);
  CHECK(r.log.size() == 1);
  r.run_until(both + sec(10));
  REQUIRE(r.log.size() == 2);
  CHECK(is(r.log[1], ButtonEventKind::BothHeld10s, both + sec(10)));
  r.run_until(both + sec(100));
  CHECK(r.log.size() == 2);
  // The first release ends the chord; the other button stays silent until released.
  r.edge(kDown, false, r.now);
  r.run_until(r.now + sec(5));
  REQUIRE(r.log.size() == 3);
  CHECK(r.log[2].kind == ButtonEventKind::BothReleased);
  r.edge(kUp, false, r.now);
  r.run_until(r.now + sec(5));
  CHECK(r.log.size() == 3);
  CHECK(r.b.ticks_until_deadline(r.now) == kNoDeadline);
}

TEST_CASE("button: U11 both released between 2 s and 10 s: info only, no bootloader, no steps") {
  Rig r;
  r.edge(kDown, true, kBase);
  r.edge(kUp, true, kBase + ms(10));
  r.edge(kUp, false, kBase + sec(5));
  r.edge(kDown, false, kBase + sec(5) + ms(30));
  r.run_until(kBase + sec(20));
  REQUIRE(r.log.size() == 2);
  CHECK(r.log[0].kind == ButtonEventKind::BothHeld2s);
  CHECK(is(r.log[1], ButtonEventKind::BothReleased, kBase + sec(5) + kDebounce));
}

TEST_CASE("button: chord window boundary: exactly 150 ms is a chord, one tick more is not") {
  {
    Rig r;
    r.edge(kUp, true, kBase);
    r.edge(kDown, true, kBase + kWindow);
    r.run_until(kBase + sec(1));
    CHECK(r.log.empty());
  }
  {
    Rig r;
    r.edge(kUp, true, kBase);
    r.edge(kDown, true, kBase + kWindow + 1);
    r.run_until(kBase + sec(1));
    REQUIRE(r.log.size() == 1);
    CHECK(is(r.log[0], ButtonEventKind::Press, kUp, kBase + kDebounce + kWindow));
  }
}

TEST_CASE("button: U10 the second button after the window: the first press stands, then chord rules") {
  Rig r;
  r.edge(kUp, true, kBase);
  r.edge(kDown, true, kBase + sec(1));  // Up has already repeated once
  const std::uint64_t both = kBase + sec(1) + kDebounce;
  r.run_until(both + sec(3));
  REQUIRE(r.log.size() == 4);
  CHECK(r.log[0].kind == ButtonEventKind::Press);
  CHECK(r.log[1].kind == ButtonEventKind::Repeat);
  CHECK(r.log[2].kind == ButtonEventKind::Repeat);
  CHECK(is(r.log[3], ButtonEventKind::BothHeld2s, both + sec(2)));
  CHECK(r.count(ButtonEventKind::Press) == 1);
}

TEST_CASE("button: a tap released before the other goes down is its own press") {
  Rig r;
  r.edge(kUp, true, kBase);
  r.edge(kUp, false, kBase + ms(50));
  r.edge(kDown, true, kBase + ms(100));
  r.edge(kDown, false, kBase + ms(200));
  r.run_until(kBase + sec(2));
  REQUIRE(r.log.size() == 2);
  CHECK(r.log[0].id == kUp);
  CHECK(r.log[1].id == kDown);
}

TEST_CASE("button: after a chord, the button left held is silent; the released one presses normally") {
  Rig r;
  r.edge(kUp, true, kBase);
  r.edge(kDown, true, kBase + ms(20));
  r.edge(kDown, false, kBase + ms(500));  // chord ended before 2 s
  r.run_until(kBase + sec(3));
  REQUIRE(r.log.size() == 1);
  CHECK(r.log[0].kind == ButtonEventKind::BothReleased);
  r.edge(kDown, true, r.now);
  r.edge(kDown, false, r.now + ms(100));
  r.run_until(r.now + sec(3));
  REQUIRE(r.log.size() == 2);
  CHECK(r.log[1].kind == ButtonEventKind::Press);
  CHECK(r.log[1].id == kDown);
  CHECK(r.count(ButtonEventKind::Repeat) == 0);  // Up, still held, never repeated
}

TEST_CASE("button: U15 a button held at boot gives no press until released and pressed again") {
  Rig r;
  // Nothing announced the held button; polls see nothing.
  r.run_until(kBase + sec(5));
  r.edge(kUp, false, kBase + sec(5));  // its first edge is a release
  r.run_until(kBase + sec(10));
  CHECK(r.log.empty());
  r.edge(kUp, true, kBase + sec(10));
  r.edge(kUp, false, kBase + sec(10) + ms(100));
  r.run_until(kBase + sec(12));
  CHECK(r.log.size() == 1);
}

TEST_CASE("button: U16 both held at boot: no gesture") {
  Rig r;
  r.run_until(kBase + sec(20));
  r.edge(kUp, false, kBase + sec(20));
  r.edge(kDown, false, kBase + sec(20) + ms(5));
  r.run_until(kBase + sec(40));
  CHECK(r.log.empty());
}

TEST_CASE("button: a repeated edge with the same level is ignored") {
  Rig r;
  r.edge(kUp, true, kBase);
  r.edge(kUp, true, kBase + ms(10));  // does not restart the debounce
  r.run_until(kBase + kDebounce + kWindow);
  REQUIRE(r.log.size() == 1);
  CHECK(r.log[0].at == kBase + kDebounce + kWindow);
}

TEST_CASE("button: equal and backward timestamps never crash and never emit") {
  Buttons b;
  CHECK(b.on_edge(kUp, true, kBase + sec(1)).empty());
  CHECK(b.poll(kBase + sec(1)).empty());
  CHECK(b.poll(kBase).empty());                         // backwards
  CHECK(b.on_edge(kUp, false, kBase).empty());          // backward edge: taken at the newest time
  CHECK(b.on_edge(kUp, true, kBase + sec(1)).empty());  // equal
  CHECK(b.poll(0).empty());
  // The backward release and equal press cancelled each other at the newest time: the press from
  // kBase + 1 s stands, as the line never left "pressed" for long.
  ButtonEvents e = b.poll(kBase + sec(1) + kDebounce + kWindow);
  REQUIRE(e.count == 1);
  CHECK(e.items[0].kind == ButtonEventKind::Press);
  CHECK(b.poll(kBase + sec(1) + kDebounce + kWindow).empty());  // the same tick again
}

TEST_CASE("button: U20 an edge and a poll at the same tick give the same result in either order") {
  for (int order = 0; order < 2; ++order) {
    Buttons b;
    b.on_edge(kUp, true, kBase);
    const std::uint64_t t = kBase + kDebounce;  // the press is confirmed at this tick
    ButtonEvents first;
    ButtonEvents second;
    if (order == 0) {
      first = b.poll(t);
      second = b.on_edge(kUp, false, t);
    } else {
      first = b.on_edge(kUp, false, t);
      second = b.poll(t);
    }
    CHECK(first.empty());
    CHECK(second.empty());
    // The release at the confirmation tick: a tap, reported at its own debounce.
    ButtonEvents e = b.poll(t + kDebounce);
    REQUIRE(e.count == 1);
    CHECK(is(e.items[0], ButtonEventKind::Press, kUp, t + kDebounce));
  }
}

TEST_CASE("button: a late poll gives the press and one repeat, then repeats resume a period later") {
  Buttons b;
  b.on_edge(kUp, true, kBase);
  const std::uint64_t late = kBase + sec(5);
  ButtonEvents e = b.poll(late);
  REQUIRE(e.count == 2);
  CHECK(is(e.items[0], ButtonEventKind::Press, kUp, kBase + kDebounce + kWindow));
  CHECK(is(e.items[1], ButtonEventKind::Repeat, kUp, kBase + kDebounce + kRepeatDelay));
  CHECK(b.ticks_until_deadline(late) == kPeriod);
}

TEST_CASE("button: a late edge first settles the earlier press, then starts its own debounce") {
  Buttons b;
  b.on_edge(kDown, true, kBase);
  ButtonEvents e = b.on_edge(kDown, false, kBase + ms(100));  // no poll in between
  CHECK(e.empty());  // the press is pending (window), the release not yet debounced
  e = b.poll(kBase + ms(100) + kDebounce);
  REQUIRE(e.count == 1);
  CHECK(is(e.items[0], ButtonEventKind::Press, kDown, kBase + ms(100) + kDebounce));
}

TEST_CASE("button: one call can carry a press and both chord events in time order") {
  Buttons b;
  b.on_edge(kUp, true, kBase);
  // Down's edge comes before Up's press is reported, but is debounced after it: U10, not a chord.
  CHECK(b.on_edge(kDown, true, kBase + ms(160)).empty());
  ButtonEvents e = b.poll(kBase + sec(30));
  REQUIRE(e.count == 3);
  CHECK(e.items[0].kind == ButtonEventKind::Press);
  CHECK(is(e.items[1], ButtonEventKind::BothHeld2s, kBase + ms(160) + kDebounce + sec(2)));
  CHECK(is(e.items[2], ButtonEventKind::BothHeld10s, kBase + ms(160) + kDebounce + sec(10)));
}

TEST_CASE("button: deadlines follow the pending work") {
  Buttons b;
  b.on_edge(kUp, true, kBase);
  CHECK(b.ticks_until_deadline(kBase) == kDebounce);
  CHECK(b.ticks_until_deadline(kBase + sec(9)) == 0);  // overdue
  b.poll(kBase + kDebounce);
  CHECK(b.ticks_until_deadline(kBase + kDebounce) == kWindow);
}

TEST_CASE("button: 64-bit time near 2^40 works the same") {
  Rig r;
  const std::uint64_t t0 = (1ULL << 40) + 12345;
  r.now = t0 - 1;
  r.edge(kUp, true, t0);
  r.run_until(t0 + kDebounce + kRepeatDelay);
  REQUIRE(r.log.size() == 2);
  CHECK(r.log[0].at == t0 + kDebounce + kWindow);
  CHECK(r.log[1].at == t0 + kDebounce + kRepeatDelay);
}

TEST_CASE("button: an hour of random edges keeps every invariant") {
  Rig r;
  std::uint32_t seed = 12345;
  auto next = [&seed]() {
    seed = seed * 1103515245u + 12345u;
    return (seed >> 16) & 0x7fff;
  };
  std::uint64_t t = kBase;
  bool level[2] = {false, false};
  while (t < kBase + sec(3600)) {
    t += static_cast<std::uint64_t>(next()) * 4;  // up to about 4 s
    const std::size_t i = next() & 1u;
    level[i] = !level[i];
    r.edge(i == 0 ? kUp : kDown, level[i], t);
  }
  r.edge(kUp, false, t + 1);
  r.edge(kDown, false, t + 2);
  r.run_until(t + sec(120));
  std::uint64_t last = 0;
  for (const ButtonEvent& e : r.log) {
    CHECK(e.at >= last);
    last = e.at;
  }
  CHECK(r.count(ButtonEventKind::Press) > 0);
  CHECK(r.count(ButtonEventKind::BothHeld10s) <= r.count(ButtonEventKind::BothHeld2s));
  CHECK(r.count(ButtonEventKind::BothHeld2s) <= r.count(ButtonEventKind::BothReleased));
  CHECK(r.b.ticks_until_deadline(r.now) == kNoDeadline);
  CHECK(r.b.dropped_events() == 0);
}

TEST_CASE("button: a poll at the end of time returns (nothing pending is never due)") {
  Buttons b;
  CHECK(b.poll(UINT64_MAX).empty());
  CHECK(b.ticks_until_deadline(UINT64_MAX) == kNoDeadline);
}

TEST_CASE("button: U15 start_held: a button held at boot is silent until released, then works") {
  Rig r;
  r.b.start_held(kUp);
  r.edge(kUp, true, kBase);  // an adapter that also reports the boot level as an edge
  r.run_until(kBase + sec(3600));
  CHECK(r.log.empty());
  r.edge(kUp, false, r.now + 1);
  r.run_until(r.now + sec(1));
  CHECK(r.log.empty());
  r.edge(kUp, true, r.now);
  r.edge(kUp, false, r.now + ms(100));
  r.run_until(r.now + sec(1));
  REQUIRE(r.log.size() == 1);
  CHECK(r.log[0].kind == ButtonEventKind::Press);
  CHECK(r.log[0].id == kUp);
}

TEST_CASE("button: U16 start_held on both: no gesture, never BothHeld10s, nothing on release") {
  Rig r;
  r.b.start_held(kUp);
  r.b.start_held(kDown);
  r.edge(kUp, true, kBase);
  r.edge(kDown, true, kBase);
  r.run_until(kBase + sec(60));
  r.edge(kUp, false, kBase + sec(60));
  r.run_until(kBase + sec(70));
  r.edge(kDown, false, kBase + sec(70));
  r.run_until(kBase + sec(80));
  CHECK(r.log.empty());
}

TEST_CASE("button: a button held at boot does not form a chord with the other") {
  Rig r;
  r.b.start_held(kUp);
  r.edge(kUp, true, kBase);
  r.edge(kDown, true, kBase + sec(1));
  r.edge(kDown, false, kBase + sec(1) + ms(100));
  r.run_until(kBase + sec(5));
  REQUIRE(r.log.size() == 1);
  CHECK(r.log[0].kind == ButtonEventKind::Press);
  CHECK(r.log[0].id == kDown);
}

TEST_CASE("button: U14 the max hold is exact: a repeat due on the limit is not emitted") {
  ButtonConfig cfg;
  cfg.repeat_delay_ticks = 8192;
  cfg.repeat_period_ticks = 8192;
  cfg.max_hold_ticks = 10 * 8192;  // the repeat grid lands on the limit
  Rig r(cfg);
  r.edge(kUp, true, kBase);
  const std::uint64_t pressed = kBase + kDebounce;
  r.run_until(pressed + cfg.max_hold_ticks + sec(1));
  CHECK(r.count(ButtonEventKind::Repeat) == 9);
  REQUIRE(!r.log.empty());
  CHECK(r.log.back().at == pressed + 9 * 8192);
}

TEST_CASE("button: a backward edge is applied at the newest time seen") {
  Buttons b;
  const std::uint64_t t = kBase + sec(10);
  b.on_edge(kUp, true, t);
  CHECK(b.poll(t + ms(100)).empty());                // pressed, inside the chord window
  CHECK(b.on_edge(kUp, false, t - sec(5)).empty());  // a stale timestamp: taken as t + 100 ms
  CHECK(b.poll(t + ms(100) + kDebounce - 1).empty());
  ButtonEvents e = b.poll(t + ms(100) + kDebounce);
  REQUIRE(e.count == 1);
  CHECK(is(e.items[0], ButtonEventKind::Press, kUp, t + ms(100) + kDebounce));
}

TEST_CASE("button: near 2^64 deadlines saturate instead of wrapping to an early tick") {
  Buttons b;
  const std::uint64_t end = UINT64_MAX;
  b.on_edge(kUp, true, end - 5000);
  CHECK(b.poll(end - 4000).empty());  // confirmed; its chord window would end past the end of time
  CHECK(b.poll(end).empty());         // and this returns
  CHECK(b.ticks_until_deadline(end) == kNoDeadline);
}

TEST_CASE("button: a zero configuration cannot hang (periods are at least one tick)") {
  ButtonConfig zero;
  zero.debounce_ticks = 0;
  zero.chord_window_ticks = 0;
  zero.repeat_delay_ticks = 0;
  zero.repeat_period_ticks = 0;
  zero.both_info_ticks = 0;
  zero.both_bootloader_ticks = 0;
  zero.max_hold_ticks = sec(1);
  Rig r(zero);
  r.edge(kUp, true, kBase);
  r.run_until(kBase + 100);
  CHECK(r.count(ButtonEventKind::Press) == 1);
  CHECK(r.count(ButtonEventKind::Repeat) == 101);  // one per tick, from the press tick on
  r.edge(kDown, true, kBase + 200);
  r.run_until(kBase + sec(2));
  CHECK(r.count(ButtonEventKind::BothHeld10s) == 1);
  CHECK(r.b.dropped_events() == 0);
}

// Mutation campaign (U5): a poll that is late by less than a period keeps the repeat phase; one that is
// late by exactly a period gives one repeat, not two (no catch-up), and the next comes a period on.
TEST_CASE("button: U5 repeat timing after a slightly late and an exactly-one-period-late poll") {
  const std::uint64_t pressed = kBase + kDebounce;  // the debounced press time
  {
    Buttons b;
    b.on_edge(kUp, true, kBase);
    REQUIRE(b.poll(pressed + kWindow).count == 1);  // Press
    const std::uint64_t first = pressed + kRepeatDelay;
    ButtonEvents e = b.poll(first + ms(100));  // 100 ms late
    REQUIRE(e.count == 1);
    CHECK(e.items[0].kind == ButtonEventKind::Repeat);
    CHECK(e.items[0].at == first);
    CHECK(b.ticks_until_deadline(first + ms(100)) == kPeriod - ms(100));  // phase kept
  }
  {
    Buttons b;
    b.on_edge(kUp, true, kBase);
    REQUIRE(b.poll(pressed + kWindow).count == 1);
    const std::uint64_t first = pressed + kRepeatDelay;
    ButtonEvents e = b.poll(first + kPeriod);  // exactly one period late
    REQUIRE(e.count == 1);
    CHECK(e.items[0].at == first);
    CHECK(b.ticks_until_deadline(first + kPeriod) == kPeriod);
  }
}
