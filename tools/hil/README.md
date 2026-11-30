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

## Manual Bluetooth check after flashing the bridge

No generator needed: this checks the bridge's Bluetooth side (firmware/app/src/adapters/ble_cycling_zephyr.cpp)
on its own, by hand, in about two minutes. Run it after every flash of a new bridge firmware.

1. Flash the bridge (`firmware/scripts/flash.sh`, the `ble_only-release` or `ble_only-debug` UF2) and build the
   listener once: `tools/hil/build.sh`.
2. The bridge advertises only while ACTIVE. Turn the crank (or close the reed contact) **twice within 10 s**, then
   right away, from the repository root:

   ```
   open -W -n --stdout /tmp/xbike.log --stderr /tmp/xbike.log tools/hil/build/XbikeCheck.app --args --duration 30 --name Xbike; cat /tmp/xbike.log
   ```

3. Keep pedalling slowly for part of the 30 s, then stop.

Expected output, one JSON object per line (values in `<>` vary):

```
{"event":"scanning","t":<t>}
{"connectable":true,"event":"found","id":"<uuid>","name":"Xbike","rssi":<dBm>,"t":<t>,"tx_power":0}
{"event":"connected","t":<t>}
{"event":"device_info","field":"manufacturer","hex":"7862696b65","t":<t>,"value":"xbike"}
{"event":"device_info","field":"model","hex":"...","t":<t>,"value":"XIAO nRF52840 bridge"}
{"event":"device_info","field":"serial","hex":"...","t":<t>,"value":"<16 hex digits, e.g. D5C77D67A512FA5A>"}
{"event":"device_info","field":"hardware","hex":"7869616f5f626c652f6e72663532383430","t":<t>,"value":"xiao_ble/nrf52840"}
{"event":"device_info","field":"firmware","hex":"...","t":<t>,"value":"<version, e.g. 0.3.0>"}
{"event":"device_info","field":"software","hex":"4e435320332e342e32","t":<t>,"value":"NCS 3.4.2"}
{"event":"subscribed","battery":true,"battery_status":true,"t":<t>}   after all services are discovered and every subscription is active
{"battery":<percent>,"char":"2A19","hex":"<xx>","t":<t>}  the level read once at connect time
{"battery_present":true,"char":"2BED","charge_level":"good","charge_state":"discharging_active","charging_fault":0,"charging_type":0,"flags":0,"hex":"00c100","power_state":193,"t":<t>,"wired_power":"no","wireless_power":"no"}
                                                         Battery Level Status read at connect time, on the battery
                                                         (on USB: "wired_power":"yes", "charge_state":"charging" or
                                                         "discharging_inactive", "charge_level":"unknown", hex 002300 / 006300)
{"cadence_rpm":null,"char":"2A5B","evt":<n>,"hex":"02<revs><evt>","revs":<n>,"t":<t>}
{"cadence_rpm":<rpm>,"char":"2A5B",...}                  one line per second
{"battery":<percent>,"char":"2A19","hex":"<xx>","t":<t>}  when the level changes
{"event":"finished","t":<t>}
```

PASS when:

