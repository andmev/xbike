# Plan: xbike — an exercise bike in Apple Health, with a display and buttons on the device

> Status: **replanned 2026-11-29** around an on-device display and buttons. Awaiting the owner's approval before
> implementation of stage FW3 starts.
> Tasks with statuses: [`tasks/todo.md`](todo.md) · Architecture: [`docs/firmware-architecture.md`](../docs/firmware-architecture.md)
> · Build guide: [`docs/build-guide.md`](../docs/build-guide.md)

## 1. What we are building and why

A small box on the bike, within reach of the resistance knob. Inside: a Seeed XIAO nRF52840, a 0.96" OLED display,
two buttons, the bike's own hand-grip pulse board and a LiPo cell. **It replaces the bike's stock console
entirely** (decided 2026-11-29): it reads the reed switch directly, senses hands on the grips, and
presents itself to an **Apple Watch** as a standard Bluetooth cycling sensor. Every Indoor Cycle workout then
records **cadence and power** in Apple Health, and the display shows level, cadence and power.

**Why the stock console goes (decided 2026-11-29).** With our own display and buttons the console only duplicated
them, needed its own AAA batteries and its own Bluetooth module. The console is unplugged, not cut: its boards are
kept so the bike can be returned to the factory state. **Everything the owner paid for keeps working**: cadence,
the resistance knob (mechanical), and the hand-grip heart-rate sensor, whose pulse board moves into our box.

The bike has no sensor for its resistance level (1–16), and power depends on it. The rider therefore tells the
device the level **with two buttons**, and the display shows it: turn the knob on the bike, press "+" or "−" to
match. This replaces the earlier plan of setting the level through Apple Home.

**Why the change (decided 2026-11-29).** Entering the level through Apple Home needs Matter over Thread on the same
chip as Bluetooth. That was the riskiest part of the project: it was unknown whether it fits, whether it coexists
with a Bluetooth connection, and it costs the most battery when idle. A display and two buttons are simple, need
no hub and no pairing, work anywhere, and show the rider what the device believes. The Apple Home path is kept as a
separate, optional track (section 11) and is not on the way to the first release.

**Goals**
- Cadence and power appear on the Watch and in the Health workout without any iPhone app.
- The level is set on the device in one press; the display always shows which level the device is using.
- The device wakes on the first pedal turn or a button press and sleeps by itself. At least a month per charge.
- The bike is not damaged and can be restored: the console is unplugged, no bike cable is cut, the console
  boards are kept.
- The grips are a touch sensor, not a pulse meter (FW3.12, 2026-11-30: the stock grip board carries no heart rate).
  Taking hold of them plays a short "raised hands" celebration on the display, at most once per 10 minutes. No pulse,
  distance, speed or ODO is shown (on this bike they were invented: speed = 0.26 × cadence, distance its sum). It is never sent anywhere (no Heart Rate service, no heart-rate field in any frame, not in Health or the
  journal); the Watch's own sensor is the real heart rate. Reverse engineering showed the stock console never measured
  the pulse either (`docs/findings.md`).
- Works with two watches used in turn.

**Not doing (deliberately)**
- No speed or distance: the bike does not measure them.
- No iPhone app, no automatic resistance, no GymKit.
- No sensor on the resistance knob.
- No Apple Home / Siri in the main line (optional track, section 11).

**What counts as a failure, even if it "technically works"**
- The battery lasts less than a few weeks.
- Cadence in Health differs noticeably from the real one, or power is sent for a level the rider did not set.
- The display or buttons are awkward enough that the rider stops setting the level.
- A damaged bike cable, or a console that cannot be put back.
- The grip pulse shows numbers while nobody holds the grips, or reaches the Watch or Health in any form.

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

