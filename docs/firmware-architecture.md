# Xbike bridge firmware: architecture, TDD and edge cases

> Status: **draft for approval** · 2026-11-29
> Tasks: [`tasks/todo.md`](../tasks/todo.md) (prefix FW) · Research with sources:
> [`reports/Xbike bridge firmware research.md`](../reports/Xbike%20bridge%20firmware%20research.md),
> notes in `research_notes/Xbike bridge firmware research/`.
> Markers: **[P]** — proven (verified against a source), **[H]** — hypothesis, to be checked by an experiment (section 9).

## 1. What the firmware does

| # | Function | For whom | State without it |
|---|---|---|---|
| 1 | Counts crank revolutions from the reed switch (shared with the console) | — | nothing works |
| 2 | BLE sensor: Cycling Speed & Cadence (`0x1816`) + Cycling Power (`0x1818`) + Battery + Device Info | Apple Watch | no data in the workout |
| 3 | A Matter over Thread device "Bike" with a level 1–16 | Apple Home, Siri, Watch | watts off, cadence works |
| 4 | Power = level table × cadence (section 9 of the plan), with the level checked against the coast-down | Watch → Health | cadence only |
| 5 | Measures the LiPo, protects it, lasts ≥ 1 month (goal: several months) | the owner | — |

**Main principle: cadence is untouchable.** No failure of Matter, Thread, the power estimate or the battery
(except full discharge) may stop cadence on the Watch. Everything else degrades step by step:
`watts + Home` → `watts with the last level` → `cadence only` → `sleep to protect the battery`.

## 2. Hard platform constraints

| Constraint | Consequence for the firmware |
|---|---|
| **nRF Connect SDK v3.4.x LTS (we use v3.4.2)** — the last branch where nRF52 has Thread; in v3.5 Nordic removed OpenThread on nRF52 and the Partition Manager [P] | pin the version in `west.yml` by SHA, **never update above 3.4.x** |
| The factory UF2 bootloader of the XIAO: `0xF4000–0xFFFFF`; the SoftDevice area `0x0–0x26FFF` is not used by Zephyr; the application starts at `0x27000` [P] | code ≤ **784 kB**: `0x27000–0xEAFFF`; `factory_data` `0xEB000` (4 kB); `storage` `0xEC000` (32 kB) |
| Nordic's standard partition file for the nRF52840 puts factory data and settings at `0xF7000/0xF8000` — **inside the XIAO bootloader** [P]; the first write would erase it [H] | our own DTS partition overlay + an automatic check of every UF2 (FW0.3) |
| Matter light bulb, release build with LTO: ~627 kB of flash, ~169 kB of RAM on the DK [P]; debug build 693–777 kB | release fits (margin ~150 kB minus our code); **full debug does not fit** → a separate "debug-lite" configuration |
| No MCUboot, no OTA | updates only over USB cable (UF2); settings in `storage` survive updates as long as the layout is unchanged |
| The board has only a RESET button (double press = bootloader) | pairing with Home and reset without buttons (section 5.5) |
| Zephyr tests (`native_sim`, `unit_testing`, BabbleSim) **do not work on macOS** [P] | all logic lives in a pure core without Zephyr, tested on the Mac with plain clang; the Zephyr level runs in a Linux container in CI |
| An erased bootloader can be restored only with an SWD programmer [P] | layout checks are mandatory; a programmer is insurance (question Q3) |
| Apple Home has no "number" type and no Mode Select; everything is percent or degrees; unsupported types are rejected by Home [P] | level = "lamp" brightness in percent (1–16 %) [H], final after experiment X1 |
| After a device **reboot** Apple hubs take 10–18 minutes to restore the connection (two reports) [P] | no System OFF between workouts; avoid reboots |
| BLE has priority over 802.15.4: Thread suffers during a BLE connection [P] | connection interval ~100 ms, Thread tolerates losses; compatibility test X4 |

## 3. Architecture

### 3.1 Layers ("ports and adapters")

```
┌────────────────────────────────────────────────────────────────────────────┐
│  firmware/core  — pure C++17, no Zephyr, no heap, no exceptions            │
│  debounce · crank · cadence · csc_codec · cps_codec · power_model · coast  │
│  level_trust · home_level_map · battery · activity · adv_policy · journal  │
│  app_core (the single owner of state: Event → [Command])                   │
└───────────────▲───────────────────────────────────────────┬────────────────┘
                │ events (Event)                            │ commands (Command)
┌───────────────┴───────────────────────────────────────────▼────────────────┐
│  firmware/app/adapters — thin, Zephyr/NCS                                   │
│  reed_gpio · ble_cycling (GATT, advertising) · home_matter (LevelControl)   │
│  battery_adc · store_settings · led · wdt_fault · diag_ble · power_mgmt     │
└───────────────▲───────────────────────────────────────────┬────────────────┘
                │                                           │
     reed switch, SAADC, BLE stack, CHIP stack, settings, RTC, WDT, LED, USB
```

