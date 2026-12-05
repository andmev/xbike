# Xbike bridge: project history and knowledge

One document with everything learned so far: what the project is, how it got here, what was tried,
what failed and why, which decisions were taken, and what is still open. Written 2026-12-05, at
v1.0.0 plus enclosure v17.4. Detailed sources are linked in each section.

---

## 1. Goal

Get an inSPORTline Xbike Max (folding magnetic spin bike, manual 16-level resistance knob) into
Apple Health and Fitness+ with **real** data and an Apple-like experience: no app of our own, no
cloud, nothing to set up per workout. The Watch sees a standard Bluetooth cycling sensor and records
cadence and power in its own Indoor Cycle workout.

What "failure" means even if it technically works: battery that needs charging more than about
once a month, data in Health that differs from reality, or damage to the bike.

---

## 2. Timeline

| Date | Milestone |
|---|---|
| 2026-11-26 | Bike research: console, BLE module, logs of every button and knob position; Mac test bridge (FTMS → CSC) — Watch records "Avg Cadence 59 RPM". Reed switch found on the red 2-pin connector. |
| 2026-11-26 | Knob-sensing experiments with the iPhone magnetometer (phyphox): magnet fingerprints 16/16 static, failed live. |
| 2026-11-29 | Spin-down runs A, B, C with the iPhone gyroscope on the crank → measured power curve per level. Home/Siri (Matter) design written, then parked: display + buttons chosen; console removed. Repository made public with a clean history. |
| 2026-11-30 | Breadboard first light (XIAO + SSD1306 + buttons). Grip pulse reverse engineering → no heart rate; grips become a touch sensor for the "celebration". Typeface A approved. |
| 2026-12-01 | PCB rev 0.1 layout and routing (DRC 0). |
| 2026-12-02 | On the bike. Reed bounce fixed. Perfboard build. Level-1 default, 100 mA charging. v1.0.0-rc.1, then **v1.0.0**. |
| 2026-12-03 | Enclosure v17 → v17.4 (support-free, thinner). Battery confirmed charging to full and powering the board. |

---

## 3. What the bike really does (measured, 2026-11-26)

Source: [`findings.md`](findings.md).

- Console runs on 2×AAA; rear jacks SENSOR (flywheel reed switch) and PULSE (handlebar grips).
- BLE is a separate FitShow module (FS-BLE-V3X) on the console's UART. It advertises FTMS 0x1826
  plus vendor services.
- **Only cadence is real.** Speed = exactly 0.26 × cadence, "power" = 1.3 × cadence whatever the
  knob says, resistance field always 0. FTMS resistance/ERG commands answer "success" and do nothing.
- The knob is purely mechanical (cable to the brake magnets), clicks on each of 16 levels, a bit
  more than half a turn from LOW to HIGH. Return spring is at the brake, so the cable is not dangerous.
- Reed switch: open = OL, closed ≈ 2.6 Ω, **1 pulse per pedal revolution**. Line voltage 3.055 V
  awake / 3.038 V with the console asleep.
- Grip "heart rate" is unreliable (160 bpm at rest) and, as later found, the grip board carries no
  heart rate at all.
- GymKit is impossible (MFi/NFC). Fitness+ exposes no class cues and cannot set resistance.

---

## 4. Power without a power meter (2026-11-29)

Sources: [`findings.md`](findings.md), [`coast-accuracy.md`](coast-accuracy.md),
`tools/mac/experiments/spindown_*.py` and their data.

**Why:** Apple Health has no "resistance" field; the only way to get load into Health is power over
the Cycling Power service. Power = brake torque × crank speed, and the brake torque depends on the
knob level.

**Method: coast-down (spin-down).**
- An iPhone in a silicone case was taped flat to the crank arm (centre 75 mm from the axle);
  phyphox Gyroscope at 100 Hz, read live over phyphox remote access by a Python script that gave
  spoken instructions (macOS `say`, Ukrainian voice).