| F9 | The reed line carries **3.055 V with the console asleep**: the console keeps its pull-up on (wiring Variant A) | multimeter, 2026-11-29 |
| F10 | The reed switch gives **1 pulse per pedal revolution** | continuity beeps over 5 revolutions, 2026-11-29 |
| F11 | Male-to-female jumper wires (2.54 mm) fit both halves of the red plug | tried by the owner, 2026-11-29 |
| F12 | Our firmware runs on the board; **an Apple Watch lists "Xbike" and shows cadence** in an Indoor Cycle workout (bench build with simulated pedalling) | first hardware session, 2026-11-29 |
| F13 | Brake model and power table per level measured by coast-down runs; inertia 2.03 kg·m² ±8 % | `docs/findings.md`, 2026-11-29 |

**Not yet verified**
- U1: whether Fitness+ shows cadence on the **TV** (it shows it on the Watch).
- U2: whether cadence appears as separate records in Health → Cycling Cadence.
- U6: what the Watch shows for power, and what it does when power stops while cadence continues (experiment X3).
- U7: the display running from the board's 3V3 rail, and its current when on, dimmed and asleep (experiment X8).
- U8: sleep current of the whole device and real battery life (experiment X6).

## 3. Hardware

| Item | State | Note |
|---|---|---|
| Seeed XIAO nRF52840 **Sense** | in hand, flashed, works | the firmware runs unchanged on the plain and the Sense variant; the IMU and microphone stay off |
| Second XIAO nRF52840 | in hand, sealed | spare, and the pulse generator for the test bench |
| OLED display 0.96", 128×64, SSD1306, I2C, 4 pins (GND, VCC, SCL, SDA), address 0x3C | in hand | has its own 3.3 V regulator (marking 662K) and 4.7 kΩ pull-ups on the bus |
| Tactile buttons 12×12 mm, 4 legs, square stem for a cap | in hand | two are used ("+" and "−"); a third position is reserved |
| LiPo 1S 3.7 V, 1500 mAh, with a protection circuit | in hand, **not soldered yet** | soldered last, after everything works from USB |
| Male-to-female jumper wires (2.54 mm) | in hand | connect the reed half of the bike plug to the device (they fit it); bench wiring |
| Hand-grip pulse board from the stock console (green, marked `SH601-M1`; 4-pin 2.54 mm header `+ E O −`; the four grip wires on `CN2`) | in hand, **taken out of the console** 2026-11-29 | moves into our box; plugs onto female jumper wires, no soldering on it; the role of `E` is confirmed by measurement (FW3.10) |
| Stock console boards (main board, Bluetooth module, button strip) | in hand | not used; kept in a bag to restore the bike |
| 1 kΩ resistor | in hand | series protection of the reed input |
| Soldering iron, solder, flux, heat-shrink, thin wire | in hand | |
| Multimeter ZL128B (auto-ranging) | in hand | shows the sign next to "DC" |
| 3D printer + PETG | in hand | enclosure |

Nothing needs to be bought.

## 4. Hardware design

### 4.1 Pin map (fixed)

View of the XIAO from above, USB-C at the top.

| Board pin | Chip pin | Connects to | Notes |
|---|---|---|---|
| D0 | P0.02 | reed SIGNAL through 1 kΩ | interrupt on both edges, low-power SENSE; **pull-up from the device** (the console that provided it is gone): internal pull-up, switched off while the magnet rests on the reed (5.1) |
| D1 | P0.03 | button **UP ("+")**, other side to GND | internal pull-up, pressed = LOW, low-power SENSE |
| D2 | P0.28 | button **DOWN ("−")**, other side to GND | same |
| D3 | P0.29 | reserved for a third button (MODE) | not fitted in the first build |
| D4 | P0.04 | display **SDA** | I2C bus `i2c1`, 400 kHz |
| D5 | P0.05 | display **SCL** | |
| D6 | P1.11 | pulse board pin **O** (open-collector; ~2 ms lows every ~100 ms while hands are on, high with hands off; findings 2026-11-30) | input, interrupt on both edges, only while the pulse board is on |
| D7 | P1.12 | pulse board pin **E** if it is an enable input; otherwise pin **+** (power) | decided by FW3.10: drive E to switch the board on during a ride, or power the board from this pin if it draws little enough (about 2 mA), else a transistor switch |
| 3V3 | — | display **VCC** | the display has its own regulator; it is put to sleep by command, not by cutting power |
| GND | — | display GND, both buttons, reed GND, pulse board GND | one common ground |
| BAT+ / BAT− (pads on the back) | — | LiPo red / black | soldered last |
| 5V and all other pins | — | nothing | |