- `found` names `Xbike` within a few seconds of pedalling (fast advertising, 20 ms), with `"tx_power":0` (the
  advertised TX Power Level) and `"connectable":true`; `device_info` shows manufacturer `xbike`, model
  `XIAO nRF52840 bridge`, a `serial` of 16 hex digits (the same on every run and after a reflash; on the debug
  image the console's `ble: ready, ... serial <S>` line shows the same value), hardware `xiao_ble/nrf52840`, a
  firmware version and software `NCS 3.4.2`.
- `subscribed` has `"battery_status":true` and a `2BED` line arrives at connect time as shown. Plugging or
  unplugging USB during the run gives new `2BED` lines (each notification changes one field; the last one is the
  final state) and no `2A19` line unless the percentage changed.
- On the `ble_only-debug` image, the console shows per connection `ble: link <n> controller TX power 0 dBm (as
  advertised)` (the advertising power itself cannot be read from this controller build: check A5 in
  `docs/apple-ble-compliance.md`), `ble: link <n> data length request 69 octets (0)` (the bridge's own request;
  `(-120)` = already that length), no `latency mode not set` warning, `ble: link <n> data length tx 69 rx 69 octets`
  and `ble: link <n> ATT MTU tx <x> rx <y>` (note which comes first: rule D2 of `docs/apple-ble-compliance.md`), and
  about 5 s after connecting `ble: link <n> params <i> x 1.25 ms, latency 0, timeout 6000 ms` with `<i>` between 72
  and 96 when the central accepted the request (90-120 ms).
- `subscribed` appears (the bridge accepts CSC and CPS subscriptions without asking for pairing: no pairing dialog
  on the Mac), and `2A5B` lines arrive once per second; `revs` grows by the revolutions you made. After you stop, the
  lines keep coming once per second with unchanged `revs` and `evt` (`cadence_rpm` null): that is how a receiver
  sees 0 rpm.
- `2A63` (power) lines appear when the central subscribed to Cycling Power **and** the level is known: `ble_only`
  sends power since FW3.4 (architecture 5.2; `app_core.cpp`). A board with no stored level (first start, level `--`)
  sends none until a level is set with the buttons, so a bridge that never had a level shows no `2A63` lines.

Further checks, one at a time:

- **Advertising comes back (B3):** run the command a second time right after the first one finished (the Mac
  disconnected): `found` must appear within about 1 s of `scanning`.
- **Fixed address (B7):** note the `id` from `found`, reflash the same firmware (or another version), pedal, run
  again: the `id` is the same on the same Mac. (macOS shows a per-Mac identifier, not the address itself; a changed
  address shows as a new `id`.)
- **Two centrals (B2/B11):** keep `XbikeCheck` connected (`--duration 120`) and connect a second device, for
  example LightBlue on an iPhone: both receive notifications.
- **Diagnostics:** read the Diagnostics service with LightBlue as described in `docs/diagnostics.md`; the Status
  value starts with `01` and its "notifications sent" counter grows while a listener is subscribed.

## Pulse board probe

A diagnostic in the `ble_only-bench` image only (`CONFIG_XBIKE_PULSE_PROBE`, never in a release image). It
finds out what the bike's hand-grip heart-rate board (marked SH601-M1, header `+ E O -`) does. Not a test: it
only logs.

Wiring (the board ran from about 3 V): `+` to XIAO 3V3, `-` to GND, `O` (output) to D6 (P1.11), `E` to D7 (P1.12).

Phases, 40 s each, repeating forever (a log line at each start):

1. `E: input, no pull`: E is not driven. The probe reads and logs the level E settles at by itself.
2. `E: driven HIGH`: E is an input for 1 s, then driven high.
3. `E: driven LOW`: E goes back through input (never straight from high to low), then is driven low after 1 s.

D6 is an input with no pull and an interrupt on both edges in every phase. Read the log on the USB serial port
(`ble_only-bench` has the debug console on it):

- `probe: phase=<n> "<name>" start t=<ms>`: a phase begins.
- `probe: phase=<n> t=<ms> E=<0|1> O=<0|1>`: once a second, the levels of E and O.
- `pulse: t=<ms> level=<0|1> dt_prev_same_edge=<ms|na>`: one line per edge on O (at most 32 lines a second;
  the rest are counted as `unlogged`).
- `probe: phase=<n> summary ...`, then four `probe:   <name>(n/min/med/max)=...` lines: edge counts, widths of
  the high and low levels, the intervals between rising and between falling edges, and `bpm_if_rise` /
  `bpm_if_fall`, the heart rate the median interval would give if that edge were the beat (0 = fewer than two
  edges). `overflow` counts edges lost because the 256-entry ring buffer was full.

How to read it: the phase in which pulses appear on O is the one where E enables the board (E driven high or
low, or E left alone). If E alone reads a steady level in phase 1, that is its idle level. The `bpm_if_*` value
that matches your real pulse (hold the grips, compare with a watch) tells the edge to use; the widths tell the
polarity and the pulse length.

## Status of this bench

Written and unit-tested without boards: the generator builds to a checked UF2, the parser/schedule and the
comparison have host tests, `xbike_check` compiles. **Not yet run against real hardware**: USB serial behaviour,
actual pulse timing, Bluetooth behaviour of the bridge (including whether it sends a notification before the first
pulse), and the Mac side of `run.py` with a real device.
