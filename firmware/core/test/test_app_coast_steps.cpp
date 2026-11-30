// AppCore runs the coast fit in steps (docs/firmware-architecture.md 5.3, "the coast check in
// steps"): no handled event does more than AppConfig::coast_evals_per_step cost evaluations, the
// steps follow each other on Tick{Deadline}s, and the journal and level trust end up exactly as
// with the whole fit in one Tick (coast_evals_per_step = 0, the behaviour before the steps).
#include <cmath>
#include <cstdint>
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
    s.idle(250 * kMs);  // the press is decided after the 150 ms chord window; the fit needs 0.4 s
    CHECK_FALSE(s.core.coast().busy());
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
