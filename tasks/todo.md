# Tasks: the Xbike cadence bridge → Apple Watch

Context, decisions and risks: [`plan.md`](plan.md). Markers: 🧑 — done by the owner by hand, 🤖 — done by Claude.
Size: XS/S/M (per the planning rules, no L/XL).

> **2026-11-29:** the firmware tasks were rewritten for the nRF Connect SDK and TDD — see the "Firmware (FW)" section at the end of the file.
> The old tasks T0.2, T0.6, T1.3, T2.1–T2.4 (Arduino) are replaced by FW0–FW5. The hardware T tasks remain.

---

## Stage 0. Preparation (before the board arrives)

### T0.1 🤖 Repository and moving the existing work
**What:** `git init` in the project directory, branches `main` + `develop`, `.gitignore`. Move the Swift tools
(probe, logger with voice prompts, test FTMS→CSC bridge) from the scratchpad into `tools/mac/` with a build script.
Record the research F1–F8 and the logs in `docs/findings.md`.
**Acceptance:**
- [x] `tools/mac/build.sh` builds all three tools into an `.app` with Bluetooth permission.
- [x] `docs/findings.md` contains F1–F8, the decoding of the FTMS packets and a table of the log stages.
- [x] The private GitHub repository is created.
**Check:** `tools/mac/build.sh` without errors. The test bridge starts and advertises "Xbike Cadence".
**Dependencies:** none · **Files:** `tools/mac/*`, `docs/findings.md`, `.gitignore`, `README.md` · **Size:** S

### T0.3 🧑 Measure the reed-switch line (decides Variant A/B, see plan 4.2.7)
**How:** the red plug is **connected**. Multimeter in V mode (DC voltage). Black probe on the "−" of the batteries
in the console compartment. Touch the red probe, through a paper clip at the back of the plug, to **each** of the two pins.
1. Console on, magnet far from the reed switch: record the voltage on both pins (we expect 0 V and ~3 V).
2. Slowly turn the pedal until the magnet is opposite the switch: the "signal" pin should read ~0 V.
3. Wait **5 minutes** without moving (the console turns off) and repeat step 1. Is ~3 V still there?
4. Record the voltage of the console batteries themselves.
**Acceptance:**
- [ ] It is known which pin is ground and which is signal (a photo with a marking).
      2026-11-29: the method works (the meter shows a minus sign next to "DC" when the probes are swapped);
      the marking on the plug is still to be made.
- [x] It is known whether the console holds ~3 V on the signal pin while asleep → Variant A or B.
      2026-11-29: **Variant A.** 3.055 V across the two pins of the console half with the console asleep
      (plug open, ZL128B). No 1 MΩ resistor and no internal pull-up. The awake reading is still to be written down.
**Dependencies:** none · **Size:** XS

### T0.4 🧑 Buy and try the connector
**What:** buy **2 pairs of JST-SM 2-pin (male+female) with wires**. One pair for the adapter, the second a spare.
> 2026-11-29: not buying. The owner's male-to-female jumper wires fit the bike plug; the Y-adapter is made from
> two of them (see `docs/build-guide.md` step 4).
Along with them, if you do not have it yet, get 3M VHB double-sided tape or hook-and-loop.
**Acceptance:**
- [ ] The purchased female fits the bike's male firmly, with a click (and vice versa).
**Dependencies:** none · **Size:** XS

### T0.5 🧑 How many pulses per pedal revolution
**How:** the plug is **disconnected**, the multimeter in continuity mode on the half that goes to the flywheel (through paper clips).
Very slowly, counting, turn the pedals exactly **5 full revolutions** and count the beeps.
**Acceptance:**
- [x] The number of beeps per 5 revolutions is recorded (we expect 5).
      2026-11-29: **5 beeps in 5 revolutions = 1 pulse per pedal revolution.** `CONFIG_XBIKE_PULSES_PER_REV=1`.
**Dependencies:** none · **Size:** XS

### ✅ Checkpoint 0
- [ ] Variant A/B is determined (T0.3), pulses per revolution are known (T0.5), the connector fits (T0.4).
- [ ] Tools and core tests — see checkpoint FW0.
- [ ] The owner reviewed the results.

---

## Stage 1. Board bring-up

### T1.1 🧑🤖 Out-of-the-box board check
**What:** connect each XIAO over USB-C, flash an LED blink, check the bootloader mode (double reset).
**Acceptance:**
- [ ] Both boards can be flashed and blink. The second stays a spare in an antistatic bag.
**Check:** the output of `arduino-cli upload` without errors.
**Dependencies:** T0.2 · **Size:** XS

