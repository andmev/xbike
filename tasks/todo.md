# Tasks: xbike — cadence and power for Apple Watch, with a display and buttons

Context, decisions and risks: [`plan.md`](plan.md). Architecture, edge cases and test strategy:
[`docs/firmware-architecture.md`](../docs/firmware-architecture.md). Hardware steps: [`docs/build-guide.md`](../docs/build-guide.md).

Markers: 🧑 done by the owner by hand, 🤖 done by Claude. Size: XS / S / M (nothing larger).
Every firmware task: **a failing test first**, then code. "Done" = criteria met + tests green + a commit.
Commands: `firmware/scripts/test.sh` (core), `firmware/scripts/test_zephyr.sh` (simulator),
`firmware/scripts/build.sh ble_only <release|debug|bench>`, `firmware/scripts/flash.sh <file.uf2>`.

> **Replanned 2026-11-29** around a display and buttons on the device. Stages FW0–FW2 are done and kept below as
> the record. The earlier stages "FW3 Matter and Home", "FW4 Watts" and "FW5 Endurance" are replaced by the new
> FW3–FW5; Apple Home is an optional track at the end.

## Where the earlier hardware tasks went

| Earlier task | State | Now |
|---|---|---|
| T0.3 measure the reed line | done: Variant A, 3.055 V asleep | marking the ground pin on the plug is part of FW4.1 |
| T0.4 buy a connector | dropped: jumper wires fit the plug | — |
| T0.5 pulses per revolution | done: 1 | — |
| T1.1 out-of-the-box board check | done: flashed, boots, advertises | — |
| T1.2 solder the battery | open | FW5.1 |
| T3.1 Y adapter | dropped: the console is removed (2026-11-29) | the reed connects straight to the device, FW4.1 |
| T3.2 comparison with the console | open | FW4.3 |
| T3.3 a real workout | open | FW4.4 |
| T4.1–T4.3 enclosure and a week of use | open | FW4.5, FW4.6 |

---

## Firmware and hardware stages

### Stage FW0. Foundation (no board)

#### FW0.1 🤖 Tools and skeleton
> ✅ 2026-11-29. At the owner's request nothing is installed on macOS: everything runs in a Linux container
> (Apple Container, image `xbike-fw:2`, since FW3R `xbike-fw:3`, SDK in the volume `xbike-ncs`). We do not use `nrfutil sdk-manager`.
> Details: `firmware/README.md`. Zephyr-level tests (`native_sim`) can now also be run locally in the container.
**What:** install NCS v3.4.2 (`nrfutil sdk-manager`), a `firmware/` skeleton as a workspace application (`west.yml` with
SHA), an empty application for `xiao_ble`, the scripts `build.sh` / `test.sh` / `flash.sh`.
**Acceptance:**
- [x] `build.sh ble_only` produces `zephyr.uf2`; the NCS/tool versions are recorded in `firmware/README.md`.
- [x] `west.yml` pins sdk-nrf by SHA; the README has the warning "do not update above 3.4.x".
**Check:** a clean build from scratch following the README. **Dependencies:** none · **Size:** S

#### FW0.2 🤖 Core test harness on the Mac + CI
**What:** `firmware/core` (CMake, C++17, `-Wall -Wextra -Werror`), doctest, ASan+UBSan, llvm-cov coverage,
a grep test "there is no `<zephyr/` in the core", a GitHub Actions workflow for the core tests.
**Acceptance:**
- [x] `test.sh` passes on the Mac in < 10 s with one example test; the coverage report is printed.
- [x] CI is green; CI fails when core coverage is < 95 % of lines / < 90 % of branches.
**Check:** `firmware/scripts/test.sh`; a deliberately broken test turns CI red. **Dependencies:** FW0.1 · **Size:** S

#### FW0.3 🤖 Bootloader protection: layout and `check_uf2.py`
**What:** `boards/xiao_ble.overlay` with partitions (code `0x27000`+784 kB, factory `0xEB000`, storage `0xEC000`,
the bootloader read-only); `tools/fw/check_uf2.py`; `flash.sh` refuses to copy a UF2 without the check.
**Acceptance:**
- [x] Tests of `check_uf2.py`: accepts a correct file; rejects a block at `0xF4000`, a block below `0x27000`, a block in storage.
- [x] A test compares the partitions from the generated devicetree with the table in the architecture (section 6).
- [x] CI fails if the code is > 768 kB (784 minus a 16 margin).
**Check:** pytest + CI. **Dependencies:** FW0.1 · **Size:** S · **Cases:** S7, S8

#### FW0.4 🧑🤖 Experiment X1: the look in Home (no board)
**What:** add a virtual Matter device on the Mac (matter.js) to the owner's Home; try Light, Fan, Thermostat.
**Acceptance:**
- [x] For each type the look on the iPhone and what comes from Home are recorded; Siri was checked on Thermostat.
      The Watch was not checked (we will check on a real board, FW3).
- [x] The Light formula is confirmed at one point (87 → 34 %); no longer needed, because Light was rejected.
- [x] The decision is recorded in `docs/findings.md`: **Thermostat**.
- [ ] The owner removed the three test devices from Home.
**Dependencies:** none (can run in parallel with FW0.1) · **Size:** S · **Risk:** K2

#### FW0.5 🤖 Reference data
**What:** a script `levels.csv → power_table.h`; a Python power reference → vectors; gyroscope coast-downs (A/B/C) →
sequences of reed-switch pulses with a known level.
**Acceptance:**
- [x] A test: the generated header matches `levels.csv` (CI fails on a mismatch).
- [x] ≥ 300 power vectors (16 levels × cadences 20–130) and ≥ 90 coast-down recordings in `core/test/data/`.
**Dependencies:** FW0.2 · **Size:** S

