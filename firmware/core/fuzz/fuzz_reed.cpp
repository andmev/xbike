// (i) Reed chain: Debounce -> Crank -> Cadence fed arbitrary edge and time streams, including clock
// jumps and timestamps that go backwards. Invariants: no crash or UB (ASan, UBSan); the revolution
// counters only move forward, by one per revolution, and the 16-bit counter is the 32-bit one modulo
// 2^16 (R6); the event time matches the last revolution; cadence is finite, within 0..250 rpm (R4),
// and 0 once the stop timeout has passed (R7).
#include <cmath>

#include "fuzz_input.h"
#include "xbike/cadence.h"
#include "xbike/crank.h"
#include "xbike/debounce.h"
#include "xbike/ticks.h"

using namespace xbike;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  fuzz::Input in(data, size);
  const auto ppr = static_cast<std::uint8_t>(in.u8() % 5U);  // 0 is treated as 1
  const std::uint64_t dead = in.u16() % 8192U;                // 0..250 ms
  const std::uint64_t stop = 1U + in.u32() % (10U * kTicksPerSecond);
  Debounce debounce(dead);
  Crank crank(ppr);
  Cadence cadence(stop);
  std::uint64_t now = in.u32();
  std::uint32_t revs = 0;
  std::uint64_t last_rev = 0;
  bool have_rev = false;
  int ops = 0;
  while (!in.done() && ops++ < 4096) {
    const std::uint8_t op = in.u8();
    if ((op & 0x0FU) == 0x0FU) {
      now -= in.u16() % (now + 1U);  // the clock goes backwards (must be ignored)
    } else {
      now = add_sat(now, in.dt());
    }
    if ((op & 0x10U) != 0) {
      const bool closed = (op & 0x20U) != 0;
      if (debounce.on_edge(closed, now)) {
        FUZZ_CHECK(closed);
        if (crank.on_pulse(now)) {
          ++revs;
          last_rev = now;
          have_rev = true;
          cadence.on_revolution(now);
        }
      }
    }
    FUZZ_CHECK2(crank.total_revolutions() == revs, crank.total_revolutions(), revs);
    FUZZ_CHECK(crank.revolutions() == static_cast<std::uint16_t>(revs));
    if (have_rev) {
      FUZZ_CHECK(crank.last_revolution_ticks() == last_rev);
      FUZZ_CHECK(crank.last_event_time() == ticks_to_bt_event_time(last_rev));
    }
    const std::uint64_t probe = (op & 0x40U) != 0 ? add_sat(now, in.dt()) : now;
    const float rpm = cadence.rpm(probe);
    FUZZ_CHECK(std::isfinite(rpm));
    FUZZ_CHECK(rpm >= 0.0F && rpm <= Cadence::kMaxRpm);
    if (have_rev && probe >= last_rev && probe - last_rev >= stop) {
      FUZZ_CHECK2(rpm == 0.0F, probe - last_rev, stop);
    }
  }
  return 0;
}