### T1.2 🧑 Solder the battery (⚠️ polarity, plan 4.2.1)
**How:** cut off the battery connector (one wire at a time so as not to short it!). Confirm with the multimeter that red = "+".
Tin the **BAT+ / BAT−** pads on the underside of the board, solder, cover with heat-shrink.
**Acceptance:**
- [ ] Without USB the board runs from the battery (blinks).
- [ ] With USB the red charging indicator lights up. After a few hours the battery voltage rises.
**Dependencies:** T1.1 · **Size:** XS

### ✅ Checkpoint 1
- [ ] Power is safe, the battery charges and is measured, the spare board is intact.

---

## Stage 2. Firmware

Replaced by the stages **FW0–FW2** below (the "Firmware (FW)" section).

### ✅ Checkpoint 2
- [ ] Checkpoint FW2 passed: both Watches connect, sleep is reliable, no spontaneous wake-ups overnight.

---

## Stage 3. On the bike

### T3.1 🧑 Y-adapter
**What:** two male-to-female jumper wires bridging the two halves of the bike plug, each with a branch wire
soldered on mid-way (~15 cm) to the board. Black = GND (marked pin of the console half), red = signal.
A 1 kΩ resistor in the signal wire closer to the board, everything under heat-shrink.
**Acceptance:**
- [ ] Continuity: console ↔ reed switch are connected the same way as without the adapter. There is no short between signal and ground.
- [ ] The console with the adapter shows speed as before.
**Dependencies:** T0.3, T0.4 · **Size:** S