Rules:
1. **The core knows nothing about the hardware.** No `#include <zephyr/...>` in `core/` — CI checks this (a grep test).
2. **One thread owns the state.** `app_core` handles events from a single queue (`k_msgq`). The reed-switch interrupt,
   the BLE callbacks and the CHIP thread **only put events into the queue**. The core has no mutexes and no races.
3. **Time is a parameter.** Every event carries a 64-bit timestamp in ticks of 1/32768 s. The core never asks a clock
   itself → tests control time, and a month can be "lived through" in milliseconds.
4. **Commands are data.** `app_core` returns a list of commands (`NotifyCsc{…}`, `StartAdv{interval}`, `SetHomeLevel{…}`,
   `PersistLevel{…}`, `EnterLowBattery`), and the adapters execute them. Tests compare the commands with the expected ones.
5. **Adapters have no logic.** Everything that can be decided with "if … then …" lives in the core and is covered by tests.

### 3.2 Events and commands

| Event | From | Data |
|---|---|---|
| `ReedEdge` | reed-switch ISR | time, line level |
| `Tick` | 1 s timer (active state only) | time |
| `HomeLevelWritten` | CHIP thread | `OccupiedHeatingSetpoint` (hundredths of °C) or `SystemMode`, source |
| `BleConnected / Disconnected / Subscribed` | BLE callbacks | connection id, which characteristic |
| `BatterySample` | SAADC | mV, whether USB is present, whether charging |
| `ThreadState / MatterState` | CHIP | attached / detached / commissioned |
| `Boot` | start | reset reason, saved state |

| Command | To |
|---|---|
| `NotifyCsc`, `NotifyCps`, `SetBatteryLevel` | `ble_cycling` |
| `AdvStart{interval}`, `AdvStop`, `DisconnectAll` | `ble_cycling` |
| `ReportHomeLevel{level}`, `ReportHomeMode{Heat}` | `home_matter` |
| `PersistLevel`, `JournalAppend` | `store_settings` |
| `Led{pattern}` | `led` |
| `EnterLowBattery`, `ArmTick{on/off}` | `power_mgmt` |

### 3.3 Threads

| Thread | What it does | Note |
|---|---|---|
| GPIO ISR (PORT/SENSE) | timestamp `k_uptime_ticks()`, `k_msgq_put(K_NO_WAIT)` | if the queue is full — a loss counter, no blocking |
| `app` (ours, priority above CHIP) | loop: take an event → `app_core` → execute commands | the only place with logic |
| BT RX / system queue | callbacks → events | we call `bt_gatt_notify` from the `app` thread |
| CHIP (Matter) | attributes, Thread | attributes are written from `app` only through `SystemLayer().ScheduleLambda` |
| Watchdog | fed from `app` if the loop is alive | 60 s, does not stop during sleep |

### 3.4 Device states

```
        ┌──────────── voltage < 3.30 V (after the filter) ──────────┐
        ▼                                                           │
 [LOW_BATTERY]  radio off, System OFF; exit only via USB/RESET      │
                                                                    │
 [IDLE]  System ON, core sleeps; Thread SED polls every 5 s;        │
   │     no BLE advertising; reed switch via a PORT event           │
   │ 2 pulses within ≤ 10 s                                         │
   ▼                                                                │
 [ACTIVE]  BLE advertising (20 ms × 30 s → 1022.5 ms), 1 Hz notify ─┘
   │       Tick 1 s, battery every 5 min
   │ 10 min without pulses → DisconnectAll, AdvStop
   ▼
 [IDLE]
```

Separately, independently: `Matter: UNCOMMISSIONED → COMMISSIONING (15 min after start) → COMMISSIONED`,
`Thread: DETACHED ↔ ATTACHED`, `Power trust: NO_LEVEL / ASSUMED / VERIFIED / CONFLICT` (section 5.3).

**Why not System OFF between workouts:** (a) Home must accept a level before the first revolution; (b) Apple hubs
need up to 18 minutes to restore the connection after a reboot; (c) the gain of ~3–5 µA is smaller than the battery
self-discharge (equivalent to 40–100 µA). System OFF remains only as protection of a depleted battery.