- Each trial: phone straight down, set the knob, spin the far pedal by hand, let go, record until
  stopped. Levels 12–16 were too heavy to spin by hand, so the pedals were spun at level 1 and the
  knob was flicked to the target during the coast; the analysis finds the moment the brake caught.
- Three runs × 2 tries × 16 levels (A ascending, B descending, C ascending).

**Model** (fitted in integral form, no numerical derivative):
`dω/dt = −(a_L + b_L·ω/(1+(ω/ωc)²)) − K·sin θ`
- `a` = constant friction, `b·g(ω)` = eddy-current brake that bends over towards a critical speed
  ωc ≈ 200 crank rpm (one ωc for the bike; physics: Wouterse 1991),
- `K = m·g·r / I` = the phone's own weight swinging on the crank. With m = 249 g phone + ~32 g case
  and r = 75 mm this gave the inertia **I = 2.03 kg·m² ±8 %** (18 coasts ≥ 3 revolutions).

**Result (watts):**

| Level | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 | 13 | 14 | 15 | 16 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 60 rpm | 21 | 22 | 24 | 26 | 28 | 31 | 34 | 37 | 42 | 47 | 55 | 64 | 72 | 91 | 119 | 166 |
| 80 rpm | 32 | 34 | 36 | 39 | 43 | 47 | 53 | 59 | 66 | 75 | 88 | 104 | 111 | 146 | 192 | 272 |
| 90 rpm | 37 | 40 | 43 | 47 | 51 | 56 | 63 | 70 | 79 | 90 | 106 | 125 | 133 | 176 | 232 | 330 |

- Repeatability between tries: ±1–4 % at levels 1–9, ±4–9 % at 10–16.
- Absolute accuracy about ±10–15 % (inertia, a warm brake is 10–14 % weaker, belt losses under load
  add 1–5 % that a coast-down cannot see).
- A level off by one costs +5…10 % at levels 1–9 and +15…40 % at 12–16.
- Knob play: on levels 10–11, turning down from above gave a 7–13 % stronger brake than turning up.
- The coefficients live in `firmware/core/data/levels.csv` and are compiled into `gen/power_table.h`.

**Lessons from the runs:**
- Run A used a fixed 8 s window and no known start angle: level 1 was cut off, levels 14–16 coasted
  less than half a turn, and the inertia spread was ±35 %. Fixes in B/C: adaptive window, retry of
  weak spins, 6 s setup pause, "phone down" start, knob flick for heavy levels.
- "Phone down" still left a steady ~35° phase offset (hand nudge), so the gravity phase is fitted
  freely on long coasts.
- "Levels 1–7 are almost identical" was true only at 30 rpm; at 80 rpm level 7 is 1.7× level 1.

---

## 5. How the level is known

### Tried and rejected
1. **Magnet fingerprints** (2026-11-26): magnets on the knob rim, iPhone magnetometer as a stand-in
   for a TLV493D. Layout designed with a dipole simulation (three 8×5 mm N52 magnets in thirds of
   the scale, different orientations, because three identical magnets 120° apart are rotationally
   ambiguous). Static test 16/16 correct; **live test with fast switching drifted 21–200 µT** →
   rejected as guesswork.
2. **Direct angle sensor on the knob** (AS5600/MT6701 on the axis, accelerometer on the rim) — the
   owner did not want an extra sensor; no ready-made knob with a sensor exists.
3. **Guessing the level from watts** — impossible: while pedalling, rider torque and brake torque
   balance, so the bridge only sees cadence.
4. **Apple Home / Siri via Matter over Thread** (2026-11-29): feasible on nRF52840 (Nordic supports
   BLE services next to Matter; Thread sleepy end device ~3.2 µA sleep; Matter Light ~700 kB fits
   without OTA). Percent phrasing was rejected; a Thermostat 1–16 was chosen in experiment X1
   (`tools/x1-home`, matter.js virtual device). **Parked** in favour of a display and buttons.
