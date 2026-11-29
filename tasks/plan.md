# Plan: a cadence bridge for the inSPORTline Xbike Max → Apple Watch

> Status: **draft for approval** · created 2026-11-26
> Tasks with statuses: [`tasks/todo.md`](todo.md)

## 1. What we are building and why

A small box on the frame under the bike's console. It reads the **real cadence** from the bike's
reed switch and passes it to the **Apple Watch** as a standard Bluetooth speed and cadence sensor
(Cycling Speed & Cadence, service `0x1816`). Any Indoor Cycle workout on the Watch
(and Fitness+ classes) records cadence in **Apple Health** together with the workout. Heart rate,
calories, Effort and Training Load are computed by the Watch itself.

**Goals**
- Cadence appears on the Watch and in the Health workout without any iPhone app.
- The bridge wakes up by itself on the first pedal turn and goes to sleep by itself. Charging once every few months.
- We do not damage the bike: we connect with an adapter spliced into the connector, and the cable is not cut.
- Works with two watches, used in turn: Apple Watch Ultra 2 and Apple Watch 10.
- An "Apple-like" look: unobtrusive, no buttons, only a short LED flash.

**Not doing (deliberately)**
- We do not transmit speed, distance and power: the bike does **not measure** them, it computes them from cadence.
  Made-up data would spoil the statistics in Health.
- We do not transmit heart rate from the grips: it is unreliable (it showed 160 bpm at rest).
- We do not build an iPhone app, auto-resistance, GymKit (technically impossible) or NFC.
- We do **not** fit a resistance-knob sensor yet (see section 9, "Next stage").

**What we count as a failure, even if it "technically works"**
- The bridge drains the battery faster than in a few weeks.
- Cadence in Health differs noticeably from the real one.
- A damaged console or bike cable, or a lost warranty because of irreversible changes.

## 2. What has already been verified (the facts the plan stands on)

| # | Fact | How it was verified |
|---|------|---------------|
| F1 | The bike has a FitShow BLE module FS-BLE-V3X, protocol FTMS (`0x1826`), and connects reliably from a Mac (up to 7 min without drops) | own tests from a Mac, 2026-11-26 |
| F2 | **Only cadence** (reed switch) and heart rate from the grips are measured. Speed = 0.26 × cadence, "power" = 1.3 × cadence | log of 14 stages, 2026-11-26 |
| F3 | The resistance knob is purely mechanical (16 levels, magnetic brake) and is not measured anywhere. The resistance field is always 0, FTMS commands are ignored | log + a 1↔25 test + the manual |
| F4 | The MODE/SET/RESET buttons have no effect on Bluetooth | log of 14 stages |
| F5 | The red 2-pin plug = "sensor cable" (items 31/36 in the manual), reed switch: open OL, closed ~2.6 Ω | multimeter + manual, step 7 |
| F6 | Console: 2×AAA, wakes up on a motion sensor or button, turns off after 4 min of inactivity | English manual, p. 11 |
| F7 | **Apple Watch accepts our emulated CSC sensor**: an Indoor Cycle workout saved "Avg. Cadence 59 RPM" | test bridge on a Mac, 2026-11-26 |
| F8 | The 24-month warranty does not cover "design changes" and "adjustments by an unqualified person" → only a removable connection | English manual, p. 14 |

**Not yet verified (we will check along the way, see the tasks)**
- U1: whether Fitness+ shows cadence on the **TV** (it definitely shows it on the Watch).
- U2: whether cadence appears as separate records in Health → Cycling Cadence (it is in the workout itself).
- U3: how many reed-switch pulses there are per pedal revolution (we expect 1).
- U4: what voltages are on the reed-switch line and whether the console holds that voltage while asleep.
- U5: the type of the red connector. From a photo with a ruler (2026-11-26) the pitch is ≈ 2.5 mm, the connector is wire-to-wire
  with a latch, so almost certainly **JST-SM 2-pin**. We will confirm it finally by trying the purchased pair (T0.4).

## 3. Hardware

