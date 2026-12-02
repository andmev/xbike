# Xbike bridge firmware: architecture, TDD and edge cases

> Status: **rewritten 2026-11-29** for the replan around an on-device display and two buttons. Stages FW0–FW2 are
> built; FW3 (display and buttons) is implemented in the code and its tests but not yet run on a board (the desk bring-up is `docs/bench-checklist.md`); FW4–FW5 are planned. Plan and decisions: [`tasks/plan.md`](../tasks/plan.md) · Tasks with acceptance criteria:
> [`tasks/todo.md`](../tasks/todo.md) (prefix FW) · Measurements: [`docs/findings.md`](findings.md),
> [`docs/coast-accuracy.md`](coast-accuracy.md) · Diagnostics format: [`docs/diagnostics.md`](diagnostics.md).
>
> Evidence markers: **[P]** proven against a source (datasheet, SDK, specification), **[M]** measured or observed on
> our hardware (recorded in `docs/findings.md`), **[H]** hypothesis, to be settled by an experiment (section 9).
> Status words: **implemented** = in the code and covered by host or simulator tests; **planned FWx.y** = specified
> here, not written yet. "Default, open question Qn" = the plan's default while the owner has not answered Qn.
> "Proposed" = a value this document sets because the plan does not; it is reviewed with the task that builds it.
>
> Apple Home / Matter over Thread is an **optional, parked track** and is not part of the product described in
> sections 1–11. Everything about it is in [Appendix A](#appendix-a-optional-track-apple-home-matter-over-thread).

## 1. What the firmware does

| # | Function | For whom | State without it | Status |
|---|---|---|---|---|
| 1 | Counts crank revolutions from the reed switch, wired straight to the device through 1 kΩ to D0 (the console is removed; the device pulls the line up itself) | — | nothing works | implemented; real reed verified on the bike 2026-12-02 (bounce fix, settled edges) |
| 2 | Bluetooth sensor: Cycling Speed and Cadence (`0x1816`), Cycling Power (`0x1818`), Battery, Device Information, Diagnostics | Apple Watch | no data in the workout | implemented; cadence on the Watch [M]; power sent by the product build since FW3.4, not yet seen on the Watch |
| 3 | The resistance level 1–16 is set with two buttons and shown on a 0.96" OLED with cadence, power, battery and connection | rider | power off, cadence works | implemented (FW3.1 to FW3.6, R5); not yet run on a board |
| 4 | Power = measured brake model of the level × cadence (plan section 9), guarded by a plausibility cap and a coast-down check in shadow mode | Watch → Health | cadence only | implemented in the core and wired in the product build (FW3.4) |
| 5 | Measures the LiPo, protects it (no flash writes when low, power-off when empty), sleeps between rides; ≥ 1 month per charge | owner | — | implemented in code; nothing measured yet (FW5) |
| 6 | Journal and counters readable over Bluetooth without a cable | owner | blind debugging | implemented |

**Main principle: cadence is untouchable.** No failure of the display, the buttons, the power estimate, the flash or
the battery handling (short of full discharge) may stop cadence on the Watch. A missing or broken display leaves a
working sensor that the rider cannot see. Everything else degrades step by step:
`power with the level on screen` → `power with the remembered level` → `cadence only` → `power-off to protect the battery`.

## 2. Hard platform constraints

| Constraint | Consequence for the firmware |
|---|---|
| **nRF Connect SDK v3.4.2**, pinned by SHA in `firmware/west.yml`. FW0–FW2 were built and tested on it. v3.5 removes OpenThread and the Partition Manager on nRF52 [P] | never update above v3.4.x; staying on 3.4.x also keeps the optional track (appendix A) possible |
| The factory UF2 bootloader of the XIAO occupies `0xF4000–0xFFFFF`; the SoftDevice area `0x0–0x26FFF` is unused by Zephyr; the application starts at `0x27000` [P] | code ≤ **784 kB** (`0x27000–0xEAFFF`); layout in section 6 |
| Nordic's standard partition file for the nRF52840 puts settings at `0xF7000/0xF8000`, **inside the XIAO bootloader** [P]; the first settings write would erase it [H] | our own devicetree overlay + `tools/fw/check_uf2.py` on every UF2 + a layout test (FW0.3) |
| No MCUboot, no OTA | updates only as UF2 over USB (section 5.5); settings in `storage` survive as long as the layout is unchanged |
| The board has one RESET button; a double press within about 0.5 s opens the UF2 bootloader drive [M] | the two buttons add a firmware-update gesture for the release build (5.5) |
| An erased bootloader can be restored only with an SWD programmer [P] | layout checks are mandatory; a spare board exists |
| Pin absolute maximum VDD + 0.3 V [P]; the reed line carried 3.055 V from the console's pull-up (wiring Variant A) [M]; the console is removed (plan section 1) | 1 kΩ series resistor on D0; the device provides the pull-up itself and parks it while the magnet rests on the reed (`CONFIG_XBIKE_REED_PULLUP=y`, 5.1); `=n` remains for a bike that keeps its console |
| P0.14 HIGH puts the full battery voltage on AIN7 [P] | P0.14 is an output LOW from the first line of `main`, held by a devicetree gpio-hog, enforced by `tools/fw/check_p014.py` in CI (E1) |
| The display and both buttons share the board's **3V3 and GND**. The 3V3 rail comes from the board's SGM2040 regulator (250 mA) [P]; the display module has its own 3.3 V regulator (marking 662K) and 4.7 kΩ bus pull-ups to that regulator's output (plan section 3) | the display cannot be switched off electrically: it is put to sleep by command and its sleep current counts in the battery budget (X8); VCC never from 5V or BAT |
| The display is on **I2C `i2c1`, SDA P0.04 (D4), SCL P0.05 (D5)**, 400 kHz, address `0x3C` (plan 4.1) [H: confirm the pinctrl of the `xiao_ble` board in FW3.6] | internal pull-ups (about 13 kΩ) on both pins while the bus is active, none while it sleeps; the module's own 4.7 kΩ pull-ups are still expected for 400 kHz (5.4) |
| The reed (P0.02), button UP (P0.03), button DOWN (P0.28) and the reserved third button (P0.29) are all on **GPIO port 0** | one `sense-edge-mask` on `gpio0` gives low-power wake-up for all of them through the PORT event (5.1, 5.4) |
| Apple Watch shows the device name only when it is in the advertising packet itself [M] | the name "Xbike" is in both the advertising data and the scan response (5.2) |
| Zephyr's `native_sim` tests do not run on macOS [P]; nothing is installed on the Mac (owner's rule) | every build and test runs in a Linux container (`firmware/scripts/*.sh`); all logic lives in a Zephyr-free core |

## 3. Architecture

### 3.1 Layers ("ports and adapters")

```
┌────────────────────────────────────────────────────────────────────────────────┐
│  firmware/core — pure C++17, no Zephyr, no heap, no exceptions, no clock       │
│  ticks · debounce · crank · cadence · csc_codec · cps_codec · power_model      │
│  coast · level_trust · battery · activity · adv_policy · journal               │
│  home_level_map (optional track, unused) · button · ui_model ·                 │
│  screen_render                                                                 │
│  app_core — the single owner of state: Event → [Command]                       │
└───────────────▲─────────────────────────────────────────────┬──────────────────┘
                │ events (Event)                              │ commands (Command)
┌───────────────┴─────────────────────────────────────────────▼──────────────────┐
│  firmware/app — thin Zephyr/NCS adapters (src/adapters/<name>.h = contract)    │
│  reed_gpio (reed_fake in bench) · ble_cycling (GATT, advertising, diagnostics) │
│  power (SAADC, charge state, System OFF) · store_settings · led · watchdog     │
│  bootloader · usb_bootloader_touch (debug, bench) · buttons, display (null)    │
│  home (optional track: interface and null stub only)                           │
└───────────────▲─────────────────────────────────────────────┬──────────────────┘
                │                                             │
   reed switch, buttons, SAADC, BLE stack, I2C + SSD1306, NVS settings, RTC, WDT, LEDs, USB
```

Rules:
1. **The core knows nothing about the hardware.** No `#include <zephyr/...>` in `firmware/core`; CI checks this
   (`firmware/core/test/check_no_zephyr.sh`).
2. **One thread owns the state.** `AppCore` handles events from a single queue (`k_msgq`, depth 32; 16-byte entries since R6,
   `src/event_pack.h`: a Boot, which only tests queue, keeps its payload in a side slot). The reed and
   button interrupts, the Bluetooth callbacks, the battery work item and the timers **only put events into the
   queue**. The core has no mutexes and no races.
3. **Time is a parameter.** Every event carries a 64-bit timestamp in ticks of 1/32768 s since boot
   (`CONFIG_SYS_CLOCK_TICKS_PER_SEC=32768`). The core never reads a clock, so tests control time and a month can be
   "lived through" in milliseconds.
4. **Commands are data.** `AppCore::handle` writes commands (`NotifyCsc{…}`, `AdvStart{interval}`, `PersistLevel{…}`,
   `DisplayFrame{…}`, `EnterLowBattery`) into a fixed `CommandQueue`; the app thread executes them through the
   adapters. Tests compare the commands with the expected ones.
5. **Adapters have no logic.** Everything that can be decided with "if … then …" lives in the core and is covered by
   tests. The one adapter with slow I/O, the display, runs its bus traffic on its own thread (3.3) so that no
   command call blocks the app thread.

### 3.2 Events and commands

Types live in `firmware/core/include/xbike/app_events.h`; each adapter header in `firmware/app/src/adapters/` lists
what it posts and executes.

| Event | From | Data | Status |
|---|---|---|---|
| `ReedEdge` | the reed's settle timer (`reed_gpio.cpp`; also its parked sample and catch-up reads), or the bench fake reed | contact closed / open, settled (`reed_gpio.cpp`, "Contact bounce"); time: the burst's first edge, taken in the GPIO ISR, so the event is posted up to the settle time (at most the burst cap) after the time it carries | implemented |
| `Tick` | the app thread's two `k_timer`s: `ArmTick` (1 Hz) and `ArmTimer` (one-shot deadline) | time; `kind` = `Periodic` (1 Hz: notifications are due) or `Deadline` (a core deadline: buttons, display, battery, flash; never a notification) | implemented |
| `BleConnected`, `BleDisconnected`, `BleSubscribed` | Bluetooth host callbacks | connection id; characteristic (CSC, CPS, Battery) and on/off | implemented |
| `BatterySample` | power adapter work item, the reply to `SampleBattery` | mV, USB present, charging | implemented |
| `Boot` | `main()`, before any radio | reset reason, previous uptime, boot battery, restored level, crash history, journal bytes, settings flags, crash fingerprint, pulses per revolution, `matter_enabled` (false in the product; the flag of the optional track); since FW3.4 also the buttons held at boot (`up_held`, `down_held`: such a button stays silent until released, U15, U16), the firmware version and the Bluetooth address tail (INFO screen) | implemented |
| `ButtonEdge` | the button's settle timer (`buttons_gpio.cpp`; also its boot correction and resync) | `button` (Up, Down; a Mode button is not modelled), `pressed`, time (the event's `ticks`: the burst's first edge, taken in the GPIO ISR); settled edges: one per change of the level read once the line is quiet (or at the burst cap), the core still debounces 20 ms | implemented (core, FW3.4); adapter `buttons_gpio.cpp` (FW3.5) |
| `GripEdge` | grip GPIO ISR (`grip_gpio.cpp`, O on D6), only while the board is powered | `low` (the level of O as read), time | implemented (FW3.14); the core feeds it to `grip_touch` only while ACTIVE (5.4, "Grips") |
| `HomeSetpointWritten`, `HomeModeWritten`, `ThreadState`, `MatterState` | CHIP thread | — | in the core, never posted by the product build: optional track, appendix A.1 |

| Command | To | Status |
|---|---|---|
| `NotifyCsc`, `NotifyCps`, `SetBatteryLevel`, `SetBatteryStatus` | `ble_cycling` | implemented; `NotifyCps` whenever the level is trusted (`level_trust.watts_allowed()`) and the device is not in safe mode, with or without Matter (FW3.4); `SetBatteryStatus` (external power, charging, battery state) at boot and on a change of one of them, for Battery Level Status (R7) |
| `AdvStart{interval}`, `AdvStop`, `DisconnectAll` | `ble_cycling` | implemented |
| `SampleBattery`, `EnterLowBattery` | `power` | implemented |
| `PersistLevel`, `PersistCrashLoop`, `JournalPersist` | `store` | implemented |
| `Led{pattern}` (Off, BootFlash, BatteryWarning) | `led` | implemented |
| `ArmTick{on}`, `ArmTimer{delay}` | app thread timers | implemented |
| `DisplayFrame` | `display` | implemented (core, FW3.4; adapter `display_ssd1306.cpp`, FW3.6). The 1024-byte frame is **not** copied into the command: the command says that `AppCore::framebuffer()` changed, valid until the next `handle()`, and the adapter copies it into its back buffer before returning (a by-value frame would make every `Command` ≥ 1 kB and the 32-slot `CommandQueue` ≥ 32 kB of RAM). At most one per handled event, never while the display was last told Off |
| `DisplayPower{Off \| Dim \| Full}` | `display` | implemented (core, FW3.4); adapter FW3.6. Sent when the brightness of the view changes, and `Off` before `EnterLowBattery` and `EnterBootloader` (D14). A display command that does not fit the command queue is sent with the next event (`DisplayLink`) |
| `EnterBootloader` | `bootloader` (`bootloader.cpp`: the same `GPREGRET = 0x57` write and reset as the USB touch, in every build) | implemented (FW3.4); after `DisplayPower{Off}` and a `BootloaderRequested` journal record; checked on hardware in FW3.8 |
| `GripPower{on}` | `grip` (E on D7) | implemented (FW3.14): on exactly while ACTIVE, off before System OFF; one that does not fit the command queue is sent with the next event |
| `StartMatter`, `ReportHomeSetpoint`, `ReportHomeMode`, `ReportHomeLocalTemperature` | `home` | optional track, appendix A.1 |

Display errors do not come back to the core as events. The display adapter counts them and exposes them through
diagnostics (planned, Status layout version 2). The core's behaviour does not depend on whether the display works,
which keeps "cadence is untouchable" true for display faults by construction.

### 3.3 Threads