5. A manual web page: Safari on iOS has no Web Bluetooth.

### Chosen (v1.0.0)
- Two buttons ("+" right on D1, "−" left on D2) and a 0.96" OLED showing the level large.
- No stored level → **level 1, marked ASSUMED, power sent from it** (owner, 2026-12-02).
- **Coast checks in shadow mode:** when the rider stops, the deceleration between reed pulses is
  compared with the table. At 1 pulse/rev, 18 of 95 recorded coasts give an estimate (levels 1–8,
  all exact) and 9 give "heavy ≥ 12". Results are journaled only; two disagreements in a row are
  required for a CONFLICT once shadow mode is turned off.
- Power policy "Suppress": when power is not trustworthy, cadence continues and no power is sent.
  Plausibility cap 500 W for 30 s.

---

## 6. Hardware as built

Sources: [`build-guide.md`](build-guide.md), [`wiring.svg`](wiring.svg),
[`perfboard.svg`](perfboard.svg), [`../tasks/pcb.md`](../tasks/pcb.md), `hardware/`.

- **Parts:** Seeed XIAO nRF52840 (spare board doubles as a bench pulse generator), SSD1306 0.96"
  OLED at I2C 0x3C, two 12×12 mm tactile buttons, 1 kΩ resistor, the bike's SH601-M1 grip board,
  LiPo 1S 1500 mAh with protection circuit.
- **The stock console is removed** and kept; the bridge reads the reed switch directly and replaces
  the console. Nothing on the bike is cut.
- **Pins:** D0 reed (through 1 kΩ, internal pull-up) · D1 "+" · D2 "−" · D3 reserved · D4/D5 SDA/SCL
  (400 kHz) · D6 grip O · D7 grip E (also powers the grip board only while active) · 3V3 display and
  grip "+" · BAT+/BAT− pads on the back · 5V unused.
- **Prototypes:** breadboard (2026-11-30) → perfboard 80×60 with the XIAO soldered directly
  (2026-12-02). PCB rev 0.1: KiCad, 2 layers, 30 × 49.6 mm, display and buttons in front, XIAO on the
  back; fabrication not ordered.
- **Enclosure:** PETG, generated by a Fusion script. v17.4 is support-free, 30.7 mm thick, M3 screws,
  M4 nut pockets, 6 mm brim; v17.3 printed at about 51 g / 2 h 14 min.
- **Battery:** BQ25101 charger at **100 mA** (P0.13 LOW). The charger's safety timer ends before a
  1500 mAh cell is full (≈ 60–90 %); a full charge from empty needs a USB replug. No reverse-polarity
  protection, no temperature sensing (charge indoors only). Battery reading via a 1 MΩ/510 kΩ
  divider on P0.31; **P0.14 is always LOW** (HIGH can damage P0.31) — enforced by a gpio-hog and a CI
  check. Confirmed 2026-12-03: charges to full (4177 mV after rest) and runs the board without USB.

---

## 7. Firmware (v1.0.0)

Sources: [`firmware-architecture.md`](firmware-architecture.md), `firmware/README.md`,
[`../CHANGELOG.md`](../CHANGELOG.md).

- **Platform:** nRF Connect SDK v3.4.2, pinned (v3.5 drops OpenThread and the Partition Manager),
  board `xiao_ble`, built in a container; nothing is installed on the Mac. Flashing via the XIAO's
  UF2 bootloader (`firmware/scripts/flash.sh`), with a fixed flash layout guarded by `check_uf2.py`
  (code at 0x27000, storage 0xEC000, bootloader 0xF4000 untouched).
- **Structure:** a pure C++17 core (`firmware/core`: debounce, cadence, CSC/CPS codecs, power model,
  coast fit, level trust, battery, activity, journal, UI model, renderer) and thin Zephyr adapters
  (`firmware/app/src/adapters`). Build variants: release, debug, bench, probe, demo, batdemo.