#### ✅ Checkpoint FW0
- [ ] The build, core tests, CI and bootloader protection work; the device type in Home is chosen (X1).
- [ ] The owner reviewed the X1 decision.

### Stage FW1. Core through TDD (no board)

Every task: a module in `core/src`, a header in `core/include/xbike`, tests in `core/test`. Size S.

#### FW1.1 🤖 `debounce` + `crank`
- [x] Tests R1–R4, R6, R7, R11 green (bounce, magnet on the reed switch, jitter, 250/700 rpm, overflow, `PULSES_PER_REV`).
- [x] Overflow of `uint16` revolutions and 1/1024 s time: the reference receiver in the test computes the correct cadence across the boundary.

#### FW1.2 🤖 `cadence`
- [x] The first pulse after a pause gives no jump; predictive decay; 0 after 3 s without pulses.
- [x] Steady pace 30/60/90/120 rpm → estimate ±0.5 rpm.

#### FW1.3 🤖 `csc_codec` + `cps_codec`
- [x] Reference bytes from the specification tables (CSC 5 bytes `0x02`; CPS 8 bytes `0x0020`); Feature and Sensor Location.
- [x] 60 pulses over 1000 ms → the receiver formula gives 60 rpm from both packets; `sint16` is clamped.
- [ ] The fuzzing target builds and finds no failures in 60 s.
      Not done: the phasing property tests exist, a real fuzzing target does not. Carried into FW5.4.

#### FW1.4 🤖 `power_model`
- [x] All vectors from FW0.5 within ±0.5 W; 0 rpm → 0 W; > 130 rpm clamped; never NaN (P2, P3, P9).

#### FW1.5 🤖 `home_level_map`
- [x] `OccupiedHeatingSetpoint` 100…1600 ↔ level 1–16 (Thermostat, decision X1); half steps (950, 1350) are rounded
      and written back; out-of-range values are clamped; Off mode does not change the level (M1–M3).

#### FW1.6 🤖 `battery`
- [x] mV → % by table; median of 5; hysteresis at 3.50/3.40/3.30 V; "charging" (E2–E4, E6).

#### FW1.7 🤖 `coast`
- [x] On the recorded coast-downs (the criterion was refined from the data, see `docs/coast-accuracy.md`): with 1 pulse per revolution
      only coast-downs of levels 1–9 with ≥ 4 pulses give an estimate (18 of 95, all accurate); 14–16 → "heavy"; refusals P5–P7.
      With ≥ 4 pulses per revolution: an estimate for ≥ 75 % of the recordings of all levels, all within ±1.
- [x] The table "estimate against the true level" is stored as a test artifact.

#### FW1.8 🤖 `level_trust`
- [x] All transitions NO_LEVEL/ASSUMED/VERIFIED/CONFLICT; our own write does not loop; plausibility threshold (P1, P8, M11).

#### FW1.9 🤖 `activity` + `adv_policy`
- [x] A single pulse does not start; 2 within 10 s start; 20 ms × 30 s → 1022.5 ms; 10 min of silence → IDLE (R8, B5).

#### FW1.10 🤖 `journal` + `app_core` with scenarios
- [x] The scenarios from architecture 8.2 (8 of them) are green, including "30 days of idleness" and "fault → safe mode" (S2, S5, S9).
- [x] No event blocks cadence: the property is checked in every scenario.
**Dependencies:** FW1.1–FW1.9 · **Size:** M

#### ✅ Checkpoint FW1
- [x] Core coverage ≥ 95 % / 90 % (actual 99.9 % / 97.5 %, 239 tests); ASan/UBSan clean; the core builds for the nRF52840.
- [ ] The owner reviewed the `coast` accuracy table and approved the default thresholds.

### Stage FW2. Board and the "BLE only" product (cadence on the Watch)

> Status 2026-11-29: all FW2 software is merged and proven by builds, simulator and host tests. Nothing has run
> on a board yet. Unticked items below need the board; the bench checks are listed in `tasks/fw2.md` and
> `tools/hil/README.md`.

#### FW2.1 🧑🤖 First start on the board
**What:** a debug build: an LED flash, USB console, reset reason. Charge the battery first (it was 3.38 V).
**Acceptance:**
- [ ] The UF2 passed `check_uf2.py`, the board blinks, the console shows the version and the reset reason.
      Done 2026-11-29: UF2 check, flash, boot, version and reset reason on the console. Not checked: an LED blink.
- [x] A double RESET returns to the bootloader after our firmware (checked twice).
      Checked twice on 2026-11-29.
**Dependencies:** FW0.3, T1.1 · **Size:** S

#### FW2.2 🤖 Reed-switch adapter
- [x] A `native_sim` test with `gpio_emul`: 1000 pulses → 1000 events with monotonic timestamps (R9).
- [ ] On the board: PORT/SENSE (`sense-edge-mask`), D0 = LOW for an hour → 0 events and IDLE current (R2).
**Dependencies:** FW1.10, FW2.1 · **Size:** S

#### FW2.3 🤖 BLE adapter: CSC + CPS + Battery + Device Info
- [x] A fixed address from the chip identifier: the same after a reboot and after a full erase of settings (B7). (address derivation unit-tested on the host; on-board check pending)
- [x] Advertising per Apple's schedule, restart from `recycled`; up to 3 connections; `-ENOTCONN/-ENOMEM` do not break the loop (B1–B4, B11). (decision logic unit-tested on the host; radio behavior pending on the board)
- [x] A Mac script (the existing Swift tools or bleak) sees both services and the correct bytes.
      2026-11-29 on the board: found, connected, 105 CSC notifications, cadence exactly 60 and 90 rpm (bench build).