| Item | State | Note |
|---|---|---|
| 2 × Seeed XIAO BLE nRF52840 (102010448), one spare | ordered | standard version, not Sense |
| LiPo 1S 3.7 V, 1500 mAh, 494251 (4.9×42×51 mm), with a protection board (PCM) | in hand, 3.38 V | we will cut off the connector at the end of the wire |
| Adapter to branch off the red connector | **buy 2 pairs of JST-SM 2-pin "male+female" with wires** (for example SparkFun CAB-14574) | pitch ≈ 2.5 mm from the photo. The Dupont set **does not mate** |
| 1 kΩ resistor | in hand (the owner confirmed) | protects the board input |
| Thin 2-core wire, heat-shrink, soldering iron, solder | in hand | |
| Multimeter ZLLJMETER ZL128B | in hand | measures V, Ω, continuity. Probably does not measure microamps (see R6) |
| Dupont 2.54 set + pins | in hand | for a removable "wire ↔ box" connection (optional) |
| Prusa 3D printer + PETG | in hand | enclosure |
| 3M VHB double-sided tape or hook-and-loop | to be clarified | mounting to the frame |

## 4. Hardware design

### 4.1 Wiring diagram

```
 Bike console                               Frame under the console
 ┌──────────────┐  red            Y-adapter          ┌──────────────────────────┐
 │ console MCU  │  plug    ┌──────────┐  ┌──────────┐ │ XIAO nRF52840            │
 │ (pull-up ~3V)├─────────┤ fem.|male ├──┤ fem.|male├─┼── to the reed switch     │
 └──────────────┘          └────┬─────┘  └──────────┘ │   (flywheel)             │
                                │ branch (2 wires, ~15 cm)                       │
                                ├── signal ──[ 1 kΩ ]──► D0 (P0.02)             │
                                └── console GND ────────► GND                    │
                                                      │ BAT+ ◄── LiPo red        │
                                                      │ BAT− ◄── LiPo black      │
                                                      │ USB-C — charging/flashing│
                                                      └──────────────────────────┘
```

### 4.2 Electrical rules (from the documentation, so that nothing gets burned)

1. **Battery polarity is critical.** The XIAO battery input has **no reverse-polarity protection**.
   The BQ25101 charger chip, and through a P-MOSFET the regulator, are fed directly from the same line (XIAO schematic v1.2).
   Before soldering, confirm with the multimeter: red wire = "+", and solder it to the **BAT+** pad.
2. **No temperature sensor during charging.** The charger chip's TS input sits on a 10 kΩ resistor,
   so temperature is not monitored. Charge only indoors (0–45 °C), not next to a radiator.
   Do not close the box hermetically.
3. **Charging current.** By default ~50 mA: P0.13 as an input without a pull. 100 mA: P0.13 = LOW.
   We keep **50 mA**: 1500 mAh charges from zero in ~30 h, but a full discharge will almost never happen.
   The code example on the wiki contradicts its text, so the firmware **does not touch** P0.13 (default state).
4. **P0.14 (READ_BAT).** The battery is measured through a 1 MΩ / 510 kΩ divider on P0.31 (AIN7), so the voltage
   on the pin ≈ VBAT × 0.338. Reading is enabled when P0.14 = LOW. **Never set P0.14 to HIGH**,
   especially while charging: P0.31 could receive up to 3.6 V, which is the limit (Seeed wiki warning, FAQ Q3).
   Firmware rule: P0.14 is always OUTPUT LOW, or INPUT when we are not reading.
5. **Pin voltage limits.** The nRF52840 absolute maximum is VDD + 0.3 V (≈ 3.6 V at 3.3 V).
   The reed-switch line is powered from the console's 2×AAA (up to ~3.2 V with alkaline cells). This is within limits,
   but a **1 kΩ series resistor** limits the current if something goes wrong.
   ⚠️ Do **not** put lithium AAA cells (1.8 V fresh = 3.6 V) into the console.
6. **Common ground.** The XIAO GND is connected only to the console GND through the "ground" pin of the reed-switch connector,
   and we determine this pin by measurement (T0.3). There are no other connections between the batteries.
7. **Input pull.** Depends on the result of T0.3:
   - **Variant A** (the console holds ~3 V on the line all the time, even while asleep): we do **not** enable
     the XIAO internal pull, we only listen. Zero additional consumption.
   - **Variant B** (the console releases the line while asleep): we enable the nRF52840 internal pull (~13 kΩ).
     When the magnet has stopped opposite the reed switch, ~0.25 mA leaks from the battery, i.e. ~0.5% per day. Acceptable.

