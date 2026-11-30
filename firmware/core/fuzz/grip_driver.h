#pragma once
// Grip touch fed arbitrary level reports, polls and time streams, including clock jumps, equal and
// backward timestamps and odd configurations. Shared by the libFuzzer target (fuzz_grip.cpp) and the
// doctest replay of committed crash inputs (test/test_fuzz_regressions.cpp). Invariants, checked after
// every operation: Touched and Released alternate, starting with Touched, and match touched();
// celebrate only with a Touched, and exactly when no celebration was confirmed (celebrated(), which the
// stream does for some and not others, as the app does for the ones it shows) within the cooldown on
// the grip's own clock; no deadline while not touched. Returns "" when they hold, else the first
// violation.
#include <cstdint>
#include <string>

#include "fuzz_input.h"
#include "xbike/grip_touch.h"
#include "xbike/ticks.h"

namespace fuzz {

inline std::string run_grip(const std::uint8_t* data, std::size_t size) {
  using namespace xbike;
  Input in(data, size);
  GripConfig cfg;
  if (in.flag()) {
    cfg.min_spacing_ticks = in.u16();
    cfg.max_spacing_ticks = in.u16();
    cfg.release_ticks = in.u32() % (60U * kTicksPerSecond);
    cfg.cooldown_ticks = in.u32();
    cfg.pulses_to_touch = in.u8();
  }
  GripTouch grip(cfg);
  std::uint64_t now = in.u32();
  bool touched = false;
  bool celebrated = false;
  std::uint64_t last_celebration = 0;
  // The grip's clock: the newest tick passed to it. Not the start value of `now`, which the grip never sees
  // when the clock goes back before the first call (crash-ecc8b106).
  std::uint64_t newest = 0;
  int ops = 0;
  const auto at = [&ops](const std::string& what) { return "after op " + std::to_string(ops) + ": " + what; };
  while (!in.done() && ops++ < 4096) {
    const std::uint8_t op = in.u8();
    if ((op & 0x0FU) == 0x0FU) {
      const std::uint64_t back = in.u16();
      now = back > now ? 0 : now - back;  // the clock goes backwards (held at the newest tick)
    } else if ((op & 0x0FU) == 0x0EU) {
      grip.reset();
      touched = false;
      continue;
    } else {
      now = add_sat(now, in.dt());
    }
    newest = now > newest ? now : newest;
    const GripResult r = (op & 0x10U) != 0 ? grip.poll(now) : grip.on_edge((op & 0x20U) != 0, now);
    if (r.event == GripEvent::Touched) {
      if (touched) return at("Touched while touched");
      touched = true;
      const bool due = !celebrated || newest - last_celebration >= grip.config().cooldown_ticks;
      if (r.celebrate != due) {
        return at(std::string(r.celebrate ? "celebrate" : "no celebrate") + " " +
                  std::to_string(newest - last_celebration) + " ticks after the last one shown, cooldown " +
                  std::to_string(grip.config().cooldown_ticks));
      }
      if (r.celebrate && (op & 0x40U) == 0) {  // shown: the caller confirms it
        grip.celebrated(now);
        celebrated = true;
        last_celebration = newest;
      }
    } else {
      if (r.celebrate) return at("celebrate without a Touched");
      if (r.event == GripEvent::Released) {
        if (!touched) return at("Released while not touched");
        touched = false;
      }
    }
    if (grip.touched() != touched) return at("touched() disagrees with the events");
    if (!touched && grip.ticks_until_deadline(now) != kNoDeadline) return at("a deadline while not touched");
  }
  return "";
}

}  // namespace fuzz
