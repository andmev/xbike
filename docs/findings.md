# Research on the inSPORTline Xbike Max (2026-11-26)

All findings come from measurements made from a Mac (tools in `tools/mac/`) and from the bike's manual.
The plan built on these facts: [`tasks/plan.md`](../tasks/plan.md).

## Bike and console
- Console: 2×AAA, no mains power, no USB. At the back there are SENSOR (reed switch near the flywheel) and PULSE (handlebar sensors) sockets.
- It turns on with a button or a motion sensor and turns off after 4 minutes of inactivity (English manual, p. 11).
- Resistance: magnetic brake, 16 levels, **manual** knob; it is not measured anywhere. Flywheel 3 kg, max user weight 125 kg.
- Console cables: red "sensor cable" (items 31/36) and black "pulse cable" (items 30/35), joined by plugs in the console bracket.
- Red plug: 2 pins, pitch ≈ 2.5 mm, wire-to-wire with a latch, probably **JST-SM 2-pin**.
  Reed switch: open — OL, closed — ~2.6 Ω.
- The 24-month warranty does not cover "design changes" → we connect only through a removable adapter.

## Bluetooth module
- A separate FitShow FS-BLE-V3X board (firmware LowCode.2A18, software V2.0.9Gbeta), 4 wires to the console: T, R (UART), −, +.
- Advertising: name "Xbike MAX", services `0x1826` (FTMS) + `FFF0`; FTMS service data `01 20 00` = Indoor Bike.
- Services: FTMS `1826`, `FFF0` (FitShow), `FEE0`, `FFE0`, `15F1E600-…`, Device Info, Battery (level of the console's AAA cells), `F000FFC0` (TI OAD, firmware update, **do not touch**).
- It connects from a Mac instantly and reliably (up to 7 minutes without drops). The instability was on the side of the iPhone apps.

## What the bike really transmits (FTMS Indoor Bike Data `0x2AD2`)
Frame with flags `0x0B54`: speed (0.01 km/h), cadence (0.5 rpm), distance (uint24, m), power (sint16, W),
energy (kcal), heart rate (bpm), time (s). Frame with flags `0x0021`: resistance level (always 0).

| Field | Conclusion |
|---|---|
| Cadence | **real** (reed switch) |
| Speed | exactly 0.26 × cadence |
| Power | exactly 1.3 × cadence; the resistance knob has no effect (1.28–1.30 W per revolution from the lowest to the highest level) |
| Resistance | always 0 |
| Heart rate | from the hand grips, unreliable: 158–160 bpm at complete rest |
| Time | counts real time from the start, even when the pedals are still |
| After stopping | distance freezes at once, cadence falls smoothly to 0 in ~3 s |

- The bike acknowledges FTMS Control Point commands (request control, start, resistance 1–25 in two formats, ERG 50/150/300 W)
  with a "success" code (`80 xx 01`), but **changes nothing**. In a blind test the owner felt nothing.
- The MODE/SET/RESET buttons have no effect on Bluetooth. RESET does not even zero the time, distance and calories in BLE.
- FitShow `FFF2`: replies came only to `50 00` → `00 58 08` and `42` → `00`. The other private channels stayed silent.
  The second `FEE4` byte duplicates the heart rate from the grips.
- Ranges (FTMS): resistance 1.0–25.0 step 1.0 (`2AD6`), power 0–9999 W (`2AD8`), Feature `fe 56 00 00 / 0e 00 00 00`.

Full log of the 14-stage guided session: [`log-2026-11-26-guided-session.txt`](log-2026-11-26-guided-session.txt).

## Apple Watch
- watchOS accepts an emulated Cycling Speed & Cadence sensor (`0x1816`, crank only, Feature `0x0002`, Location `0x06`):
  Settings → Bluetooth → Health Devices → "Xbike Cadence".
- An Indoor Cycle workout on 2026-11-26, 18:38–18:41, saved **Avg. Cadence 59 RPM** (test bridge `XbikeBridge` on the Mac).
- During a workout the Watch subscribes to notifications and receives a packet every second. Short unsubscribes/resubscribes happen (pause, switching screens).

## XIAO nRF52840 board (from Seeed documentation, schematic v1.2)
- BQ25101 charger: ~50 mA (P0.13 Hi-Z, default) or ~100 mA (P0.13 LOW). The TS input sits on a 10 kΩ resistor, so **temperature is not monitored**.
- Battery → 1 MΩ / 510 kΩ divider → P0.31 (AIN7). Reading is enabled when P0.14 = LOW. **P0.14 HIGH is forbidden** (risk to P0.31, wiki FAQ Q3).
- **There is no battery reverse-polarity protection.**
- Power: USB through the SDM20U40 Schottky diode, battery through the LP0404N3T5G P-MOSFET, SGM2040-3.3 regulator (250 mA).
- nRF52840: System OFF 0.4 µA (no RAM retention). Absolute maximum on a pin is VDD + 0.3 V.
  Wake-up from System OFF uses the SENSE mechanism on any GPIO.
- The Arduino core's `systemOff(pin, wake_logic)` always enables its own pull and waits for a given level → we need our own version.

## Charger safety timer (E8) (2026-11-29, datasheet and schematic, not yet observed on the board)

**Result: a 1500 mAh cell does not finish charging before the BQ25101 safety timer, at either charge current.**

| | default (P0.13 Hi-Z) | P0.13 LOW |
|---|---|---|
| R_ISET (schematic) | 2.7 kΩ (R18) | 2.7 kΩ ∥ 2.7 kΩ (R18, R12) = 1.35 kΩ |
| Fast-charge current I = K_ISET / R_ISET, K_ISET 129 / 135 / 145 A·Ω (min/typ/max) | 47.8 / 50 / 53.7 mA | 95.6 / 100 / 107.4 mA |
| Time a 1500 mAh cell needs (constant current only, the CV tail comes on top) | ≈ 30 h | ≈ 15 h |
| Fast-charge safety timer t_MAXCH: 34 000 / 38 800 / 45 000 s | 9.4 / 10.8 / 12.5 h | 9.4 / 10.8 / 12.5 h |
| Charge put in before the timer stops it (current × timer, worst to best case) | ≈ 450–670 mAh (30–45 %) | ≈ 900–1340 mAh (60–90 %) |

- The timer is active on this board: TS goes to GND through R20 = 10 kΩ, so V_TS ≈ 50 µA × 10 kΩ ≈ 0.5 V. That is the normal
  window. The timer would only be held in reset in TTDM, which needs TS ≥ 1.6 V.
- When the timer runs out, charging stops and /CHG (P0.17) goes high-impedance. The firmware then sees "USB present, not charging"
  below 4.1 V. Only a new charge cycle restarts the timer: unplugging and replugging USB, a TS disable or TTDM.
- The timer clock runs at half speed during thermal regulation or input DPM. The 30-minute pre-charge timer applies only
  below 2.5 V.
- Consequence for E8: an empty cell needs about 3 USB plug-ins at 50 mA, or 2 at 100 mA. Choosing between 100 mA (drive P0.13 LOW)
  and a "replug USB" hint was a product decision (Q14, decided 2026-12-02: 100 mA): by default the firmware drives P0.13 LOW (about 100 mA, `CONFIG_XBIKE_CHARGE_CURRENT_100MA=y`); `n` leaves it undriven (about 50 mA).
- Sources: TI bq2510x datasheet SLUSBV8C (Aug 2014, revised Nov 2014): §7.5 Electrical Characteristics (K_ISET, t_MAXCH, t_PRECHG),
  §8.3.6 ISET, §8.3.9 Timers, TTDM; Seeed "Seeed Studio XIAO nRF52840 v1.2" KiCad schematic (260828), sheet "02 XIAO Header &
  nRF52840": U2 = BQ25101YFPT, ISET = R18 2.7 kΩ to GND plus R12 2.7 kΩ to P0.13, TS = R20 10 kΩ to GND, /CHG to P0.17.
- To check on the board: charge an empty cell from USB and log the time at which P0.17 goes HIGH and the voltage at that moment.

## Resistance knob: magnet test (2026-11-26, iPhone 18 Pro Max + phyphox)
- Scripts: `tools/mac/experiments/knob_phyphox.py` (guides through the levels by voice, reads phyphox remote access),
  `locate_sensor.py`. Data: `tools/mac/experiments/data/`.
- The iPhone 18 Pro Max magnetometer is **at the bottom center, next to USB-C** (a magnet near the cameras reads −7 µT, at the bottom −3530 µT).
  phyphox raw mode: noise ~0.2 µT.
- Without magnets: the field change from level 1 to 16 is only ~25 µT (steel moves in the knob, but weakly).
- 3×8×3 at 120°: a large signal, but the upward and downward sweeps differ by up to 82 µT, and the layout is symmetric → rejected.
- **3×8×5 in thirds of the scale with different orientations: 16 of 16 levels recognized correctly** on the downward sweep
  against the calibration of the upward sweep. The smallest difference between neighboring levels is 35 µT (at the iPhone sensor depth), the
  up/down difference is 6–51 µT, largest at levels 1–2.
- **The live test (fast switching) failed:** the fingerprints shifted by 21–200 µT and the drift grew. The magnetic
  approach was rejected; a direct measurement of the knob angle is needed.

## Spin-down test (2026-11-29, iPhone on the crank arm, phyphox gyroscope 100 Hz)
- Scripts: `tools/mac/experiments/spindown_phyphox.py` (recording), `spindown_analyse.py` (analysis).
  Data: `data/spindown-A-20261129-094106/` (levels 1–16, 2 attempts each, spun by hand to 30–90 rpm).
- The signal is clean (rotation about the Z axis, noise ~0.01 rad/s). The weight of the phone on the crank makes a "pendulum",
  so the model is `dω/dt = −(a + bω) + c·sinθ + d·cosθ`; at levels 14–16 the spin-down is under half a turn and the model is unstable there.
- Direct measurement without a model: the time to fall from 30 to 10 rpm (mean of 2 attempts, spread ±4%):

| level | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 | 13 | 14 | 15 | 16 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| s | 1.66 | 1.71 | 1.61 | 1.52 | 1.50 | 1.46 | 1.30 | 1.24 | 1.19 | 1.04 | 0.88 | 0.79 | 0.63 | 0.50 | 0.45 |
| brake ×(level 2) | 1.0 | 1.0 | 1.0 | 1.1 | 1.1 | 1.1 | 1.3 | 1.3 | 1.4 | 1.6 | 1.9 | 2.1 | 2.6 | 3.3 | 3.7 |

- **Levels 1–7 are almost identical** (±10% at low speed); the real braking grows from level 8, strongest at 12–16.
- Part of the braking is proportional to speed (b): levels 2–6 b ≈ 0.2 1/s, level 13 b ≈ 0.75 → at a cadence of 80 the
  difference between levels is larger than at 30 rpm (model extrapolation: level 2 ~25, level 13 ~72 rpm/s).
- This is a **relative** curve. Watts need the moment of inertia: repeat the test with a known mass on the crank.
- Level 1, attempt 1 is empty (not spun up); level 1, attempt 2 is cut off by the 8 s window.

### Runs B and C (2026-11-29) and the final curve
- Recording was improved: 6 s pause, start with the phone facing down, adaptive duration, repeat of weak attempts; at levels
  12–16 spin-up at level 1 and a quick turn of the knob (the analysis finds the moment the brake kicked in by itself).
  Hand speed 100–130 rpm. B: 16→1, C: 1→16. Analysis by the integral method (no differentiation).
- **The brake weakens with speed**: model b·ω/(1+(ω/ωc)²), ωc ≈ 200 crank rpm (SSE −13…−42% against the linear one).
- **Inertia from the phone's weight** (249 g + case ~32 g, center 75 mm from the axis): K = m·g·r/I = 0.102 rad/s² →
  **I = 2.03 kg·m² ±8%** (18 spin-downs of ≥ 3 turns). The start phase averages 35° from "down" (a push by hand),
  so the phase is left free.
- Repeatability (deceleration at 30 rpm): levels 1–9 ±1–4%, 10–14 ±4–9%, 15 ±26% (one bad attempt).
  Run A at levels 14–16 is unusable (spin-down under half a turn); for 12–16 we use B+C.
- Knob backlash: at 10–11 a downward approach gives a 7–13% stronger brake; at 13–16 B and C (both from below) differ by ~10%.
- The conclusion "levels 1–7 are almost identical" held only at 30 rpm. At 80 rpm the difference is already ×1.7.

| level | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 | 13 | 14 | 15 | 16 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| W at 60 rpm | 21 | 22 | 24 | 26 | 28 | 31 | 34 | 37 | 42 | 47 | 55 | 64 | 72 | 91 | 119 | 166 |
| W at 80 rpm | 32 | 34 | 36 | 39 | 43 | 47 | 53 | 59 | 66 | 75 | 88* | 104 | 111 | 146 | 192 | 272 |
| W at 90 rpm | 37 | 40 | 43 | 47 | 51 | 56 | 63 | 70 | 79 | 90 | 106* | 125 | 133 | 176 | 232 | 330 |

\* extrapolation above the measured speed. Levels 1–11: A+B+C, 12–16: B+C. Absolute error ±10–15%.

## Experiment X1: how a level looks in Apple Home (2026-11-29)

A virtual Matter device (`tools/x1-home/`, matter.js 0.18.1) on a Mac, added to the owner's Home. Three types in turn.

| Type | Look in Home (iPhone) | What Home sends | Owner's verdict |
|---|---|---|---|
| Dimmable Light | yellow slider, "34 %" | `moveToLevelWithOnOff`, ~4 values/s while moving; 87 → 34 % (formula `round(v·100/254)` confirmed) | "not useful" |
| Fan, MultiSpeed, SpeedMax 16 | the same slider, blue, "30 %" | only `PercentSetting` (3, 24, 60, 80, 40, 20, 70, 90, 60, 30); Home never touches `SpeedSetting` | "the same but blue" |
| **Thermostat**, heating, limits 1–16 °C | "HEAT TO 9,0" dial, a number without a percent sign | `OccupiedHeatingSetpoint` in hundredths of °C: 600, 400, 300, 100, 1600, 1350, 950, 100, 900 | "MUCH BETTER", "looks great" |

- **Decision: Thermostat.** Home respects the limits 1 and 16 (it reached exactly 100 and 1600).
- **Siri:** "set Bike to 12" → the device received exactly 1200, and Home showed 12,0. The Siri banner said "Cooling to 12 °C"
  (the temperature wording stays; this is the price of the Thermostat type).
- **Half steps:** the Home dial moves in steps of 0.5 (1350 and 950 arrived). The firmware rounds to an integer and writes it back.
  Whether the dial then "sticks" to integers has not been checked yet (check on the virtual device before FW3.2).
- **Not checked:** the look and the Digital Crown on Apple Watch; the Heat/Off mode switch; behavior with °F units.

## First run on hardware (2026-11-29)

Board: Seeed XIAO nRF52840 **Sense**; bootloader `UF2 Bootloader 0.6.1` (Nov 12 2021), `SoftDevice: S140 version 7.3.0`
reported in `INFO_UF2.TXT`. Firmware: `ble_only` debug build, flashed by copying the UF2 after `check_uf2.py`.

What was observed:

- The board restarts into the firmware by itself and enumerates as a Zephyr USB serial device.
- Boot log: `boot battery 3758 mV, usb 1, charging 0` (no battery connected, see below); NVS mounted (8 sectors of 4096 bytes); reed input on
  pin 2 with both edges; Bluetooth ready with a static random address; `xbike: running, ble_only`.
- The periodic thread report shows every thread alive and the CPU about 99 % idle. Highest stack use seen:
  thread analyzer 57 %, USB controller 56 %, USB device 47 %, main 35 % (during boot), logging 30 %.
- A double press of RESET while our firmware was running brought back the bootloader drive (checked once).
- Warning at boot: `Num of Controller's ACL packets != ACL bt_conn_tx contexts (3 != 6)` (a buffer-count mismatch
  in the configuration; being fixed).

Practical notes for flashing:

- The bootloader's double-press window is about half a second: press RESET twice like a fast mouse
  double-click. A slower second press simply restarts the board.
- Opening the factory firmware's serial port at 1200 baud switches the board to the bootloader's **serial-only**
  update mode: no drive appears, so this cannot replace the button for UF2 flashing.
- Boot messages are printed before the host opens the USB serial port, so they are lost unless a listener
  reconnects immediately; the firmware now repeats a boot summary for this reason (bench and debug builds).

### Bluetooth on air, bench build (same day)

The `bench` build replaces the reed input with scripted pulses (20 s idle, 60 rpm for 60 s, 90 rpm for 60 s,
15 s stop, 80 rpm for 120 s, 30 s idle, repeating). Checked from a Mac with `tools/hil/XbikeCheck`:

- Advertising started 1 s after the first scripted pulses, fast (20 ms) for 30 s, then slow (1022.5 ms), as designed.
- The Mac found the device, connected and subscribed; Device Information reads manufacturer `xbike`, model
  `XIAO nRF52840 bridge`, firmware `0.0.0-dev`.
- 105 Cycling Speed and Cadence notifications in 104 s (interval 0.73–1.26 s, mean 1.000 s). Cadence computed by
  the receiver: exactly 60 rpm during the 60 rpm phase, 89.96–90.02 rpm during the 90 rpm phase. Crank
  revolutions went from 5 to 133 with no gap or repeat.
- Connection parameters requested by the device were accepted by macOS: 105 ms interval, latency 0, 6 s timeout.
- The boot summary shows `reset pin, prev uptime 0 s, short resets 0, crash none, store flags 0x00, level 0`.
- The same Bluetooth address was reported on every boot, including after flashing a different build.
- A second double press of RESET from our firmware again brought back the bootloader drive.
- No Cycling Power notifications: expected, the `ble_only` configuration sends cadence only.
- The earlier buffer-count warning is gone. One benign warning remains at connection time:
  `bt_l2cap: Ignoring data for unknown channel ID 0x003a`.

Device name: with the name only in the scan response, Apple Watch listed the bridge under Health Devices as
plain "Accessory" and the Mac scan reported an empty name. With the name in the advertising packet itself, both
show "Xbike" (confirmed on the Watch and from the Mac).

Apple Watch: after connecting "Xbike" under Health Devices, an Indoor Cycle workout shows cadence from the
bridge (bench build, scripted pulses). Not yet recorded: the exact values per phase, what the Watch shows
during a stop, and how long the connection is kept outside a workout (experiment X3).

Battery readings in these runs are not meaningful: **no battery was connected**. With USB power and no cell the
charger output floats, which explains the two different boot readings (3758 mV and 4156 mV) with "charging 0".
The battery measurement still has to be checked against a multimeter once a cell is soldered on.

Not yet observed on hardware: the real reed input, sleep current, the battery
reading compared with a multimeter, storage surviving a power cycle, the watchdog.

## Reed line voltage (2026-11-29)

Measured across the two pins of the console half of the red plug, plug open, auto-ranging multimeter:
**3.055 V DC with the console asleep.** The console therefore keeps its pull-up on the reed line while it
sleeps: wiring **Variant A**. With the console connected (the earlier Y-adapter design) the bridge would need no
pull-up of its own, and the level is safely below the 3.4 V limit for a direct connection through 1 kΩ.
**Superseded (2026-12-02):** the console is now unplugged and stored, the reed plug goes straight to the device
(one wire through 1 kΩ to D0, the other to GND), and the device provides the pull-up
(`CONFIG_XBIKE_REED_PULLUP=y`, the default). See [build-guide.md](build-guide.md).
The ground pin is the one under the black probe when the reading is positive. A second reading a few minutes later was 3.038 V; swapping the probes shows the same value with a minus sign.

**Pulses per pedal revolution: 1** (5 continuity beeps in 5 slow revolutions on the reed-switch half).

Consequences of one pulse per revolution:

- Cadence needs nothing more: one pulse is one crank revolution (`CONFIG_XBIKE_PULSES_PER_REV=1`).
- The coast-down level check is limited, as measured in [coast-accuracy.md](coast-accuracy.md): it gives an
  estimate only for long coasts at levels 1–8, and a coarse "heavy" result at levels 14–16. Levels 9–13 cannot
  be checked this way, so for those the level the rider sets in Apple Home is trusted (with the plausibility cap
  on sustained power as the only safeguard).

## Design decision: display and buttons instead of Apple Home (2026-11-29)

The resistance level (1–16) is now entered **on the device with two buttons and shown on a 0.96" OLED display**,
instead of through Apple Home. Reasons (`tasks/plan.md`, section 1):

- Apple Home needs Matter over Thread on the same chip as Bluetooth. That was the riskiest part of the project:
  it was unknown whether it fits in flash and RAM, whether it coexists with a Bluetooth connection to the Watch,
  and it costs the most battery while idle.
- A display and two buttons are simple, need no hub and no pairing, work anywhere, and show the rider what the
  device believes the level is, which also helps against a forgotten or wrong level.
- Radio becomes Bluetooth only, and power can be sent on the Watch in the one product build.

The result of the Apple Home experiment above (a Matter Thermostat with limits 1–16 works well in Home and with
Siri) stays valid for the optional, parked Apple Home track.

## Stock console taken apart (2026-11-29)

Decision: the device replaces the stock console; the console's boards are kept in a bag. What is inside:

| Board | Markings | Connects to |
|---|---|---|
| Main board (orange, paper-phenolic) | `25-3633-A-P008`, `2025-6-27`; MCU under a black blob; LCD contacts; buzzer `BZ` | `SENSOR` (the reed plug, 2 wires), `POWER +/−` twice (battery box, and power to the Bluetooth module), `+ M R S` (button strip: MODE, RESET, SET), a 4-pin socket `− O E +` (pulse board) |
| Hand-grip pulse board (green) | `SH601-M1`; chip under a black blob; `CN2` pads to the four grip wires; 4-pin 2.54 mm header `+ E O −` | plugged into the main board's `− O E +` socket; a separate single black wire from pin `O` runs towards the FitShow Bluetooth module (to be confirmed by continuity) |
| FitShow FS-BLE-V3X Bluetooth module | `T4125`; pads `+ − R T` | main board (power and UART) |
| Button strip | `RESET`, `MODE`, `SET` | main board `+ M R S` |

The reed plug goes straight to the main board's `SENSOR` pads; it does not pass through the pulse board.
The role of the pulse board's pin `E` (ground or an enable input) is not known yet.

## Grip pulse board on the bench (2026-11-29)

Wiring: pulse board `+` → 3V3, `−` → GND, `O` → D6 (P1.11), `E` → D7 (P1.12), USB power, bench firmware with the
pulse probe (`firmware/app/src/adapters/pulse_probe.cpp`), live view `tools/hil/pulse_live.py`.

- **D6/D7 are the XIAO's UART pins** (TX = P1.11, RX = P1.12). The board leaves `uart0` enabled, and with
  `CONFIG_SERIAL=y` its driver held D6 high and blocked D7. `uart0` is now disabled in the overlay (the console is
  USB CDC ACM).
- **`E` is an active-high enable.** With `E` low or floating the board's output never moves; with `E` high it reacts
  to hands on the grips.
- **`O` is open-collector**: it needs a pull-up (the device's internal one works); without it the pin reads a
  constant 0.
- **What `O` sends with `E` high and both hands on the grips:** a steady train of short low pulses, period
  100.1 ms (the board's own clock), each low for about 2.3 ms. Nothing with hands off. A few longer lows
  (13–550 ms) appear when the hands are placed or moved.
- Long lows spaced about 1.0 s apart that drift slowly against the board's 100 ms grid turned out to be
  **interference from the device's own Bluetooth advertising** (interval 1022.5 ms): they disappear when the
  radio is silent.
- **No heartbeat could be found in the signal so far**: with the radio silent, neither the pulse spacing (jitter
  0.06 ms) nor the pulse widths show a rhythm near the Watch's 69–71 bpm in about 90 s of holding. Open: whether
  the console drives `E` with a pattern (a request/response protocol) or the board needs something else before it
  reports beats. Next step: observe the console and the pulse board together.

### Pulse board driven by the stock console (2026-11-29, later the same evening)

The pulse board was connected back to the console's main board (console on 2×AAA, woken with MODE) while the
device only listened on `O` and `E` (probe listen mode, radio silent).

- **What the console does on `E`:** at wake it sends about 30 bursts, one per second, of 12 pulses at 50 Hz
  (10 ms high, 10 ms low, 230 ms per burst); after that it holds `E` high. So `E` is an enable, as found on the
  bench; the bursts look like a start-up pattern, not a data protocol.
- **What the board sends on `O`:** the same short low pulses, but on the console's ≈3 V supply their spacing varies
  between about 100 and 111 ms (median 104.9 ms) instead of the fixed 100.1 ms seen on the device's 3.3 V.
- **Heart rhythm:** looking for a rhythm in that varying spacing over three holds (32 s and 58 s analysed; Watch
  67–69 and 72–74 bpm, the second with moist palms) gives strongest components at about 140–160 bpm, with weaker
  ones near 55–85 bpm. **The strongest component matches the 158–160 bpm the stock console showed at rest**, so the
  console itself was most likely reading noise. No reliable heart rate can be read from the grips with what is known
  now.
- Decision pending with the owner: park the grip heart rate (the Watch records heart rate in Health anyway) or
  continue the research with longer recordings against the Watch's own heart-rate samples.
- Owner's note: the stock console's own display showed a more or less normal grip pulse; the 158–160 bpm at rest came
  from the FitShow module's FTMS data. So the console's MCU decodes `O` in a way not understood yet. An attempt to
  read the console's computed heart rate through the FitShow module failed: with the black `O` wire to the module cut,
  the module did not advertise at all. With the console powering the board, pulse widths vary at random between 0.1
  and 10 ms (likely slow rising edges with only the console's pull-up), so widths carry no information; the pulse
  spacing varies between 100 and 111 ms.
- Caveat: the last recording that evening ran on the other session's bench build (pulse probe driving `E` high),
  not on the listen build, so the console and the device both drove `E` high during it.
- Next step if the grip pulse is pursued: put the console's LCD glass back so its pulse reading can be compared with a
  simultaneous recording of `O` — that comparison is the missing key to the encoding.

### What the pulse board looks like (photos, 2026-11-29)

- Silkscreen: `SH601-M1`, revision `V2.2`, and a number `2552` (probably a date code, week 52 of 2025).
- The chip is a **black epoxy blob (chip-on-board)**, so it has no marking and cannot be identified. No crystal is
  visible, which fits the board's 100 ms pulse train drifting with the supply voltage (an RC clock).
- Grip connector `CN2`: `R C C L`, i.e. right, two common, left. This is the usual four-electrode layout: one sensing
  and one common plate per hand, with the commons tied together.
- Output connector `CN1`: `+ E O −`. A resistor marked `205` (2 MΩ) sits next to `E` and `O`.
- Two footprints for electrolytic capacitors, `C10S` and `C11S`, are left empty.
- A web search (`reports/` in the session, not committed) found no datasheet or listing for `SH601`. A Chinese module
  with the same `V E O G` pins (enable active high, output normally low) exists, and every documented grip board
  sends one pulse per heartbeat, unlike the fixed 10 Hz train recorded here. Grip heart rate stays parked.

### Pulse board on the FitShow module, against the Watch (2026-11-30)

Setup: the board wired to the FitShow BLE module as stock (the module now drives the display), our device listening on
`O` and `E` with no pull-up of its own and the radio silent (`CONFIG_XBIKE_BENCH_FAKE_REED=n`,
`CONFIG_XBIKE_PULSE_PROBE_LISTEN=y`). The Mac read the module's heart rate over BLE at the same time. Reference: an
Apple Watch "Indoor Cycle" workout. Protocol: hold 2 min at rest, 20 squats, hold 2 min.

- **`O` is a slot stream, not a pulse per beat.** With the module's own pull-up the line runs on an exact 125.000 ms
  grid: each slot starts with a ~22.9 ms low, then stays high (call it 1) or low (0) for the rest of the slot. That is
  8 slots a second. Hands off: all slots 0. Earlier recordings (100–111 ms, random widths) were made with our pull-up
  or on other supplies and showed this stream distorted.
- About a quarter of the slots are 0, in groups of one or two. No slot position is fixed when the stream is folded on
  12 or 24 slots, so it is not a framed serial word. Both holds show a weak repeat every 12 slots (1.5 s) that does not
  change with the pulse.
- **Nothing in the stream follows the Watch.** Watch: about 76 in the first hold; 109 right after the squats, falling to
  about 85. Zero groups per minute in 15 s windows: 80–108 in the first hold, 60–100 in the second, with no fall after
  the squats. The share of 0 slots, the run lengths and the strongest repeat behave the same way.
- **The FitShow module does not measure either.** In three holds its value started at 52, 98 and 76, rose by exactly
  26–27 every few seconds and stopped at 150–160 until the hands came off. The second hold, after the squats, gave the
  same 150–158 as the first at rest. The `FEE4` value mirrors it.
- First conclusion (H0, no usable heart rate) was **too early**: it relied on the module's BLE value. The console's own
  display shows a different, plausible number (owner: display 72 / Watch 83, later display 78–80 / Watch 73–74),
  updated every 2–5 s at irregular moments, and it follows jumps in the pulse.
- Live comparison by the owner: the number of zero groups per minute over 10 s, and 480 / mean group interval (in
  slots), roughly follow the display; 480 / median interval does not (it can only take a few values).
- The spectrum of the zero-slot series has fixed lines at about 119/min and 160/min (and 59.5) in every hold, at rest
  and after squats. 50 Hz mains sampled at 8 slots/s aliases to about 2 Hz (120/min), so these are most likely mains
  pickup (the `E` input also showed clean 50 Hz when floating). Unplugging our device from the Mac did not make the
  display good, so the pickup is not only from our rig.
- **Owner's decision:** the grip pulse is too poor to send to the Watch or Health; show it on our own display as it
  is, as a rough number.
- **Video of the display (14:02:39–14:04:18, one frame every 5 s), owner's real pulse at most 74 throughout:** `P`,
  `P`, then 74, 84, 93, 99, 106, 108, 114, 116, 122, 124, 130, 134, 141, 145, 152, 155, 159, 162 — a steady climb of about
  1 bpm per second for the whole 84 s hold. The BLE value in the same hold: 74 → 126 → 153 → 160 in 25 s. Our zero-group
  rate stayed at 84–120 (480 / mean interval 97–127). So the console display ramps too, only more slowly than the BLE
  value; the plausible numbers seen earlier were the first seconds of a hold. **Neither the display nor the module
  measures the pulse**, and the stream itself reads 30–50 above the real pulse.

### Pulse board alone on the device (2026-11-30, FW3.12)

Setup: FitShow and console unplugged; the board's `+` on the device's 3V3, `−` on GND, `E` driven high by D7, `O` on
D6 with the internal pull-up; radio silent (`CONFIG_XBIKE_BENCH_FAKE_REED=n`, probe not in listen mode). Hands off,
hold at rest, 30 squats, hold; the Watch showed 81–83 in the holds. Recording:
`tools/hil/data/pulse-2026-11-30-board-only.log`.

- **The 125 ms slot stream is gone.** With hands on, `O` is a fixed train of ~2 ms lows every 100.15 ms (standard
  deviation 0.11 ms over 1520 periods). Hands off: `O` stays high. A few times a minute a 330–560 ms low or high
  appears, at moments of grip contact, not at a heartbeat rate.
- Neither the low width nor the period varies by more than one or two timer ticks (30.5 µs): standard deviation
  0.02–0.06 ms, with no spectral peak near the Watch's 81–83.
- **What the FitShow-era stream really was:** the module runs its own exact 125 ms grid on the shared line. The
  board's 10 Hz train beating against that 8 Hz grid gives a 2 Hz pattern, which is the fixed ~119/min line in every
  FitShow recording. The "zero groups" (A and C) were this beat, not heartbeats, which is why they sat at 90–120 at any
  real pulse. The owner's live view showed 45–50 on the board-only stream only because the slot decoder does not fit
  a 2 ms train.
- **Conclusion (FW3.12):** no usable heart rate is reachable from this board, alone or through the FitShow module.
  FW3.13, FW3.14 and FW3.17 are dropped.

## Firmware with display and button support on the board, nothing soldered yet (2026-11-29, evening)

Bench build from develop 781c888 (core UI, buttons adapter, display adapter, pulse probe), flashed from the Mac
with `firmware/scripts/flash.sh` and **no button press**: the 1200 baud touch put the board into the UF2
bootloader, the drive appeared, the file was copied and the board restarted by itself.

- Boot log: `buttons: up pin 3, down pin 28, both edges, internal pull-ups`; the display driver reports
  `Failed to initialize device`, and the adapter logs once `display: not found (-5), running without it`.
  Everything else runs: the absent display does not disturb the rest (corner case D1).
- Reset reason is reported as `software` after a flash through the touch, as expected.
- From the Mac (`XbikeCheck`): found as "Xbike"; subscribed with the battery characteristic present; one Battery
  Level record at connect; 31 cadence notifications in 30 s at exactly 60 rpm.
- **No Cycling Power notifications**, which is correct here: no level is stored and no button has been pressed
  (corner case P1). The battery value itself means nothing yet: no cell is connected.

Not yet observed: the display showing anything, a button press, power on the Watch.