### 4.3 Enclosure
- PETG, ~56 × 47 × 14 mm, separate pockets for the LiPo and the XIAO, an opening for USB-C, a "light guide"
  (a 0.6 mm thin wall) over the RGB LED, an exit for 2 wires with a strain relief.
- The model is made in Fusion (installed), export 3MF to PrusaSlicer.
- Mounting: VHB or a clamp to the frame under the console, USB-C accessible for charging.
- A few ventilation slots, because charging is without temperature control (item 4.2.2).

## 5. Firmware

> **Rewritten 2026-11-29.** Full architecture, the catalog of edge cases and the test strategy:
> [`docs/firmware-architecture.md`](../docs/firmware-architecture.md). Research with sources:
> [`reports/Xbike bridge firmware research.md`](../reports/Xbike%20bridge%20firmware%20research.md).
> Tasks FW0–FW5 are in [`todo.md`](todo.md). The Arduino option is cancelled.

**Decisions:**
- **SDK:** nRF Connect SDK **v3.4.2 (LTS)**, board `xiao_ble`. This is the last branch with Thread on nRF52 — we do not update above it.
- **Our own flash layout:** code `0x27000` (784 kB), factory data `0xEB000`, settings `0xEC000`, the UF2 bootloader
  `0xF4000` untouched. Nordic's standard layout would reach into the bootloader → a script checks every UF2.
- **No MCUboot/OTA:** updates over a USB cable.
- **A core without Zephyr** (C++17) with tests on the Mac; the Zephyr adapters are thin; one thread owns the state.
- **Two configurations:** `ble_only` (cadence; a finished product and the fallback) and `full` (+ Matter, watts).
- **Cadence is untouchable:** no failure of Matter/Thread/watts stops cadence.
- **Power:** between workouts the device stays in System ON (Thread SED, poll 5 s), not System OFF:
  Home must accept a level in advance, and Apple hubs need up to 18 min to restore the connection after a reboot.
  System OFF is only the protection of a depleted battery (< 3.30 V).
- **BLE:** CSC + Cycling Power from one counter, no bonding, a fixed address, advertising per Apple's rules.
- **Home:** Thermostat "Bike", 1–16 "degrees" = level (decided by experiment X1, 2026-11-29; Light and Fan rejected).
- **Watts:** a level-trust state machine; the level estimate from the coast-down starts in shadow mode.
- **TDD:** core coverage ≥ 95 % of lines / 90 % of branches; reference vectors from the specifications and the Python analysis;
  replay of 95 recorded coast-downs; a bench with a second board as the pulse generator.

**Order (risk first):** FW0 foundation + X1 (the look in Home, no board) → FW1 core (no board) → FW2 board and
"BLE only" (cadence on the Watch) → FW3 Matter (X2: does it fit; X4: does it coexist with BLE) → FW4 watts → FW5 endurance.

## 6. Repository structure

```
xbike/
├── tasks/plan.md, tasks/todo.md       # this plan and the statuses
├── docs/findings.md                   # all research on the bike (F1–F8, logs, decoding)
├── docs/wiring.svg                    # diagram, photos, measurements T0.3/T0.4
├── tools/mac/                         # Swift tools: probe, logger, test FTMS→CSC bridge
├── firmware/xbike_bridge/             # Arduino sketch + pure .h files with the logic
├── firmware/test/                     # logic tests for the Mac (clang++)
└── hardware/enclosure/                # Fusion → 3MF/STL of the enclosure
```

## 7. Stages

Full tasks with acceptance criteria are in [`todo.md`](todo.md). Here are the order and checkpoints.