D1, D2 and D3 are all on GPIO port 0, which is required for the low-power wake-up mechanism.

```
                         USB-C
                    ┌──────────────┐
   reed SIGNAL ─1kΩ─┤ D0       5V  ├─ (nothing)
   button UP ───────┤ D1      GND  ├─ GND: display, buttons, reed, pulse board
   button DOWN ─────┤ D2      3V3  ├─ display VCC
   (reserved) ──────┤ D3      D10  ├
   display SDA ─────┤ D4       D9  ├
   display SCL ─────┤ D5       D8  ├
   pulse OUT ───────┤ D6       D7  ├─── pulse board power (+)
                    └──────────────┘
                 back side: BAT+  BAT−   (LiPo, last step)
```

Tactile button, 4 legs: the legs form two pairs that are already joined inside. **Use two legs that are diagonal
to each other**; that pair is always the switch, whichever way the button is turned.

### 4.2 Electrical rules (from the documentation, so that nothing gets burned)

1. **Battery polarity is critical.** The XIAO battery input has **no reverse-polarity protection**.
   The BQ25101 charger chip, and through a P-MOSFET the regulator, are fed directly from the same line (XIAO schematic v1.2).
   Before soldering, confirm with the multimeter: red wire = "+", and solder it to the **BAT+** pad.
2. **No temperature sensor during charging.** The charger chip's TS input sits on a 10 kΩ resistor,
   so temperature is not monitored. Charge only indoors (0–45 °C), not next to a radiator.
   Do not close the box hermetically.
3. **Charging current.** By default about 100 mA (P0.13 = LOW; decided, Q14); about 50 mA with `CONFIG_XBIKE_CHARGE_CURRENT_100MA=n` (P0.13 left alone). The charger's safety
   timer (about 10 h) ends before a 1500 mAh cell is full at either setting (100 mA fills much more per plug-in), so a full charge from empty needs
   USB to be unplugged and plugged in again once (finding E8). Decided: 100 mA (Q14, 2026-12-02).
4. **P0.14 (READ_BAT).** The battery is measured through a 1 MΩ / 510 kΩ divider on P0.31 (AIN7). Reading is enabled
   when P0.14 = LOW. **P0.14 is driven OUTPUT LOW from the earliest moment of start-up and never changed**: not
   HIGH and not left floating, because the full battery voltage could then reach the analog pin. A static check
   in CI and a simulator test enforce this.
5. **Pin voltage limits.** The nRF52840 absolute maximum is VDD + 0.3 V (≈ 3.6 V at 3.3 V).
   The reed-switch line is powered from the console's 2×AAA (up to ~3.2 V with alkaline cells). This is within limits,
   but a **1 kΩ series resistor** limits the current if something goes wrong.
   ⚠️ Do **not** put lithium AAA cells (1.8 V fresh = 3.6 V) into the console.
6. **Common ground.** The board's GND is connected to the console's GND only through the ground pin of the reed
   plug (the pin under the black probe when the multimeter shows a positive value). The display and the buttons
   share the board's GND.