| Thread | What it does | Note |
|---|---|---|
| GPIO PORT ISR (reed and buttons) | takes `now_ticks()` first, then only (re)starts the pin's one-shot settle timer; it posts nothing and does not read the level (contact bounce: `adapters/edge_settle.h`, `reed_gpio.cpp`) | never blocks. The settle timer (a `k_timer` expiry, ISR context) fires once the pin has been quiet for its settle time (reed 3 ms, buttons 5 ms) or at the latest 30 ms after the burst's first edge (`CONFIG_XBIKE_EDGE_SETTLE_MAX_BURST_US`), reads the level and, if it changed, posts one event with `post_from_isr` (`K_NO_WAIT`), stamped with the burst's first edge. So an edge reaches the queue after a `Tick` that carries a later time; the core allows for that (`activity.h` `late_pulse_ticks`; `button.h` takes an older stamp as the newest). A full queue drops the event and counts it (`events lost` in diagnostics). A chattering button posts at most one change per 30 ms burst (U30). A button edge whose post failed is re-posted from a work item (about 50 ms) with the pin's current level, so a lost release cannot leave the core believing the button is held |
| `k_timer` expiry (ISR) | `ArmTick` / `ArmTimer` → `Tick` event | implemented |
| `app` (ours) | event → `AppCore::handle` → execute commands → feed the watchdog; waits at most 20 s for an event (`CONFIG_XBIKE_WDT_FEED_INTERVAL_MS`) | priority −9 (`K_PRIO_COOP(7)`): cooperative, above the Bluetooth host RX thread (−8) and the system work queue (−1), below the SoftDevice Controller RX thread (−10). Stack 3 kB. Calls `bt_gatt_notify` and settings writes. The only place with logic |
| Bluetooth host RX, system work queue | callbacks → events; advertising (re)start in `adv_work`; the battery burst (5 conversions 3 ms apart) | implemented |
| `display` (FW3.6, implemented) | owns `i2c1` and the SSD1306; takes the newest frame and the newest power state from a one-slot mailbox (older ones are overwritten, never queued) and writes them with bounded timeouts | preemptible, priority 10, the lowest of our threads; stack 2 kB (not yet measured); see below |
| Watchdog | 60 s hardware watchdog, keeps running in sleep; fed only by the `app` thread | the display thread is deliberately not watched: a hung display must not reset the device (D17) |
| Logging, USB, thread analyzer | debug and bench variants only | not in release |

**Why display writes cannot delay reed timestamps or the 1 Hz notifications.**
(1) The reed timestamp is taken first thing in the GPIO interrupt, which preempts every thread; the nRF TWIM driver
moves the bytes by EasyDMA and does not lock interrupts for the transfer [H: confirm in the NCS v3.4.2 driver,
FW3.6]. (2) The app thread is cooperative and has a higher priority than the display thread: when a `Tick` or a
reed event arrives, the app thread runs at the next scheduling point, whatever the display thread is doing.
(3) The app thread never waits for the display while running: executing `DisplayFrame` copies 1 kB and gives a
semaphore. The one exception is a shutdown: right before `EnterLowBattery` and `EnterBootloader` the dispatcher
(`AppThread::execute`) calls `Display::wait_idle(300 ms)` so the `DisplayPower{Off}` just queued reaches the panel
(D14); on a timeout the shutdown goes on. A full
frame at 400 kHz is about 1024 bytes × 9 bits plus a few control bytes ≈ 25 ms [H]; FW3.6 measures the worst case
and records it here. (4) Settings writes use partial erase (`CONFIG_SOC_FLASH_NRF_PARTIAL_ERASE`, 3 ms slices), so a
page erase delays an interrupt by at most about 3 ms.

**Time per event (timing budget).** The app thread is cooperative and above the Bluetooth host RX thread and the
system work queue, so while one `AppCore::handle` runs, nothing below it runs either: a reed edge that arrives keeps
its interrupt timestamp (cadence values stay right) but its handling, a button press and the Bluetooth host's work
wait. Rule: **no single handled event may take more than about 5 ms** on the board; work that needs longer is split
into bounded steps driven by the core's own deadline (`next_deadline()` → `ArmTimer` → `Tick{Deadline}`), with a gap
between steps in which the app thread blocks, so everything else runs. Typical events take about 0.1 ms. What one
event can cost, by code reading (board numbers: `h_reed`, `h_tick`, `h_btn` of the bench `perf:` lines,
`docs/perf-ledger.md`):

| Work in one event | Bound | Estimated cost on the board |
|---|---|---|
| Coast fit (5.3), one step | 8 cost evaluations, at most 3 488 counted operations (`CoastDetector::max_ops_per_poll(8)`, tested) | about 2.5 ms (8/416 of the 128 ms measured for the whole fit); to be confirmed with `h_tick` max |
| Render of a changed view (`DisplayLink::flush`) | at most 4 000 pixel writes (`screen_render` test bound) and a 1 kB clear | tens to a few hundred µs [H] |
| Button catch-up (`Buttons::advance`) after a late wake | one step per due deadline; a held button repeats every 250 ms and stops after 60 s, so at most about 240 steps | well under 1 ms [H] |
| UI model walk (`UiModel::advance`) | one step per timed transition (a handful of messages and brightness changes) | negligible |
| Power, cadence, level trust, battery, journal append, adv policy | constant time (the battery's percent table has 13 entries; a journal record is 8 bytes into a 64-record ring) | negligible |
| Boot only: journal deserialisation (64 records), crash history (5 entries) | once per reset | negligible |

Before the coast fit ran in steps, the whole fit ran inside one 1 Hz Tick 4 s after the last pulse: 16 levels × 26
cost evaluations × 256 integration steps, **128 ms measured** in one `h_tick` on the board, after every stop of 4 s or
more, also mid-ride.

### 3.4 Device states

The device state is about the radio and power. What the display shows is a separate state machine (3.4.1).

```
 power-on / reset
        │ battery measured first, radio off (5.6)
        ├── < 3.30 V ─────────────────────────────────────────────────────────────┐
        ▼                                                                         │
 [IDLE]   System ON, CPU sleeping. Bluetooth off: no advertising, no links.       │
   │      Display off, unless a button press or a single pedal bump woke it       │
   │      (the UI times it out, 3.4.1). Waits for a PORT event (reed pulse or     │
   │      button), the hourly battery sample or a due flash write.                │
   │                                                                              │
   │ 2 accepted reed pulses within 10 s                                           │
   ▼                                                                              │
 [ACTIVE] Advertising 20 ms for 30 s, then 1022.5 ms; up to 2 Watches.            │
   │      1 Hz Tick: CSC to subscribers, CPS when the level is trusted (5.3).     │
   │      Battery sampled every 5 min. Display per 3.4.1 (off 60 s after the      │
   │      last pulse, while ACTIVE goes on).                                      │
   │ 10 min without an accepted pulse → DisconnectAll, AdvStop                    │
   ▼                                                                              │
 [IDLE]                                                                           │
                                                                                  │
 any state: filtered battery < 3.30 V and not charging ──────────────────────────►┤
                                                                                  ▼
 [LOW_BATTERY]  display put to sleep first (`DisplayPower{Off}`), radio off, System OFF, every GPIO wake source cleared.
                Only USB power or RESET starts the chip again (a fresh boot).
```

States in the code: `DeviceState::{Booting, Idle, Active, LowBattery}` (`app_core.h`), `ActivityState`
(`activity.h`). Independent of them: the level trust state (5.3) and safe mode (5.7).

**Why System ON between rides, not System OFF.** Waking from System OFF is a reset: the first pedal turns and the
button press that should wake the display would be spent on booting, and the RAM journal and crank counters would
restart. The saving is a few µA [H], smaller than the cell's self-discharge. System OFF stays only as the
protection of an empty battery. To be revisited with the measured idle current (X6).

#### 3.4.1 UI states (module `ui_model`, FW3.2; wired into `app_core` in FW3.4)

> **Decided 2026-11-29 (`tasks/plan.md` §5), replacing the matching "proposed" values below:** while a prompt
> ("LEVEL?" or "CHECK LEVEL") is shown, the first press of either button only confirms the level and closes the
> prompt; with no stored level level 1 is used and shown (owner, 2026-12-02; it was "LEVEL –" with the first press
> selecting level 1); two presses within
> 150 ms count as "both"; the information screen closes after 10 s; the display turns off 60 s after pedalling
> stops, or 60 s after the last press when nobody is pedalling.


Screens and brightness are two variables of one state machine. All values come from the plan's user-interface
specification (plan section 5) unless marked "proposed".

```
                    first accepted reed pulse (brightness DIM)
                    or a button press (brightness FULL; the press only wakes: Q11 default)
        ┌───────────────────────────────────────────────────────────────┐
        │                                                               ▼
     [OFF] ◄── 60 s after the last accepted pulse AND the last press ── [RIDE] ◄─────────────┐
        ▲      (Q10 option instead: off 30 s after the last press)       │                    │
        │                                                     ride start │ (BecameActive)     │ 15 s, or a
        │                                                                ▼                    │ press (±1)
        │                                                         [LEVEL_PROMPT] ─────────────┘
        │
        │   overlays, entered from RIDE or LEVEL_PROMPT; each returns to the screen it covered:
        │     both buttons held 2 s ──────────────────► [INFO]         exit: a press or 10 s (proposed)
        │     trust enters CONFLICT ──────────────────► [CHECK_LEVEL]  exit: a press (sets the level: ±1)
        │     battery state reaches WARNING, or the
        │     display wakes while it is WARNING ──────► [LOW_BATTERY]  exit: 5 s (proposed) or a press
        │                                                               (that press does not change the level)
        │   both buttons held 10 s (INFO counts down the last 5 s) ──► DisplayPower{off}, EnterBootloader
        └── device enters LOW_BATTERY ──► DisplayPower{off} before EnterLowBattery

 brightness:  OFF ──wake by pulse──► DIM ◄──30 s after the last press── FULL ◄──any press── (DIM or OFF)
```

| Item | Rule | Source |
|---|---|---|
| Short press UP / DOWN, display on | level +1 / −1, clamped to 1…16 | plan |
| Press with the display off | wakes it at full brightness, level unchanged | default, open question Q11 |
| Hold one button | first repeat after 0.6 s, then 4 per second | plan |
| Both buttons | held 2 s → INFO; held 10 s → firmware-update mode | plan |
| Debounce | 20 ms | FW3.1 |
| Chord window | a single press is reported 150 ms after it is debounced unless the other button goes down within that time; then it is part of a chord and no step is taken (`ButtonConfig::chord_window_ticks`, `button.h`; tests `test_button.cpp`) | decided 2026-11-29 (`tasks/plan.md` §5); the plan requires that a chord gives no single-button events |
| Full → dim | 30 s after the last press | plan |
| While riding | stays on, dimmed | default, open question Q10 (alternative: off 30 s after the last press) |
| Off | 60 s after pedalling stops, read as: after the last accepted pulse; when nobody pedalled, 60 s after the last press | plan; the "nobody pedalled" half is proposed |
| LEVEL? prompt | at ride start (activity `BecameActive`): the level inverted with "LEVEL?", for 15 s or until a press | plan; "ride start = BecameActive" is this document's reading |
| No level stored | level 1 is used and shown ("1"); power is sent from it; the first "+" gives 2, "-" at 1 stays at 1 | owner, 2026-12-02 (it was "--" and no power) |
| Pixel shift | the whole picture moves by one pixel once per minute while the display is on, cycling through 4 offsets inside a 2 × 2 pixel square and wrapping | plan; the offset pattern is proposed |
| Messages | "LOW BATTERY" below 3.50 V; "CHECK LEVEL" while trust is CONFLICT. While coast shadow mode is on only the plausibility cap can cause CONFLICT, so a coast disagreement is journaled, never shown | plan; the shadow-mode reading is this document's |
| Several messages due at once | shown one after another: LOW BATTERY, CHECK LEVEL, LEVEL? | proposed |
| Level memory | stored 10 s after the last change, only at ≥ 3.40 V; restored at boot | plan, implemented in the core |
| Safe mode (5.7) | the RIDE screen with a "SAFE" mark instead of power; the buttons wake the display and the information screen and bootloader gestures work, but level steps and confirmations are ignored (decision FW3.4) | implemented (FW3.4); whether the display runs in safe mode at all is open (section 10, K21) |
| Celebration (FW3.14) | hands on the grips while the RIDE screen is on top and the display on: two raised hands in place of RIDE for 2 s, at most once per 10 minutes counted from the last one shown; skipped (not queued) under a message or with the display off; a press ends it and acts as usual (5.4, "Grips") | DECISION of FW3.14 (2026-11-30), pending the owner's look in FW3.17; the cooldown starts only when the animation is shown |
| Text | English, few words | default, open question Q12 |
| Buttons | two ("+", "−"); D3 reserved for a MODE button | default, open question Q9 |

`ui_model` takes button events, activity start/stop, ticks, battery state, connection state, trust state and the
celebration (from the grips), and gives the screen, the brightness, the pixel offset and level edits. It has no
pixels; `screen_render` draws its state (4, 5.4).

### 3.5 Build configurations

One product configuration, three variants. A build is `prj.conf` + the configuration + the variant
(`firmware/scripts/build.sh ble_only <release|debug|bench>`); options are in `firmware/app/Kconfig.xbike`.

| File | What it contains | Why |
|---|---|---|
| `prj.conf` | C++17, UF2 output, 32768 Hz ticks, GPIO, Bluetooth peripheral (no SMP, no privacy, no Bluetooth settings), `BT_MAX_CONN=3`, connection parameters, buffers, watchdog, SAADC, gpio-hog, QSPI deep power-down, `POWEROFF`, NVS settings with partial erase, app stack 3 kB | common to every build |
| `ble_only.conf` | `CONFIG_XBIKE_MATTER=n` | **the product.** The name is historical and means "without the optional track (Matter)"; since FW3.4 it sends power too |
| variant `release.conf` | no USB stack, no console, no logging, no asserts (Bluetooth host asserts stay, without strings); `XBIKE_DEBUG_BUILD=n` | the battery build; USB CDC alone would cost about 140 µA [P] |
| variant `debug.conf` | USB CDC console and log, asserts, stack guards and the thread analyzer every 60 s, the boot summary every 60 s, the 1200-baud bootloader touch (`XBIKE_USB_BOOTLOADER_TOUCH`); `XBIKE_DEBUG_BUILD=y` | debugging on USB power; not for the battery |
| variant `bench.conf` | `debug` + `XBIKE_BENCH_FAKE_REED=y`: a scripted fake reed replaces the GPIO reed (20 s idle, 60 s at 60 rpm, 60 s at 90 rpm, 15 s stop, 120 s at 80 rpm, 30 s idle) | a board with nothing on the reed pin; never on a bike. `CMakeLists.txt` stops any release configuration that asks for the fake reed or the touch. **Limit:** a cycle is 305 s and the fake reed's last pulse is followed by only 30 s + 20 s = 50 s without pulses (closing and opening idle), less than the 60 s after which the display turns off, so on the bench variant the display never goes off: the 60 s rule (and "off", then wake on a press) is tested with the release variant, where nothing pedals (`docs/bench-checklist.md` 4.3, test 10) |

CI builds `ble_only` release and debug on every run, with the UF2 check, the size report, the P0.14 check on the
generated devicetree and the layout test; the bench variant is built locally. The display and button adapters are
in all three variants; the bench variant has a real display and real buttons with the fake reed (FW3.8 is the
desk run of exactly that, `docs/bench-checklist.md`). There is no `full` configuration: `CONFIG_XBIKE_MATTER=y` today only links the `home` null stub of the optional track (appendix A.1).

## 4. Core modules (all through TDD)

All in `firmware/core` (`include/xbike/<name>.h`, `src/<name>.cpp`, `test/test_<name>.cpp`).

| Module | Responsibility | Key tests | Status |
|---|---|---|---|
| `ticks` | the 1/32768 s time base; conversion to the Bluetooth 1/1024 s event time (16 bit, wraps every 64 s); saturating elapsed time | wrap of the 16-bit event time; time going backwards gives 0 | implemented |
| `debounce` | reed edges → exactly one pulse per magnet pass: a closing edge counts only after the line was seen open, with a 100 ms dead time | bounce 0.1–2 ms; magnet parked for hours; slow jitter; 250 rpm passes, 700 rpm is rejected | implemented |
| `crank` | cumulative revolutions (`uint16`) and last event time (1/1024 s, `uint16`) as CSC and CPS carry them; one revolution per N pulses | overflow of both fields; `pulses_per_rev` ≠ 1; pauses longer than 64 s | implemented |
| `cadence` | rpm for the power formula: 60 / last interval, no smoothing; predictive decay while a revolution is late; 0 after 3 s; at most 250 rpm | first pulse after a pause gives no jump; steady 30/60/90/120 rpm within ±0.5 rpm | implemented |
| `csc_codec` | CSC Measurement (5 bytes, flags `0x02`), Feature `0x0002`, Sensor Location 6 | reference bytes; the receiver formula gives 60 rpm for 60 pulses in 1 s | implemented |
| `cps_codec` | Cycling Power Measurement (8 bytes, flags `0x0020`), Feature `0x00000008`, Sensor Location 6; power clamped to 0…32767 W | reference bytes; clamping; the same counters as CSC | implemented |
| `power_model` | `P = I·(a_L + b_L·g(ω))·ω` from `gen/power_table.h` (generated from `data/levels.csv`); cadence clamped to 130 rpm; level outside 1…16 → 0 W; never NaN | ≥ 300 vectors from the Python reference within ±0.5 W; 0 rpm → 0 W | implemented |
| `coast` | finds a free coast to a stop in the pulse stream (4 s stop timeout) and fits the level: `kEstimate` with a range, `kHeavyOnly` (≥ 12), or `kNone` with a reason; the fit runs in bounded steps (5.3) | replay of 95 recorded coasts and synthetic ones; refusals for too few intervals, knob turned, pedalling resumed (`docs/coast-accuracy.md`); stepped fit bit-identical to the fit in one go, bounded work per step | implemented |
| `level_trust` | trust state ASSUMED / VERIFIED / CONFLICT (NO_LEVEL is no longer entered, 5.3) from level writes, coast results and power samples; shadow mode; plausibility cap (5.3) | every transition; Device-sourced writes are ignored (no loop); plausibility timing and sample gaps | implemented; the buttons are a rider source (`LevelSource::Rider`, FW3.4) |
| `battery` | mV → % (generic LiPo table), median of 5, thresholds 3.50 / 3.40 / 3.30 V with 50 mV hysteresis, charging, invalid samples | noise, sag, thresholds, charging | implemented |
| `activity` | IDLE ↔ ACTIVE: 2 accepted pulses within 10 s start, 10 min of silence stops; a Tick ends the ride only 250 ms after the timeout (`late_pulse_ticks`: a settled reed edge is posted after a later Tick), and a pulse from before the timeout that arrives after the ride ended is ignored | a single bump does not start; restart after the timeout; a closure from before the timeout handled after a later Tick keeps the ride | implemented |
| `adv_policy` | advertising schedule: 20 ms for 30 s, then 1022.5 ms; off at 2 links; `DisconnectAll` once on stop | timing; a disconnect restarts the fast window | implemented |
| `journal` | 64-record RAM ring of 8-byte records (types 1–19, fixed forever), serialisation; `JournalBudget` (≤ 50 persisted records per 24 h); `CrashLoop` (5 abnormal resets within 600 s → safe mode) | encode/decode, overflow, unknown types survive, budget windows | implemented |
| `home_level_map` | Thermostat setpoint ↔ level for Apple Home (optional track) | half steps, clamping, Off mode | **kept and tested, unused in the product build** (appendix A) |
| `app_core` | ties everything together: `Event → [Command]`; CSC first on every Tick; CPS policy while power is not allowed (`Suppress` default, `ZeroWatts`, `CadenceOnly`); level persistence; battery schedule; journal; safe mode | the scenario tests of 8.2; "cadence is never blocked" in each; month-long time | implemented, with the buttons and the display (FW3.4; `app_core_ui.cpp`, `display_link`) |
| `button` | `ButtonEdge`s (settled by the adapter, still debounced here) → press, repeat while held, chord of both buttons held 2 s and 10 s; 20 ms debounce (a press is accepted on the leading edge after a stable release; a release only after 20 ms without edges); stuck-button detection | bounce bursts 0.1–5 ms → one press; a release glitch < 20 ms keeps the hold; repeat timing; chords suppress single events; equal or backward timestamps never crash or emit | implemented (FW3.1) |
| `grip_touch` | edges of the grip board's O line → Touched (8 pulses 80–130 ms apart) / Released (1 s without a pulse), and whether a celebration may be shown (none shown in the last 10 min; the caller confirms one it showed) (5.4, "Grips") | the bench recording: one Touched per hold, none for hands off or contact glitches; cooldown exact to the tick and started only by the confirmation; equal and backward timestamps, floods, the end of time; fixed small state | implemented (FW3.13, FW3.14) |
| `ui_model` | the UI state machine of 3.4.1: screen, brightness, level edits, timeouts, pixel offset; the boot mark, the "connected" confirmation (R5, 5.4) and the celebration (FW3.14) | table-driven: every input in every state; every timeout at the exact tick; no unreachable state; each animation frame at its tick and never a deadline while idle | implemented (FW3.2) |
| `screen_render` | draws a `ui_model` state into the 128 × 64 one-bit framebuffer (row-major; the display adapter converts to the SSD1306 page layout): the rounded tabular numerals, captions, status marks, prompts, the boot mark and the celebration's raised hands of 5.4 (R5, FW3.14); fonts and pictures as generated constant tables | golden images of every screen and the extremes; nothing drawn outside the buffer at any pixel offset; every value 0–999 / 1–16 inside its region; tabular digits; a bounded changed region per one-step change; bounded operation count per frame | implemented (FW3.3, R5) |

## 5. Key decisions

### 5.1 Reed switch
- Pin D0 (P0.02), active low, **the device's own internal pull-up** (`CONFIG_XBIKE_REED_PULLUP=y`, the default since
  FW3.15): the stock console that held about 3 V on the line (3.055 V and 3.038 V measured, Variant A) [M] is removed
  (plan section 1). A 1 kΩ series resistor limits the current if anything goes wrong. `=n` (no pull of our own) is
  kept for a bike that still has its console.
