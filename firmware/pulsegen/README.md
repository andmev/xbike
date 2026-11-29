# Xbike pulse generator

A second XIAO nRF52840 that plays reed-switch pulses into the bridge's reed input, so the bridge can be tested
without pedalling. The Mac sends it a scenario over USB; see [`tools/hil/README.md`](../../tools/hil/README.md)
for the whole bench.

- Output: **D1 = P0.03**, open drain. A pulse pulls the pin to ground; at all other times the pin is released
  (high impedance). It never drives HIGH, so it cannot fight the bridge's pull-up or the bike console.
  Configured as `GPIO_OUTPUT_HIGH | GPIO_OPEN_DRAIN` (nRF `S0D1`): the hardware cannot drive high.
- Input: USB CDC ACM serial (`/dev/cu.usbmodem*` on the Mac). The baud rate is ignored.
- Same flash layout as the bridge (`boards/xiao_ble.overlay` is a copy of `firmware/app/boards/xiao_ble.overlay`):
  the UF2 bootloader is never touched. Build: `firmware/scripts/build_pulsegen.sh` -> `firmware/out/pulsegen.uf2`
  (checked by `tools/fw/check_uf2.py`). Flash like the bridge: double-press RESET, copy the UF2.
- Host tests of the parser and the schedule: `firmware/scripts/test_pulsegen.sh`.

## Line protocol

ASCII lines ending in `\n` (`\r` is ignored), at most 63 characters, commands in capitals. Every command gets one
answer line starting with `OK` or `ERR`. Times are **ticks of 1/32768 s**.

| Command | Answer | Meaning |
|---|---|---|
| `PING` | `OK PONG` | alive |
| `LOAD <n>` | `OK READY <n>` | then send exactly `n` lines, each one pulse start time in ticks, relative to RUN, strictly increasing (the first may be 0). No answer per line. After the last: `OK LOADED <n>`. The first bad line gives `ERR load line <k>: ...` and cancels the load (buffer emptied). `n` is 1..16384. Refused while running. |
| `PULSEWIDTH <ms>` | `OK width_ms=<ms>` | how long each pulse stays low, whole ms 1..1000, default 20 |
| `BOUNCE <on\|off>` | `OK bounce=<on\|off>` | default off. On: each transition gets three chatter edges (see below) |
| `RUN` | `OK RUNNING pulses=<n>` | start playing; tick 0 of the scenario is 100 ms after the command is handled. Refused (`ERR`) if nothing is loaded, already running, or if some pulse is followed by the next one too soon for the current width/bounce (it names the pulse index: shorten `PULSEWIDTH`) |
| `STOP` | `OK STOPPED pulses=<n>` | stop at once and release the line; always allowed |
| `STATUS` | `OK state=<idle\|running> loaded=<n> pulses=<emitted> width_ms=<w> bounce=<on\|off>` | `pulses` = pulses started since the last RUN; `state` returns to `idle` by itself when the last pulse is done |

`PULSEWIDTH`, `BOUNCE` and `LOAD` are refused with `ERR busy` while running. Anything else gives `ERR unknown command`.

Pulse shape (b = 10 ticks = 0.305 ms, w = pulse width in ticks, t = the pulse's time; `L` = pulled low,
`H` = released):

```
plain:   L@t                                   H@t+w
bounce:  L@t H@t+b L@t+2b  (stable low)        H@t+w L@t+w+b H@t+w+2b  (stable high)
```

A receiver that counts falling edges after debouncing must count exactly one revolution per pulse. The time
`t` is the first falling edge.

## Design choices

- **Whole scenario buffered, no streaming.** 16 384 pulses x 4 bytes = 64 kB of the 256 kB RAM (build uses
  84 kB in total). The "10 000 revolutions" scenario fits with 60 % margin and a 12 000 minimum is met.
  Buffering means no timing dependence on the USB link during the run, which is the point of a test bench.
  The load itself is flow-controlled by USB: the firmware reads from a 4 kB ring buffer and, when it is full,
  stops reading, so the USB hardware answers NAK and the host's write simply waits.
- **Timing: `k_timer` in kernel ticks with `CONFIG_SYS_CLOCK_TICKS_PER_SEC=32768`**, so one kernel tick is one
  schedule tick (the nRF RTC rate). Each edge is armed on an *absolute* tick (`start + edge time`), so errors do
  not accumulate over a run of any length. The edge is applied in the timer interrupt.
- **Expected jitter** (from the design, not measured): every edge lands on its scheduled 30.5 us tick, plus
  the interrupt latency of about 10-20 us; the USB interrupt can delay it by up to about 100 us in the worst case
  (during the load only; USB is idle during a run except for `STATUS`). Pulse-to-pulse intervals therefore have a
  jitter of about +-30 us, i.e. below 0.01 % of a revolution at 120 rpm. The 32.768 kHz crystal's own error (tens
  of ppm) scales the whole time axis; the bench checks revolution counts and cadence to 1 rpm, so this is
  irrelevant. Measure with a logic analyser before relying on the bounce edges (0.3 ms) for anything finer.
- The parser and schedule (`src/pg_protocol.*`, `src/pg_schedule.*`) include no Zephyr headers (a test checks it);
  `src/main.cpp` is the only hardware file.