- **Bluetooth:** CSC 0x1816 and Cycling Power 0x1818 sharing one counter, Battery 0x180F,
  Device Information, a read-only Diagnostics service (status, version, journal). Name "Xbike" in
  the advertising packet. No pairing. Up to 2 Watches.
- **Screen and buttons:** ride screen (level, rpm, W, Bluetooth, battery), LEVEL? prompt, LOW BATTERY,
  INFO (both buttons 2 s), restart into the bootloader (both buttons 10 s). Display dims while
  riding and turns off 60 s after the last activity.
- **Celebration:** two raised hands, 2 s, when both hands touch the grips for 1 s; at most once per
  10 minutes.
- **Power states:** IDLE (Bluetooth off, wake on reed or button) → ACTIVE after 2 pulses in 10 s →
  back to IDLE after 10 min without pulses. Battery: WARNING below 3.50 V (3 red blinks, LOW BATTERY),
  no flash writes below 3.40 V, System OFF below 3.30 V.
- **Reliability:** 60 s watchdog; crash loop (5 abnormal resets in 10 min) → safe mode, cadence only.
- **Quality bar:** core coverage 98.13 % lines / 97.71 % branches, 6 fuzz targets, mutation score
  92.8 % (v1.0.0 check), clang-tidy and cppcheck clean, 57 golden screen images, CI on every push,
  release workflow on a `v*` tag.
- **Performance:** revolution-to-screen latency median 700 ms → 6 ms; coast fit 128 ms per tick →
  2.9 ms (stepped fit).

---

## 8. Problems met and how they were solved

### Research and measurement
- Bike's own BLE data is fake (power = 1.3 × cadence) → own sensor on the reed switch.
- Flaky connections in iPhone apps were the apps' fault, not the module's → own emulated CSC sensor.
- iPhone magnetometer position guessed wrongly (near the cameras); located by a 9-point magnet test
  (bottom centre, near USB-C) → phone repositioned.
- Three identical magnets 120° apart are ambiguous → asymmetric layout from a dipole simulation;
  the whole magnet approach was later rejected after the live test.
- Spin-down run A: fixed window too short, unknown start angle, heavy levels too short to fit →
  adaptive recorder, setup pause, knob flick, integral fit; run A kept only for levels 1–11.
- phyphox stopped answering when the app went to the background → re-enable remote access.

### Firmware and Bluetooth
- Default Nordic layout put settings inside the UF2 bootloader → own overlay and layout check.
- Watch showed "Accessory" because the name was only in the scan response → name in the ADV packet.
- ACL buffer count mismatch warning → controller TX count set to 6.
- D6/D7 are UART pins; uart0 held D6 high → uart0 disabled.
- Pulse probe reset every 40 s (stack overflow in the workqueue) → fields cleared in place.
- Reed parked under the magnet would draw ~230 µA through the pull-up → pull-up park policy; the reed
  pin is disconnected in System OFF.
- **Reed contact bounce on the real bike:** only 2 of ~38 closures were posted (the GPIO latch hid
  the bounce) → read the line after it settles (reed 3 ms, buttons 5 ms), cap a noise burst at 30 ms.
- A late reed edge ended the ride at the timeout → 250 ms grace.
- Screen values lagged up to 1 s → set on every revolution.
- Boot already in WARNING gave no signal → boot counts as a transition.
- Coast fit blocked a tick for 128 ms → split into steps with identical results.
- A celebration that was not displayed used up its cooldown → cooldown starts on display.
- Release images: float printf removed (−4.7 kB), smaller event queue (−2.4 kB RAM).
- Fuzzing found a miscounted pulse around the bootloader restart → fixed.

### Grips (pulse)
- Reverse engineering the grip signal (random widths, a ramp to ~160 from the FitShow module, an
  8 Hz stream that was a beat against a 10 Hz train, mains aliasing) → **no heart rate exists**; the
  grips became a touch sensor. Cutting the grip wire to the FitShow module stopped it advertising →
  abandoned.

