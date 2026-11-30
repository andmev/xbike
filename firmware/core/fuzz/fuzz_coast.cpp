// (iii) Coast-down detector with arbitrary pulse streams and configurations. Invariants: no crash or
// UB; every result is self-consistent: kEstimate has reason kOk, 1 <= level_lo <= level <= level_hi
// <= 16 and at least min_intervals intervals; kHeavyOnly has reason kOk and only heavy levels; kNone
// has a reason other than kOk; quality and start rpm are finite and not negative (P9: never NaN).
#include <cmath>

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
}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  fuzz::Input in(data, size);
  CoastConfig cfg;
  cfg.pulses_per_rev = static_cast<std::uint8_t>(in.u8() % 5U);
  cfg.stop_timeout_ticks = 1U + in.u32() % (8U * kTicksPerSecond);
  cfg.min_intervals = static_cast<std::uint8_t>(in.u8() % 8U);
  cfg.heavy_level = static_cast<std::uint8_t>(1U + in.u8() % 16U);
  CoastDetector coast(cfg);
  std::uint64_t now = in.u16();
  int ops = 0;
  while (!in.done() && ops++ < 2048) {
    const std::uint8_t op = in.u8();
    if (op < 200U) {
      // A pulse after an interval that grows with op (a plausible coast) or an arbitrary one.
      const std::uint64_t step = (op & 1U) != 0 ? in.u16() : 2000U + static_cast<std::uint64_t>(op) * 40U;
      now = add_sat(now, step);
      coast.on_pulse(now);
    } else if (op < 230U) {
      now -= in.u16() % (now + 1U);  // backwards: must be tolerated
      coast.on_pulse(now);
    } else {
      now = add_sat(now, in.dt());
    }
    if (auto r = coast.poll(now)) check(*r, cfg);
  }
  if (auto r = coast.poll(add_sat(now, 60ULL * kTicksPerSecond))) check(*r, cfg);
  return 0;
}