**Dependencies:** FW2.1, FW1.3 · **Size:** M

#### FW2.4 🧑🤖 Experiment X3 with the Watch
> 2026-11-29: first result on the bench build — the Watch lists "Xbike" under Health Devices and an Indoor Cycle
> workout shows cadence. The detailed observations below are still open.
- [ ] Recorded: whether a device with two services is visible; where cadence comes from; what the Watch shows when watts stop arriving
      (three policies in turn); starting a workout before the first revolution; whether the Watch keeps the connection outside a workout.
- [ ] The "watts unknown" policy is chosen and recorded in the architecture (5.2).
**Dependencies:** FW2.3 · **Size:** S · **Risk:** K4

#### FW2.5 🧑🤖 Battery adapter
- [x] An `adc_emul` test: mV → event; P0.14 LOW from the first line; a CI check that P0.14 is never HIGH/INPUT anywhere (E1).
- [ ] On the board the reading differs from the multimeter by ≤ 0.05 V at 3 voltages; the charging state from P0.17 is visible.
- [x] The charger chip's safety timer is checked in the datasheet (E8), the result is in `docs/findings.md`.
**Dependencies:** FW2.1, FW1.6, T1.2 · **Size:** S

#### FW2.6 🧑🤖 Sleep current (experiment X6)
- [x] Release without USB/console, QSPI in deep power-down, LEDs off. (configured; current not measured yet)
- [ ] IDLE (no advertising) ≤ 30 µA on the battery side; the number and the method are recorded.
**Dependencies:** FW2.2, FW2.5 · **Size:** S · **Risk:** K6, K9

#### FW2.7 🤖 Storage, journal, diagnostics
- [x] The level and the journal in settings; the write is deferred by 10 s and forbidden at < 3.4 V; corrupt data → defaults (S4, S9, E6). (simulator tests; on-board reboot check pending)
- [ ] The diagnostics BLE characteristic can be read from the Mac: version, reset reason, counters.
**Dependencies:** FW2.3 · **Size:** S

#### FW2.8 🤖 Watchdog and safe mode
- [ ] An injected hang → reset ≤ 60 s, the reason in the journal; 5 faults within 10 min → cadence only (S1–S3).
- [ ] Start with a voltage < 3.30 V → System OFF before the radio (E5), checked with a lab supply or a depleted battery.
**Dependencies:** FW2.7 · **Size:** S

#### FW2.9 🤖🧑 Bench (HIL)
- [x] `firmware/pulsegen` on the second board replays a scenario; `tools/hil/run.py` checks the BLE notifications. (built and unit-tested; not yet run on boards)
- [ ] 10 000 revolutions at varying pace: 0 extra/lost, cadence ±1 rpm.
**Dependencies:** FW2.3, a decision on Q3 · **Size:** M

#### ✅ Checkpoint FW2 = the finished "cadence" product
- [x] The firmware runs on the board; an Apple Watch shows cadence from the bench build (2026-11-29).
- [x] Decision 2026-11-29: the level comes from a display and buttons on the device (stage FW3 below). Matter is
      an optional track. The open bench checks of FW2.4–FW2.8 are carried into FW3.9, FW4 and FW5.

### Stage FW3. Display and buttons, on the bench (USB power, no bike)

Goal: the rider's whole interaction works on the desk. The reed input is simulated by the bench build; the
display and buttons are real. Corner-case IDs (U…, D…) refer to the architecture document.

#### FW3.1 🤖 Core: `button`
**What:** turns raw button edges (pressed/released with a timestamp) into events: press, long press, repeat while
held, both-buttons-held. Debounce 20 ms. Pure, test-first.
**Acceptance:**
- [x] Bounce bursts of 0.1–5 ms give exactly one press; a release shorter than the debounce time does not end a hold.
- [x] Hold: first repeat after 0.6 s, then 4 per second; both held 2 s and 10 s give their own events and suppress
      single-button events for that hold.
- [x] Equal or backward timestamps never crash or emit; coverage of the module ≥ 95 % lines.
**Verification:** `firmware/scripts/test.sh` · **Dependencies:** none · **Size:** S · **Files:** `core/include/xbike/button.h`, `core/src/button.cpp`, `core/test/test_button.cpp`

#### FW3.2 🤖 Core: `ui_model`
**What:** the state machine of the user interface, with no pixels: which screen is shown (off, ride, level prompt,
information, low battery, check level), brightness (full, dim, off), level editing, timeouts, pixel-shift offset.
Inputs: button events, activity start/stop, ticks, battery state, connection state, trust state.
**Acceptance:**
- [x] Level editing: +1 / −1 clamped to 1…16; with the display off the first press only wakes (Q11 default).
- [x] Timeouts: full → dim after 30 s; off 60 s after pedalling stops; "LEVEL?" prompt for 15 s at ride start or
      until a press; pixel shift once per minute; every boundary tested at the exact tick.
- [x] Every input in every state has a defined result (table-driven test); no state can be left unreachable.
**Verification:** `firmware/scripts/test.sh` · **Dependencies:** FW3.1 · **Size:** M · **Files:** `core/include/xbike/ui_model.h`, `core/src/ui_model.cpp`, `core/test/test_ui_model.cpp`

#### FW3.3 🤖 Core: `screen_render`
**What:** draws a `ui_model` state into a 128×64 one-bit framebuffer: large level digits, cadence, power, battery
and Bluetooth symbols, short messages. Built-in fonts as constant tables. No Zephyr.
**Acceptance:**
- [x] Golden-image tests: each screen and the extremes (level 1 and 16, cadence 0 and 199, power 0 and 999, battery
      0 / 50 / 100 %, connected or not) match stored reference images; a script writes the images as PNG/PBM files
      so a person can look at them.