7. **Reed input pull-up.** ~~Measured: the console holds about 3 V on the line even while asleep (Variant A). The
   board therefore enables **no pull-up of its own** on D0 and adds no current.~~
   **Superseded (2026-11-29, built 2026-12-02):** the stock console is removed, so Variant A no longer exists. The
   device reads the reed switch directly through the 1 kΩ resistor and enables the **internal pull-up** on D0. To
   avoid a standing current (about 230 µA) while the magnet rests on the reed, the pull-up park policy applies: the
   pull-up is switched off while the reed is closed and the line is checked once per second, and the pin is
   disconnected in System OFF (see section 5). The text above is kept as history.
8. **Display.** VCC only to **3V3**, never to 5V or to the battery pad. The module's bus pull-ups go to its own
   3.3 V rail, which is safe for the chip's pins.
9. **Buttons** connect a pin to GND and nothing else. Never connect a button to 3V3 or 5V.
10. **Order of work:** everything is soldered and tested from USB first. The battery is soldered last, with USB
    unplugged.

### 4.3 Enclosure

One printed box holding the board, the display (window in the lid) and two button caps, mounted where the rider's
hand reaches it next to the resistance knob. USB-C stays accessible for charging. Details come with stage FW4,
after the electronics work on the bench.

## 5. Firmware

**Platform (unchanged):** nRF Connect SDK v3.4.2 (pinned, never above v3.4.x), board `xiao_ble`, built and tested in a
container; nothing is installed on the host. The UF2 bootloader is protected by the flash layout, `check_uf2.py`
and a layout test. See [`firmware/README.md`](../firmware/README.md).

**Already done and proven** (stages FW0–FW2): the hardware-free core (cadence, crank counters, Bluetooth codecs,
power model, battery, coast-down estimator, level trust, journal, app core), the Zephyr adapters (reed input,
Bluetooth, battery and power, storage, watchdog), the bench build with simulated pedalling, flashing without the
RESET button. On the real board: boots, advertises as "Xbike", an Apple Watch shows cadence.

**What the display and buttons change:**

| Area | Before | Now |
|---|---|---|
| Where the level comes from | Apple Home (Matter Thermostat) | two buttons on the device |
| Feedback to the rider | none on the device | display: level, cadence, power, battery, connection |
| Radio | Bluetooth + Thread | Bluetooth only |
| Power on the Watch | only in the build with Matter | in the one and only product build |
| "Forgot to set the level" safeguard | coast-down check + plausibility cap | the display asks at the start of each ride; the same two checks remain |
| Buttonless flows (pairing window, factory reset by 5 resets) | needed | not needed |
| Firmware update | double press of RESET | hold both buttons 10 s (release build), or from the Mac (debug builds) |

**What removing the stock console changes:**

| Area | With the console | Without it |
|---|---|---|
| Reed pull-up | the console held the line at about 3 V | the device's internal pull-up; while the magnet rests on the reed the pull-up is switched off and the line is checked once per second, so no current flows (first revolution after such a stop is seen up to 1 s late) |
| Connection to the reed | Y adapter in the plug | the reed half of the plug goes straight to the device |
| Heart rate from the grips | shown by the console, sent by its Bluetooth module (both a ramp to ~160, not a measurement) | pulse board powered by the device and used only as a touch sensor (celebration animation); no heart rate |
| Bike's own Bluetooth ("FS-..." FTMS) | present | gone; the device is the bike's only Bluetooth sensor |

**User interface (the specification the firmware is built to):**

- **Buttons.** Short press of UP / DOWN: level +1 / −1, limited to 1…16. Holding a button repeats 4 times per
  second after 0.6 s. If the display is off, the first press only wakes it and does not change the level.
  Both buttons held 2 s: information screen (closes by itself after 10 s). Both held 10 s: restart into the
  firmware-update mode. Two presses within 150 ms of each other count as "both".
- **Confirming without changing.** While a prompt is on the screen ("LEVEL?" or "CHECK LEVEL"), the first press of
  either button only confirms the level shown and closes the prompt; further presses change the level.
- **No stored level** (first start, or after the settings were reset): level 1 is **assumed** and marked ASSUMED on
  the screen; power is sent from it, and the first press confirms or changes it (decided 2026-12-02). Earlier text:
  the screen showed "LEVEL –" and no power was sent until the first press.
