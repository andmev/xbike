// AppCore runs the coast fit in steps (docs/firmware-architecture.md 5.3, "the coast check in
// steps"): no handled event does more than AppConfig::coast_evals_per_step cost evaluations, the
// steps follow each other on Tick{Deadline}s, and the journal and level trust end up exactly as
// with the whole fit in one Tick (coast_evals_per_step = 0, the behaviour before the steps).
#include <cmath>
#include <algorithm>
#include <cstdint>
#include <tuple>
#include <vector>

#include "scenario.h"
#include "third_party/doctest.h"

using namespace scn;

namespace {

AppConfig monolithic() {
  AppConfig c;
  c.coast_evals_per_step = 0;
  return c;
}

void start_ride(Sim& s) {
  s.pulse(s.now + 1 * kSec);
  s.pulse(s.now + 750 * kSec / 1000);
  s.connect(1);
}

// Pedal steadily, then let the crank coast out on `level`; the time stops at the last pulse.
void pedal_and_coast(Sim& s, int level, double rpm) {
  s.pedal(rpm, 20);
  const std::uint64_t t0 = s.last_pulse_ticks;
  for (double ts : coast_pulses(level, rpm, s.ppr)) {
    s.pulse(t0 + static_cast<std::uint64_t>(std::llround(ts * kSec)), false);
  }
}

// Advances in 1 ms steps until the core has captured the stop (a fit is in progress).
bool until_fitting(Sim& s, std::uint64_t limit = 10 * kSec) {
  const std::uint64_t end = s.now + limit;
  while (!s.core.coast().busy() && s.now < end) s.idle(kMs);
  return s.core.coast().busy();
}

// The same for either core: until the stop is found (stepped: the fit started; monolithic: the
// result is journaled).
bool until_found(Sim& s, std::uint64_t limit = 10 * kSec) {
  const std::size_t n = s.journal_count(JournalType::CoastEstimate);
  const std::uint64_t end = s.now + limit;
  while (!s.core.coast().busy() && s.journal_count(JournalType::CoastEstimate) == n && s.now < end) s.idle(kMs);
  return s.core.coast().busy() || s.journal_count(JournalType::CoastEstimate) != n;
}

struct Rec {
  std::uint8_t type, arg8;
  std::uint16_t arg16;
  bool operator==(const Rec& o) const { return type == o.type && arg8 == o.arg8 && arg16 == o.arg16; }
};

std::vector<Rec> journal(const Sim& s) {
  std::vector<Rec> v;
  for (std::size_t i = 0; i < s.core.journal().size(); ++i) {
    const JournalRecord& r = s.core.journal().at(i);
    v.push_back({r.type, r.arg8, r.arg16});
  }
  return v;
}

// A ride with several stops on different levels, at 1 and 4 pulses per revolution; once
// `resume` pedalling starts again right after each stop is found, while the fit is running.
void ride(Sim& s, std::uint8_t ppr, bool resume) {
  Boot b = product_boot(6);
  b.pulses_per_rev = ppr;
  s.boot(b);
  start_ride(s);
  const int levels[] = {6, 6, 11, 16, 3, 1, 8};
  const double rpms[] = {80, 95, 80, 90, 100, 70, 60};
  for (std::size_t i = 0; i < 7; ++i) {
    pedal_and_coast(s, levels[i], rpms[i]);
    if (resume) {
      REQUIRE(until_found(s));
      s.pedal(rpms[i], 3);
      pedal_and_coast(s, levels[i], rpms[i]);
    }
    s.idle(6 * kSec);
  }
}

}  // namespace