| Stage | Tasks | What we get | Board needed? |
|---|---|---|---|
| 0. Preparation | T0.1–T0.6 | repository, measurements on the bike, connector type, tools | no |
| ✅ Checkpoint 0 | | we know Variant A/B, the connector is ordered | |
| 1. Board bring-up | T1.1–T1.3 | the board can be flashed, the battery charges and is measured | yes |
| ✅ Checkpoint 1 | | safe power confirmed | |
| 2. Firmware | T2.1–T2.4 | the Watch sees the sensor, cadence from a button, sleep/wake-up | yes |
| ✅ Checkpoint 2 | | both Watches connect, sleep < 50 µA (estimate) | |
| 3. On the bike | T3.1–T3.3 | adapter, comparison with the console, a real workout | yes |
| ✅ Checkpoint 3 | | cadence in Health matches the console within ±2 rpm | |
| 4. Enclosure and mounting | T4.1–T4.3 | a nice box on the frame, a week of real use | yes |
| ✅ Final | | all goals from section 1 are met | |

We start stage 0 at once, before the board arrives. Stages 1–4 go sequentially.

## 8. Risks

| Risk | Impact | How we reduce it |
|---|---|---|
| R1. Swapping the battery polarity (no protection) | High: the board burns out | multimeter check before soldering, a spare board |
| R2. The console does not hold the line pull while asleep | Medium | measurement T0.3 → Variant B |
| R3. Wrong connector for the adapter | Low | photo + ruler (T0.4), if needed a set of several types |
| R4. Several pulses per revolution or reed-switch bounce | Medium: wrong cadence | T0.5 + comparison with the console in T3.2 |
| R5. The Watch does not reconnect after the bridge sleeps | Medium | a test in T2.4: a pause > 10 min in the middle of a workout |
| R6. The multimeter does not measure microamps | Low | we estimate consumption from the battery voltage drop over a week (T4.3) |
| R7. Charging without temperature control | Low | only indoors, ventilation in the enclosure |
| R8. The board "hangs" after a failed flash | Low | double-press reset → bootloader, a spare board |
| R9. Fitness+ does not show cadence on the TV | Low | it is on the Watch and in Health, and that is the main thing |

## 9. Next stage (not doing yet): power estimate

**How the knob works (photo 2026-11-26):** a "TENSION CONTROL" knob on the frame, scale 1–16, from LOW to HIGH a little
more than half a turn, **it clicks at every level**. The middle disc with the scale is fixed, the outer ring with
a ▲ rotates. From the bottom, a cable leaves the metal box towards the brake magnets. There is no electronics. The return spring sits
near the brake, so the cable will not "shoot out" when disassembled.

**The power curve is measured (2026-11-29, spin-down test, `docs/findings.md`).** An iPhone on the crank arm, gyroscope 100 Hz,
3 runs × 2 attempts × 16 levels. The spin-down model `dω/dt = −(a + b·ω/(1+(ω/ωc)²)) − K·sin θ`, integral
least squares. Inertia from the weight of the phone itself: **I = 2.03 kg·m² ±8%**, the brake's critical speed
ωc ≈ 200 rpm at the crank. Power P = I·(a + b·g(ω))·ω, the coefficients a, b for each level are in
`tools/mac/experiments/data/spindown-C-*/levels.csv`. Relative error between levels 1–9 ±1–4%, 10–16 ±4–9%;
absolute ±10–15% (inertia, brake heating −0.5…−0.7 %/K, belt losses under load +1–5%).
For the bridge this is a table of 16 pairs (a, b) + ωc + I in the firmware: P is computed from cadence on every revolution.

**The knob-level sensor is not chosen.** Magnetic fingerprints (TLV493D + magnets on the rim) passed the slow test
16/16, but **failed the live test with fast switching**: the field drifted by 21–200 µT. Rejected.
Candidates for a direct angle measurement: an accelerometer on the knob rim (angle = atan2 against gravity, without a cover),
AS5600/MT6701 on the axis (a bracket above the scale is needed), a sensor inside the knob (disassembly is needed).
The next step is a test with an iPhone glued to the knob, with fast switching.
The knob has backlash: at levels 10–11 a downward approach gives a 7–13% stronger brake than an upward one.

**What it gives:** level 1–16 + cadence → power. The bridge additionally presents itself as Cycling Power (`0x1818`):
power on the Watch, Power Zones, a chart in Health. The Watch computes calories from heart rate, so watts do not spoil them.
A wrong level = wrong watts in Health, so without a reliable knob sensor we do not enable Cycling Power.

## 9a. Knob level from Apple Home and Siri (chosen 2026-11-29, instead of a sensor on the knob)