- **Parked magnet (FW3.15).** The internal pull-up is about 13 kΩ [P]: a magnet resting on the reed would draw
  3 V / 13 kΩ ≈ 230 µA for as long as the bike stands. A Zephyr-free state machine
  (`src/adapters/reed/pullup_policy.h`, host-tested) decides, the adapter (`reed_gpio.cpp`) applies:

  | Mode | Pin | Leaves when |
  |---|---|---|
  | Normal | pull-up on, interrupt on both edges (PORT/SENSE), the ISR and settle-timer path (3.3) | a check finds the line closed and continuously closed (since its closing edge) for **5 s** or more → Parked. A check that falls while an edge burst is still settling decides nothing: the burst's read does (a rider starting just as the 5 s run out is not parked mid-bounce). A burst read at the 30 ms cap with the level unchanged does not restart the 5 s, so a noisy closed line still parks |
  | Parked | edge interrupt off (the driver sets the pin to NOSENSE), then pull-up off | once per **1 s**: pull-up on, wait **100 µs**, read; open → Normal, closed → pull-up off again |

  Leaving Parked posts a synthetic `ReedEdge{closed = false}` stamped with the sample's time, keeps the pull-up on,
  re-enables the edge interrupt and reads the line once more (a closure between the sample and arming SENSE is
  posted, not missed; a duplicate "closed" is ignored by the debounce). The core sees an ordinary opening: the next
  closure is the next revolution, and because a parked stop lasts more than the 3 s cadence stop timeout the cadence
  restarts instead of spiking. The ISR drops anything that reaches it while Parked.
  The numbers (`// DECISION:` in the header):
  - **5 s**: one closure per revolution; the slowest pedalling, about 20 rpm, is 3 s per revolution and the reed
    is closed only while the magnet passes (a small arc, well under half a turn: < 1.5 s). 5 s is more than a whole
    revolution at 20 rpm, so a turning pedal never parks.
  - **1 s**: the delay before a release is seen; the cost grows with the rate.
  - **100 µs settle**: the pull-up (11–16 kΩ) charges the pin directly and a 1–2 m cable (about 50–100 pF/m) through
    the 1 kΩ series resistor: R ≤ 17 kΩ, C ≈ 250 pF, τ ≈ 4.3 µs; the input reads high after about 1.2 τ = 5 µs.
    100 µs is 23 τ, and still 5.9 τ for a 1 nF line.
  - **Average current with the magnet parked (estimate, to be measured in FW5.3):** the pull-up conducts 230 µA for
    about 0.1 ms per second = 0.02 µA; the CPU is awake for the sample (timer interrupt, two pin reconfigurations,
    100 µs busy wait) about 0.12 ms per second at about 3.3 mA = 0.4 µA. In all about **0.4–0.5 µA** instead of
    230 µA, on top of the System ON idle. Entering Parked costs 230 µA × 5 s once per stop.
  - Limitations: a revolution completed entirely between the magnet leaving and the next sample (a first turn faster
    than 60 rpm from a standstill) is not counted; while pedalling, a sample that lands inside a closure reads
    "closed" and the line stays parked until a sample lands in the open part of a revolution (R17). Between the
    release and that sample the line floats with the input buffer connected (at most 1 s; its current is not
    measured).
  - Glitch-free: the pin is never an output; every change is `GPIO_INPUT` with or without `GPIO_PULL_UP`.
  - System OFF (5.6): the GPIO configuration survives it, so `system_off` clears SENSE on every pin **and disconnects
    the reed pin** (`power_hw::reed_pin_off`: no pull, no input buffer, tested in `tests/power`); otherwise a stop
    with the magnet on the reed, in Normal mode, would leave 230 µA on an already flat cell.
  - Robustness: after the first arming at init and after every re-arm the line is read once more (a change in that
    window gives no SENSE event); a failed re-arm (never seen) is logged once and retried every second.
  - Not observable in the simulator (FW5.3, oscilloscope on D0): the order "interrupt off, then pull-up off" at the
    park moment, and the settle time against a 1 nF load at unpark.
- Edges through the **PORT/SENSE** event (`sense-edge-mask` on `gpio0`: bits 2, 3 and 28 = reed, UP, DOWN), not a GPIOTE IN channel: about 2.4 µA
  instead of 17 µA idle [P]. Both edges are posted; the core debounces (`debounce`, 100 ms dead time).
- **One pulse per crank revolution** [M] (`CONFIG_XBIKE_PULSES_PER_REV=1`, passed to the core in `Boot`).
- Timestamp: `k_uptime_ticks()` (64 bit, 30.5 µs), taken first in the ISR. Not `k_cycle_get_32()`: it wraps in 36 h.
- The reed switch does not see the direction: pedalling backwards counts as forwards (known limitation).
- Status: implemented and tested in the simulator with `gpio_emul` (1000 pulses → 1000 events; FW3.15: 20–250 rpm
  with the pull-up, a 10 s hold parks the line, the release is seen within 1 s, the suite also runs with `=n` as
  `tests/reed_console`). On hardware only the bench build with the fake reed has run; the real reed input is FW4.2,
  the parked current FW5.3.

### 5.2 Bluetooth for Apple Watch
- Services declared by hand (`BT_GATT_SERVICE_DEFINE`, `gatt_tables.c`): there is no CSC/CPS library in Zephyr/NCS [P].
  Battery Service from Zephyr, with Battery Level Status `0x2BED` (`CONFIG_BT_BAS_BLS`, without its optional level
  field) fed by the core's `SetBatteryStatus`; Device Information (manufacturer, model, serial number, hardware,
  firmware and software revision) and Diagnostics are our own tables. The serial number is the first 8 bytes of a
  SHA-256 of the chip's device ID (`serial_number.h`). Audit against Apple's Accessory Design Guidelines R32u1
  chapters 57 and 33, rule by rule with the test that guards each: [`apple-ble-compliance.md`](apple-ble-compliance.md).
- CSC and CPS are fed from **one counter**, so it makes no difference which one the Watch takes cadence from.
- No pairing, no bonding, no privacy (`BT_SMP=n`, `BT_PRIVACY=n`, `BT_SETTINGS=n`). **The address is fixed**: a static
  random address derived at every start from the chip's FICR device ID (`ble_address.h`, docs/diagnostics.md), never
  stored, so no reflash or settings wipe changes it. The same address was reported on every boot, including after
  flashing a different build [M].
