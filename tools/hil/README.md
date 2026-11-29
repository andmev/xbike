# Hardware-in-the-loop bench

A second XIAO (the **generator**) pulls the bridge's reed input low like a reed switch would. The Mac tells the
generator which pulses to play, listens to the bridge over Bluetooth, and checks that what the bridge reports
matches what was sent. Design: `docs/firmware-architecture.md` section 8.3.

```
 Generator XIAO              Bridge XIAO (device under test)         Mac
 D1 (P0.03) --[1 kOhm]-----> D0 (P0.02)                               |
 GND ----------------------> GND                                      |
 USB <------- scenario (serial) ------------------------------------- run.py
                             Bluetooth ---------------------------> xbike_check
```

Only two wires. The generator pulls D1 low and otherwise lets go (open drain), so the bridge's own pull-up on D0
(or the one the firmware turns on) provides the high level. Never connect 3.3 V between the boards.
Power: both boards on USB, or the bridge on its battery. If both are on USB of the same Mac the grounds are
already shared; the GND wire is still needed when the bridge runs from a battery.

## Files

| File | What |
|---|---|
| `../../firmware/pulsegen/` | generator firmware and its line protocol ([README](../../firmware/pulsegen/README.md)) |
| `scenario.py` | builds pulse lists (steady, ramp, stop/start, jitter, coast replay, long) and the expected values |
| `compare.py` | the pure comparison: bridge notifications against the pulses sent (tested) |
| `run.py` | runs a whole test: load the generator, start `xbike_check`, run, compare, PASS/FAIL |
| `xbike_check.swift`, `build.sh` | the Bluetooth listener (CoreBluetooth), built as `build/XbikeCheck.app` |
| `tests/` | unit tests: `firmware/scripts/dev.sh --no-ncs pytest tools/hil/tests -q` |

Tick-list file format (same as `firmware/core/test/data/coast/*.csv`): optional `#` comment lines, then one pulse
time per line in ticks of 1/32768 s, relative to the start, strictly increasing.

## One-time setup

1. Build the generator firmware: `firmware/scripts/build_pulsegen.sh` (result `firmware/out/pulsegen.uf2`).
2. Flash it to the **generator** board: double-press RESET (the board shows up as a USB drive), copy
   `pulsegen.uf2` onto it. Flash the bridge board with its own UF2 the same way (`firmware/scripts/flash.sh`).
3. Build the Mac listener: `tools/hil/build.sh`.
4. Wire the boards as drawn above.

## Run a test

1. Plug both boards in. Reset the bridge (so its revolution counter starts at 0 and it advertises).
2. From the repository root:

   ```
   python3 tools/hil/run.py steady --rpm 80 --revs 200 --start-revs 0
   ```

   Scenarios: `steady`, `ramp`, `stopstart`, `jitter`, `coast --file <coast_*.csv>`, `file --file <ticks>`, and
   `long` (10 000 revolutions with varying cadence and pauses; about 2 hours). Options: `--rpm`, `--revs`,
   `--bounce` (contact-bounce chatter), `--pulsewidth <ms>`, `--level <1..16>` or `--power <W>` (also check
   power), `--pulses-per-rev`, `--bridge-name`, `--serial <device>`.
3. The first time, macOS asks whether `XbikeCheck` may use Bluetooth: allow it.
4. Read the result. Exit code 0 = PASS, 1 = FAIL, 2 = the bench itself failed (no generator, no bridge, ...).
   Logs are kept in `tools/hil/runs/` (`<date>-<scenario>.jsonl`, one JSON object per notification). Re-check one
   without hardware: `python3 tools/hil/run.py steady --revs 200 --check-log <file>`.

## What PASS means

- **Revolutions exact**: the bridge's cumulative crank revolutions (in the CSC and in the power notifications)
  grew by exactly the number of pulses sent. One missing or one extra revolution is a FAIL. The counter's start value
  is the last notification before the run; if the bridge sends nothing before the first pulse, give `--start-revs 0`
  after a reset.
- **Cadence within +-1 rpm**: for every pair of consecutive notifications inside a *steady* part of the scenario,
  the cadence a receiver computes (revolutions x 1024 x 60 / event-time difference, uint16 wrap handled) is within
  1 rpm of the cadence that was sent. Ramps, pauses and jitter are not judged on cadence, only counted.
- **Power within +-1 W** (only with `--level` or `--power`): in steady parts, every power value in the notifications
  is within 1 W of the model (`tools/fw/power_model.py`) at the sent cadence.
- A dropped notification does not fail the test (the receiver sees the sum); a duplicated one is ignored;
  losing the very last notification shows as one lost revolution (run again).

## Beginner checklist

- [ ] Generator flashed with `pulsegen.uf2`, bridge flashed with the bridge firmware.
- [ ] Wire from generator **D1** through the **1 kOhm** resistor to bridge **D0**; wire GND to GND.
- [ ] Both boards powered (USB, or bridge on battery). Bridge reset just before the test.
- [ ] `ls /dev/cu.usbmodem*` shows exactly one device (the generator). If two, pass `--serial`.
- [ ] `tools/hil/build.sh` done; Bluetooth allowed for `XbikeCheck`; Mac Bluetooth is on.
- [ ] Short test first: `python3 tools/hil/run.py steady --revs 50 --start-revs 0`. Then `--bounce`, then the long one.
- [ ] If it says `BENCH ERROR`: the message names the missing piece. If it says `FAIL`: the first FAIL line says
      which check failed and by how much; keep the log file from `tools/hil/runs/`.

## Status of this bench

Written and unit-tested without boards: the generator builds to a checked UF2, the parser/schedule and the
comparison have host tests, `xbike_check` compiles. **Not yet run against real hardware**: USB serial behaviour,
actual pulse timing, Bluetooth behaviour of the bridge (including whether it sends a notification before the first
pulse), and the Mac side of `run.py` with a real device.