- **Ride screen.** The level in large digits; cadence (rpm) and power (W) in smaller digits; a battery symbol and a
  Bluetooth symbol (connected or not). **Grips:** when the rider takes hold of them, the screen shows a ~2 s "raised hands" animation instead of the
  ride screen, at most once per 10 minutes (decided 2026-11-30). No pulse field.
- **Start of a ride.** When pedalling starts, the level is shown inverted with the word "LEVEL?" for 15 s or until a
  button is pressed. Power is sent from the first second with the remembered level (state "assumed").
  After a firmware reset with no stored level, level 1 is assumed and power is sent from it (2026-12-02); earlier
  text: no power until the rider presses a button.
- **Brightness and sleep.** Full brightness for 30 s after a button press, then dimmed. While riding the display
  stays on, dimmed (default; can be changed to "off after 30 s"). 60 s after pedalling stops, or 60 s after the last
  press when nobody is pedalling, it turns off. A pedal turn or a button press wakes it. The picture shifts by a pixel every minute to avoid burn-in.
- **Messages.** "LOW BATTERY" below 3.50 V; "CHECK LEVEL" when the coast-down check or the plausibility cap
  disagrees with the level (in the first weeks this is only logged, not shown).
- **Level memory.** The level is stored 10 s after the last change and restored at boot.

**Principles that stay:** cadence must never be blocked by anything else (now including the display and buttons:
a missing or broken display must not stop cadence); all logic lives in the tested core; tests first.

Full detail: [`docs/firmware-architecture.md`](../docs/firmware-architecture.md).

## 6. Repository structure

```
firmware/core/          hardware-free logic and its tests (adds: button, ui_model, screen_render)
firmware/app/           Zephyr application and adapters (adds: buttons_gpio, display_ssd1306)
firmware/pulsegen/      pulse generator for the test bench
tools/fw/               UF2 checker, generators, static checks
tools/hil/              test bench tools for the Mac
tools/mac/              measurement scripts and data behind the findings
tools/x1-home/          virtual Matter device from the Apple Home experiment (optional track)
docs/                   architecture, build guide, wiring diagram, findings
tasks/                  this plan and the task list
```

## 7. Stages

Full tasks with acceptance criteria are in [`todo.md`](todo.md).

| Stage | What we get | Needs |
|---|---|---|
| FW0 Foundation | toolchain in a container, CI, bootloader protection, measured brake model | done |
| FW1 Core | all logic, test-first | done |
| FW2 Board | firmware on the board, cadence on an Apple Watch from the bench build | done (bench checks of battery and sleep current move to FW5) |
| **FW3 Display and buttons, on the bench** | level from buttons, the screens, power on the Watch, all without the bike | display and two buttons soldered to the board; USB power |
| ✅ Checkpoint FW3 | the rider's whole interaction works on the desk | |
| **FW4 On the bike** | Y adapter, real reed switch, comparison with the console, real rides, enclosure | the bike; USB power first |
| ✅ Checkpoint FW4 | cadence matches the console within ±2 rpm; a week of real use | |
| **FW5 Battery and first release** | battery soldered, sleep current measured, a month-per-charge estimate from data, release v1.0.0 (done 2026-12-02; the month-per-charge estimate is still open) | battery |
| ✅ Final | all goals of section 1 are met | |
| Optional: Apple Home | the level also settable from Home / Siri | separate track, section 11 |

Order of risk: the display on the 3V3 rail and its sleep current (FW3), then the real reed signal (FW4), then
battery life (FW5).

## 8. Risks