- Advertising: 20 ms for the first 30 s, then 1022.5 ms (Apple's accessory guidelines) [P]; observed on the board:
  started 1 s after the first pulses, fast for 30 s, then slow [M]. Flags, both service UUIDs, Appearance `0x0484`
  (cycling power sensor), TX Power Level (the configured `CONFIG_BT_CTLR_TX_PWR_DBM`, 0 dBm) and the **complete name
  "Xbike" in the advertising packet** (23 of 31 bytes) as well as the scan response: with the name only in the scan
  response the Watch listed the device as "Accessory" [M]. The layout, the name rules, the intervals and the
  channel/undirected options are checked at compile time (`adv_data.h`). After a disconnect advertising restarts
  from the `recycled` callback [P].
- Connection parameters requested: 90–120 ms, latency 0, supervision timeout 6 s, checked at compile time against
  Apple's general and Apple Watch rules (`conn_params.h`). The former 90–105 ms broke the Watch rule "max ≥ min +
  30 ms" [P]; macOS accepted 105 ms / 0 / 6 s with it [M]. What the Watch grants is not recorded yet (X3). A refusal
  is fine: we work with the central's parameters. Peripheral latency stays 0; 4 is the value the power package (R6)
  is to measure (radio event model in `apple-ble-compliance.md`).
- Data length extension up to 69 octets and ATT MTU 65 (one ATT PDU per link-layer packet; fewer round trips in
  service discovery and journal reads; +1.9 kB RAM) [P].
- `CONFIG_BT_MAX_CONN=3`; `adv_policy` stops advertising at 2 links (two Watches), the third slot is spare.
- When standing still the device keeps notifying at 1 Hz with unchanged counters, so the receiver computes 0 rpm by
  itself [P]. On the bench build: 105 CSC notifications in 104 s, receiver cadence exactly 60 rpm and 89.96–90.02 rpm
  in the 60 and 90 rpm phases, no gap in the revolution counter [M].
- **Apple Watch lists "Xbike" under Health Devices and shows cadence in an Indoor Cycle workout** (bench build) [M].
- **Open (experiment X3, FW3.9):** what the Watch shows for power; that power follows a level change made with the
  buttons; what it shows when power stops while cadence continues; whether it keeps the connection outside a
  workout; a workout started before the first revolution; Appearance `0x0484` versus `0x0483`. The product build
  sends CPS since FW3.4; power on the Watch has not been seen yet.
- **"Power unknown"** (CONFLICT, safe mode): the specification has no "no data" value [P]. The default
  (`CpsPolicy::Suppress`) is to send **no** Cycling Power Measurement and let cadence go through CSC; the
  alternatives `ZeroWatts` and `CadenceOnly` are implemented for X3 to choose from. **Chosen 2026-11-30 by the
  owner after X3: `Suppress`.** Reason: a 0 W value would be shown and stored in Health as real power and pull the
  workout's average power down; X3 showed the Watch displays every 0 W it receives as 0.
  - **Note, 2026-12-02:** the owner chose level 1 as the default ("if I don't set the level, that means level 1,
    and power is computed from it"). A device with no stored level is now level 1 in state `ASSUMED` and sends
    power, so "power unknown" now arises only from `CONFLICT` (and safe mode). `NO_LEVEL` is no longer entered.

### 5.3 Level and trust in the watts

The rider tells the device the level with the buttons. Nothing on the bike measures it (plan F3), so the firmware
keeps a **trust state** and sends power only while it trusts the level (`level_trust`).

| State | Set by (today in the code / planned) | Power on the Watch |
|---|---|---|
| `NO_LEVEL` | not entered any more (owner, 2026-12-02: no stored level is level 1, `ASSUMED`). Kept in the enum only because `UiStatus` defaults to it and the renderer still draws "--" for level 0 | no |
| `ASSUMED` | boot with a stored level, or with none (level 1: first boot, settings lost or corrupt, Matter reset); a level set by the rider (every button step is a rider decision; a press that confirms CHECK LEVEL too) | yes |
| `VERIFIED` | 2 coast results in a row agree with the level (`agreements_to_verify`) | yes |
| `CONFLICT` | the plausibility cap; or 2 disagreeing coast results in a row once shadow mode is off | no, until the rider sets the level again; CSC continues |

- **Source of a level.** `level_trust` knows two sources: `Rider` (a button step or confirmation; on the optional
  track also a level written in Home, `LevelSource::Home` is the same value) and `Device` (our own write-back,
  ignored so that nothing loops). Out-of-range levels are ignored. `LevelSet` journals where a level came from
  (arg16 = `LevelSetOrigin`: 0 Home, 2 Button, 3 Confirm). Button steps are journaled once, when the level settles
  (with the 10 s write), not per step (decision FW3.4: a held button would push older records out).
- **Confirming.** A press that closes LEVEL? or CHECK LEVEL confirms the level in use (`ConfirmLevel`). In CONFLICT
  it is a rider decision for that level (→ ASSUMED, power resumes, P12); with a trusted level it changes nothing in
  `level_trust`, so VERIFIED stays VERIFIED (decision FW3.4). Either way it is journaled and, like a step, discards a
  coast in progress (P11).
- **The start-of-ride prompt.** At every ride start the display shows the level inverted with "LEVEL?" for 15 s or
  until a press (3.4.1). Power is sent from the first second with the remembered level (ASSUMED). After a reset with
  no stored level nothing is sent until the rider presses a button.
- **A level change mid-ride** takes effect from the next notification (the app thread handles one event at a time,
  so a notification never mixes two levels). The level is stored 10 s after the last change (no more often) and only
  while flash writes are allowed (≥ 3.40 V); otherwise the write waits (E6). Implemented in `app_core`.
- **Plausibility cap.** Sustained power strictly above 500 W (`tasks/plan.md` §9; 350 W before FW3.4) for longer
  than 30 s (a sample gap over 5 s restarts the
  timer) → CONFLICT. It is active from the start, not in shadow mode. Both numbers are `LevelTrustConfig` parameters.
  Known limit: at level 16 the model gives 330 W at 90 rpm and about 512 W at 120 rpm (`docs/findings.md`), so a
  rider above about 118 rpm at level 16 trips it legitimately (P12); one press confirms the level.
- **Coast-down check, shadow mode.** When the rider stops pedalling and the flywheel coasts to a stop, `coast` fits
  the deceleration to the brake model. Cost (measured 2026-11-30, `docs/perf-ledger.md` 2.5.1): the fit runs inside
  `AppCore::handle` of the first tick 4 s after the last pulse (16 levels × 26 cost evaluations × 256 integration
  steps) and took **128 ms** on the board, on the cooperative app thread. No pulse is lost (the ISR stamps the edges,
  the 32-deep queue holds them), but it runs after every stop of 4 s or more, also in the middle of a ride, and the
  CSC notification of that tick goes out up to about 128 ms late (risk K22). Flash writes on the app thread
  (journal records, a level change) can also fall in a ride: tens of ms while connected, up to about 1 s on the rare
  NVS garbage collection (5.3, `store_settings.cpp`). With **one pulse per revolution** this is weak (`docs/coast-accuracy.md`):
  of 95 recorded coasts only 18 give a level, all at levels 1–8 coasted from about 70–100+ rpm (≥ 4 pulses), all
  exact; 9 more give "heavy (≥ 12)" at levels 14–16; levels 9–13 and slow coasts give nothing. Feet resting on the
  pedals over-estimate (+1.4 levels at +30 % friction). So the check starts in **shadow mode**
  (`shadow_mode = true`): every result is journaled (`CoastEstimate`) next to the level in use, disagreements are
  counted (`would_conflict`), nothing is acted on and nothing is shown. The code judges "agree" as
  |estimate − level| ≤ 2; `docs/coast-accuracy.md` recommends a stricter bracket rule. Thresholds, whether to leave
  shadow mode, and any auto-correction (not implemented; an extension point in `level_trust.h`) are decided from a
  month of logged rides (X7). Levels 9–13 can never be checked this way: there the cap is the only safeguard.
- **The coast check in steps.** The fit (16 levels × 26 evaluations of the model cost, each 256 integration steps
  plus one per coast interval: about 128 ms on the board) must not run in one event (3.3, time per event). When
  `poll()` finds the stop, `CoastDetector` copies the coast intervals into a buffer of its own (immutable until the
  result), forgets the pulse history, and then does at most `AppConfig::coast_evals_per_step` = 8 evaluations per
  handled Tick (at most 3 488 counted operations, about 2.5 ms, an estimate). While a fit is in progress
  `next_deadline()` asks for a `Tick{Deadline}` `coast_step_gap_ticks` = 256 ticks (7.8 ms) after each step, in
  ACTIVE and IDLE; the app thread blocks in between, so queued events, Bluetooth and the display run first. 52 steps:
  the result comes **about 0.4 s** after the stop is found (51 gaps of 7.8 ms in core time; on the board each gap starts
  after its step of about 2.5 ms, so about 0.53 s in all, well under 1 s), instead of at once. The result is bit-identical to the fit in one
  go (`coast_evals_per_step = 0`): `test_coast_steps.cpp` compares the stepped detector with the old one kept as a
  test-only reference (`test/coast_reference.h`) on the 95 recorded coasts with 10 step sizes and on 160 random pulse
  streams with pulses between the steps; `fuzz_coast` does the same on arbitrary streams; `test_app_coast_steps.cpp`
  compares journal and trust of whole rides with the monolithic configuration. What happens meanwhile:
  - *a reed pulse (pedalling resumed)*: the fit goes on and its result is delivered; the coast it judges was complete
    when the stop was found. The pulse starts the next history (DECISION: completing, not abandoning, gives the same
    result as before the steps).
  - *a rider decision that sets the level* (a button step, a confirmation in CONFLICT, a level from Home: everything
    through `rider_level`): the fit is dropped, as a coast in progress is (P11); no result and no `CoastEstimate`
    record for that stop. DECISION: the only difference from the fit in one Tick, where a press in the 0.4 s after the
    stop was found came after the result; the coast would be judged against a level or trust the rider has just
    changed, so dropping it is the safe side.
  - *a confirmation of the level already trusted* (LEVEL? or CHECK LEVEL closed while ASSUMED or VERIFIED: level and
    trust unchanged): the fit finishes and its result counts exactly as with the fit in one Tick (same streaks, same
    VERIFIED or coast conflict); only the pulse history is forgotten (P11 for a coast still in progress). DECISION:
    otherwise such a press would delay VERIFIED or the coast conflict by one stop. The journal holds the same records;
    the confirmation's `LevelSet` may come before the coast's `CoastEstimate` instead of after it.
  - The step Tick already armed when a fit ends or is dropped is replaced by the next deadline or cancelled.
  - *a second stop* before the fit is done: only if the steps are not driven for longer than a stop timeout (never
    in the app); it is taken by the first poll after the first result.
  - *the display going off*: no effect (the fit does not depend on the display). *System OFF* (`LowBattery`): the
    core handles nothing more, the fit is dropped with the rest of RAM; *the bootloader*: the chip resets. Neither
    waits for the fit. *The watchdog* (fed by the app thread after every event, at least every 20 s): unaffected; the
    step Ticks are events too.
- **What remains unprotected:** a level wrong by one or two (+5…40 %, plan section 9), knob backlash at 10–11, and
  a warm brake (10–14 % weaker, not compensated). The display showing the level in use is the main defence.

### 5.4 Display and buttons

**Display (FW3.3, adapter FW3.6: `src/adapters/display_ssd1306.cpp`, `src/adapters/display/`).**
- Module: 0.96" 128 × 64 OLED, SSD1306, I2C address `0x3C`, own 3.3 V regulator and 4.7 kΩ pull-ups (plan section 3).
  Whether it starts reliably from the board's 3V3 rail through its own regulator is experiment X8 (risk K12).
- Driver: Zephyr's SSD1306 display driver (`drivers/display/display_ssd1306.c`, compatible `solomon,ssd1306`) through
  the display API (write, set contrast, blanking on/off) [P: read in the NCS v3.4.2 sources]. Its init sequence
  (display off, clock, precharge, VCOMH, multiplex, COM pins, segment remap and COM scan direction, charge pump
  `8D 14`, then `33`, contrast, display on) runs on the display thread: the node is `zephyr,deferred-init` and the
  display thread calls `device_init()`, so boot never waits for the bus. It first waits until 100 ms of uptime
  (`ready-time-ms = <100>`, binding default 10 ms) for the module's regulator and the panel to power up. The driver
  has no re-initialisation entry point (no deinit function, so `device_deinit()` returns `-ENOTSUP`), and the kernel
  refuses a second `device_init()` (`-EALREADY`) even after a failed one. So a failed start-up is retried by clearing
  the kernel's record of the failed init (`dev->state->initialized`, `init_res`; only for a device whose init
  failed) and calling `device_init()` again, which runs the driver's whole init again (`zephyr_panel.cpp`,
  DECISION with the source lines; proven on `native_sim` with a deferred device whose init fails twice). The `33` after
  `8D 14` is the driver's `SSD1306_SET_PUMP_VOLTAGE_90` (pump voltage 9.0 V); that command (`30`–`33`) exists in the
  SH1106 datasheet, not in the SSD1306 command table, where `8D` takes only the one argument `14`. An SSD1306 should
  ignore it [H: confirm at first light on this module, FW3.8].
  Orientation is set in the devicetree (`segment-remap` + `com-invdir`; delete both to turn the picture 180°).