TEST_CASE("app_core coast steps: the same journal and trust as the whole fit in one Tick") {
  for (int p : {1, 4}) {
    const auto ppr = static_cast<std::uint8_t>(p);
    for (bool resume : {false, true}) {
      CAPTURE(ppr);
      CAPTURE(resume);
      Sim stepped;
      Sim mono(monolithic());
      ride(stepped, ppr, resume);
      ride(mono, ppr, resume);
      CHECK(stepped.journal_count(JournalType::CoastEstimate) >= 7);
      CHECK(journal(stepped) == journal(mono));
      CHECK(stepped.core.trust().state() == mono.core.trust().state());
      CHECK(stepped.core.trust().agreements() == mono.core.trust().agreements());
      CHECK(stepped.core.trust().disagreements() == mono.core.trust().disagreements());
      CHECK(stepped.core.trust().shadow_conflicts() == mono.core.trust().shadow_conflicts());
      CHECK(stepped.core.trust().agreements() >= 1);
      // The bound: no Tick did more than 8 evaluations (a few ms on the board); the monolithic
      // core did all 416 in one Tick per stop.
      CHECK(stepped.coast_max_evals == 8);
      CHECK(stepped.coast_max_ops <= CoastDetector::max_ops_per_poll(8));
      CHECK(mono.coast_max_evals == CoastDetector::kEvalsPerAnalysis);
      CHECK(stepped.coast_step_ticks == 52 * mono.coast_step_ticks);
      CHECK_MESSAGE(stepped.cadence_never_blocked(), stepped.diag());
      CHECK(stepped.csc_extra == 0);  // the step Ticks are deadline Ticks: no extra notification
    }
  }
}

TEST_CASE("app_core coast steps: the result comes about 0.4 s after the stop is found, by deadline Ticks") {
  Sim s;
  Boot b = product_boot(6);
  s.boot(b);
  start_ride(s);
  pedal_and_coast(s, 6, 90);
  REQUIRE(until_fitting(s));
  const std::uint64_t found = s.now - s.now % kMs;  // within the last ms
  const std::size_t estimates = s.journal_count(JournalType::CoastEstimate);
  const std::uint32_t wakes = s.deadline_ticks;
  CHECK(s.core.next_deadline() <= s.now + AppConfig{}.coast_step_gap_ticks);
  while (s.core.coast().busy()) s.idle(kMs);
  const std::uint64_t took = s.now - found;
  CHECK(s.journal_count(JournalType::CoastEstimate) == estimates + 1);
  // 51 more steps, 256 ticks apart: 13 056 ticks = 0.398 s (plus the 1 ms resolution here).
  CHECK(took >= 51 * 256);
  CHECK(took <= 51 * 256 + 2 * kMs);
  CHECK(s.deadline_ticks - wakes >= 50);  // the 1 Hz Tick in between may take one step
  CHECK(s.deadline_ticks - wakes <= 51);
  // Done: the core asks for no more step Ticks.
  CHECK((s.core.next_deadline() == kNoDeadline || s.core.next_deadline() > s.now + kSec / 2));
  CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
}

TEST_CASE("app_core coast steps: while IDLE the steps run on their own and then the device sleeps") {
  AppConfig cfg;
  cfg.activity.idle_timeout_ticks = 2 * kSec;  // IDLE before the coast's 4 s stop timeout
  Sim s(cfg);
  Sim mono([] {
    AppConfig c = monolithic();
    c.activity.idle_timeout_ticks = 2 * kSec;
    return c;
  }());
  for (Sim* x : {&s, &mono}) {
    x->boot(product_boot(6));
    start_ride(*x);
    pedal_and_coast(*x, 6, 90);
    x->idle(5 * kSec);
    REQUIRE(x->core.state() == DeviceState::Idle);
    // A deadline Tick finds the stop (in IDLE nothing else polls the coast).
    x->send(Tick{TickKind::Deadline});
  }
  CHECK(s.core.coast().busy());
  const std::uint32_t wakes = s.deadline_ticks;
  const std::uint32_t mono_wakes = mono.deadline_ticks;
  s.idle(60 * kSec);
  mono.idle(60 * kSec);
  CHECK_FALSE(s.core.coast().busy());
  CHECK(journal(s) == journal(mono));
  CHECK(s.deadline_ticks - wakes == (mono.deadline_ticks - mono_wakes) + 51);
  const std::uint32_t after = s.deadline_ticks;
  s.idle(30 * kMin);
  CHECK(s.deadline_ticks == after);  // nothing more wakes it (the hourly battery sample is later)
}