| Risk | Impact | How we reduce it |
|---|---|---|
| R1. Battery polarity swapped | High: the board burns out | measured with the multimeter before soldering; soldered last; a spare board |
| R2. Display does not start or flickers from the 3V3 rail (its own regulator needs headroom) | Medium | first bench step of FW3; fallback: bypass the module's regulator or lower contrast |
| R3. Display sleep current higher than expected | Medium: battery life | measured in FW5; fallback: switch the display's power with a transistor or a spare pin |
| R4. Display or buttons awkward to use while pedalling | Medium: the level is not set | large digits, one press per level, the enclosure placed by the knob; a week of real use in FW4 |
| R5. Button bounce or a wet finger gives double steps | Low | debounce in the tested core; the display shows the result at once |
| R6. A faulty display blocks the I2C bus | Medium | display errors are counted and ignored; cadence never waits for the display (tested) |
| R7. OLED burn-in from a static picture | Low | dimming, pixel shift, display off when idle |
| R8. Reed-switch bounce or noise on the long wire to the device | Medium: wrong cadence | debounce is tested; comparison with the console in FW4 |
| R9. The Watch does not reconnect after the device sleeps | Medium | a pause longer than 10 minutes in the middle of a workout is a test in FW4 |
| R10. The multimeter cannot measure microamps | Low | a series resistor and voltage readings; a voltage log over two weeks |
| R11. The charger's safety timer ends before the cell is full | Low | documented; a second charge cycle by replugging USB, or 100 mA charge current (decision in FW5) |
| R12. Wrong power because the rider set a wrong level | Medium | the display always shows the level; the start-of-ride prompt; coast-down check and plausibility cap |
| R13. Grip contact glitches (330–560 ms lows/highs a few times a minute) or a noisy line start a celebration with no hands, or several in a row | Low: a spurious animation | 1 s of a steady ~100 ms train to count as a touch, 1 s silence to release, 10 min cooldown; replayed against the bench recording (FW3.13) |
| R14. The pulse board draws milliamps continuously | Medium: battery life | its current is measured before desoldering (FW3.10); the device powers it only during a ride (D7, or a transistor switch) |
| R15. Desoldering damages the pulse board or the grip wires | Medium | only the three `CN1` wires to the console are cut, at the console end; the grip wires on `CN2` are not touched; photos before any cut |
| R16. Without the console's pull-up, noise on the long reed wire gives false pulses | Low | the device's own pull-up, the existing debounce, a test on the bike against counted revolutions (FW4.3) |

## 9. Power, accuracy and battery

**The brake is measured** (coast-down runs with a phone on the crank, 2026-11-29; `docs/findings.md`). Model of the
free coast: `dω/dt = −(a + b·ω/(1+(ω/ωc)²))`, inertia **I = 2.03 kg·m² ±8 %**, critical speed ωc ≈ 200 crank rpm.
Power at the crank: `P = I·(a + b·g(ω))·ω`, with one pair (a, b) per level in the firmware
(`firmware/core/gen/power_table.h`, generated from `firmware/core/data/levels.csv`).

**Accuracy**

| Situation | Error |
|---|---|
| Cadence | ±1 rpm |
| Level set correctly | ±10–15 % absolute, ±1–9 % between levels |
| Level wrong by 1 | +5…10 % at levels 1–9, +15…40 % at 12–16 |
| Knob backlash at levels 10–11 | 7–13 % depending on the direction the knob was turned |
| Brake warm after a long ride | 10–14 % weaker; not compensated |

**Safeguards against a wrong level**
1. **The display.** The level in use is always visible, and the device asks "LEVEL?" at the start of every ride.
2. **Coast-down check.** When the rider stops pedalling and the flywheel coasts to a stop, the deceleration
   reveals the level. With one pulse per revolution this works only for long coasts at levels 1–8 and gives a
   coarse "heavy" result at 14–16 (`docs/coast-accuracy.md`). It starts in shadow mode: results are logged, not
   acted on, until a month of real rides shows how reliable it is.
3. **Plausibility cap.** Sustained power above a threshold (500 W for 30 s by default) stops power being sent
   and shows "CHECK LEVEL" until the rider confirms or changes the level. The earlier default of 350 W was too
   close to real values: level 16 at 90 rpm is already 330 W.