- Bus: `i2c1`, SDA P0.04 (D4), SCL P0.05 (D5), 400 kHz. The overlay adds the internal pull-ups (about 13 kΩ,
  `bias-pull-up` in `i2c1_default`; the sleep state stays input-disconnected without pull) so that a module without
  pull-ups is not silently "no display" and an empty bus idles high (a bring-up attempt then ends with a quick
  address NAK). They are too weak for 400 kHz on their own (rise time ≈ 0.55 µs at 50 pF against the 0.30 µs
  fast-mode limit; 0.15 µs together with the module's 4.7 kΩ): **the module's own pull-ups are still expected**.
  Nothing else is on this bus. (The Sense
  variant's IMU is on another bus and stays off [H].) The board file selects the legacy TWI driver; the overlay
  switches `i2c1` to TWIM (EasyDMA, one interrupt per transaction, no interrupt lock during a transfer) with a
  257-byte concatenation buffer: the driver sends the control byte and the data as two messages that TWIM joins
  into one transaction (a write that does not fit fails with `-ENOSPC`), and the adapter never writes more than
  256 data bytes at once (two pages; R4: 768 B of RAM less than a frame-sized buffer for +0.05 to +0.16 s of bus time
  per riding hour, `docs/perf-ledger.md` section 3). Each transaction times out after 100 ms (`CONFIG_I2C_NRFX_TRANSFER_TIMEOUT`,
  default 500), after which the driver recovers the bus itself. Between requests the display thread suspends TWIM
  (`pm_device_action_run`, pins in their sleep state).
- Frame format: the core framebuffer (`ui_view.h`) is one bit per pixel, 1024 bytes, row-major: 16 bytes per row,
  most significant bit = leftmost pixel. The display adapter converts it on the display thread to the driver's
  vertical-tiled layout (8 pages × 128 columns, each byte 8 vertical pixels, least significant bit = top;
  `PIXEL_FORMAT_MONO01`, 1 = lit). Frames are produced on change: once per `Tick` on the ride screen and at once
  after a button event; the display thread writes only the newest.
- Partial updates (R4; `display/panel_control.h`, `display/frame_regions.h`, both Zephyr-free and tested on the host
  against an oracle). The display thread keeps a copy of what the panel shows in the converted layout (the page frame
  it always had: no RAM added) and converts each new frame page by page into it, noting which columns of each page
  changed. Then: nothing changed and the content is known: **nothing is sent** (identical-frame skip); otherwise
  **one rectangle** over every changed byte (whole pages × the changed column window; the driver takes any column
  window and rows in whole pages, `pitch == width`, and checks no bounds: `Region::valid()` does) in one
  `display_write`, i.e. two I2C transactions with 12 bytes of overhead. A rectangle one page high or full width is
  written from the copy in place; other rectangles are repacked into the engine's own mailbox slot, free once
  converted. Writes above 256 data bytes go out as bands of whole pages. The whole panel is written: while the
  content is not known (from start-up until the clear succeeded, after any failed call, after the bus recovery that
  ends a back-off), for the first frame after a wake (the RAM is believed right, but there is no reset pin: safe
  choice, one 23 ms frame per wake), for a rectangle of at least 75 % of the panel (`XBIKE_DISPLAY_PROMOTE_PERMILLE`:
  the once-a-minute burn-in shift), and for the first frame 60 s after the last whole write
  (`XBIKE_DISPLAY_FULL_REFRESH_S`, the safety net against a glitch that corrupted the panel RAM without a failed
  call; no timer of its own). A lit panel left unknown with no new frame is rewritten by the thread itself after
  the back-off time (repair). Cost while riding (host replay of a 60-minute ride, `perf_host.sh`): a median of
  67 bytes per frame instead of 1036, **6.7 to 8.7 s of bus-active time per hour** instead of 73.5 to 75.4 (over 0
  to 300 µs of driver time per transaction) [derived from the driver and the replay; the per-transaction time is
  measured on the board with `parse_perf.py`, FW3.8]. One whole-panel write is 4 writes of 2 pages: 1072 bytes,
  8 transactions, ≈ 24.2 ms of wire time; a failing write stops at the first failed transaction, so a frame
  costs at most about 100 ms more than its wire time (one transaction at the timeout).
- Contrast: two levels, **full** (the panel maximum, `0xFF`) and **dim** (the lowest value that stays readable in the
  room; `0x10` until then), Kconfig `XBIKE_DISPLAY_CONTRAST_FULL` / `_DIM`, chosen on the bench in FW3.8 / X8 and
  measured for current in FW5.3. A wake sets the contrast before it unblanks.
- Blanking: the driver's `blanking_on` sends only `AE` (display off = sleep); VCC stays on, the RAM keeps the picture,
  and the internal charge pump runs only while the display is on (command `8D`, bit 2: "enable during display on").
  Datasheet sleep current of the controller is at most 10 µA [datasheet]; the module's regulator adds its quiescent
  current; the whole module is measured in X8 [H]. Before System OFF and the bootloader restart the core sends
  `DisplayPower{off}`, and the dispatcher waits up to 300 ms (`Display::wait_idle`) until the panel is blank and the
  bus asleep (D14). That wait never sits out a back-off pause: a wanted Off gets one attempt inside the pause.
  The power and bootloader adapters know nothing of the display.
- Error handling: every call is bounded in time; an error is counted and the frame dropped; the next frame is tried
  normally, as the whole panel (see partial updates). After 3 failures in a row the adapter recovers the bus
  (`i2c_recover_bus`) and leaves it alone for 5 s (`XBIKE_DISPLAY_BACKOFF_MS`), then one attempt per pause until a
  call succeeds; a power state that failed, or a lit panel whose content is unknown, is retried with the next request
  or after 5 s; a wake that finds the panel content unknown rewrites it at once, one attempt, without waiting for
  those 5 s (no stale picture at the moment the rider looks). The panel is not re-initialised (the driver cannot): the whole-panel writes above and the contrast
  sent at every wake repair a corrupted picture or brightness, but a panel that lost its configuration
  (a reset by a loose wire, D11, D19) stays wrong until the device restarts. A display that does not come up at
  start-up (absent, a loose wire, a slow power-up, a NAK) disables the adapter's bus traffic, not the search: the
  display thread tries the bring-up again every 5 s (`XBIKE_DISPLAY_BACKOFF_MS`) for as long as it fails, with the
  bus asleep in between, and a panel that answers later comes up asleep and cleared as at boot and then shows the
  newest request (D1). Requests meanwhile cost the app thread a mailbox copy and nothing else, and
  `wait_idle()` does not wait (except for an attempt in progress). Cost with no panel fitted: 12 wake-ups per
  minute of well under 1 ms each (`docs/perf-ledger.md` section 2.7). Counters (frames written, skipped, dropped,
  whole-panel writes, errors, pauses, start-up retries, disabled / searching) are read with `display_stats()` and
  printed in the repeated boot summary of debug-class builds (`main.cpp`).
- Power-on: the panel RAM holds random data at power-up and the driver's init ends with the display on, so a brief
  flash of random pixels before the display thread blanks and clears the panel is possible and harmless.
- Burn-in: dim while riding (default Q10), off when idle, the one-pixel shift once per minute, the inverted prompt
  only for 15 s, few static pixels (small icons and labels).

**The look (R5; all of it in `screen_render`, `screen_font` and `ui_model`; contact sheet `docs/screens.png`).**
- Typography: one rounded face for every number, drawn by this project as pen strokes (lines and elliptic arcs with a
  round pen) and rasterised by `tools/fw/gen_screen_glyphs.py` into `core/gen/screen_glyphs.h` (2.3 kB of tables;
  no font file, nothing copied). Large numerals 22 × 39 (pen 5.6) and medium 10 × 15 (pen 3) are tabular: every
  digit of a size has the same advance (25 and 12 pixels), so digits never move when their neighbours change. Words,
  captions and units are one small hand-drawn face, five rows high, one column of tracking. The boot wordmark
  ("xbike", lower case) uses the numerals' pen.
- Grid: two bands. The caption band (rows 2–6, always page 0) holds the screen's caption at the left margin and the
  status marks at the right. The body (rows 16–54) holds the values. Margins are two columns at both sides and one
  free row and column for the burn-in offset (`kDesignArea`). The medium numbers sit at rows 16–30 and 40–54, so each
  stays inside two controller pages at either vertical offset; units ("RPM", "W") follow their number on its
  baseline, smaller and lighter.
- Ride hierarchy: the level is the large number at the left, under its caption; cadence over power, medium, at the
  right. DECISION: the level is primary because it is the one value the rider sets on this device and must confirm
  from a metre away after every press, and the only one the Watch does not show; cadence and power change every
  second, are on the Watch, and stay readable at medium size in a small, fixed region that costs little to redraw.
  The level is left-aligned (its first digit stays under the caption); cadence and power right-aligned (the units
  digit stays put). "--" for no level, no power or a value out of range; in safe mode "-- SAFE" in the power place.
- Status marks: the Bluetooth rune, solid when a central is connected and drawn lighter (every other pixel) when not;
  a bolt while charging; a small battery outline with its fill (spec: always shown on the ride screen).
- One grammar for prompts and messages: caption at the top left, the value large at the level's place. LEVEL? and
  CHECK LEVEL are the ride picture with their caption and the level dark on a lit rounded block (both ask the rider
  to confirm the level by a press); with no level the block holds "--". LOW BATTERY: the percent, large, with "%" and
  an empty battery outline. INFO: four caption lines on the body's 10-row grid; the bootloader countdown replaces
  them with "UPDATE IN" and the seconds, large.
- Motion (new `ui_model` state, each a pure function of time, so they never delay a press, a pulse or a cadence
  update and never run while idle): the boot mark after power-on (`on_boot()`: the wordmark, dimmed, wiped in over 4
  frames 80 ms apart, dark at 1.5 s; not a wake: a press during it only wakes the display, a pulse wakes it as
  always) and the "connected" confirmation when a Watch subscribes while the display is on (`UiStatus::
  ble_subscribed` rising: the status marks give way to a check, then the check and "CONNECTED", for 2 s; it ends
  early when the Watch unsubscribes or the display goes off; a subscription with the display off shows nothing).
  Their cost is bounded: the boot mark is one whole-panel write and three small ones per power-on, the confirmation
  three page-0 writes of at most 60 bytes (`docs/perf-ledger.md` section 9).
- The celebration (FW3.14, `on_celebrate()`): when both hands take hold of the grips (below), two raised hands
  replace the ride screen for 2 s, in 8 frames 250 ms apart (rise, up, then two pictures that alternate), and the
  ride screen returns. DECISION: it is shown only with the display on and the ride screen on top; otherwise it is
  skipped, not queued, and it never wakes the display or keeps it on. A press ends it and then acts as usual; a
  message or the display going off ends it too. Nothing redraws it between steps: 9 frames per celebration, most of
  them whole-panel writes (`docs/perf-ledger.md` section 9).

**Grips (implemented, FW3.13, FW3.14).** The grip board on the handlebar gives no usable heart rate; it is kept as a
touch sensor. With both hands on it pulls its output O low for about 2 ms every 100 ms; with hands off O stays high.
- Pins: O on D6 (P1.11, internal pull-up, both edges), E on D7 (P1.12, the board's power), devicetree node
  `xbike_grip`. DECISION: the board is powered and its interrupt enabled only while ACTIVE (`GripPower`), so the
  grips cost no current and no wake-up while idle; edges outside ACTIVE are ignored.
- `grip_touch` turns the edges into Touched and Released; the ride's end resets it. A Touched with no celebration
  shown in the last 10 minutes asks the UI model for one. DECISION: the 10-minute cooldown starts only when the
  animation is actually shown (`UiResult::celebration_started`, confirmed with `GripTouch::celebrated()`), so a hold
  while LEVEL? is up or the display is off does not use it up; the cooldown outlives the ride.
- The release deadline is asked for only while ACTIVE with the display on; otherwise the next edge works it out.
- Nothing about the grips leaves the device: no Bluetooth field, no journal record (a core test compares every
  outgoing command and the journal byte for byte with and without grip activity).

**Buttons (implemented, FW3.1, FW3.5).**
- Electrical: a 12 × 12 mm tactile switch between the pin and GND (two diagonal legs), nothing else; internal
  pull-up (about 13 kΩ [P]); pressed = LOW. While a button is held the pull-up draws about 0.25 mA. No capacitors:
  debouncing is in software.
- Pins: UP on D1 (P0.03), DOWN on D2 (P0.28); D3 (P0.29) reserved and left unconfigured (default, open question Q9).
- Adapter: the same pattern as the reed adapter (own devicetree node, both edges, timestamp in the ISR, events to the
  queue). Not Zephyr's input subsystem: debouncing and timing stay in the tested core.
- Debounce 20 ms and gestures in `button` (section 4); the timing of repeats and chords is in 3.4.1.
- Wake: the button pins join the reed in `sense-edge-mask` (bits 2, 3 and 28 = `0x1000000C`, one statement in the overlay's `gpio sense mask` block; each adapter asserts its own pin at build time). A PORT event
  wakes the CPU from System ON sleep; nothing is polled. A button does not wake the device from LOW_BATTERY (System
  OFF clears every GPIO wake source): only USB or RESET does (U24).

### 5.5 Firmware update and service gestures

| Action | How | Builds | Status |
|---|---|---|---|
| Open the UF2 bootloader drive | press RESET twice quickly (about 0.5 s window) | all, factory bootloader | [M] (twice from our firmware) |
| Open the UF2 bootloader drive | hold both buttons 10 s: the core emits `DisplayPower{Off}`, then `EnterBootloader`; `bootloader.cpp` writes `0x57` (`DFU_MAGIC_UF2_RESET`) to `POWER.GPREGRET` and resets; the INFO screen counts down the last 5 s. Buttons held at boot never start it (U16) | all, including release | core and the restart implemented (FW3.4); the button adapter is FW3.5; checked on hardware in FW3.8 |
| Open the UF2 bootloader drive from the Mac | `firmware/scripts/flash.sh` sends the "1200 baud touch" over USB CDC; `usb_bootloader_touch.cpp` writes the same `0x57` and resets | debug and bench only (they have USB); refused for release by `CMakeLists.txt` | implemented; a hardware run is not recorded in `docs/findings.md` |
| Information screen | hold both buttons 2 s: four lines `FW <version>`, `BAT <mV> MV`, `RST <reset reason code>`, `ADDR <last 4 hex digits of the Bluetooth address>` under the caption `INFO` (`screen_render.cpp` `draw_info`, golden `info.pbm`; battery percent, connection count and trust state are **not** shown); closes after 10 s or a press | all | implemented (FW3.2 to FW3.4) |

- **No pairing flows are needed.** The Watch pairs from its own Bluetooth settings without any action on the device,
  and the Bluetooth identity is fixed, so there is nothing to reset. (The pairing window and the reset gestures of
  the optional track are in appendix A.3.)
- **Slow-RESET counter.** The watchdog adapter counts RESET-pin resets that each ended a boot of 2–10 s
  (`consecutive_short_resets()`, `reset_logic.h`). It was built for the Matter reset gesture of the optional track (appendix A.3); it is
  detection only and nothing acts on it in the product. RESET-pin resets never count towards the crash loop.
- Every update method keeps `storage` (level, journal) because the layout never changes (S6).

### 5.6 Battery and power
- **P0.14 is always an output LOW**: devicetree gpio-hog, an early init function before any driver, and
  `tools/fw/check_p014.py` on the sources and on every generated devicetree in CI [P] (implemented).
- SAADC: AIN7, internal 0.6 V reference, gain 1/6, 40 µs acquisition, 12 bit, 16× oversampling. At boot the median of
  7 conversions with the radio off; later bursts of 5 conversions 3 ms apart (the median drops samples spoiled by a
  radio event); the core takes the median of the last 5 bursts (implemented).
- Thresholds with 50 mV hysteresis: < 3.50 V WARNING (Battery Service level, three red LED blinks once on entering it, also when the
  device boots below 3.50 V, and the LOW BATTERY message); < 3.40 V **flash writes forbidden** (erratum 242: a write during a sag can hang the CPU) [P];
  < 3.30 V LOW_BATTERY → System OFF. While charging the thresholds do not apply.
- **At start the battery is measured first, then the radio**: below 3.30 V the device goes to System OFF before
  Bluetooth starts (no "switch on → sag → reset" loop). Implemented in `main.cpp` and `app_core`.
- Battery sampling: every 5 min while ACTIVE, hourly while IDLE (so a month of idle drain still reaches the shutdown
  threshold). Implemented.
- Known current traps closed: QSPI flash in deep power-down (otherwise 10–26 µA) [P]; release has no USB stack (USB CDC
  ≈ 140 µA) [P]; LEDs off; no GPIOTE IN channels. The unused RNG peripheral has no driver (R6; entropy is CryptoCell 310). Clocks and
  regulators (R6 audit, `docs/perf-ledger.md` section 8): REG1 in DC/DC (board default), LFXO 32.768 kHz crystal at the
  conservative 50 ppm setting, HFXO only on request of MPSL (radio; USB in debug images). Charge state read on P0.17 (`pwm0` disabled because it claims that
  pin). P0.13 is not driven: the charge current today is about 50 mA. The plan proposes 100 mA as the default (open question Q14, owner decision pending, planned for FW5); R6 added
  `CONFIG_XBIKE_CHARGE_CURRENT_100MA` (default n = today's 50 mA; y drives P0.13 LOW from the EARLY init). The question exists because
  the charger's safety timer ends before a 1500 mAh cell is full at either current (`docs/findings.md`, E8).
- **Budget (plan section 9; all estimates [H], nothing measured yet):**

| State | Current | Per month (12 rides of 1 h) |
|---|---|---|
| Idle: Bluetooth off, display asleep | 10–30 µA, plus the display's sleep current (unknown, X8) | 7–22 mAh |
| Ride: Bluetooth with the Watch, 1 Hz notifications | 0.5–1.5 mA | 6–18 mAh |
| Display on, dimmed, during rides | 5–10 mA | 60–120 mAh |
| Display at full brightness (30 s after a press) | 10–15 mA | a few mAh |
| **Total, display on during rides** (default Q10) | | **about 80–160 mAh** |
| Total, display off 30 s after a press (Q10 option) | | about 20–45 mAh |

  With 1500 mAh × 80 % usable the default leaves several months per charge on paper. The display is the largest
  consumer while riding. **Measured status:** no current has been measured; the boot battery readings recorded so far
  are meaningless because no cell was connected (3758 / 4156 mV with the charger output floating) [M]. Idle current
  (X6), display current on, dimmed and asleep (X8) and the battery reading against a multimeter are FW5.2–FW5.3.

### 5.7 Reliability
- **Watchdog** 60 s (keeps running in sleep), fed by the app thread after every event and at least every 20 s while
  idle. Reset reason read at boot (`RESETREAS` through hwinfo) and journaled. Implemented; a stalled thread on
  hardware is FW5.4.
- **Crash loop → safe mode:** 5 abnormal resets (watchdog or fault) whose boots lasted less than 600 s in total →
  safe mode: reed + CSC only, no power. RESET button, power-on, clean reboot and System OFF wake clear the streak.
  Implemented. The display shows the ride screen with "SAFE" instead of power; level edits are ignored (3.4.1, FW3.4).
- **Fault fingerprint:** the fatal-error handler stores pc, lr and the Zephyr reason in 64 bytes of retained RAM at the
  top of SRAM and reboots without a flash write; the next boot journals it as CrashPc / CrashLr / CrashFaultHigh.
- **Settings** read errors → defaults and a `SettingsProblem` journal record, never a crash (S4).
- **Queues:** the event queue (32) drops and counts when full; the core's command queue (32 per event) drops and
  counts, and CSC is always the first command of a Tick.
- **Diagnostics without a cable:** a read-only Bluetooth service with Status (counters, reset reason), firmware
  version and the journal (`docs/diagnostics.md`). Planned: display and button counters appended in a new Status
  layout version.
- **The display never affects reliability:** its errors are counted, its thread is not watched, and the core does
  not know whether it works.

## 6. Flash layout (fixed forever)

| Partition | Start | Size | Note |
|---|---|---|---|
| (SoftDevice, unused) | `0x00000` | 156 kB | not touched: the bootloader expects the application at `0x27000` |
| `code_partition` | `0x27000` | 784 kB (`0xC4000`) | UF2 |
| `factory_data_partition` | `0xEB000` | 4 kB | reserved for Matter factory data (optional track, appendix A); unused by the product, kept so the layout never changes |
| `storage_partition` | `0xEC000` | 32 kB | NVS settings: our level, crash history and journal (Matter would share it on the optional track) |
| UF2 bootloader | `0xF4000` | 48 kB | **read only** |

Protection: `tools/fw/check_uf2.py` parses every built UF2 and fails if even one block is outside
`[0x27000, 0xEB000)`; `build.sh` and `flash.sh` always run it. `tools/fw/tests/test_partitions.py` compares the
generated devicetree with this table. Both run in CI.

## 7. Catalog of edge cases

Every row has a test or a named check. "Level" is where it is checked: **U** core unit test (host, in the container),
**S** Zephyr simulator (`native_sim`), **HW** hardware on the bench or the bike, **A** by hand with Apple devices,
**CI** a static check or build check in CI, **review** a design or schematic review, **—** documented limitation.
Note: the case family **U** (7.7) and the level code **U** share a letter; case IDs are always in the "#" column.

### 7.1 Reed switch and revolutions
| # | Case | Expected behavior | Level |
|---|---|---|---|
| R1 | Contact bounce (several edges within 0.1–2 ms) | 1 revolution | U, HW |
| R2 | The magnet stopped on the reed switch (line LOW for hours) | 0 revolutions, no interrupt storm, idle current | U, HW |
| R3 | Slow "jitter" near the magnet (edges 5–50 ms apart) | 1 revolution (dead zone + open requirement) | U |
| R4 | Very fast (250 rpm) / noise of 700 "rpm" | the first is counted, the second is rejected | U |
| R5 | Pedalling backwards | counted as forwards (documented limitation) | — |
| R6 | Overflow of `uint16` revolutions and 1/1024 s time | the receiver gets the correct cadence across the boundary | U |
| R7 | The first pulse after a long pause | no jump in cadence or power | U |
| R8 | A single pulse (the pedal was bumped) | no Bluetooth advertising; the display wakes dimmed and turns off after 60 s; 2 pulses within 10 s start a ride | U |
| R9 | The event queue overflowed | the event is lost, counted, the ISR does not block | S |
| R10 | Console asleep, or the console's AAA cells flat (no pull-up on the line); only with `CONFIG_XBIKE_REED_PULLUP=n` (console kept) | asleep: the pull-up stays on (3.055 V) [M]; flat cells: no edges, no cadence → `=y` (the device's pull-up, the product default) is the fallback | HW |
| R11 | Several pulses per revolution | `pulses_per_rev` from Kconfig; 1 on this bike [M] | U |
| R12 | Our battery is flat while the console holds 3 V on the pin | current limited by 1 kΩ and the console's pull-up; safe | review |
| R13 | A reed edge and a button edge in the same PORT interrupt | both events posted with the same timestamp; neither lost | S |
| R14 | The magnet rests on the reed with the device's pull-up (line LOW 5 s or more) | Parked: edge interrupt (SENSE) off, then pull-up off; sampled once per second (pull-up on for 100 µs); no event, 0 revolutions; about 0.4–0.5 µA instead of 230 µA (estimate, 5.1) | U, S, HW (FW5.3) |
| R15 | Leaving Parked: the magnet moves off the reed | seen at the first sample that reads open (≤ 1 s): synthetic opening at the sample's time, pull-up and interrupt back; the next closure counts once; cadence restarts (gap > 3 s), no spike; a closure right after arming SENSE is re-read and posted | U, S |
| R16 | Pull-up settle before a sample | 100 µs ≥ 23 τ of the estimated line (17 kΩ × 250 pF), 5.9 τ for 1 nF; never an output, only the pull changes | review, HW |
| R17 | A revolution while Parked: completed before the first sample, or a sample that lands inside a closure | not seen (documented limitation): at most the turns before the first sample in the open part of a revolution; at a cadence locked to the 1 s sample rate (60, 120 rpm) with an unlucky phase, a few. Probability per sample = the reed's closure duty (to be measured on the bike, FW4.2) | — |

### 7.2 Bluetooth and Watch
| # | Case | Expected behavior | Level |
|---|---|---|---|
| B1 | No subscribers (`-ENOTCONN`) / buffers full (`-ENOMEM`) | skip the sample (the counters are cumulative), count it | S |
| B2 | Two Watches; one subscribed only to CSC | each receives its own | S, HW |
| B3 | Disconnect in the middle of a ride | advertising again within ≤ 1 s, fast window restarted; the counters are **not** reset | U, HW |
| B4 | `bt_le_adv_start` returned an error | retry after 1 s, counted in diagnostics | S |
| B5 | The Watch stays connected outside a workout | after 10 min without pulses the device disconnects | U, HW, A |
| B6 | Reboot in the middle of a workout | counters restart from 0; the Watch survives without a jump | A |
| B7 | Address after a reboot, a reflash or a settings wipe | unchanged | U, HW [M for reboot and reflash] |
| B8 | The Watch started a workout **before** the first revolution | picks up the sensor once advertising starts | A (X3) |
| B9 | Both services in one device: whether it is visible, where cadence comes from | visible as "Xbike" with cadence [M]; source of cadence open | A (X3) |
| B10 | Power stops (CONFLICT, safe mode) | the Watch does not show frozen watts; cadence stays | A (X3) |
| B11 | A third-party phone connects (no encryption) | allowed; with 2 links advertising stops | S |
| B12 | Matter commissioning over Bluetooth during a Watch connection | optional track only (appendix A.4) | — |
| B13 | Connection parameters rejected | the device works with the central's parameters; the request (90–120 ms, latency 0, 6 s) obeys Apple's general and Watch rules, checked at compile time | U (host), HW |
| B14 | Old watchOS bugs: cadence twice too low, "sticky" watts | checked on the current watchOS | A |
| B15 | The level changes while a Watch is connected | the next CPS notification uses the new level; CSC counters untouched | U, A (X3) |
| B16 | Battery percent changes; USB plugged or unplugged; battery state changes | a percent change notifies Battery Level only; a change of external power, charging or battery state notifies Battery Level Status only (Apple ADG 33.1) | U, HW |

### 7.3 Matter, Thread, Home: moved to the optional track

The M cases (M1–M14) apply only to the optional Apple Home track and are listed in appendix A.4 with their IDs
unchanged. The product build never posts Home events and never executes Home commands.

### 7.4 Power
| # | Case | Expected behavior | Level |
|---|---|---|---|
| P1 | The level is not set | level 1 (ASSUMED): power is computed from it (owner, 2026-12-02; it was no power and "--") | U |
| P2 | Cadence 0 / < 20 rpm | 0 W | U |
| P3 | Cadence outside the measured range (> 130 rpm) | clamped to the model's range, journaled once (`PowerClampHigh`) | U |
| P4 | Level change in the middle of a revolution | the new level from the next notification | U |
| P5 | Coast-down with < 3 intervals; levels 12–16 (< 1 revolution) | "no estimate" or only "heavy" | U |
| P6 | Coast-down with feet on the pedals; slowing down without a stop | not a coast, or an over-estimate (logged in shadow mode) | U, X7 |
| P7 | The knob was turned during a coast-down; pedalling resumed | the segment is discarded | U |
| P8 | Implausibly high power for a long time | CONFLICT, CPS stops, CHECK LEVEL shown, cadence goes on | U |
| P9 | NaN / overflow, going beyond `sint16` | clamped, never NaN | U |
| P10 | A warm brake (10–14 % weaker) | not compensated; a known error | — |
| P11 | The level is changed with a button during a coast-down | the coast result is discarded (the knob probably moved): a step, a confirmation or a level written in Home restarts the coast detector | U |
| P12 | A strong rider at levels 15–16 legitimately above the cap for 30 s | CONFLICT and "CHECK LEVEL"; one press confirms the level and power resumes. The cap is 500 W since FW3.4 (350 W before) and is revisited with X7 data | U, X7 |
| P13 | Events while the coast fit runs (0.4 s after the stop is found) | a reed pulse: the fit completes on the captured coast; a decision that sets the level (step, confirmation in CONFLICT, Home): the fit is dropped (P11); a confirmation of the level already trusted: the fit finishes and counts; System OFF or the bootloader: dropped; no event waits more than one step (about 2.5 ms) for it (5.3, "the coast check in steps") | U |

### 7.5 Battery and power supply
| # | Case | Expected behavior | Level |
|---|---|---|---|
| E1 | P0.14 ever HIGH or an input | impossible: static check of sources and devicetree, gpio-hog, early init | CI, S, HW |
| E2 | Charging (4.2 V, USB) | 100 % / "charging", no thresholds | U, HW |
| E3 | Sag during transmission | median of bursts, measurement spread over radio events | U, S |
| E4 | The voltage "wanders" near a threshold | hysteresis, no flickering of states or of the LOW BATTERY message | U |
| E5 | Start with an almost empty battery | measured before the radio → System OFF, no reset loop | U, HW |
| E6 | Flash write at < 3.40 V | deferred until allowed | U |
| E7 | The cell's protection board cut it off | cold start after charging, the level from flash | HW |
| E8 | The charger's safety timer ends before 1500 mAh is full | known from the datasheet [P]; 100 mA (`CONFIG_XBIKE_CHARGE_CURRENT_100MA`, off today; the plan proposes it as the default, question Q14, owner decision pending) and replugging USB | HW |
| E9 | Sleep current after any firmware change | measured in the release checklist | HW |
| E10 | Battery reaches WARNING while the display is on, or the device boots already in WARNING | LOW BATTERY message once per state change and at each wake; the three red blinks once on entering WARNING, at boot too (in place of the green boot flash); riding continues | U |
| E11 | LOW_BATTERY while the display is lit | `DisplayPower{off}` before `EnterLowBattery`; the panel does not stay lit from the 3V3 rail in System OFF | U, S, HW |

### 7.6 System
| # | Case | Expected behavior | Level |
|---|---|---|---|
| S1 | The app thread hangs | watchdog reset ≤ 60 s, the reason in the journal | S, HW |
| S2 | A loop of crash resets | safe mode (cadence only) | U, HW |
| S3 | Memory fault / stack overflow | MPU stack guard, fingerprint in retained RAM, journal; stack sizes measured on the board | HW |
| S4 | Settings corrupt or the partition full | defaults, `SettingsProblem`, operation continues | S |
| S5 | Months without a reboot | 64-bit time; tests "fast-forward" a month | U |
| S6 | Update via UF2 (any method of 5.5) | the stored level and journal are kept (layout unchanged, settings schema version) | HW |
| S7 | A build that reaches into the bootloader | impossible: `check_uf2.py` in CI and before every flash | CI |
| S8 | Code exceeds 784 kB | CI fails on the size check (16 kB margin) | CI |
| S9 | Flash wear | level ≤ 1 write per 10 s and only on change; journal ≤ 50 records per day | U |
| S10 | The variants diverge | CI builds release and debug and runs the same core tests; bench is built locally from debug + one option | CI |
| S11 | The display thread hangs inside the driver | cadence, power and the watchdog unaffected; a frame-age counter in diagnostics shows it (planned) | S |
| S12 | Safe mode with a display (the display might be the crash cause) | cadence only; the display shows the ride screen with "SAFE" (FW3.4); whether to keep the display off in safe mode is open (K21) | U, S |

### 7.7 Buttons and UI (family U, implemented FW3.1–FW3.5)
| # | Case | Expected behavior | Level |
|---|---|---|---|
| U1 | Contact bounce, bursts of 0.1–5 ms on press and on release | exactly one press | U, S |
| U2 | A release glitch shorter than 20 ms during a hold | the hold continues; no extra press; repeat timing unchanged | U |
| U3 | Short press with the display on | level ±1, clamped to 1…16; power from the next notification | U |
| U4 | UP at level 16 / DOWN at level 1 | the level stays; no flash write; the screen refreshes (the press is visibly taken) | U |
| U5 | One button held | first repeat at 0.6 s, then every 250 ms; repeats stop at the limit and at release | U |
| U6 | Rapid presses (10 per second) | every debounced press counts; one flash write 10 s after the last | U |
| U7 | Press while the display is off | wakes at full brightness; the level does not change (default Q11) | U |
| U8 | A button held from the display-off state | the wake press is consumed whole: no repeats until it is released | U |
| U9 | Both buttons go down within the chord window | no single step; held 2 s → INFO; 10 s → bootloader | U |
| U10 | The second button goes down after the chord window | the first press's step stands; from then on the chord rules apply (no repeats) | U |
| U11 | Both held 2–10 s, then released | INFO stays; no level change; no bootloader | U |
| U12 | Both held 10 s | INFO counts down from 5 s; at 10 s `DisplayPower{off}`, then `EnterBootloader`; the UF2 drive appears | U, HW |
| U13 | An object rests on both buttons | after 10 s the device enters the bootloader and cadence stops until RESET or a power cycle; the enclosure keeps the caps flush with the lid | HW, review |
| U14 | One button stuck pressed (held > 60 s, proposed) | marked stuck: no more repeats, ignored until released, journaled (new record type, planned); the other button and cadence work; costs about 0.25 mA while held | U, S |
| U15 | A button already held at boot | no press until it is released and pressed again | U, S |
| U16 | Both buttons held at boot | no gesture (no loop into the bootloader after a reset) | U |
| U17 | First boot, no stored level | level 1, ASSUMED, power sent; the first "+" gives 2, "-" at 1 stays 1 (owner, 2026-12-02) | U |
| U18 | A press during the LEVEL? prompt | level ±1, prompt ends, ride screen | U |
| U19 | Timeouts at their exact tick: prompt 15 s, dim 30 s, off 60 s, pixel shift 60 s, repeat 0.6 s / 0.25 s, chord 2 s / 10 s | each happens at T, not at T − 1 or T + 1 | U |
| U20 | A button edge and a `Tick` with the same timestamp | the same result in either order | U |
| U21 | A level change "mid-notification" | impossible to tear: one event at a time; the next `Tick` uses the new level; CSC counters unaffected | U |
| U22 | Press after a coast has started | the coast result is discarded (P11) | U |
| U23 | Press while the LOW BATTERY message is shown | dismisses it; the level does not change | U |
| U24 | Press after the LOW_BATTERY shutdown (System OFF) | nothing; only USB or RESET wakes the chip | HW |
| U25 | Press while flash writes are forbidden (< 3.40 V) | the level changes and is used at once; the write waits (E6) | U |
| U26 | Level changed, then a reset within 10 s | the previously stored level comes back (the 10 s write delay) | U, S |
| U27 | Press while IDLE, nobody pedalling | the display wakes; Bluetooth stays off; off 60 s after the last press | U |
| U28 | Pixel-shift counter over a month | cycles and wraps; no overflow (64-bit time) | U |
| U29 | Any screen at any pixel offset | nothing drawn outside the 128 × 64 buffer (sanitizers) | U |
| U30 | A noisy button (1 kHz chatter) | the edges only restart the pin's settle timer; the level is read at the latest 30 ms after a burst's first edge and posted only if it changed (at most about 33 events per second), the core debounces; the app thread keeps running and reed pulses and notifications are not lost | U, S |
| U31 | The knob is turned without pressing a button | the device does not know; covered by the prompt, the cap and the coast check (P5–P8) | — |
| U32 | INFO screen left alone | back to the previous screen after 10 s (proposed) | U |
| U33 | CHECK LEVEL shown | any press sets the level again (±1) → ASSUMED → power resumes; a rider whose level was right presses + then − | U |
| U34 | D3 (reserved pin) floating | not configured; no events, no current | review, S |
| U35 | Bootloader gesture while riding | cadence stops (deliberate); the Watch sees a disconnect | HW |
| U36 | A hold across the 30 s dim timeout | each repeat counts as a press: brightness stays full | U |

### 7.8 Display (family D, implemented FW3.3, FW3.6)
| # | Case | Expected behavior | Level |
|---|---|---|---|
| D1 | Display absent at boot (not fitted, wrong address, broken wire, slow power-up) | the adapter sends nothing to the bus and counts it; the device works blind (cadence, power with the remembered level, buttons still change the level); the bring-up is retried every 5 s for ever, so a panel that answers later comes up without a reboot, with the newest frame | S, HW |
| D2 | I2C NACK on one write | the frame is dropped and counted; the next frame is written normally; the app thread never waits | S |
| D3 | NACK on every call (display removed while running) | after 3 failures in a row: recovery, then one attempt per 60 s (proposed); no effect on cadence or the radio | S |
| D4 | SDA or SCL stuck low | each transfer ends at its timeout [H: TWIM timeout in NCS v3.4.2]; bus recovery tried, then back-off; reed timestamps and notifications on time | S, HW |
| D5 | A slow write (long frame time) | newer frames overwrite the waiting one; nothing queues; the worst-case frame time is measured and recorded (3.3) | S, HW |
| D6 | A display write while a reed edge arrives | the ISR preempts; the timestamp is exact | S, HW |
| D7 | A display write when the 1 Hz `Tick` is due | the app thread preempts the display thread; notifications stay at 1 Hz | S, HW |
| D8 | Frames produced faster than written (rapid presses) | only the newest frame is written (one-slot mailbox) | S |
| D9 | Brown-out on the 3V3 rail when the panel is unblanked (charge-pump inrush) | no reset of the chip (reset reason stays clean); checked in X8 | HW (X8) |
| D10 | The display flickers or does not start from 3V3 (regulator headroom) | X8; fallback: bypass the module's regulator or lower the contrast (K12) | HW (X8) |
| D11 | Garbage on the screen after a glitch (ESD, the panel lost its init) | full frames only, re-initialised at every wake and after errors: the glitch lasts at most until then | S, HW |
| D12 | The contrast command fails | the brightness stays as it was; counted; retried with the next state change, never in a loop | S |
| D13 | The blank (sleep) command fails | retried at the next state change and every 60 s while the display should be off (proposed); counted (battery cost) | S |
| D14 | System OFF with the panel lit | `DisplayPower{off}` is sent before `EnterLowBattery` and `EnterBootloader`; the dispatcher (`AppThread::execute`) waits up to 300 ms for the display thread (`Display::wait_idle`) and then shuts down whatever the result; also at boot while the panel is still being brought up; during a back-off pause the Off gets one attempt (no waiting out the pause); an absent display costs no wait (only a bring-up attempt in progress is waited for) | U, S |
| D15 | Burn-in from static content | dim, pixel shift, off when idle, short prompts; inspected after months of use | U, HW |
| D16 | Sleep current of the display higher than expected | measured in X8 / FW5.3; fallback: switch the display's VCC with a transistor (K13) | HW |
| D17 | The display thread hangs in the driver | cadence, power and the watchdog unaffected; a frame-age counter shows it (planned) | S |
| D18 | A frame copied while the display thread is reading | double buffer and a semaphore: no torn frame | S |
| D19 | A loose display wire resets the panel while running | blank or garbage until the next re-initialisation (D11); no effect elsewhere | HW |
| D20 | The module is an SH1106 (132 columns) sold as SSD1306 | the picture is shifted by 2 columns: seen at first light (FW3.8); the devicetree compatible is changed | HW |
| D21 | A flash page erase while a frame is being written | partial erase in 3 ms slices; the frame is delayed, not broken | review |
| D22 | The display wakes and the first `DisplayFrame` arrives before the init sequence finished | the adapter writes the frame after init; a frame never goes to an uninitialised panel | S |

## 8. Test strategy (TDD)

### 8.1 Pyramid
| Level | What | Where | Time | When |
|---|---|---|---|---|
| L0 Static | `-Wall -Wextra -Werror -Wconversion`, no Zephyr includes in the core, P0.14 check on sources and devicetree, release images cannot contain the fake reed or the USB touch | container + CI | s | every commit |
| L1 Core unit tests | doctest, ASan + UBSan, llvm-cov coverage gate (≥ 95 % lines, ≥ 90 % branches); **golden-image tests of `screen_render`** (51 images in `core/test/data/screens/`), a stricter-warnings build, `lint.sh` (clang-tidy and cppcheck), `fuzz.sh` and the mutation sample (CONTRIBUTING.md) | container on the Mac (`firmware/scripts/test.sh`) + CI | s | before every change (red → green → refactor) |
| L1b Adapter logic on the host | the Zephyr-free parts of adapters: `ble_address`, `ble_logic`, `diagnostics`, USB touch logic, watchdog reset logic (`app/tests/host`) | container + CI | s | every PR |
| L2 Zephyr integration | `native_sim/native/64`: spine, reed (`gpio_emul`), power and LEDs (`adc_emul`, fake SoC half), store (flash simulator), watchdog, bench fake reed; **buttons (`gpio_emul`)** and **display (a fake display device)** (`app/tests/buttons`, `app/tests/display`) | container (`firmware/scripts/test_zephyr.sh`) + CI | min | every PR |
| L3 Build | `ble_only` release and debug; size report; `check_uf2.py`; layout test; P0.14 on the generated devicetree | CI | 10–20 min | every PR |
| L4 Bench (HIL) | a second XIAO generates reed pulses by script → D0; the Mac checks the notifications (`tools/hil/`) | Mac + 2 boards | min | before flashing a bike build |
| L5 Human and Apple acceptance | checklists: display, buttons, Watch, workout in Health | by hand | — | every stage |
| L6 Endurance | long rides, idle days, reconnections, reboots, injected faults (8.4) | bench, bike | hours | before a release |

Adapters are covered by L1b, L2 and L4; only the core has a coverage gate.

**Golden images (`screen_render`, FW3.3).** Reference images of every screen and the extremes (level 1 and 16,
cadence 0 and 199, power 0 and 999, battery 0 / 50 / 100 %, connected or not, every message, every pixel offset)
are stored under `firmware/core/test/data/screens/` and compared byte for byte. A script writes them as PBM/PNG for
a person to look at; a changed image is regenerated only on purpose and reviewed by the owner (the look is a product
decision). The same tests check that nothing is written outside the buffer (sanitizers) and count the operations per
frame.

**Simulator tests with a fake display and `gpio_emul` buttons (FW3.5, FW3.6).** The fake display is a Zephyr display
device defined in the test devicetree that records every write, contrast and blanking call and can be told to
fail, to hang for a set time, or to answer slowly. Tests drive buttons through `gpio_emul` (bounce, holds, both
buttons, an hour-long hold, chatter) together with reed pulses and check: frames arrive byte-exact; blank, unblank
and contrast follow the core's commands; with every display call failing or slow, reed events keep exact timestamps
and notifications stay at 1 Hz; no button pattern loses reed events.

**What a person must check on hardware.** First light from the 3V3 rail without flicker; full and dim contrast both
readable; blanking after 60 s and waking by a button; 50 presses per button = 50 steps; hold-to-repeat feel; both
buttons → INFO and → bootloader drive; no display errors in the debug log while pressing fast during a simulated
ride (FW3.8). Current with the display on, dimmed and asleep, and the idle current (X8, X6). The Watch showing power
and following level changes (X3). The real reed against the console within ±2 rpm (FW4.3). Readability and reach
from the saddle, placement on the bike (Q13), a week of real use (FW4). Burn-in after months.

### 8.2 TDD rules for this project
1. First a failing test; then minimal code; then refactoring. A commit at every green step.
2. **Reference vectors from an independent source:** CSC/CPS bytes from the Bluetooth specifications; power from the
   Python analysis (`tools/fw/power_model.py`, `spindown_analyse.py`), not from the same C++.
3. **Replay of real recordings:** 95 gyroscope coast-downs turned into reed pulse trains (`tools/fw/gen_golden.py`)
   run through `coast`. Recordings from real rides (X7) are added to the set.
4. **`app_core` scenario tests:** a script of "time → event" and the expected commands. Mandatory scenarios
   (FW3.4):
   - a full workout with the level changed by the buttons mid-ride (power follows from the next notification);
   - start of a ride with a stored level (power from the first second, the LEVEL? prompt shown);
   - first boot with no level (no power until a press);
   - a 12-minute pause;
   - the battery draining during a ride;
   - a crash loop → safe mode (cadence only, the display shows a notice).

   In every scenario "cadence is never blocked" is checked, including with display commands failing, button events
   flooding the queue and a button stuck pressed for an hour. Implemented in FW3.4 in
   `firmware/core/test/test_app_buttons.cpp`; the checker (`scenario.h`) also requires CSC to be the first command
   of every 1 Hz Tick, no CSC from any other event, no frame while the display is told Off and at most one frame
   per event. "Display commands failing" is covered by a command queue too small for them: the display's errors
   never reach the core (3.2), so a failing panel looks to the core exactly like a working one. The FW1 scenarios
   (a)–(h) in `firmware/core/test/test_app_core.cpp` stay as regression tests; those driven by Home events belong to
   the optional track and keep testing the code that stays in the core.
5. **Fuzzing** (libFuzzer: `firmware/core/fuzz/`, targets app_core, coast, journal, reed, ui), 60 s per target in CI and
   `firmware/scripts/fuzz.sh` locally; found inputs are replayed by `test_fuzz_regressions.cpp` (`docs/fuzzing.md`).
6. A bug found on hardware first becomes a test at level L1 or L2, then it is fixed.

### 8.3 Bench (HIL)
```
 Second XIAO ("generator")           Bridge XIAO (DUT)              Mac
 GPIO ──[1 kΩ]───────────────────────► D0                          │
 GND ────────────────────────────────► GND                         │
 USB ◄──────── pulse scenario ──────────────────────────────────── │ tools/hil/run.py
                                       BLE ◄──── subscription, check of cadence/power/battery
                                       display + buttons: watched and pressed by a person (FW3.8)
```
The generator (`firmware/pulsegen`) replays the same scenarios as the core tests (one file format). Criteria:
cadence ±1 rpm, no extra or lost revolution per 10 000, power within ±1 W of the reference for the level set.
Status: built and unit-tested; not yet run on two boards.

### 8.4 Endurance criteria (proposal)
| Test | Criterion |
|---|---|
| 60 min of riding, display on and dimmed | 0 disconnects caused by us; notification loss < 1 %; 0 display errors |
| 24 h idle | 0 resets; average current within the budget (5.6) |
| 50 cycles "workout → 12 min pause → workout" | the Watch picks up the sensor every time without user action |
| 20 reboots and 5 firmware updates | the level is kept each time |
| 1 h with one button held | no extra steps, cadence normal, the stuck button journaled once |
| Injected faults (hang, memory fault) | recovery ≤ 60 s, a journal entry, safe mode after the 5th in 10 min |

## 9. Experiments that settle the open questions

| # | Question | How | Needs | Status | What it decides |
|---|---|---|---|---|---|
| X1 | How Apple Home shows a level (Light, Fan, Thermostat); Siri | a virtual Matter device on the Mac (`tools/x1-home/`) | Mac, owner | **done 2026-11-29**: Thermostat; result parked with the optional track (appendix A.5) | the Home device type, if the track is taken up |
| X2, X4, X5 | Matter size and pairing on the XIAO; Thread with a Watch connection; Home recovery after a reboot | — | — | moved to the optional track (appendix A.5) | — |
| X3 | Watch behaviour: both services, source of cadence, power shown, power following the buttons, power stopping, start before the first revolution, connection outside a workout, Appearance | bench build with the buttons (FW3.9) | board, Watch | **mostly done** (2026-11-30): the Watch lists "Xbike" and shows cadence [M]; it shows power once a power view is switched on in the Indoor Cycle workout views, and the power follows the level set with the buttons [M]; 0 W in a pause is shown as 0 [M]; the Watch ends the link when the workout ends (reason 0x13) [M]. Open: what it shows while cadence continues and no CPS is sent (`Suppress`), not yet provoked | the "power unknown" policy (5.2) |
| X6 | Idle current of the whole device (Bluetooth off, display asleep) and real battery life | series resistor + multimeter for static states, a voltage log over two weeks (no µA meter: Q4) | battery soldered | not started (FW5.3, FW5.5) | the battery budget, System ON vs OFF (3.4) |
| X7 | How reliable the coast-down check is on real rides, feet on the pedals included | shadow mode: every estimate journaled next to the level in use; a Mac script tabulates them | a month of rides | not started (FW4.6) | thresholds, leaving shadow mode, auto-correction for levels 1–8 (5.3) |
| X8 | The display on the board's 3V3 rail: clean start without flicker, contrast levels, current on (full, dim) and asleep | bench: first light (FW3.8); current with the series-resistor method (FW5.3) | display soldered | not started | contrast values (5.4), the budget (5.6), whether the display needs a power switch (K13) |

## 10. Risks

Aligned with plan section 8 (its IDs R1–R12 are given in the last column; this document keeps the prefix K because R
is the reed-switch case family).

| # | Risk | Impact | Mitigation | Plan |
|---|---|---|---|---|
| K3 | Erasing the bootloader with a wrong layout | high: a brick without a programmer | `check_uf2.py`, the layout test, a spare board | — |
| K4 | When power stops, the Watch shows frozen watts or loses cadence | medium | X3; three CPS policies in code (5.2) | — |
| K5 | The coast-down estimate is unreliable (1 pulse per revolution, feet on the pedals) | medium | shadow mode, the plausibility cap, the display and the prompt | R12 |
| K6 | Sleep current higher than expected (QSPI, USB, GPIOTE, display) | medium: battery life | the known traps closed in 5.6; X6, X8 | R3 |
| K8 | NCS 3.4.x is the last line for nRF52 Thread: no new fixes for Matter | low (only the optional track) | LTS; the version is pinned | — |
| K9 | No µA meter | low | a series resistor for static states and a two-week voltage log; a meter only if needed (Q4) | R10 |
| K10 | One developer; new code (UI, display) on top of a working core | medium | the core first with tests; the product already works without a display; vertical slices FW3.1–FW3.9 | — |
| K11 | Battery polarity swapped | high: the board burns out | measured with the multimeter before soldering; soldered last; a spare board | R1 |
| K12 | The display does not start or flickers from the 3V3 rail (its regulator needs headroom) | medium | first bench step of FW3 (X8); fallback: bypass the module's regulator or lower the contrast | R2 |
| K13 | Display sleep current higher than expected | medium: battery life | measured in X8 / FW5.3; fallback: switch its power with a transistor | R3 |
| K14 | Display or buttons awkward to use while pedalling | medium: the level is not set | large digits, one press per level, the box by the knob; a week of real use (FW4) | R4 |
| K15 | Button bounce or a wet finger gives double steps | low | debounce in the tested core; the display shows the result at once | R5 |
| K16 | A faulty display blocks the I2C bus | medium | errors counted and ignored; the display on its own thread; cadence never waits for it (tested, D-cases) | R6 |
| K17 | OLED burn-in | low | dimming, pixel shift, off when idle | R7 |
| K18 | Reed bounce or noise on the long wire to the box | medium: wrong cadence | debounce tested; comparison with the console (FW4.3) | R8 |
| K19 | The Watch does not reconnect after the device slept | medium | a pause longer than 10 min mid-workout is a FW4.4 test | R9 |
| K20 | The charger's safety timer ends before the cell is full | low | documented; replug USB or 100 mA (option exists, off today; Q14 pending) | R11 |
| K21 | The display is the cause of a crash loop, and safe mode keeps it running | low | safe mode shows a notice (FW3.4); if a display fault is ever seen to cause resets, safe mode leaves the display off (not decided in FW3.4: no display fault has been seen; revisit with FW3.6 / FW3.8) | — |
| K22 | The coast analysis (128 ms of CPU on the app thread, after any stop of 4 s or more) or a flash write / NVS garbage collection (up to about 1 s) during a ride delays a cadence notification and the Bluetooth host thread | low to medium: one late notification (data cumulative and correct, nothing lost); not yet observed with a Watch | measured on the board without a Watch (perf ledger 2.5.1); if it shows: a cheaper fit (fewer steps or iterations) or the analysis off the app thread | — |

Risks of the old main line that now belong to the optional track: K1 (Matter and Bluetooth do not fit or coexist),
K2 (the Home look, settled by X1), K7 (Apple hubs slow to recover) — appendix A.6.

## 11. Repository structure (firmware)

```
firmware/
├── west.yml                       # NCS v3.4.2, pinned by SHA
├── container/                     # Containerfile of the build image (nothing installed on macOS)
├── core/                          # the pure core (C++17) + CMake for host and Zephyr
│   ├── include/xbike/*.h          # ticks debounce crank cadence csc_codec cps_codec power_model coast
│   │                              # level_trust battery activity adv_policy journal home_level_map
│   │                              # app_events app_core button ui_model screen_render display_link ...
│   ├── src/*.cpp
│   ├── data/levels.csv → gen/power_table.h        (generated by tools/fw/gen_power_table.py, checked in CI)
│   └── test/                      # doctest; scenarios; golden power vectors and 95 coast-downs in data/;
│                                  # data/screens/ (golden images, 51)
├── app/                           # the Zephyr application
│   ├── src/main.cpp, app_thread.*, event_queue.*
│   ├── src/adapters/<name>.h      # contracts: ble_cycling bootloader buttons display home led power reed
│   │                              # store watchdog
│   ├── src/adapters/*.cpp         # ble_cycling_zephyr, power_nrf, power_hw_nrf, led_gpio, reed_gpio,
│   │                              # reed_fake (bench), store_settings, watchdog_nrf, bootloader,
│   │                              # usb_bootloader_touch, buttons_gpio, display_ssd1306, *_null stubs
│   ├── src/adapters/{ble,store,usb,watchdog}/     # Zephyr-free halves, tested on the host
│   ├── boards/xiao_ble.overlay    # layout, the `gpio0` sense-edge-mask (reed, UP, DOWN), P0.14 hog, SAADC, pwm0 off, retained RAM
│   │                              # also the i2c1 + SSD1306 node, button nodes, sense bits 3 and 28
│   ├── dts/bindings/xbike,reed.yaml               # (xbike,buttons.yaml and the display binding are in the same folder)
│   ├── prj.conf, ble_only.conf, release.conf, debug.conf, bench.conf, Kconfig.xbike
│   └── tests/                     # host/ (L1b); bench, buttons, display, power, reed, spine, store, watchdog (L2)
├── pulsegen/                      # pulse generator firmware for the bench
└── scripts/                       # build.sh, flash.sh, test.sh, test_zephyr.sh, test_app_host.sh, dev.sh, …
tools/fw/      check_uf2.py, check_p014.py, gen_power_table.py, gen_golden.py, power_model.py, usb_touch.py
               gen_screen_glyphs.py (the display's faces), pbm_to_png.py (golden screens -> docs/screens.png)
tools/hil/     run.py, scenario.py, compare.py, xbike_check.swift (bench tools for the Mac)
tools/mac/     measurement scripts and data behind docs/findings.md
tools/x1-home/ virtual Matter device of experiment X1 (optional track)
.github/workflows/firmware.yml (core, tools, build, simulator), release.yml
```

---

## Appendix A. Optional track: Apple Home (Matter over Thread)

**Not scheduled.** Kept because the groundwork exists and it could be added later without changing the hardware.
Plan section 11 is the authority for whether it is taken up; the first step would be a feasibility experiment
(Nordic's Matter sample with our flash layout on this board, size recorded, pairing in Home, one hour of Bluetooth and
Thread together). Nothing below runs in the product build.

### A.1 What exists in the code today
- `CONFIG_XBIKE_MATTER` (n in `ble_only.conf`); with y, `CMakeLists.txt` links only `home_null.cpp`. There is no
  Matter stack and no `full.conf`.
- The `home` adapter contract (`firmware/app/src/adapters/home.h`): posts `HomeSetpointWritten`, `HomeModeWritten`,
  `ThreadState`, `MatterState` from the CHIP thread; executes `StartMatter`, `ReportHomeSetpoint`, `ReportHomeMode`,
  `ReportHomeLocalTemperature`, each only scheduled onto the CHIP thread (`SystemLayer().ScheduleLambda`).
- In the core: those events and commands (`app_events.h`), `home_level_map`, the `home_available()` gate in
  `app_core_home.cpp` (since FW3.4 it no longer gates CPS, see 3.2; a button level is reported to Home when the
  track runs), journal types 10 `ThreadState` and 11 `MatterState`, and scenario tests (c), (e), (f) and the
  M-tests in `test_app_core.cpp`.
- The `factory_data` partition (section 6) and `tools/x1-home/`.

### A.2 Design decisions (as made before the replan)
- **Device type: Thermostat "Bike"** (heating only), decided by X1. Level = `OccupiedHeatingSetpoint / 100`; limits
  `Abs/MinHeatSetpointLimit = 100`, `Abs/MaxHeatSetpointLimit = 1600`; `LocalTemperature` repeats the level. Home shows
  a number without a percent sign; Siri accepts "set Bike to 12". Light and Fan were rejected (percent sliders; Home
  never uses the Fan's 16 speeds).
- Home moves the dial in steps of 0.5: half steps round up to an integer level and are written back.
  `SystemMode = Off` does not change the level and `Heat` is reported back at once.
- **Start order:** the reed switch and the Bluetooth services start first (the battery level for the Battery Service
  is published before `StartMatter`); after `StartMatter` a stored level is reported to Home (M4). A Matter init
  failure → journal + behave as `ble_only` (M12).
- The level must be accepted from Home before the first revolution, and Apple hubs take 10–18 minutes to restore a
  device after a reboot [P], so this track needs the device to stay System ON as a Thread Sleepy End Device between
  rides (ICD SIT: slow poll 5 s, fast poll 200 ms, active mode 300 ms, idle 120 s, Nordic's example [P]; LIT not used:
  Apple support unconfirmed [P]). Nordic measured 3.2 µA sleep and 21 µC per poll [P].
- Our own write-back is marked `LevelSource::Device` so that it never loops (M11).
- Bluetooth: Matter's commissioning advertising and ours share the radio through `BLEAdvertisingArbiter`
  (commissioning first); the third Bluetooth connection is for commissioning, but `adv_policy` stops advertising at 2
  links today, so that path is never offered (revisit if the track is taken up). Connection intervals around 100 ms
  are Nordic's advice for coexistence with Thread [P].
- Nordic test certificates (VID `0xFFF1`): Home shows "Uncertified Accessory".
- With buttons on the device, the rule when Home and the buttons disagree would be: the most recent change wins and
  the display always shows the result (plan section 11 proposal).

### A.3 Pairing and reset without buttons (the old 5.5)
| Action | How |
|---|---|
| Pair with Home | after start an unpaired device advertises for pairing for 15 min; the QR code is generated at build time |
| Reopen the pairing window | one press of RESET |
| Reset Matter | "Remove Accessory" in Home (the device erases its fabric data and reboots); or **5 slow RESETs**, each 2–10 s after the previous boot (the detection primitive is implemented: `consecutive_short_resets()`, 5.5); or a USB console command in debug |
| What the reset does not touch | the Bluetooth address, the power table, the journal; the level becomes the default 1 (`ASSUMED`) |

With the buttons now on the device these gestures would move to a button gesture; not designed.

### A.4 Corner cases M (IDs unchanged)
| # | Case | Expected behavior | Level |
|---|---|---|---|
| M1 | Setpoint written below 100, 100–1600, above 1600 | clamped to level 1…16, written back when it differs | U, A |
| M2 | Thermostat turned "Off" / Siri "turn off Bike" | the level stays; `Heat` reported back | U, A |
| M3 | Half steps from the dial (950, 1350) | rounded up to an integer level, written back | U, A |
| M4 | Reboot | the stored level is restored and reported to Home | U, S |
| M5 | Frequent level changes (turning the dial or the Digital Crown) | one flash write 10 s after the last (same rule as U6) | U |
| M6 | An unpaired device | 15 min of pairing advertising; cadence always works | HW |
| M7 | Removal from Home / 5 slow RESETs | Matter erased, ready for pairing, same Bluetooth address, level 1 ASSUMED | U, HW, A |
| M8 | The hub rebooted / Thread vanished | reattach with pauses; cadence and power with the last level go on | U, HW |
| M9 | After our reboot Home shows "No Response" for up to 18 min | the level comes from memory; no reboots without need | A (X5) |
| M10 | Level change during a ride (radio busy with Bluetooth) | arrives within ≤ 10 s | HW (X4) |
| M11 | Our own level write (write-back, later auto-correction) | Home shows the new level; no loop | U, A |
| M12 | Matter initialisation failed (corrupt factory data, low memory) | runs as `ble_only`, journaled | U, S |
| M13 | A second administrator (chip-tool for tests) | does not break Home | HW |
| M14 | A flash write blocks the radio | writes only in IDLE or rarely; partial erase | review, HW |

### A.5 Experiments
| # | Question | Status |
|---|---|---|
| X1 | How Home, Siri and the Watch show a Light, a Fan with 16 speeds, a Thermostat | done 2026-11-29: Thermostat chosen; Siri "set Bike to 12" → exactly 1200; the Watch, the Heat/Off switch and °F units not checked (`docs/findings.md`) |
| X2 | Whether Matter fits on the XIAO with our layout and pairs | not started |
| X4 | Thread and a Bluetooth connection to the Watch for an hour | not started |
| X5 | Home's recovery time after a reboot (10 reboots, stopwatch) | not started |

### A.6 Constraints and risks of the track
- A Matter light, release build with LTO: about 627 kB of flash and 169 kB of RAM on the DK [P]; debug builds
  693–777 kB do not fit the 784 kB code partition → a reduced debug configuration would be needed. No OTA.
- Bluetooth has priority over 802.15.4: Thread suffers during a Bluetooth connection [P].
- The XIAO nRF52840 is not one of Nordic's Matter boards; no Matter project on it was found.
- K1: Matter and Bluetooth do not fit or do not coexist (high) → X2 and X4 first; fallback: a second XIAO as an
  always-on Matter relay of the level.
- K2: Home does not give a convenient "12 = level 12" → settled by X1 (Thermostat).
- K7: Apple hubs recover slowly or are unstable with several border routers → no reboots, persistent subscriptions,
  cadence never depends on Home.
- Endurance criteria if taken up: 60 min of riding with Thread attached (Thread never detached > 60 s; a Home level
  change arrives within 10 s in 95 %); 24 h idle with Home responding; 20 reboots with the time to "responds in Home"
  recorded.