- [x] Nothing is ever drawn outside the buffer, including with the pixel-shift offset (sanitizers on); rendering one
      frame takes a bounded, measured number of operations.
- [ ] The reference images are reviewed by the owner (the look of the screens is a product decision).
      Sent to the owner on 2026-11-29 (`docs/screens.png`); awaiting an answer.
**Verification:** `firmware/scripts/test.sh`; images under `firmware/core/test/data/screens/` · **Dependencies:** FW3.2 · **Size:** M

#### FW3.4 🤖 Core: the level comes from the buttons
**What:** `app_core` takes button edges and emits display commands; a level set by the rider with a button is a
"rider" decision for `level_trust`; Cycling Power is sent in the product build without Matter; the Home mapping
stays in the core for the optional track but is not wired in.
**Acceptance:**
- [x] Scenario tests: full workout with the level changed by buttons mid-ride (power follows from the next
      notification); start of ride with a stored level (power from the first second, prompt shown); first boot with no
      level (no power until a press); 12-minute pause; battery draining; crash loop → safe mode (cadence only,
      display shows a notice).
- [x] "Cadence is never blocked" holds in every scenario, including: display commands failing, button events flooding
      the queue, a button stuck pressed for an hour.
- [x] Level persistence unchanged: stored 10 s after the last change, only above 3.4 V.
- [x] The plausibility cap default moves from 350 W to 500 W for 30 s (level 16 at 90 rpm is already 330 W), and a
      press while a prompt is shown confirms the level without changing it.
**Verification:** `firmware/scripts/test.sh` (coverage gate) · **Dependencies:** FW3.1–FW3.3 · **Size:** M

#### ✅ Checkpoint FW3-core
- [ ] Core tests green with the coverage gate; the owner has seen the screen images and agreed (or asked for changes).
      Core side done 2026-11-29 (FW3.1–FW3.4 merged, each independently reviewed). Waiting for the owner's view on the screens.

#### FW3.5 🤖 Adapter: buttons
**What:** two GPIO inputs (D1, D2; D3 reserved) with internal pull-ups, both edges, the low-power SENSE mechanism,
ISR timestamps, events to the queue. Same pattern as the reed adapter.
**Acceptance:**
- [x] Simulator test (`gpio_emul`): 500 presses with bounce on each button arrive in order with ISR timestamps; a
      button held for a simulated hour produces no further edges; both buttons together are seen as two edges.
- [x] The generated devicetree shows pull-ups and the SENSE mask for both pins; release and debug builds pass the UF2
      check; the pin-safety check (P0.14) still passes.
**Verification:** `firmware/scripts/test_zephyr.sh`, `firmware/scripts/build.sh ble_only release` · **Dependencies:** FW3.4 · **Size:** S
> Deviation from U30: the adapter does not rate-limit; a chattering line is bounded by the event queue (overflow dropped and counted) and a work item re-posts the level after a dropped edge.

#### FW3.6 🤖 Adapter: display
**What:** SSD1306 over I2C (`i2c1`, D4/D5) through Zephyr's display driver: write the core's framebuffer, set
contrast (full/dim), blank and unblank (sleep). All calls bounded in time; an absent or failing display is counted
and ignored.
**Acceptance:**
- [x] Simulator test with a fake display device: frames reach the device byte-exact; blank/unblank and contrast
      calls follow the core's commands; an I2C error on every call leaves the application running and cadence
      notifications on time (D-cases in the architecture).
- [x] The display is written from a thread or work item that cannot delay the reed timestamps or the 1 Hz
      notifications: worst-case frame time measured from the driver and documented.
- [x] Release and debug builds pass the UF2 check; flash and RAM growth reported.
**Verification:** `firmware/scripts/test_zephyr.sh`, both builds · **Dependencies:** FW3.4 · **Size:** M

#### FW3R 🤖 Hardening, efficiency and Apple-first polish (added 2026-11-30)
**What:** before first light, make the firmware reference quality: measured efficiency (display first), deeper
tests (mutation campaign, fuzzing, static analysis), Apple guideline compliance and an Apple-like look on the
device's own screen. Packages and their status: [`fw3r.md`](fw3r.md).
**Acceptance:**
- [ ] Every optimization has before/after numbers in `docs/perf-ledger.md`; neutral or worse changes were reverted.
- [ ] Mutation campaign over the core: every surviving mutant is either killed by a new test or listed as equivalent.
- [ ] Fuzz targets and static analysis run in CI without findings.
- [ ] Each package independently reviewed; all suites, all builds and CI green; a release-candidate UF2 exists.
**Dependencies:** FW3.1–FW3.6 · **Size:** several S/M packages

#### FW3.7 🧑 Solder the display and the two buttons
> 2026-11-30: built on a solderless breadboard instead (the XIAO and the display have header pins; male-male jumpers,
> the top blue rail is the common ground). Same nets as below. Continuity checks passed; photos taken before power.
**What:** per `docs/build-guide.md`: display to 3V3, GND, D4 (SDA), D5 (SCL); button UP between D1 and GND; button
DOWN between D2 and GND. USB unplugged while soldering. No battery yet.
**Acceptance:**
- [x] Continuity checks from the guide pass (no short between 3V3 and GND; each button closes its pin to GND only
      while pressed).
- [x] A photo of both sides of the assembly is taken before power is applied.
**Dependencies:** none (can be done while FW3.1–FW3.6 are written) · **Size:** S