4. **Memory.** The last level is stored in flash; the mechanical knob also stays where it was between rides.

**Data collection (owner's plan).** For the first month the owner sets the level carefully on every ride. The
device logs each coast-down estimate next to the level in use. After a month the data decides whether the device
may correct levels 1–8 by itself.

**Battery budget (estimates, to be replaced by measurements in FW5)**

| State | Current | Per month (12 rides of 1 h) |
|---|---|---|
| Idle: Bluetooth off, display asleep, waiting for a pedal turn or a button | 10–30 µA | 7–22 mAh |
| Ride: Bluetooth with the Watch, one notification per second | 0.5–1.5 mA | 6–18 mAh |
| Display on, dimmed, during rides | 5–10 mA | 60–120 mAh |
| Display at full brightness (30 s after a button press) | 10–15 mA | a few mAh |
| **Total with the display on during rides** | | **about 80–160 mAh** |
| Total with the display off after 30 s | | about 20–45 mAh |

1500 mAh × 80 % usable = 1200 mAh, so even the brighter setting leaves several months per charge on paper. The
cell's own self-discharge is larger than the idle current. The requirement "not more often than once a month" is
met with a wide margin if the measured numbers are anywhere near these.

## 10. Open questions

Decisions needed from the owner. Each has a default that is used if nothing else is said.

- Q9. Number of buttons: two ("+" and "−") or three (adds MODE to switch screens)? Default: **two**; the third pin
  stays reserved.
- Q10. Display while riding: stays on, dimmed, or turns off 30 s after the last button press? Default:
  **stays on, dimmed**. Estimated cost: about 10–13 % of the battery per month instead of 2–3 %.
- Q11. First press with the display off: only wake the display, or also change the level? Default: **only wake**.
- Q12. Text on the display: English ("LEVEL", "LOW BATTERY") or symbols only? Default: **English, few words**.
- Q13. Where the box sits on the bike (this sets the wire length to the reed plug and the enclosure shape).
  Default: **where the stock console was**, since the reed and grip cables already end there.
  Decide before stage FW4.
- ~~Q14~~ DECIDED 2026-12-02: charge current **100 mA** (finding E8: neither 50 nor 100 mA fills 1500 mAh within the
  charger's safety timer in one go; 100 mA fills more per plug-in, 0.067 C is safe). `CONFIG_XBIKE_CHARGE_CURRENT_100MA` defaults to y.

- Q4 (still open). A current meter for microamps (about 100 EUR)? Default: **no**.

Closed: Q15 grip pulse over Bluetooth (never; display only, not logged — owner 2026-11-30), Q1 hosting (public GitHub repository), Q3 debug probe (no), Q5 spare board as pulse generator (yes),
Q6 where tests run (locally in the container and in CI), Q7 and Q8 (Apple Home questions, moved to the optional
track), keep or remove the stock console (removed, kept in a bag; 2026-11-29).

## 11. Optional track: the level from Apple Home and Siri (parked)

Not on the way to the first release. Kept because the groundwork exists and it can be added later without
changing the hardware.

- What exists: the Apple Home experiment (a Matter **Thermostat** with a 1–16 setpoint works well in Home and with
  Siri; see `docs/findings.md`), the tested mapping in the core (`home_level_map`), the virtual device in
  `tools/x1-home/`, and a flash layout that already reserves the Matter factory-data area.
- What it would need: Matter over Thread on the same chip as Bluetooth (unproven: size, coexistence, idle current),
  pairing without a QR label on the box, and a rule for who wins when the buttons and Home disagree (proposal: the
  most recent change wins, and the display always shows the result).
- Decision point: after the first release, if the owner still wants Siri.

The original design notes for this track follow.

### Original notes: Knob level from Apple Home and Siri (chosen 2026-11-29, instead of a sensor on the knob)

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