TEST_CASE("app_core coast steps: a level change while the fit runs drops it (P11)") {
  for (ButtonId button : {ButtonId::Up, ButtonId::Down}) {
    CAPTURE(static_cast<int>(button));
    Sim s;
    s.boot(product_boot(6));
    start_ride(s);
    pedal_and_coast(s, 6, 90);
    REQUIRE(until_fitting(s));
    const std::size_t estimates = s.journal_count(JournalType::CoastEstimate);
    const std::uint32_t agreements = s.core.trust().agreements();
    // The LEVEL? prompt of the ride start is long over: one press is a level step.
    s.at(s.now + 20 * kMs, ButtonEdge{button, true});
    s.at(s.now + 100 * kMs, ButtonEdge{button, false});
    // The press is decided after the 150 ms chord window; the fit needs 0.4 s.
    const std::uint64_t until = s.now + 250 * kMs;
    while (s.core.coast().busy() && s.now < until) s.idle(1);
    CHECK_FALSE(s.core.coast().busy());
    // The step Tick armed before the drop is replaced by the next deadline (or cancelled).
    const std::uint64_t nd = s.core.next_deadline();
    const bool none = nd == kNoDeadline || nd - s.now >= kSec;  // ACTIVE: the 1 Hz Tick serves it
    CHECK(s.timer_at == (none ? kNever : nd));
    const std::uint32_t wakes = s.deadline_ticks;
    if (none) {
      s.idle(kSec / 2);
      CHECK(s.deadline_ticks == wakes);
    }
    s.idle(250 * kMs);
    CHECK(s.core.trust().level() != 6);
    s.idle(5 * kSec);
    CHECK(s.journal_count(JournalType::CoastEstimate) == estimates);  // no result for that coast
    CHECK(s.core.trust().agreements() == agreements);
    CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
  }
}

TEST_CASE("app_core coast steps: System OFF while the fit runs ends it; nothing runs any more") {
  Sim s;
  s.boot(product_boot(6));
  start_ride(s);
  pedal_and_coast(s, 6, 90);
  REQUIRE(until_fitting(s));
  const std::size_t estimates = s.journal_count(JournalType::CoastEstimate);
  for (int i = 0; i < 5 && !s.off; ++i) s.battery(3280);
  REQUIRE(s.off);
  CHECK(s.core.state() == DeviceState::LowBattery);
  CHECK(s.journal_count(JournalType::CoastEstimate) == estimates);
  // The adapter is off: any Tick that still came would be ignored by the core.
  CommandQueue q;
  s.core.handle(Event::of(s.now + kSec, Tick{TickKind::Deadline}), q);
  CHECK(q.size() == 0);
}

TEST_CASE("app_core coast steps: a dropped fit leaves no step Tick behind") {
  // A level from Home (optional track) drops the fit within its own event, which has no deadline of
  // its own: the step Tick armed by the previous step is cancelled, not left to fire for nothing.
  for (bool active : {true, false}) {
    CAPTURE(active);
    AppConfig cfg;
    if (!active) cfg.activity.idle_timeout_ticks = 2 * kSec;
    Sim s(cfg);
    Boot b = default_boot();  // Matter on: Home levels are accepted
    b.restored_level = 6;
    s.boot(b);
    start_ride(s);
    pedal_and_coast(s, 6, 90);
    if (active) {
      REQUIRE(until_fitting(s));
    } else {
      s.idle(5 * kSec);
      REQUIRE(s.core.state() == DeviceState::Idle);
      s.send(Tick{TickKind::Deadline});
      REQUIRE(s.core.coast().busy());
    }
    s.idle(3 * kMs);  // between two steps
    REQUIRE(s.core.coast().busy());
    REQUIRE(s.timer_at != kNever);
    REQUIRE(s.timer_at <= s.now + AppConfig{}.coast_step_gap_ticks);
    s.home(900);  // level 9 from Home: a rider decision
    CHECK_FALSE(s.core.coast().busy());
    const std::uint64_t nd = s.core.next_deadline();
    const bool none = nd == kNoDeadline || (active && nd - s.now >= kSec);
    CHECK(s.timer_at == (none ? kNever : nd));
    const std::uint32_t wakes = s.deadline_ticks;
    s.idle(kSec / 4);
    if (none || nd > s.now) CHECK(s.deadline_ticks == wakes);
  }
}

