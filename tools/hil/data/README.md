# Grip pulse board recordings (2026-11-30)

Serial log lines (`pulse:` edges on `O`/D6, `probe:` once a second) from the pulse probe build, colour codes removed.
Each line starts with the Mac's wall clock. Analysis and conclusions: `docs/findings.md`, sections "Pulse board on the
FitShow module, against the Watch" and "Pulse board alone on the device".

- `pulse-2026-11-30-fitshow.log`: board wired to the FitShow module as stock, our device only listening (no pull,
  radio silent). 12:55:56–13:00:32: hold at rest (Watch about 76), 20 squats, hold (Watch 109 falling to 85).
- `pulse-2026-11-30-board-only.log`: board powered from the device's 3V3, `E` driven high by D7, `O` with the internal
  pull-up, FitShow and console unplugged, radio silent. 14:25–14:29: hands off, hold at rest, 30 squats, hold
  (Watch 81–83 in the holds).

# Reed trace on the bike (2026-12-02)

- `reed-trace-2026-12-02-breadboard.log`: debug build with `CONFIG_XBIKE_TRACE_RIDE`, the bike's reed through 1 kOhm to
  D0 and GND, internal pull-up on. About 38 pedal revolutions: each pass gave two edges 90-120 ms apart, both read
  `reed=0`; only 2 closures read `reed=1`. Cause and fix: `firmware/app/src/adapters/reed_gpio.cpp`, "Contact bounce".