#### FW3.8 🤖🧑 First light: bench build with the real display and buttons (experiment X8)
> 2026-11-29: the bench build with the display and button adapters runs on the board with nothing soldered: flashed
> without the RESET button, the absent display is reported once and ignored, cadence over Bluetooth is unaffected,
> no power is sent while no level is set. The items below need the display and buttons.
> 2026-11-30, first light on the breadboard: panel found at boot, ride screen sharp, no flicker, right way up; both
> buttons change the level (owner). Console over 3 min: disp_err 0, render_mismatch 0, events lost 0, 78 button
> events, press -> frame 170 ms for a held press (debounce 20 ms + chord window 150 ms, as designed), stk_app
> 1052/3072, stk_disp 824/2048.
> 2026-11-30, FW3.8 run with the owner: 1 -> 16 -> 1 by single presses, twice, exact every time (60 presses); INFO
> after both held 2 s, gone after 10 s; both held 10 s -> UPDATE IN 5..1 -> the bootloader drive appeared; debug
> build: dark when idle, first press only wakes, second steps the level, dims then goes off, a press wakes with the
> level kept. disp_err 0, events lost 0 throughout. The owner chose the right button as "+" (D1 wired to it).
> Left for FW3.9: cadence rate while pressing (needs the Watch connected).
**What:** flash the bench build (simulated pedalling, real display and buttons).
**Acceptance:**
- [x] The display shows the ride screen from the 3V3 rail without flicker; contrast full/dim is visible; it blanks
      60 s after the simulated ride stops and wakes on a button.
- [x] Each button changes the level by exactly one per press over 50 presses; hold-to-repeat works; both-buttons
      information screen works; both held 10 s restarts into the update mode and the drive appears.
- [ ] The console log shows no display errors; cadence notifications stay at 1 Hz while buttons are pressed rapidly.
**Dependencies:** FW3.5–FW3.7 · **Size:** S · **Risk:** R2, R5

#### FW3.9 🧑🤖 Watch with power (experiment X3, continued)
**What:** with the bench build and a level set by the buttons, record what the Apple Watch does.
> 2026-11-30, first run: the Watch found "Xbike" under Health Devices only while the bench build was pedalling (the
> debug build stays silent when idle, by design). It connected (CONNECTED shown), shows cadence, and shows power
> once a power view is switched on in the Indoor Cycle workout views (Workout -> ... -> Workout Views); power follows
> the level set with the buttons (owner: "power changes with the level"). A Mac listener on a second link at the
> same time got CPS 32 W at level 1 and 0 W in the pauses. The Watch chose 600 ms intervals, latency 1, when idle.
> In a pause the bench build sends 0 W and the Watch shows 0. The Watch ended the link itself when the workout
> ended (reason 0x13) and reconnected for the next one. Once the Watch link dropped with a supervision timeout
> (0x08) 4 s after a second link (the Mac listener) closed; not seen with the Watch alone, watch for it on rides.
> Not yet recorded: what the Watch shows when no CPS is sent while cadence continues (`Suppress`, the default for
> "power unknown"); needs a board in NO_LEVEL or CONFLICT.
**Acceptance:**
- [ ] Recorded: the Watch shows power; it changes when the level is changed with the buttons; what it shows when
      power stops (no level) while cadence continues; whether it keeps the connection outside a workout.