TEST_CASE("app_core coast steps: a step Tick cancel that did not fit the queue goes out with the next event") {
  Sim s;
  Boot b = default_boot();  // Matter on: Home levels are accepted
  b.restored_level = 6;
  s.boot(b);
  start_ride(s);
  pedal_and_coast(s, 6, 90);
  REQUIRE(until_fitting(s));
  s.idle(3 * kMs);  // between two steps
  REQUIRE(s.core.coast().busy());
  const std::uint64_t armed = s.timer_at;
  REQUIRE(armed != kNever);
  // The Home level drops the fit, but its commands meet a full queue: nothing goes out, the step Tick stays armed.
  CommandQueue full(0);
  s.core.handle(Event::of(s.now, HomeSetpointWritten{900, LevelSource::Home}), full);
  CHECK_FALSE(s.core.coast().busy());
  CHECK(full.size() == 0);
  const std::uint64_t nd = s.core.next_deadline();
  REQUIRE((nd == kNoDeadline || nd - s.now >= kSec));  // ACTIVE: nothing the 1 Hz Tick does not serve
  // The next event, before the stale step Tick: the cancel is sent now.
  const std::size_t m = s.mark();
  s.send(ThreadState{ThreadLink::Attached});
  bool cancelled = false;
  for (std::size_t i = m; i < s.log.size(); ++i) {
    if (s.log[i].c.type == CommandType::ArmTimer) cancelled = s.log[i].c.arm_timer.delay_ticks == kNoDeadline;
  }
  CHECK(cancelled);
  CHECK(s.timer_at == kNever);
  CHECK(s.now < armed);
}

TEST_CASE("app_core coast steps: confirming a trusted level while the fit runs lets it finish and count") {
  // The LEVEL? prompt of a ride start is still up (15 s) when a short ride's stop is found; a press
  // then confirms the level already trusted (ASSUMED): level and trust do not change, so the coast
  // that ended before the press still counts, exactly as with the whole fit in one Tick.
  struct Out {
    bool fitting;
    std::vector<Rec> journal;
    std::uint32_t agreements, disagreements;
    TrustState state;
  };
  auto run = [](const AppConfig& cfg) {
    Sim s(cfg);
    Boot b = product_boot(6);
    b.pulses_per_rev = 4;
    s.boot(b);
    start_ride(s);
    s.pedal(80, 4);
    const std::uint64_t t0 = s.last_pulse_ticks;
    for (double ts : coast_pulses(6, 80, s.ppr)) {
      s.pulse(t0 + static_cast<std::uint64_t>(std::llround(ts * kSec)), false);
    }
    REQUIRE(until_found(s));
    const bool fitting = s.core.coast().busy();
    s.at(s.now + 20 * kMs, ButtonEdge{ButtonId::Up, true});
    s.at(s.now + 100 * kMs, ButtonEdge{ButtonId::Up, false});
    s.idle(5 * kSec);
    CHECK(s.core.trust().level() == 6);  // a confirmation, not a step
    CHECK(s.journal_count(JournalType::LevelSet) == 1);
    // A second stop: two agreeing coasts in a row verify the level.
    pedal_and_coast(s, 6, 80);
    s.idle(6 * kSec);
    CHECK_MESSAGE(s.cadence_never_blocked(), s.diag());
    return Out{fitting, journal(s), s.core.trust().agreements(), s.core.trust().disagreements(),
               s.core.trust().state()};
  };
  const Out stepped = run(AppConfig{});
  const Out mono = run(monolithic());
  CHECK(stepped.fitting);  // the press came while the fit was running
  // The same records; only the order of the confirmation's LevelSet and the coast's result differs
  // (the press came before the result instead of after it): the timing, nothing else.
  auto sorted = [](std::vector<Rec> v) {
    std::sort(v.begin(), v.end(), [](const Rec& a, const Rec& b) {
      return std::tie(a.type, a.arg8, a.arg16) < std::tie(b.type, b.arg8, b.arg16);
    });
    return v;
  };
  CHECK(stepped.journal != mono.journal);
  CHECK(sorted(stepped.journal) == sorted(mono.journal));
  CHECK(stepped.agreements == mono.agreements);
  CHECK(stepped.agreements == 2);
  CHECK(stepped.disagreements == mono.disagreements);
  CHECK(stepped.state == mono.state);
  CHECK(stepped.state == TrustState::VERIFIED);
}