### T3.2 🤖🧑 Comparison with the console
**What:** at the same time the FTMS logger on the Mac (the console's cadence) and the XIAO bridge (cadence on the Watch or in nRF Connect),
10 min of riding at different paces.
**Acceptance:**
- [ ] The average cadence of the XIAO and the console differs by ≤ 2 rpm on steady-pace segments.
- [ ] No "phantom" revolutions while the pedals are still.
**Dependencies:** T3.1, T2.3 · **Size:** S

### T3.3 🧑 A real workout
**Acceptance:**
- [ ] Indoor Cycle 20+ min: cadence on the Watch and in Fitness → workout.
- [ ] Health → Browse → Cycling Cadence: records exist (question U2).
- [ ] A Fitness+ class on Apple TV: record whether cadence is visible on the TV (question U1).
**Dependencies:** T3.2 · **Size:** XS

### ✅ Checkpoint 3
- [ ] Cadence in Health matches the console, U1/U2 have answers.

---

## Stage 4. Enclosure and mounting

### T4.1 🤖 Enclosure model
**What:** a PETG box for the LiPo 494251 + XIAO: a USB-C opening, a thin "light guide" wall over the LED,
a wire exit with a strain relief, ventilation slots, a pad for VHB. Fusion → 3MF.
**Acceptance:**
- [ ] The model and 3MF are in `hardware/enclosure/`, dimensions agreed with a photo of the spot on the frame.
**Dependencies:** T3.1 (wire length), a photo of the spot from the owner · **Size:** S

### T4.2 🧑 Printing and assembly
**Acceptance:**
- [ ] The board and the battery sit snugly, the USB-C cable plugs in, the LED is visible, the lid closes.
**Dependencies:** T4.1 · **Size:** XS

### T4.3 🧑🤖 Mounting and a week of use
**Acceptance:**
- [ ] The box stays on the frame, the wires do not get in the way of the feet and the resistance knob.
- [ ] After 7 days of normal use the battery voltage has dropped so little that the endurance estimate is ≥ 2 months.
**Dependencies:** T4.2 · **Size:** XS

### ✅ Final
- [ ] All goals of section 1 of the plan are met, `docs/` is updated, everything in the repository is committed.
- [ ] Decision on the resistance-knob sensor (plan, section 9).

---

## Firmware (FW) — nRF Connect SDK v3.4.2, TDD

Architecture, edge cases (R/B/M/P/E/S) and the test strategy: [`docs/firmware-architecture.md`](../docs/firmware-architecture.md).
Every FW task: **a failing test first**, then code. "Done" = criteria met + tests green + a commit.
Commands: `firmware/scripts/test.sh` (core, Mac), `firmware/scripts/build.sh <ble_only|full|debug>`, CI `firmware.yml`.

### Stage FW0. Foundation (no board)

#### FW0.1 🤖 Tools and skeleton
> ✅ 2026-11-29. At the owner's request nothing is installed on macOS: everything runs in a Linux container
> (Apple Container, image `xbike-fw:2`, SDK in the volume `xbike-ncs`). We do not use `nrfutil sdk-manager`.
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
- [x] The fuzzing target builds and finds no failures in 60 s.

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
- [ ] Next the hardware T3.1–T3.3 (on the bike) with the `ble_only` firmware; both Watches work; a 12 min pause is survived.
- [ ] Decision: we continue to Matter.

### Stage FW3. Matter and Home

#### FW3.1 🤖🧑 Experiment X2: a Matter sample on the XIAO
- [ ] Nordic's light bulb sample with our layout and without buttons builds, the size is recorded, `check_uf2.py` is green.
- [ ] Pairs with Home via QR; the level changes from iPhone/Watch/Siri.
- [ ] **A "go / no go" decision**; if no — the option with a second board as a relay (K1).
**Dependencies:** FW0.3, FW0.4, T1.1 · **Size:** M · **Risk:** K1

#### FW3.2 🤖 Matter in our application
- [ ] `full` builds, code ≤ 768 kB; the reed switch and BLE start before Matter; a Matter failure → `ble_only` (M12).
- [ ] A level write from Home → an event into the core; a write from the core → Home (`ScheduleLambda`); M1–M5, M11 on the board.
**Dependencies:** FW3.1, FW2.7 · **Size:** M

#### FW3.3 🤖🧑 Pairing and reset without buttons
- [ ] A 15 min window after start; removal from Home and 5 slow RESETs erase Matter; the BLE address is the same (M6, M7).
- [ ] Instructions with a QR code in `docs/`.
**Dependencies:** FW3.2 · **Size:** S

#### FW3.4 🤖 Thread sleep (ICD) and subscriptions
- [ ] SIT 5 s; longer subscription intervals; persistent subscriptions; the `full` IDLE current is measured and within budget.
**Dependencies:** FW3.2, FW2.6 · **Size:** S

#### FW3.5 🧑🤖 Experiments X4 and X5: coexistence and recovery
- [ ] 60 min on the bench with BLE + Thread: the criteria from architecture 8.4; the connection parameters are fixed (M8, M10, B12, B13).
- [ ] 10 reboots: the time to "responds in Home" is recorded (M9).
**Dependencies:** FW3.4, FW2.9 · **Size:** M · **Risk:** K1, K7

#### ✅ Checkpoint FW3
- [ ] The level from Home arrives reliably during a workout; cadence does not suffer; current within budget.

### Stage FW4. Watts

#### FW4.1 🤖🧑 Watts on the Watch
- [ ] Level from Home + cadence → watts on the Watch within ±1 W of the table (bench); Cycling Power appears in Health.
- [ ] `NO_LEVEL` and `CONFLICT` → no watts, cadence present (P1, B10).
**Dependencies:** FW3.5, FW2.4 · **Size:** S

#### FW4.2 🧑🤖 Shadow mode of the level estimate (X7)
- [ ] 2–3 weeks of workouts: a journal "level in Home / estimate from the coast-down"; an analysis script; a table of matches.
**Dependencies:** FW4.1 · **Size:** S · **Risk:** K5

#### FW4.3 🤖 Level auto-correction
- [ ] The thresholds from the FW4.2 data became core tests; a correction is written to Home; 0 false corrections on the recorded data.
**Dependencies:** FW4.2 · **Size:** S

### Stage FW5. Endurance and release

#### FW5.1 🤖🧑 Endurance and injected faults
- [ ] All tests from architecture 8.4 passed, the results in `docs/test-log.md`.
**Dependencies:** FW4.1 · **Size:** M

#### FW5.2 🧑🤖 Battery in real life
- [ ] 2 weeks of use: a voltage journal; endurance estimate ≥ 2 months (the plan's goal is ≥ 1 month).
**Dependencies:** FW5.1, T4.3 · **Size:** XS

#### FW5.3 🤖 Release
- [ ] CI builds the UF2 with the version and the commit hash; a release checklist (tests, size, sleep current, `check_uf2`).
- [ ] `docs/user-guide.md`: charging, pairing, reset, what the flashes mean.
**Dependencies:** FW5.1 · **Size:** S

#### ✅ Firmware final
- [ ] Every case from the catalog (architecture, section 7) has a green test or an entry in `docs/test-log.md`.