- [x] The "power unknown" policy is chosen and written into the architecture (5.2). (2026-11-30: `Suppress`, the owner's choice)
**Dependencies:** FW3.8 · **Size:** S

#### FW3.10 🧑🤖 Pulse board: what each pin does
> 2026-11-29: the board is out of the console. Its 4-pin header is marked `+ E O −` and plugged into the console's
> main board at a socket marked `− O E +`; a separate single black wire runs from pin `O` towards the FitShow module.
**Acceptance:**
- [x] Photos of both sides of the pulse board and of the console socket.
- [x] Continuity with the board unpowered (2026-11-29): the single black wire is soldered directly to pin `O` (a copy of
      the output for the stock Bluetooth module, not needed); `E` to `−` silent, so `E` is not ground but an input
      (probably enable); `+` to `−` silent (no short).
- [ ] On the device (female jumper wires, USB power): `+` to 3V3, `−` to GND, `O` to D6, `E` per the result above;
      the debug build logs every edge on D6; current measured in series with `+` with hands off and on.
      2026-11-29: done on the bench (see findings "Grip pulse board on the bench"): `E` active-high enable, `O`
      open-collector, a steady 10 Hz pulse train while hands are on; no heartbeat found yet. Current not measured.
**Dependencies:** none · **Size:** S · **Risk:** R14

#### FW3.11 🧑 Take the pulse board out of the console
> Done 2026-11-29 by the owner (the board came off the main board's socket; the grip wires stay on it).
**What:** cut or desolder only the three `CN1` wires, **at the console end**, leaving them as long as possible on the
pulse board. The grip wires on `CN2` stay soldered. Tape a flag on each `CN1` wire: `+`, `GND`, `OUT`.
**Acceptance:**
- [x] The pulse board with its grip wires and three flagged `CN1` wires is free; continuity from each grip plate to
      its `CN2` pad still beeps.
- [ ] All console parts are kept in a bag (main board, Bluetooth module, button strip, display glass, battery box).
**Dependencies:** FW3.10 · **Size:** S

> **Grip pulse, display only (owner's decision 2026-11-30).** Reverse engineering (`tasks/pulse-re.md`,
> `docs/findings.md` "Pulse board on the FitShow module, against the Watch") showed that neither the stock display nor
> the FitShow module measures the pulse; the board's `O` line carries an 8 slot/s stream whose zero-slot groups give a
> rough number (A = groups per minute, C = 480 / mean group interval in slots). The owner wants that rough number on
> our display, shown only now and then, and **never sent anywhere**: no Heart Rate service, no heart-rate field in any
> BLE frame, nothing for Health or the Watch, not in the journal. D6/D7 stay reserved for the pulse board.

#### FW3.12 🧑🤖 Pulse board alone on the device: is the slot stream still there?
**Status:** done 2026-11-30. Result: no. Alone, the board sends a fixed 10 Hz train with no beat in it; the slot stream
and its "zero groups" came from the FitShow module's 8 Hz grid beating against that train (`docs/findings.md`, "Pulse
board alone on the device"; recordings in `tools/hil/data/`). The pulse tasks are replaced by the touch celebration
(FW3.13, FW3.14, FW3.17).
**What:** fail-fast check before any code. The 125.000 ms slot grid was recorded only with the FitShow module
connected; it may come from the module (its own clock and pull-up), not from the board. Record `O` with the board
powered and enabled by our device alone (FitShow and console unplugged), with the internal pull-up and then with an
external 4.7 kΩ to the board's `+`, hands off / on at rest / after 30 squats, Watch running.
**Acceptance:**
- [x] Recordings committed under `tools/hil/data/` with a note of the wiring. (Analysed with scripts in the session;
      `pulse_analyze.py` was not extended, since the slot decoder turned out to be moot.)
- [x] Decision written in `tasks/pulse-re.md`: the stream exists without FitShow (go on with FW3.13), or our device
      must imitate the module's polling (what was learned is written down, a new task is added), or there is no usable
      signal (FW3.13, FW3.14, FW3.17 dropped, owner informed).
**Dependencies:** none · **Size:** S · **Risk:** R13

#### FW3.13 🤖 Core: `grip_touch` (hands on the grips, once per 10 minutes)
**Owner's decision 2026-11-30:** the grips stay useful as a touch sensor. No pulse and no distance, speed or ODO on the
display (on an exercise bike they are invented numbers).
**What:** pure, test-first. Input: `O` edges with timestamps. While hands are on, the board sends a ~2 ms low every
~100 ms; with hands off the line stays high (`tools/hil/data/pulse-2026-11-30-board-only.log`). `grip_touch` reports
"touched" once both hands have held for 1 s (at least 8 pulses with spacings of 80–130 ms), and "released" after 1 s
without a pulse. A celebration is due on a touch only if none was shown in the last 10 minutes (cooldown counted from
the last celebration, 600 s, a constant).
**Acceptance:**
- [x] Tests replay the committed board-only recording: every real hold gives exactly one "touched"; the 330–560 ms
      contact glitches inside a hold give no new "touched"; hands off gives none.
- [x] Cooldown: touches at 0, 5 and 11 minutes give celebrations at 0 and 11 minutes only; equal or backward timestamps,
      a flood of edges and a stuck-low line never crash or emit; coverage ≥ 95 % lines.
**Status:** done 2026-11-30 (`grip_touch`, 100 % line coverage, `fuzz_grip`; the replay finds 7 holds, 7 touches). DECISION after review: the cooldown starts only when the animation is actually shown (`GripTouch::celebrated`).
**Dependencies:** FW3.12 (recording) · **Size:** S

#### FW3.14 🤖 Celebration animation on the display
**What:** the adapter feeds D6 edges to `grip_touch` (D7 drives `E` high only while a ride is active; with the board
off no edge is processed). When a celebration is due, the ride screen is replaced for about 2 s by a short animation of
two raised hands (our own pixel art for 128×64, 3–4 frames; not a copied emoji glyph), then the ride screen returns.
Nothing about the grips leaves the device: no Bluetooth field, no journal entry.
**Acceptance:**
- [x] Simulator test: an emulated pulse train on D6 during a ride shows the animation once; a second hold within
      10 minutes shows nothing; D7 is HIGH only while ACTIVE.
- [x] Golden images of each animation frame; the owner agrees with the look (2026-11-30, demo build on the bench).
- [x] A test proves the GATT table and the CSC/CPS frames are identical with and without grip activity.
**Status:** built 2026-11-30: 4 frames (rise, up, joy A/B), 8 steps of 250 ms, ride screen back at 2.0 s; 9 frames per celebration (`docs/perf-ledger.md` 9); `CONFIG_XBIKE_GRIP` on D6/D7, the probe moved to `build.sh <config> probe`. Waiting for the owner's look on the device (FW3.17).
**Dependencies:** FW3.13, FW3.6 · **Size:** M

#### FW3.17 🧑🤖 Celebration on the bench
**What:** the device with the real board and grips: hold the grips during a simulated ride.
**Acceptance:**
- [x] The animation plays within about 1–2 s of taking hold; not again before 10 minutes; never with hands off.
      (2026-12-02, bench build 08fe421 on the breadboard with the real grips: all three confirmed by the owner;
      877 grip edges handled, 0 lost events, 0 display errors.)
- [ ] The board's current with `E` high and hands off is measured and written in `docs/findings.md` (R14).
**Dependencies:** FW3.14 · **Size:** S

#### FW3.18 🤖 Digit 4 readable in the medium numerals
**Owner's report 2026-11-30:** on the device the medium "4" (cadence, power) shows no counter: the closed triangle
fills solid white at 10 x 15 with a 3 px pen.
**What:** the open form of 4 (left stem, crossbar, right stem) in both numeral sizes (they share their strokes).
**Acceptance:**
- [x] The medium and the large 4 show a clear gap between the stems above the crossbar; a generator test fails if
      any medium or large numeral has a solid lit block larger than its pen (4 x 4 for medium, 7 x 7 for large).
- [x] Goldens and `docs/screens.png` regenerated; the owner sees the new 4 on the device. (2026-11-30: superseded by
      typeface A, `docs/typography.md`, which the owner chose and approved on the device: "everything is clearly visible".)
**Dependencies:** none · **Size:** XS

**Work order for FW3.13, FW3.14, FW3.18 (2026-11-30).** Packages: (A) FW3.18 font fix; (B) FW3.13 `grip_touch` core;
(C) FW3.14 the hands animation in `ui_model`/`screen_render` plus app integration and the D6/D7 adapter. A and B run
in parallel; C after both (it shares the glyph generator and the goldens with A and uses B's interface).
Performance budget for C, checked by host tests: the animation sends at most one frame per animation step (no
frame between steps), no deadline or wake-up while the display is off or the device is idle, and a grip edge costs
one event with no frame unless a celebration starts.

#### FW3.15 🤖 Reed input without the console
**Status:** done 2026-11-29 (host and simulator tests; the board check is in FW5.3).
**What:** the device provides the reed pull-up itself: internal pull-up on D0; when the line stays closed (magnet
resting on the reed) for more than a few seconds, the pull-up is switched off and the line is sampled briefly once
per second until it opens. Core logic for the switching decision, adapter for the pin.
**Acceptance:**
- [x] Core tests: normal pulses unaffected up to 250 rpm; a parked magnet leads to "sampling" mode; the first
      revolution after leaving it is counted (seen at most 1 s late) and cadence has no spike. (Host tests of
      `src/adapters/reed/pullup_policy.h` in `firmware/app/tests/host`, fed through the core's debounce, crank and
      cadence.)
- [x] Simulator test with `gpio_emul`; documented average current with the magnet parked (estimate, measured in FW5.3).
      (`tests/reed` with the pull-up, `tests/reed_console` without; about 0.4–0.5 µA, architecture 5.1, R14–R17.)
**Dependencies:** none · **Size:** S · **Risk:** R16

#### FW3.16 🤖 Documents and wiring for the console-free design
**What:** after FW3.10 confirms the pins: architecture (pulse board, reed pull-up, new corner cases), build guide
(checks, desoldering, wiring of the pulse board, reed straight to the device), wiring diagram, README.
**Acceptance:**
- [ ] The diagram shows the pulse board on D6/D7/GND with its measured pin names; the Y adapter is gone.
- [ ] All links resolve; nothing in the documents still says the console stays on the bike.
**Dependencies:** FW3.10 · **Size:** M

#### ✅ Checkpoint FW3 = the whole interaction works on the desk
- [x] Level from buttons, screens, cadence and power on the Watch, all from USB power without the bike.
      (2026-12-02, re-checked with typeface A and the grips: buttons 1–16, dim and wake, Watch cadence and power
      following the level, 0 W in pauses.)
- [x] Taking hold of the grips plays the celebration animation, at most once per 10 minutes (FW3.14, FW3.17); no pulse
      is shown or sent anywhere.
- [ ] The owner has used it for a simulated ride and agrees with the behaviour (brightness, timeouts, prompt).

### Stage FW4. On the bike (USB power first)

#### FW4.1 🧑 Reed and grips connected to the device (console removed)
**What:** per the build guide: the console is unplugged and stored; the reed half of the red plug goes straight to
the device (signal through 1 kΩ to D0, the other wire to GND; the reed switch has no polarity); the grip cable stays
on the pulse board inside the box.
**Acceptance:**
- [ ] Continuity checks from the guide pass.
- [ ] Photos of the connection and of the stored console parts.
**Dependencies:** checkpoint FW3 · **Size:** S

#### FW4.2 🤖 Product build with the real reed input
**What:** the debug build (real reed, real display and buttons) on the bike, powered from the Mac over USB.
**Acceptance:**
- [ ] Each pedal revolution is one count: 100 slow revolutions counted by hand equal 100 on the device.
- [ ] The display wakes on the first pedal turn; advertising starts after two revolutions.
- [ ] The magnet parked on the reed switch for 10 minutes produces no events.
**Dependencies:** FW4.1 · **Size:** S · **Risk:** R8

#### FW4.3 🧑🤖 Comparison with the console
**Acceptance:**
- [ ] At about 60, 80 and 100 rpm, cadence on the device and on the Watch matches the console within ±2 rpm.
- [ ] No extra or lost revolutions over a 10-minute ride (device counter against the console's count where shown).
**Dependencies:** FW4.2 · **Size:** S

#### FW4.4 🧑 A real workout
**Acceptance:**
- [ ] A 30-minute Indoor Cycle workout with level changes by the buttons is saved in Health with cadence and power.
- [ ] A pause longer than 10 minutes in the middle: the Watch reconnects when pedalling resumes (R9).
- [ ] Both watches, one after the other.
**Dependencies:** FW4.3 · **Size:** S

#### FW4.5 🤖🧑 Enclosure
**What:** a printed box for the board, display, two button caps and (later) the battery; mounting by the knob.
**Acceptance:**
- [ ] Display readable and both buttons reachable while pedalling; USB-C accessible; not sealed air-tight.
- [ ] Model files and print settings in the repository.
**Dependencies:** Q13 (where it sits), FW3.7 · **Size:** M

#### FW4.6 🧑🤖 Coast-down estimates in shadow mode (experiment X7)
**What:** during real rides the device logs every coast-down estimate next to the level in use.
**Acceptance:**
- [ ] A way to read the log from the Mac (diagnostics over Bluetooth) and a script that tabulates estimate against
      level.
- [ ] After the first week: the table is in `docs/coast-accuracy.md`.
**Dependencies:** FW4.4 · **Size:** S

#### ✅ Checkpoint FW4
- [ ] Cadence matches the console within ±2 rpm; real workouts with power are in Health; the box is on the bike.

### Stage FW5. Battery and first release

#### FW5.1 🧑 Solder the battery (⚠️ polarity) ✅ done 2026-12-02
**Acceptance:**
- [x] Polarity measured with the multimeter before soldering; red to BAT+, black to BAT−; no short between the pads.
- [x] The device runs without USB; the charge LED lights with USB.
**Notes:** the first battery joint was bad and was resoldered. A wiring slip put 5 V reversed on the display and
killed one SSD1306 panel; the XIAO, grips and reed survived. Lesson: check 5V↔GND and 3V3↔GND with the meter
before every first power-up.
**Dependencies:** checkpoint FW4 · **Size:** S · **Risk:** R1

#### FW5.2 🧑🤖 Battery reading and charging (mostly done 2026-12-02)
**Acceptance:**
- [ ] The device's reading differs from the multimeter by ≤ 0.05 V at three voltages (not verified: the pads were closed
      in before a simultaneous reading; known gap); the charging state is correct (`charging 1` confirmed).
- [x] Charges to full (4177 mV after rest) and runs the board without USB, confirmed 2026-12-03.
- [x] Charge current decided (Q14: 100 mA, default y) and applied; the battery symbol and "LOW BATTERY" checked at
      least once (LOW BATTERY shown on hardware with the `batdemo` variant).
**Dependencies:** FW5.1 · **Size:** S

#### FW5.3 🧑🤖 Sleep current (experiments X6 and X8) (open: no microamp meter, Q4 default no)
**Acceptance:**
- [ ] Release build, display asleep, Bluetooth off: current on the battery side measured and recorded with the
      method. Target ≤ 30 µA plus the display's sleep current.
- [ ] Display current measured when on at full brightness and dimmed; the battery budget in the plan is replaced by
      measured numbers.
- [ ] Reed pull-up (FW3.15, architecture 5.1, R14–R16), cannot be observed in `gpio_emul`: with an oscilloscope on
      D0, at the park moment the edge interrupt goes off before the pull-up (no PORT event, no glitch; the pin is
      never driven); at each sample and at unpark the line settles within the 100 µs, also with a 1 nF load added
      to D0; the average current with the magnet parked is measured against the 0.4–0.5 µA estimate; in System OFF
      with the magnet on the reed no current flows through D0.
**Dependencies:** FW5.1 · **Size:** S · **Risk:** R3, R10

#### FW5.4 🤖🧑 Robustness on hardware
**Acceptance:**
- [ ] Watchdog: a deliberately stalled app thread resets within 60 s and the reason shows in diagnostics.
- [ ] Storage: the level survives a power cycle and a firmware update.
- [ ] Start below 3.30 V goes straight to power-off without starting the radio (bench supply or a drained cell).
- [ ] Test bench: 10 000 revolutions at varying cadence from the pulse generator: 0 lost or extra.
- [ ] A fuzzing target for the Bluetooth codecs and the coast estimator runs 60 s in CI without a failure.
**Dependencies:** FW5.1 · **Size:** M

#### FW5.5 🧑🤖 Two weeks of real use
**Acceptance:**
- [ ] Battery voltage logged across two weeks; projected life per charge ≥ 1 month.
- [ ] No resets, no lost workouts; the shadow-mode table updated.
**Dependencies:** FW5.2–FW5.4 · **Size:** S

#### ✅ v1.0.0-rc.1 published (2026-12-02)
Pre-release `v1.0.0-rc.1` on GitHub from ad37323 (`main` fast-forwarded; CI green on all six jobs). Hardware
checklist (`docs/releasing.md`) on the breadboard prototype on the bike, release image: UF2 by copy and double RESET
to the bootloader (needs a fast double press); cadence and power on the Watch with a 12-minute pause; level 5
survived the update; display, buttons, grips and the real reed. Open for the final `v1.0.0`: battery reading and
LOW BATTERY on hardware, sleep current (FW5.1–FW5.3).

Perfboard prototype (2026-12-02): XIAO soldered directly with the battery wires first, display, buttons, 1 kΩ, reed
and grip headers. Checked step by step: display (`disp_err=0`), buttons 2→4→2 with no lost events, 34 reed edges
with no loss, grips and the celebration, Watch cadence and power on the release image. `docs/build-guide.md` and
`docs/perfboard.svg` still show the old frame (rotated 180°) and female sockets.

#### ✅ v1.0.0 prepared (2026-12-02)
Everything for the final `v1.0.0` except the tag: `CHANGELOG.md` has the `[1.0.0]` section, `docs/releasing.md`
records the results. The version comes from the tag (`release.yml` strips the `v` and passes it as
`XBIKE_FW_VERSION`); no file holds it. Checked on the perfboard prototype with the 1500 mAh LiPo: runs from the
battery without USB, charging at 100 mA, display, buttons, reed, grips, Watch cadence and power, LOW BATTERY with
`batdemo`. Open: battery reading against the multimeter (not verified, known gap) and sleep current (not measured, a known gap).
Also in this release: `flash.sh` waits for the drive and retries the copy.

#### FW5.6 🤖 Release v1.0.0 (released 2026-12-02)
**Acceptance:**
- [x] The hardware checklist in `docs/releasing.md` is done; `CHANGELOG.md` updated; tags `v1.0.0-rc.1` and `v1.0.0`
      pushed; the release workflow publishes the checked UF2 with checksums.
**Dependencies:** FW5.5 · **Size:** S

#### ✅ Final
- [ ] All goals of plan section 1 are met.

### Optional track: Apple Home (parked)

Not scheduled. See plan section 11. If it is taken up, the first task is the feasibility experiment: Nordic's
Matter sample with our flash layout on this board, size recorded, pairing in Home, and one hour of Bluetooth and
Thread together. Only a "go" there leads to further tasks.