**Idea.** The owner sets the level (the number on the knob) in Home: a slider on the iPhone, the Apple Watch (Digital Crown)
or "Hey Siri, set Bike to 12". The bridge computes watts = the (a, b) table of the level × cadence (section 9).

**How (checked against Nordic/Apple documentation, details below):**
- The bridge becomes a **Matter over Thread device** next to its BLE services CSC/CP. Nordic explicitly supports
  "Bluetooth LE services next to the Matter stack" (BLE Arbiter, `CONFIG_BT_MAX_CONN=2`). After commissioning Matter
  stops advertising, so the Watch sees the bridge as before.
- Hub: HomePod mini / HomePod 2 / Apple TV 4K 2nd or 3rd generation (Wi-Fi + Ethernet) — a Thread border router.
  The original HomePod, Apple TV 4K 1st generation and the Wi-Fi-only 3rd generation are **not** Thread.
- Device type: **Dimmable Light "Bike"**. Apple Home does not show Mode Select and arbitrary numbers; how FanControl with
  SpeedMax=16 would be shown is unknown. The level display is to be chosen by a test (below):
  - (a) level = % directly (1–16%): Siri "set Bike to 12" → exactly level 12; on the Watch the Digital Crown steps by 1%;
    on the iPhone the slider uses only the lower sixth.
  - (b) level = ⌈% × 16 / 100⌉: the slider uses the full height, but by voice you must say "set Bike to 75 percent".
- **Sleep:** instead of System OFF the bridge always stays a Thread Sleepy End Device: Nordic measured 3.2 µA of sleep
  and 21 µC per poll → with a poll every 5 s ~7–10 µA on average, 1500 mAh lasts for years.
  A command from Home arrives within ≤ 5 s even when the bike is standing. The level is stored in flash between workouts,
  just like the mechanical knob.
- **Flash/RAM:** a minimal Matter (Light, release) ~700 kB of flash and ~167 kB of RAM on the nRF52840 → together with CSC/CP
  it fits into 1 MB **without OTA**. Firmware updates over a USB cable. OTA through the XIAO's external 2 MB QSPI is possible,
  but other people had errors; postponed.
- **Risks:** the XIAO nRF52840 is not in Nordic's list of boards for Matter (our own board overlay, the commissioning button is a pin or
  a test over BLE); no ready Matter projects on the XIAO nRF52840 were found. Nobody has described a Thread SED + an active BLE connection to the
  Watch at the same time — check it first.
- **Safeguard against a forgotten level:** when the pedals decelerate freely (≥ 3 reed-switch pulses in the coast-down, i.e.
  levels ~1–10), the bridge compares the deceleration with the table; if the level is clearly different, it turns watts off until the level is set again.
  Cadence always works.

**First step without the board:** a virtual Matter device on the Mac (matter.js) in the owner's Home — check how
Home/Watch/Siri show Light and a Fan with 16 speeds, and choose (a) or (b). Then delete the device from Home.

**Sources:** Nordic Matter memory https://nrfconnectdocs.nordicsemi.com/addons/ncs-matter/latest/memory.html ,
BLE next to Matter https://nrfconnectdocs.nordicsemi.com/addons/ncs-matter/latest/matter/getting_started/adding_bt_services.html ,
Thread power https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/protocols/thread/overview/power_consumption.html ,
Apple Thread hubs https://support.apple.com/en-za/HT210213 , XIAO and Matter https://devzone.nordicsemi.com/f/nordic-q-a/97985/matter-with-seed-xiao-nrf52840/472335

## 9b. Battery and accuracy (2026-11-29)

**Battery budget (an estimate, to be checked by measurement):**
| State | Current | Per day |
|---|---|---|
| Waiting: Thread Sleepy End Device, poll every 5 s (Nordic: 3.2 µA of sleep + 21 µC/poll) + the XIAO board | ~10–20 µA | 0.25–0.5 mAh |
| Workout, 1 h: BLE with the Watch, notifications 1/s + Thread | ~0.5–1.5 mA | 0.5–1.5 mAh |
| Variant B with a 1 MΩ pull-up, the magnet stopped on the reed switch | 3.3 µA | 0.08 mAh |
| **Total** | | **~1–2 mAh/day** |
1500 mAh × 80% usable = 1200 mAh → **theoretically 1.5–3 years**; with LiPo self-discharge and a 10× margin for
error — **at least 2–3 months**. The requirement "not more often than once a month" is met with a margin.
Check: battery voltage in the Battery Service, a chart over 1–2 weeks (the multimeter does not measure microamps, R6).
If it is really > 50 µA while waiting — poll Thread less often (10–30 s) or System OFF after 10 min of idleness.

