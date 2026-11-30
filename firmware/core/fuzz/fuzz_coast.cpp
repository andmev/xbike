// (iii) Coast-down detector with arbitrary pulse streams and configurations. Invariants: no crash or
// UB; every result is self-consistent: kEstimate has reason kOk, 1 <= level_lo <= level <= level_hi
// <= 16 and at least min_intervals intervals; kHeavyOnly has reason kOk and only heavy levels; kNone
// has a reason other than kOk; quality and start rpm are finite and not negative (P9: never NaN).
// The fit runs in steps of an input-chosen size (0 = in one go): every result is bit-identical to
// the monolithic detector it replaced (test/coast_reference.h) fed the same stream, and no step
// does more work than CoastDetector::max_ops_per_poll() allows.
#include <cmath>
#include <cstring>

#include "coast_reference.h"
#include "fuzz_input.h"
#include "xbike/coast.h"
#include "xbike/ticks.h"

using namespace xbike;

namespace {
void check(const CoastResult& r, const CoastConfig& cfg) {
  FUZZ_CHECK(std::isfinite(r.quality) && r.quality >= 0.0F);
  FUZZ_CHECK(std::isfinite(r.start_rpm) && r.start_rpm >= 0.0F);
  switch (r.kind) {
    case CoastKind::kEstimate:
      FUZZ_CHECK(r.reason == CoastReason::kOk);
      FUZZ_CHECK2(r.level >= 1 && r.level <= 16, r.level, 0);
      FUZZ_CHECK2(r.level_lo >= 1 && r.level_lo <= r.level && r.level <= r.level_hi && r.level_hi <= 16,
                  r.level_lo, r.level_hi);
      FUZZ_CHECK2(r.intervals_used >= cfg.min_intervals, r.intervals_used, cfg.min_intervals);
      break;
    case CoastKind::kHeavyOnly:
      FUZZ_CHECK(r.reason == CoastReason::kOk);
      FUZZ_CHECK2(r.level_lo >= cfg.heavy_level && r.level_hi <= 16, r.level_lo, r.level_hi);
      break;
    case CoastKind::kNone:
      FUZZ_CHECK(r.reason != CoastReason::kOk);
      break;
    default:
      FUZZ_CHECK(false);
  }
}
bool same(const CoastResult& a, const CoastResult& b) {
  return a.kind == b.kind && a.reason == b.reason && a.level == b.level && a.level_lo == b.level_lo &&
         a.level_hi == b.level_hi && a.intervals_used == b.intervals_used &&
         std::memcmp(&a.quality, &b.quality, sizeof a.quality) == 0 &&
         std::memcmp(&a.start_rpm, &b.start_rpm, sizeof a.start_rpm) == 0;
}

// Polls both at `now`; a fit the stepped detector starts is driven to its end at once, in steps
// (pulses between the steps are the unit and AppCore tests' business: here the streams are
// arbitrary, and a stop found by the reference while a fit is unfinished would not compare).
void poll_both(CoastDetector& coast, xbike::ref_coast::MonolithicCoast& ref, std::uint64_t now,
               std::uint16_t budget, const CoastConfig& cfg) {
  const std::optional<CoastResult> want = ref.poll(now);
  std::optional<CoastResult> got = coast.poll(now, budget);
  FUZZ_CHECK2(coast.last_poll_ops() <= CoastDetector::max_ops_per_poll(budget), coast.last_poll_ops(), budget);
  int steps = 1;
  while (!got && coast.busy()) {
    got = coast.poll(now, budget);
    FUZZ_CHECK2(coast.last_poll_ops() <= CoastDetector::max_ops_per_poll(budget), coast.last_poll_ops(), budget);
    FUZZ_CHECK(++steps <= CoastDetector::kEvalsPerAnalysis);
  }
  FUZZ_CHECK(want.has_value() == got.has_value());
  if (got) {
    check(*got, cfg);
    FUZZ_CHECK2(same(*want, *got), want->level, got->level);
  }
}
}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  fuzz::Input in(data, size);
  CoastConfig cfg;
  cfg.pulses_per_rev = static_cast<std::uint8_t>(in.u8() % 5U);
  cfg.stop_timeout_ticks = 1U + in.u32() % (8U * kTicksPerSecond);
  cfg.min_intervals = static_cast<std::uint8_t>(in.u8() % 8U);
  cfg.heavy_level = static_cast<std::uint8_t>(1U + in.u8() % 16U);
  const auto budget = static_cast<std::uint16_t>(in.u8() % 48U);
  CoastDetector coast(cfg);
  xbike::ref_coast::MonolithicCoast ref(cfg);
  std::uint64_t now = in.u16();
  int ops = 0;
  while (!in.done() && ops++ < 2048) {
    const std::uint8_t op = in.u8();
    if (op < 200U) {
      // A pulse after an interval that grows with op (a plausible coast) or an arbitrary one.
      const std::uint64_t step = (op & 1U) != 0 ? in.u16() : 2000U + static_cast<std::uint64_t>(op) * 40U;
      now = add_sat(now, step);
      coast.on_pulse(now);
      ref.on_pulse(now);
    } else if (op < 230U) {
      now -= in.u16() % (now + 1U);  // backwards: must be tolerated
      coast.on_pulse(now);
      ref.on_pulse(now);
    } else {
      now = add_sat(now, in.dt());
    }
    poll_both(coast, ref, now, budget, cfg);
  }
  poll_both(coast, ref, add_sat(now, 60ULL * kTicksPerSecond), budget, cfg);
  return 0;
}