### 3.5 Two configurations from one code base

| Configuration | What is in it | Why |
|---|---|---|
| `ble_only` (`CONFIG_XBIKE_MATTER=n`) | reed switch, BLE, battery, sleep; watts off | the first working product and the **fallback** if Matter does not fit or does not coexist with BLE |
| `full` | + Matter/Thread, level from Home, watts | the goal |
| `*_debug` | the same logic, USB console, log, stack checks | debugging; not for battery use |

CI builds all variants on every commit.

## 4. Core modules (all through TDD)

| Module | Responsibility | Key tests |
|---|---|---|
| `debounce` | turn reed-switch edges into exactly 1 "revolution": count closures, require the line to return high, 100 ms dead zone | contact bounce 0.1–2 ms; the magnet stays on the reed for hours; slow "jitter" at the threshold; 250 rpm passes, 700 rpm is rejected |
| `crank` | cumulative revolutions `uint16` and the time of the last event in 1/1024 s (`uint16`, overflows every 64 s) | overflow of both fields; `PULSES_PER_REV` ≠ 1; a pause longer than 64 s |
| `cadence` | current cadence for the power formula; "predictive decay": if a pulse is late, cadence ≤ 60 / the previous interval; zero after 3 s | the first pulse after a pause gives no jump; smooth decay; stop |
| `csc_codec` | CSC Measurement, 5 bytes (flags `0x02`), Feature `0x0002` | reference bytes; the receiver formula gives 60 rpm for 60 pulses over 1 s |
| `cps_codec` | Cycling Power Measurement, 8 bytes (flags `0x0020`: crank data), Feature, Sensor Location | reference bytes; `sint16` with clamping; the same counters as in CSC |
| `power_model` | `P = I·(a_L + b_L·ω/(1+(ω/ωc)²))·ω`; table from `levels.csv` | matches the Python reference to ≤ 0.5 W on a grid of 16 levels × 20–130 rpm; clamping outside the measured range; 0 W at 0 rpm; no NaN |
| `home_level_map` | `OccupiedHeatingSetpoint` (hundredths of °C) ↔ level 1–16; rounding of half steps; Off policy; clamping | 100…1600 in steps of 50: integers → level, half steps → rounding and write-back; < 100 and > 1600 → clamping; Off mode does not change the level |
| `coast` | find a free coast-down to a stop in the pulse stream and estimate the level | replay of 95 recorded coast-downs (gyroscope → pulses): ±1 level at 1–11, "≥ 12" at 12–16; refusal with < 3 intervals, when the knob is switched, when pedaling resumes |
| `level_trust` | the level-trust state machine (5.3) | all transitions; source of the change; the "own" write to Home does not loop |
| `battery` | mV → % (LiPo table), median of 5 measurements, threshold hysteresis, "charging" | noise, sag under load, thresholds 3.50/3.40/3.30 V |
| `activity` + `adv_policy` | IDLE/ACTIVE states, advertising schedule per Apple's rules, timeouts | a single pulse does not wake advertising; 10 min of silence; restart |
| `journal` | compact diagnostic records (ring) | encode/decode; ring overflow |
| `app_core` | ties everything together; scenario tests | full scenarios (section 8.2), "a month of continuous operation", 64-bit time overflow is impossible, 32-bit counters are safe |

## 5. Key decisions

### 5.1 Reed switch
- Pin D0 (P0.02), **no internal pull** (Variant A) or with an external 1 MΩ (Variant B, after T0.3).
- Interrupt via **PORT/SENSE** (`sense-edge-mask` in the overlay): 2.4 µA against 17 µA with a GPIOTE channel [P].
- Timestamp — `k_uptime_ticks()` (64 bit, 30.5 µs). We do not use `k_cycle_get_32()`: it overflows in 36 h.
- The reed switch does not see the direction of rotation: pedaling backwards counts as forwards (a known limitation).

### 5.2 BLE for Apple Watch
- We declare both services manually (`BT_GATT_SERVICE_DEFINE`): there is no ready CSC/CPS library in Zephyr/NCS [P].
- CSC and CPS are fed from **one counter**, so it does not matter where the Watch takes cadence from.
- No encryption and no bonding (the specifications allow it, the test from the Mac passed), `CONFIG_BT_PRIVACY=n`.
- **The address is fixed forever**: a static random address computed from the chip's factory identifier, not stored
  in settings — otherwise a Matter reset would change the address and the Watch would have to be paired again.