### Tooling and process
- CI did not trigger on push in the new public repository → `workflow_dispatch` and manual runs.
- `lint.sh` passed when tools were missing → now fails.
- Plain `cp` to the UF2 drive failed on macOS ("fcopyfile failed") → `cp -X`, wait for the drive,
  retry three times.
- Repository history held private notes → published with a fresh single-commit history; rules: docs
  in English, no personal data in tracked files.
- Fusion MCP calls hung when the bridge lost its session → direct HTTP client with a timeout; kill
  and restart Fusion if stuck.

### Hardware
- A bad first battery joint → resoldered.
- A wiring slip put 5 V reversed on the display and killed one SSD1306 → before first power-up,
  always check 5V↔GND and 3V3↔GND for shorts.
- Enclosure v16: switches sat below the button holes → v17.1 holes placed from a measurement;
  v17.3/v17.4 thinner and support-free.

---

## 9. Owner decisions

| Date | Decision |
|---|---|
| 2026-11-26 | No iPhone app, no own workouts; data only through standard Watch sensors. |
| 2026-11-29 | Use the phone's own weight instead of an added mass for inertia. |
| 2026-11-29 | No percent phrasing for levels; Home/Matter parked; display + two buttons; stock console removed. |
| 2026-11-29 | Repository public with clean history. |
| 2026-11-30 | Power policy Suppress; grip pulse never sent; celebration on grip touch; typeface A; "+" is the right button. |
| 2026-12-02 | Level 1 assumed by default; charge at 100 mA. |
| 2026-12-03 | Enclosure: no battery divider, thinner box, support only under the lid bridge. |
| default | No µA meter purchase (sleep current estimated, not measured). |

---

## 10. Open items

- **Not measured yet:** sleep current and real battery life (target ≥ 1 month per charge, estimate
  80–160 mAh per month); battery reading vs multimeter within 0.05 V; display and grip-board current.
- **Not verified on the perfboard:** a 30-minute workout, a pause longer than 10 minutes, both
  Watches, cadence within ±2 rpm of the console, coast-check accuracy on real rides.
- Coast-check thresholds need the owner's review before shadow mode is switched off.
- PCB fabrication outputs, a PCB enclosure and a PCB build guide (P4–P6) — ordering only with the
  owner's go.
- Remove the test devices left in Apple Home from experiment X1.
- Fitness+ on the TV: whether it shows cadence/power (on the Watch it does).
- Stale text to update: README (still describes rc.1 on a breadboard), the rc.1 CHANGELOG line
  about 50 mA, plan.md §4.2 rule 7 and §5, the bench checklist item about "LEVEL –", build guide
  stage D "not verified" note, FW5.6 still saying v0.1.0.

---

## 11. Where things are

| What | Where |
|---|---|
| Plan and tasks | `tasks/plan.md`, `tasks/todo.md`, `tasks/fw*.md`, `tasks/pcb.md`, `tasks/pulse-re.md` |
| Bike research, measurements | `docs/findings.md`, `docs/log-2026-11-26-guided-session.txt` |
| Power curve and coast accuracy | `docs/coast-accuracy.md`, `tools/mac/experiments/`, `firmware/core/data/levels.csv` |
| Build and wiring | `docs/build-guide.md`, `docs/wiring.svg`, `docs/perfboard.svg` |
| Firmware design | `docs/firmware-architecture.md`, `docs/apple-ble-compliance.md`, `docs/diagnostics.md` |
| Quality reports | `docs/coverage-report.md`, `docs/mutation-report.md`, `docs/fuzzing.md`, `docs/perf-ledger.md` |
| Release | `CHANGELOG.md`, `docs/releasing.md`, `.github/workflows/` |
| Hardware | `hardware/pcb/`, `hardware/enclosure/` |
| Mac tools | `tools/mac/`, `tools/hil/`, `tools/fw/`, `tools/x1-home/` |