**Power accuracy:**
| Situation | Error |
|---|---|
| Cadence | ±1 rpm (reed switch, 1 pulse/revolution) |
| Level set correctly | ±10–15% absolute, ±1–9% between levels |
| Level wrong by 1 | +5…10% at levels 1–9, +15…40% at 12–16 |
| Level forgotten | any — hence the safeguards below |

**"The person forgot" safeguards (the firmware does not trust Home blindly):**
1. **Coast-down check.** Every time the pedals decelerate freely (the rider stopped pedaling), the bridge sees the
   intervals between reed-switch pulses and computes the deceleration. At levels ~1–11 the coast-down gives ≥ 3 pulses → the level
   is estimated from the table of section 9 (neighboring levels differ by 3–15%, hence ±1 level). At 12–16 the pedals
   stop in < 1 revolution → only "heavy, ≥ 12" is known.
   - A match with Home → we do nothing. A mismatch of ≥ 2 levels (or "light" when Home says ≥ 12) → the bridge
     **sets the measured level itself and writes it back to Home** (the owner sees the correction in Home).
   - Limitation: feet on the pedals brake the coast-down (extra friction and inertia) → we tune the threshold on real
     workouts; at first we only write to the journal, and correct after verification.
2. **A change in the middle of a ride without a pause** is not visible until the next pause. We accept the risk; Fitness+ has pauses between
   blocks, and they provide the check.
3. **No confidence — no watts.** If the level is not confirmed by a coast-down within X minutes after a change in Home
   or the coast-down contradicts Home, the bridge keeps sending cadence but does not send power (the Watch simply will not show watts),
   instead of writing false numbers to Health. X and the thresholds — after the first weeks.
4. **Memory:** the last level is stored in flash; the mechanical knob also stays in place between workouts.

**The look in Home (decided 2026-11-29):** the wording with percentages ("set Bike to 75 percent") is **rejected**.
Candidates, chosen by testing a virtual device: Light with level = % (1–16) — "set Bike to 12" = level 12,
the Digital Crown on the Watch clicks with a vibration at each step; or Thermostat (12 = "12 degrees") if Home allows
setpoints 1–16. Home does not give its own vibration for each level: vibration is only the standard Digital Crown clicks.

## 10. Open questions

- ~~Q1. Repository hosting~~ → decided: a private GitHub repository.
- Q2. Is there 3M VHB tape or hook-and-loop? If not — add it to the purchase together with the connector.
- Q3. Decision needed: buy an SWD programmer (Raspberry Pi Debug Probe or similar, roughly 15–20 EUR) as insurance against an
  erased bootloader? Default: **no**, we work only through UF2 with a check of every file.
- Q4. Decision needed: buy a Nordic PPK2 (roughly 100 EUR) for measuring microamps? Default: **no**, a 1 kΩ shunt +
  multimeter for static states and a voltage journal over 2 weeks (lower accuracy).
- Q5. Decision needed: use the second (spare) XIAO as a pulse generator for the bench? Default: **yes**
  (flashed only through UF2, the risk is minimal).
- Q6. Decision needed: run Zephyr-level tests only in GitHub Actions CI (free minutes of a private repository) or also locally
  in Docker? Default: **CI only**.
  **Decided 2026-11-29:** locally too — the whole build and the tests run in an Apple Container (we install nothing on macOS).
- Q7. Decision needed: if after X1 Siri answers "12 percent" to "set Bike to 12" and Home shows 12 % — is that acceptable?
  Decided together after X1; fallback — 16 scenes.
  **Decided 2026-11-29:** the question is dropped — Thermostat was chosen, Home shows "12,0", Siri executes "set Bike to 12".
- Q8. Decision needed: if Matter and BLE do not coexist on one chip (X2/X4): a second XIAO as an always-on Matter relay,
  or stay with cadence without watts? Decided at checkpoint FW3.