- Advertising: 20 ms for the first 30 s, then 1022.5 ms (Apple's rules) [P]; both UUIDs + Appearance; the name "Xbike" in the scan response.
  After a disconnect advertising restarts from the `recycled` callback (the auto-restart was removed from Zephyr) [P].
- We request connection parameters of 90–105 ms, latency 0, timeout 6 s (within Apple's rules; Nordic recommends ~100 ms
  for coexistence with Thread) [P]. If the Watch refuses, we work with its parameters.
- Up to 2 Watches at once + 1 connection for Matter commissioning: `CONFIG_BT_MAX_CONN=3`.
- When standing still we keep sending at 1 Hz with unchanged counters (this is how the receiver gets 0 rpm by itself) [P].
- **"Watts unknown":** the specification has no "no data" value [P]. The default policy is **not to send
  Cycling Power Measurement**, and cadence goes through CSC. Whether the Watch then does not "hang" on the last watts and does not lose
  cadence is decided by experiment X3; fallback policies: send 0 W; send only cadence in CPS.

### 5.3 Level and trust in watts

| State | When | Watts on the Watch |
|---|---|---|
| `NO_LEVEL` | the level has never been set, or after a reset | no |
| `ASSUMED` | the level is set in Home (or restored from memory) | yes |
| `VERIFIED` | recent coast-downs agree with the level | yes |
| `CONFLICT` | ≥ 2 coast-downs in a row disagree with the level by ≥ 3 levels (or "light" at level ≥ 12) | no, until the level is set again or corrected automatically |

- The coast-down estimate is **statistical and imprecise**: if the feet stay on the pedals, they add friction and inertia; if
  the rider only slows down without letting go of the pedals, the coast-down looks like a lower level. So we take only coast-downs
  **to a full stop**, require several in a row to agree, and start in **shadow mode**: for the first weeks we only
  write to the journal (FW4.2), and enable thresholds and auto-correction based on the data (FW4.3).
- An additional simple safeguard: constant power above a plausibility threshold (e.g. > 350 W for longer than 30 s) →
  `CONFLICT`. The threshold is a parameter.
- A level change in the middle of a ride takes effect from the moment of writing. The level is saved to flash 10 s after the last change
  (no more often), and only at a voltage ≥ 3.4 V.
- A corrected level is written back to Home; our own write is marked with the source `device` so as not to loop.

### 5.4 Matter / Home
- Type: **Thermostat "Bike"** (heating only) — **decided by experiment X1, 2026-11-29** (`docs/findings.md`).
  Level = `OccupiedHeatingSetpoint / 100`; limits `Abs/MinHeatSetpointLimit = 100`, `Abs/MaxHeatSetpointLimit = 1600`;
  `LocalTemperature` repeats the level. Home shows a number without a percent sign, and Siri accepts "set Bike to 12".
  Dimmable Light and Fan are rejected: both are percent sliders; Home does not use the 16 speeds of Fan (MultiSpeed).
- Home turns the dial in steps of 0.5 → we round half steps to an integer level and write it back.
  `SystemMode = Off` → the level does not change, and we immediately report `Heat`. The level is restored from memory.
- The Light formula (`p = round(v·100/254)`) is confirmed (87 → 34 %), but is no longer needed.
- ICD SIT: slow poll 5 s, fast poll 200 ms, active mode 300 ms, idle 120 s (Nordic's example) [P].
  We do not use LIT: Apple support is not confirmed [P].
- Longer subscription intervals via `OnSubscriptionRequested`; persistent subscriptions are enabled.
- The Matter BLE advertising and ours share the radio through `BLEAdvertisingArbiter`: commissioning has priority 0, ours is lower.
- Nordic test certificates (VID `0xFFF1`): Home will show "Uncertified Accessory" — this is normal for a homemade device.
- **Start-up order:** the reed switch and the BLE services start first; a Matter initialization failure → journal + run as `ble_only`.

### 5.5 No buttons: pairing and reset
| Action | How |
|---|---|
| Pair with Home | after start an unpaired device advertises for pairing for 15 min; the QR code is generated at build time and stored in `docs/` |
| Reopen the pairing window | one press of RESET |
| Reset Matter | (1) "Remove Accessory" in Home → the device erases its data and reboots by itself; (2) **5 slow RESETs**: each 1–3 s after the LED flash (a quick double press is the bootloader, hence slow); (3) a command from the USB console in the debug build |
| What the reset does **not** touch | the BLE address (the Watch stays paired), the power table, the journal |

### 5.6 Battery and power
- P0.14 — **always an output LOW** from the first line of `main` (costs ~2.5 µA; HIGH or floating is forbidden) [P].
- SAADC: AIN7, reference 0.6 V, gain 1/6, 40 µs, oversampling; median of 5; measured only when the radio is silent.
- Thresholds: < 3.50 V — warning (Battery Service, LED flash); < 3.40 V — **flash writes forbidden** (erratum 242:
  a write during a voltage sag can hang the CPU) [P]; < 3.30 V — `LOW_BATTERY`.
- **At start the battery is measured first**, then the radio: if < 3.30 V — System OFF at once (protection against the
  loop "switched on → sagged → reset").
- We put the QSPI flash into deep power-down (otherwise 10–26 µA, and ~0.5 mA with QSPI active) [P].
- The release build has no USB stack and no console (USB CDC draws ~140 µA) [P]; the LEDs are off.
- The charging state is read from P0.17 (for this we disable `pwm0`, which occupies that pin) [H].
- Budget: IDLE ≈ 10–30 µA [H], a workout ≈ 0.5–1.5 mAh per hour [H]; battery self-discharge is larger than IDLE.
  Real numbers come from measurement (FW2.6, FW5.2).

### 5.7 Reliability
- Watchdog 60 s, fed by the `app` thread; the reset reason and counters go to the journal.
- ≥ 5 crash resets within 10 min → **safe mode**: only the reed switch + BLE cadence, Matter does not start.
- A fault → immediate reboot, saving a short "fingerprint" (PC, LR, reason) in non-erased memory.
- A settings read error → defaults, not a crash.
- Diagnostics without a cable: our own read-only BLE characteristic (version, last reset reason,
  counters, latest coast-down estimates); read by the existing Mac tools.

## 6. Flash layout (fixed forever)

| Partition | Start | Size | Note |
|---|---|---|---|
| (SoftDevice, unused) | `0x00000` | 156 kB | not touched: the bootloader expects the application at `0x27000` |
| `code_partition` | `0x27000` | 784 kB (`0xC4000`) | UF2 |
| `factory_data_partition` | `0xEB000` | 4 kB | Matter |
| `storage_partition` | `0xEC000` | 32 kB | settings: Matter, Thread, our level and journal |
| UF2 bootloader | `0xF4000` | 48 kB | **read only** |

Protection: `tools/fw/check_uf2.py` parses every built UF2 and fails if even one block is outside
`[0x27000, 0xEB000)`; a separate test compares the layout from the generated devicetree with this table. Both run in CI.

## 7. Catalog of edge cases

Every row has a test; "Level" is where it is checked: **U** core unit test on the Mac, **S** Zephyr simulator in CI,
**HW** hardware on a test bench (HIL), **A** manually with Apple devices.

### 7.1 Reed switch and revolutions
| # | Case | Expected behavior | Level |
|---|---|---|---|
| R1 | Contact bounce (several edges within 0.1–2 ms) | 1 revolution | U, HW |
| R2 | The magnet stopped on the reed switch (line LOW for hours) | 0 revolutions, no interrupt storm, IDLE current | U, HW |
| R3 | Slow "jitter" near the magnet (edges 5–50 ms apart) | 1 revolution (dead zone + HIGH requirement) | U |
| R4 | Very fast (250 rpm) / noise of 700 "rpm" | the first is counted, the second is rejected | U |
| R5 | Pedaling backwards | counted as forwards (documented limitation) | — |
| R6 | Overflow of `uint16` revolutions and 1/1024 s time | the receiver gets the correct cadence across the boundary | U |
| R7 | The first pulse after a long pause | no jump in cadence/watts | U |
| R8 | A single pulse (the pedal was bumped) | no BLE advertising; 2 pulses within 10 s — start | U |
| R9 | The event queue overflowed | the event is lost, a counter in the journal, the ISR does not block | S |
| R10 | The console is asleep / the console batteries are flat (line without a pull) | Variant B: an external pull; check that the edges are present | HW, T0.3 |
| R11 | Several pulses per revolution | `PULSES_PER_REV` from T0.5 | U |
| R12 | Our battery is flat, the console holds 3 V on the pin | current limited by 1 kΩ + the console's pull, safe | schematic review |

### 7.2 BLE and Watch
| # | Case | Expected behavior | Level |
|---|---|---|---|
| B1 | No subscribers (`-ENOTCONN`) / buffers full (`-ENOMEM`) | skip the sample (the counters are cumulative) | S |
| B2 | Two Watches; one subscribed only to CSC | each receives its own | S/HW |
| B3 | Disconnect in the middle of a ride | advertising again within ≤ 1 s; the counters are **not** reset | HW |
| B4 | `bt_le_adv_start` returned an error | retry with a pause, a journal entry | S |
| B5 | The Watch stays connected outside a workout | after 10 min of silence we disconnect ourselves | HW, A |
| B6 | Reboot in the middle of a workout | after the start the counters begin from 0; the Watch survives without a jump | A |
| B7 | Address after a reboot / reflash / Matter reset | unchanged | HW |
| B8 | The Watch started a workout **before** the first revolution | picks up the sensor after advertising starts | A (X3) |
| B9 | Both services in one device: whether it is visible, where cadence comes from | X3 | A |
| B10 | Watts stopped arriving (CONFLICT) | the Watch does not show "frozen" watts; cadence stays | A (X3) |
| B11 | A third-party phone connected (no encryption) | allowed; when there are no slots — advertising stops | S |
| B12 | Matter commissioning over BLE during a connection with the Watch | both work (advertising arbiter) | HW |
| B13 | Connection parameters rejected | we work with the Watch's parameters | HW |
| B14 | Old watchOS bugs: cadence twice too low, "sticky" watts | check on the current watchOS | A |

### 7.3 Matter, Thread, Home
| # | Case | Expected behavior | Level |
|---|---|---|---|
| M1 | Write 0 %, 1–16 %, 17–100 % | 0→1, 17+→16, write back to Home | U, A |
| M2 | "Turn off" the tile / Siri "turn off Bike" | the level stays the same, the tile is On again | U, A |
| M3 | Move/Step/"brighter" commands | the result is clamped to 1–16 | U, A |
| M4 | Reboot | the level and the On state are restored | S/HW |
| M5 | Frequent level changes (turning the crown) | one flash write 10 s after the last | U |
| M6 | An unpaired device | 15 min of pairing advertising, cadence always works | HW |
| M7 | Removal from Home / 5 slow RESETs | Matter erased, ready for pairing again, same BLE address, state `NO_LEVEL` | HW, A |
| M8 | The hub rebooted / Thread vanished | reattach with pauses; cadence and watts (the last level) work | HW |
| M9 | After our reboot Home shows "No Response" for up to 18 min | the level comes from memory; we do not reboot without need | A (X5) |
| M10 | Level change during a ride (radio busy with BLE) | arrives within ≤ 10 s | HW (X4) |
| M11 | Our own level write (auto-correction) | Home shows the new level; no loop | U, A |
| M12 | Matter initialization failed (corrupt factory data, low memory) | runs as `ble_only`, a journal entry | S |
| M13 | A second administrator (chip-tool for tests) | does not break Home | HW |
| M14 | A flash write blocks the radio | writes only in IDLE or rarely | review + HW |

### 7.4 Power
| # | Case | Expected behavior | Level |
|---|---|---|---|
| P1 | The level is not set | no watts | U |
| P2 | Cadence 0 / < 20 rpm | 0 W | U |
| P3 | Cadence outside the measured range (> 130 rpm) | computed from the model with clamping, a mark in the journal | U |
| P4 | Level change in the middle of a revolution | the new table from the next sample | U |
| P5 | Coast-down: < 3 intervals; levels 12–16 (< 1 revolution) | "no estimate" or only "heavy" | U |
| P6 | Coast-down with feet on the pedals; smooth deceleration without a stop | not treated as a coast-down, or an estimate with low weight | U, shadow mode |
| P7 | The knob was switched during a coast-down; spun up again | the segment is discarded | U |
| P8 | Implausibly high watts for a long time | `CONFLICT` | U |
| P9 | NaN/overflow, going beyond `sint16` | clamping, never NaN | U (fuzzing) |
| P10 | A heated brake (−10…14 %) | not compensated; recorded as a known error | — |

### 7.5 Battery and power supply
| # | Case | Expected behavior | Level |
|---|---|---|---|
| E1 | P0.14 ever HIGH or an input | impossible: static check of code and devicetree + a check at start | CI, HW |
| E2 | Charging (4.2 V, USB) | 100 % / "charging", no thresholds | U, HW |
| E3 | Sag during transmission | median, measurement in silence | U |
| E4 | The voltage "wanders" near a threshold | hysteresis, no flickering of states | U |
| E5 | Start with an almost empty battery | measure before the radio → System OFF, no reset loop | HW |
| E6 | Flash write at < 3.4 V | deferred | U |
| E7 | The battery protection board cut it off | cold start after charging, state from memory | HW |
| E8 | The charger chip's safety timer is shorter than the charge time of 1500 mAh at 50 mA | check in the datasheet; if needed 100 mA (P0.13 LOW) or reconnect USB | HW |
| E9 | Sleep current after any firmware change | measured in the release checklist | HW |

### 7.6 System
| # | Case | Expected behavior | Level |
|---|---|---|---|
| S1 | The `app` thread hangs | watchdog reset ≤ 60 s, the reason in the journal | S, HW |
| S2 | A loop of crash resets | safe mode (cadence only) | U, HW |
| S3 | Memory fault / stack overflow | stack guard, MPU, a report in the journal; stack sizes are measured on the board | HW |
| S4 | Settings corrupt or the partition full | defaults, operation continues | S |
| S5 | Months without a reboot | 64-bit time; tests with "fast-forwarding" | U |
| S6 | Update via UF2 | Matter pairing and the level are kept (layout unchanged, settings schema version) | HW |
| S7 | A build that reaches into the bootloader | impossible: `check_uf2.py` in CI and before every flash | CI |
| S8 | Code exceeded 784 kB | CI fails on the size check (threshold with a 16 kB margin) | CI |
| S9 | Flash wear | level ≤ 1 write per 10 s and only on change; journal ≤ 50 records per day | U |
| S10 | The two configurations "diverged" | CI builds both and runs the same core tests | CI |

## 8. Test strategy (TDD)

### 8.1 Pyramid
| Level | What | Where | Time | When |
|---|---|---|---|---|
| L0 Static | `-Wall -Wextra -Werror`, clang-tidy, a ban on Zephyr includes in the core, the P0.14 check | Mac + CI | s | every commit |
| L1 Core unit tests | doctest, ASan + UBSan, llvm-cov coverage | **Mac** (no container) + CI | < 10 s | before every change (red → green → refactor) |
| L2 Zephyr integration | adapters on `native_sim/native/64`: `gpio_emul` as the reed switch, `adc_emul` as the battery, settings in a file | CI (Nordic's Linux container) | min | every PR |
| L3 Build | `ble_only`, `full`, debug; size; `check_uf2.py`; layout | CI | 10–20 min | every PR |
| L4 Bench (HIL) | a second XIAO generates pulses by script → D0; the Mac as a BLE central checks notifications | Mac + 2 boards | min | before every flash onto the bike |
| L5 Apple acceptance | checklists: Watch, workout, Home, Siri | manual | — | every stage |
| L6 Endurance | 60 min of "riding" × N, 24 h of sleep, 50 reconnections, 20 reboots, injected faults | bench | hours | before a release |

**Target core coverage: ≥ 95 % of lines and ≥ 90 % of branches** (CI fails below). Adapters are covered by L2 and L4.

### 8.2 TDD rules for this project
1. First a failing test; then minimal code; then refactoring. A commit at every green step.
2. **Reference vectors from an independent source:** CSC/CPS bytes come from the Bluetooth specifications; power comes from the
   Python analysis (`spindown_analyse.py`), not from the same C++.
3. **Replay of real recordings:** we turn 95 gyroscope coast-downs into sequences of reed-switch pulses
   (every 2π of angle) and run them through `coast`. New recordings from real workouts are added to the set.
4. **`app_core` scenario tests:** a text scenario "time → event" and the expected commands. Mandatory scenarios:
   a full workout; a 12 min pause; a level change in the middle of a ride; battery discharge during a ride; Thread detach;
   a Matter reset; 30 days of idleness; a fault → safe mode.
5. **Fuzzing** of the codecs and `coast` (libFuzzer from Homebrew LLVM) — a short run in CI.
6. A bug found on the hardware first becomes a test at level L1/L2, then it is fixed.

### 8.3 Bench (HIL)
```
 Second XIAO ("generator")           Bridge XIAO (DUT)              Mac
 GPIO ──[1 kΩ]───────────────────────► D0                          │
 GND ────────────────────────────────► GND                         │
 USB ◄──────── pulse scenario ──────────────────────────────────── │ tools/hil/run.py
                                       BLE ◄──── subscription, check of cadence/watts/battery
```
The generator replays the same scenarios as the core tests (one file format). Criteria: cadence ±1 rpm,
no extra or lost revolution per 10 000, watts within ±1 W of the reference.

### 8.4 Endurance criteria (proposal)
| Test | Criterion |
|---|---|
| 60 min of riding, BLE + Thread | 0 BLE disconnects caused by us; notification loss < 1 %; Thread not detached for longer than 60 s; a level change from Home arrives within ≤ 10 s in 95 % |
| 24 h IDLE | 0 resets; Home responds; average current within budget |
| 50 cycles "workout → 12 min pause → workout" | the Watch picks up the sensor every time without user action |
| 20 reboots | the level is saved; the time to "responds in Home" is recorded (we expect up to 18 min) |
| Injected faults (hang, memory fault) | recovery ≤ 60 s, a journal entry, safe mode after the 5th |

## 9. Experiments that settle the open questions

| # | Question | How | Needs | What it decides |
|---|---|---|---|---|
| X1 | How Home/Watch/Siri show a "lamp", "fan", "thermostat"; whether "set Bike to 12" = 12 | a virtual Matter device on the Mac (matter.js) in Home | Mac, the owner for 15 min | the device type (5.4) |
| X2 | Whether the Matter light fits on the XIAO with our layout, whether it pairs | build Nordic's sample with the overlay | board | whether `full` is viable |
| X3 | Watch + both services; the source of cadence; what happens when watts stop; start before the first revolution | `ble_only` firmware with synthetic watts | board, Watch | the "watts unknown" policy (5.2) |
| X4 | Thread + a BLE connection for an hour | bench + Home | board, hub | connection parameters, ICD |
| X5 | Home's recovery time after a reboot | 10 reboots, a stopwatch in the journal | board, hub | confirms rejecting System OFF |
| X6 | Current in IDLE and ACTIVE | PPK2 or a 1 kΩ shunt + multimeter (static states only) | meter | the battery budget |
| X7 | Level estimate with feet on the pedals | shadow mode on real workouts | 2–3 weeks of riding | the auto-correction thresholds |

## 10. Risks

| # | Risk | Impact | Mitigation |
|---|---|---|---|
| K1 | Matter + BLE do not fit or do not coexist on one chip | high | X2 and X4 early; fallback: `ble_only` + a second XIAO as an always-on Matter relay of the level |
| K2 | Home does not give a convenient "12 = level 12" | medium | X1 before any Matter code; fallback — 16 scenes |
| K3 | Erasing the bootloader with a wrong layout | high (the board becomes a "brick" without a programmer) | `check_uf2.py`, the layout test, a spare board, a programmer (Q1) |
| K4 | When watts stop, the Watch shows "frozen" watts or loses cadence | medium | X3; three policies in code |
| K5 | The coast-down level estimate is unreliable with feet on the pedals | medium | shadow mode, the plausibility threshold, an honest "watts off" |
| K6 | Sleep current higher than expected (QSPI, USB, GPIOTE) | medium | the three known traps closed in 5.6; measurement X6 |
| K7 | Apple hubs recover slowly / are unstable with several border routers | medium | no reboots; persistent subscriptions; cadence does not depend on Home |
| K8 | NCS 3.4.x is the last one for nRF52: no new Matter fixes for a long time | low | LTS for 5 years; the version is pinned |
| K9 | No µA meter | low | a shunt for static states + a voltage journal; PPK2 (Q4) |
| K10 | A single developer, a complex stack (Matter C++) | medium | `ble_only` as a standalone result; vertical slices; everything new first in the core with tests |

## 11. Repository structure (firmware)

```
firmware/
├── west.yml                    # NCS v3.4.2, pinned by SHA
├── core/                       # the pure core (C++17) + CMake for host and Zephyr
│   ├── include/xbike/*.h
│   ├── src/*.cpp
│   ├── data/levels.csv → gen/power_table.h   (generated by a script, with a consistency test)
│   └── test/                   # doctest, scenarios, reference vectors, recorded coast-downs
├── app/                        # the Zephyr application
│   ├── src/main.cpp, adapters/*.cpp
│   ├── boards/xiao_ble.overlay # layout, sense-edge-mask, vbatt, pwm0 off, QSPI DPD
│   ├── prj.conf, ble_only.conf, full.conf, debug.conf
│   └── tests/                  # ztest for native_sim (L2)
├── pulsegen/                   # the pulse generator firmware for the bench
└── scripts/                    # build.sh, flash.sh (copies the UF2 after check_uf2), test.sh
tools/fw/check_uf2.py · tools/hil/run.py · .github/workflows/firmware.yml
```
