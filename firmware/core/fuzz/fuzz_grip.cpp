// Grip touch fed arbitrary level reports, polls and time streams, including clock jumps, equal and
// backward timestamps and odd configurations. Invariants: no crash or UB (ASan, UBSan); Touched and
// Released alternate, starting with Touched, and match touched(); celebrate only with a Touched, and
// two celebrations are at least the cooldown apart; no deadline while not touched.
#include "fuzz_input.h"
#include "xbike/grip_touch.h"
#include "xbike/ticks.h"

using namespace xbike;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  fuzz::Input in(data, size);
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
  std::uint64_t newest = now;  // the core's clock: the newest tick it has seen
  int ops = 0;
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
      FUZZ_CHECK(!touched);
      touched = true;
      if (r.celebrate) {
        FUZZ_CHECK2(!celebrated || newest - last_celebration >= grip.config().cooldown_ticks, newest,
                    last_celebration);
        celebrated = true;
        last_celebration = newest;
      }
    } else {
      FUZZ_CHECK(!r.celebrate);
      if (r.event == GripEvent::Released) {
        FUZZ_CHECK(touched);
        touched = false;
      }
    }
    FUZZ_CHECK(grip.touched() == touched);
    if (!touched) FUZZ_CHECK(grip.ticks_until_deadline(now) == kNoDeadline);
  }
  return 0;
}
