# Performance ledger

The project's performance rule: **measure before optimizing.** Every change made for speed, current
or size is recorded here with its baseline, its result and whether it was kept. A change that cannot
show a better number against this baseline is reverted, however good the idea sounded.

Baseline recorded on 2026-11-30 (package FW3R R2) at `develop` 9711318 plus the R2 tooling, which
changes no product behaviour (the release image is byte-for-byte the same, see section 2.1).

## 1. What we measure and why

| What the rider feels | What we measure | Why it stands for it |
|---|---|---|
| Battery life | Core timer ticks per minute and a modelled count of all CPU wake-ups per minute per state, events handled and commands emitted per second, bytes and bus-active seconds per hour on I2C, frames per minute | The nRF52840 sleeps between events. Every wake-up, every frame and every I2C byte is time the CPU, the TWIM and the panel spend out of sleep. Average current itself needs a meter (not done here); these are its proxies. The core's work is measurable on the host to the event; the other wake-ups (watchdog feed, interrupts, Bluetooth) are modelled from the code and the configuration and say so. |
| Responsiveness | Button press edge to `DisplayFrame` handed to the adapter, plus the panel write time | What the rider sees after pressing "+" or "-". The design floor is 20 ms debounce + up to 150 ms chord window (core `button.h`). |
| Correctness under load | Reed ISR timestamp to `AppCore::handle` latency, queue high-water mark, lost events, `handle()` time per event type | Cadence must never break. The reed timestamp is taken in the ISR, so latency does not distort cadence, but a full queue would drop a pulse. CSC notifications go out on the 1 Hz tick; their jitter is the tick handling time. |
| Resource budgets | Flash and RAM by area and module, largest symbols, stack high-water marks | 784 kB of application flash and 256 kB RAM; the UF2 bootloader must never be touched. Room for the optional Matter track has to stay. |

Where the numbers come from:

| Source | Command | Needs |
|---|---|---|
| Host harness (render cost, display traffic, wake-ups) | `firmware/scripts/perf_host.sh [--json /repo/firmware/out/x.json]` | nothing (container, `--no-ncs`) |
| Size by area and module | `firmware/scripts/dev.sh --no-ncs python3 firmware/scripts/size_by_module.py firmware/out/<dir>/zephyr.elf` (the map next to it) | a build (`build.sh`; copy `zephyr.elf` + `zephyr.map` out of the SDK volume) |
| Flash/RAM totals | printed by every `firmware/scripts/build.sh ble_only <variant>` (`size_report.py`) | the SDK volume |
| On the board | `perf:` block on the debug console of the debug and bench images (`CONFIG_XBIKE_PERF_STATS`), parsed by `tools/fw/parse_perf.py` | the board (section 6) |

The host harness lives in `firmware/app/tests/host/perf/` (`replay.h`: the real `AppCore` driven by a
script with the app thread's timer and reply behaviour emulated; `sessions.h`: the sessions below;
`frame_diff.h`: page/column diffs and the bus cost model). It is reusable: R4 can replay the same
sessions through its own frame sink. It is tested by `firmware/app/tests/host/test_perf_replay.cpp`
and never linked into the product.

Noise: the session metrics and the operation counts are **deterministic** (same build, same
numbers; checked over 5 runs: identical session JSON and tables). Only host wall times vary; they are given as the
median of 7 repeats of 4000 calls, with the spread over 5 runs of the script. Host wall time is a
proxy (an arm64 host core is far faster than a 64 MHz Cortex-M4); the pixel-write and fill counts
are the architecture-independent cost.

## 2. Baseline

### 2.1 Sizes (`build.sh ble_only <variant>`, NCS v3.4.2, Zephyr SDK 1.0.1)

Builds are reproducible: two release builds of different trees with no product change gave the same
binary (`objcopy -O binary`, sha256 `1f63a17a...0406`), so the run-to-run spread is 0.

| Image | Flash | RAM | Command |
|---|---|---|---|
| release (before R2) | 176 944 B (172.8 kB, 22.0 % of 784 kB) | 52 243 B (51.0 kB, 19.9 %) | `build.sh ble_only release` |
| release (with R2) | 176 944 B, binary identical | 52 243 B | same |
| debug (before / with R2) | 273 936 B / 279 260 B | 66 581 B / 71 119 B | `build.sh ble_only debug` |
| bench (before / with R2) | 274 656 B / 279 976 B | 76 976 B / 81 514 B | `build.sh ble_only bench` |

R2 adds 5 324 B flash and 4 538 B RAM to the debug and bench images only (`perf_stats.cpp`; of the
RAM, 1 kB is the timing render's private framebuffer and 1.5 kB the print thread's stack).

Release by area (`size_by_module.py`, from the map). Flash matches `size_report.py` within 4 B
(the 4-byte `tbss` section, which takes no flash, is counted by the map). RAM: the map gives
52 223 B, 20 B less than `size_report.py`'s 52 243 B, because `size_report.py` counts every
write-flagged section as RAM, including three that live in flash (`init_array` 12 B, `tbss` 4 B,
`.last_section` 4 B); 52 223 B is the RAM actually used.

| Area | Flash B | % | RAM B | % |
|---|---|---|---|---|
| SoftDevice Controller / MPSL | 55 039 | 31.1 | 9 171 | 17.6 |
| Bluetooth host (incl. net_buf, BAS, GAP) | 25 943 | 14.7 | 9 293 | 17.8 |
| our core (`firmware/core`) | 18 403 | 10.4 | 0 | 0 |
| our app (spine + adapters) | 18 340 | 10.4 | 20 403 | 39.1 |
| arch / SoC / nrfx / clock, timer, pinctrl | 16 433 | 9.3 | 451 | 0.9 |
| crypto (CC310 platform: entropy, CRC) | 8 975 | 5.1 | 1 141 | 2.2 |
| kernel | 8 872 | 5.0 | 7 951 | 15.2 |
| settings / NVS / flash | 8 576 | 4.8 | 842 | 1.6 |
| libc / libstdc++ / libgcc | 8 207 | 4.6 | 32 | 0.1 |
| other drivers (GPIO, ADC, WDT, hwinfo) | 3 585 | 2.0 | 296 | 0.6 |
| zephyr misc | 2 903 | 1.6 | 1 424 | 2.7 |
| display driver (SSD1306) | 1 527 | 0.9 | 6 | 0 |
| I2C (TWIM, incl. the 1025 B concat buffer) | 1 017 | 0.6 | 1 175 | 2.2 |
| USB, logging | 0 | | 0 | |

Our core per module (release, flash): app_core 4 282, ui_model 2 608, screen_render 2 568, coast
1 830, button 1 408, app_core_ui 1 102, journal 700, screen_font 627, app_core_home 610 (unused in
ble_only), level_trust 572, battery 482, the rest under 420 each. Our app (flash / RAM): ble
3 942 / 896, store 2 979 / 2 292, spine 2 920 / 11 080, display 2 209 / 5 608, power 1 954 / 88,
reed 1 540 / 117, buttons 1 096 / 98, watchdog 1 016 / 144, led 596 / 80.

The debug image adds USB 23.5 kB flash / 8.1 kB RAM and logging 10.8 kB / 3.7 kB; its per-area
flash for our app and the Bluetooth host includes log strings counted before the linker merged
duplicates (shown as a negative "merged duplicate strings" row, -41 kB), so compare debug areas only
with other debug builds.

Largest release symbols (flash): `vfprintf` and its alias `__d_vfprintf` 2 396, three obfuscated
SDC functions 1 336-1 744, `hci_internal_cmd_put` 1 292, `__dtoa_engine` 1 140, `bt_le_adv_start`
896, `cc3xx_lowlevel_get_entropy` 892, `bt_init` 868, `xbike::draw_screen` 820, `nvs_mount` 812,
`CoastDetector::analyse` 780, `AppCore::on_boot` 720, `main` 708, `__udivmoddi4` 700,
`nrfx_twim_xfer` 696. RAM: `sdc_mempool` 4 242, the display engine 3 408 (two 1 kB frame slots + the
page frame), `main::core` (AppCore) 3 288, the app stack 3 200, the event queue buffer 3 072, the
main/interrupt/system work queue/display stacks 2 176 each, `main::app` 1 400 (AppThread: its
CommandQueue of 32 commands), `twim_0_msg_buf` 1 025.

Findings and candidate savings (estimates; nothing changed):

| Finding | Candidate | Estimated saving |
|---|---|---|
| Release links picolibc's **double-precision printf** (`__d_vfprintf` + `__dtoa_engine`, 5.9 kB with helpers): `CONFIG_PICOLIBC_IO_FLOAT=y`. Nothing selects it directly: `CONFIG_CBPRINTF_FP_SUPPORT` defaults to y when `CONFIG_FPU=y` (`zephyr/lib/os/Kconfig.cbprintf`; our `prj.conf` sets FPU), and the integer levels of the `PICOLIBC_IO_LEVEL` choice depend on `!CBPRINTF_FP_SUPPORT` (`zephyr/lib/libc/picolibc/Kconfig`), so the choice falls to FLOAT. Callers of `snprintf`: our `main.cpp` and `ble_cycling_zephyr.cpp`, and the Bluetooth host (`addr.c`, `uuid.c`, `conn.c`); nothing of ours prints a float. | `CONFIG_CBPRINTF_FP_SUPPORT=n` (then the choice defaults to `PICOLIBC_IO_LONG_LONG`, since `CBPRINTF_FULL_INTEGRAL=y`); check first that no log line of ours uses `%f` (debug), and that nothing else selects it | about 4-5 kB flash (also smaller cbprintf) |
| `Event` is 96 B because `Boot` (journal pointer, crash history, fault fingerprint) lives in the union; the queue holds 32 of them. | Boot outside the union (handled once, before the queue exists) | about 2 kB RAM (32 x ~64 B), plus the copy cost per event |
| The display engine holds two 1 kB frame slots plus a 1 kB page frame (3.4 kB) and I2C a 1 025 B concat buffer. | Converting in place / one slot plus partial writes (R4) | up to 2 kB RAM |
| `CommandQueue` is 32 commands of ~40 B inside AppThread (1.4 kB) for at most a dozen per event. | Size it to the measured maximum | about 0.8 kB RAM |
| `app_core_home` (610 B) and its home commands are compiled into ble_only. | Leave: 0.3 % of flash, keeps one code path | 0.6 kB flash |
| No exception tables (8 B `.ARM.exidx`), no iostream, no heap use beyond the SDK's `sys_heap` (118 B of code). | none | - |

### 2.2 Render cost (host; `perf_host.sh`)

Pixel writes and `fill()` calls are exact (`Canvas` with a counting hook, as in the core's golden
test). ns/render is the median over 7 repeats; spread = medians of 5 separate runs (other rows: 3 runs).

| View | Pixel writes | fill() calls | Host ns/render (3 runs) |
|---|---|---|---|
| ride (level 8, 85 rpm, 152 W) | 2 057 | 195 | 2 048-2 363 |
| ride, level 16 | 2 195 | 196 | 2 425-2 437 |
| LEVEL? prompt | 5 352 | 205 | 8 055-8 316 |
| LEVEL? worst case (golden `prompt_worst_case`) | 6 129 | 272 | 8 775-9 432 |
| CHECK LEVEL | 1 604 | 153 | 2 215-2 292 |
| LOW BATTERY | 1 354 | 173 | 2 331-2 387 |
| INFO | 463 | 463 | 2 472-2 563 |
| INFO with countdown | 895 | 475 | about 3 260 |
| Off | 0 | 0 | 15 |
| `to_pages` (frame conversion, app adapter) | 8 192 pixel tests | - | 1 037-1 042 |
| `diff_frames` (page/column diff, harness) | 1 024 byte compares | - | 682-683 |

All 39 golden views are in the JSON. The LEVEL? screen is the expensive one: its inverted level
block writes 2.6 times the pixels of the ride screen. A cleared buffer is 1 024 bytes of stores
before any pixel. Expected on the board: tens to a few hundred microseconds per render (a guess
from the operation counts, not a measurement; the on-board `render=` key replaces it).

### 2.3 Display traffic and the partial-update potential (host; `perf_host.sh`, deterministic)

Bus cost today, confirmed in `zephyr/drivers/display/display_ssd1306.c` (NCS v3.4.2,
`ssd1306_write_default`) and `zephyr_panel.cpp`: one `display_write` of the whole panel is two I2C
transactions, `i2c_burst_write_dt` of 8 command bytes (`0x20 0x00 0x21 c0 c1 0x22 p0 p1`) and of
the 1 024 data bytes, each with its address and control byte: **1 036 bytes**. At 400 kHz, 9 bit
times per byte plus START/STOP: **23.3 ms of wire time per frame**. The driver's own time per
transaction (TWIM set-up, interrupt, the thread waking) is not known yet; the tables below give the
bus time for 0, 150 and 300 us per transaction, and the on-board `disp_wr=` gives the real total.
Power commands are 3 bytes (blank) or 4 (contrast).

Sessions (all with a Watch connected and subscribed to CSC; level 8 stored):

| Session | Frames/min | Identical frames | Changed pages per frame median / p95 / max | Bus bytes per frame today | Per-page partial: median / p95 bytes | One-rectangle partial: median / p95 bytes |
|---|---|---|---|---|---|---|
| `ride_60min`: 60 min at 66-96 rpm, a level tap every 2 min, display on dimmed (default) | 52.5 | 29 of 3 152 | 5 / 6 / 8 | 1 036 | 95 / 153 | 67 / 162 |
| `buttons_5min`: taps, two 3 s holds, info screen, fast taps; no pedalling | 21.6 | 3 of 108 | 2 / 8 / 8 | 1 036 | 36 / 817 | 24 / 1 004 |
| `idle_60min`: no pulses, no presses | 0 | - | - | - | - | - |
| one button held 10 s (level 8 -> 16, then the limit) | 234 | 31 of 39 | 0 / 6 / 6 | 1 036 | 0 / 169 | 0 / 168 |

Bus-active seconds per hour, by the driver's time per transaction (full frame today | per-page
partial | one rectangle). Per-page makes two transactions per changed page (up to 16 per frame;
median 10 while riding), the rectangle always two, so per-page loses its edge as the overhead grows:

| Session | 0 us | 150 us | 300 us |
|---|---|---|---|
| `ride_60min` | 73.5 \| 7.7 \| 6.6 | 74.5 \| 12.0 \| 7.5 | 75.4 \| 16.2 \| 8.5 |
| `buttons_5min` | 30.2 \| 3.8 \| 3.7 | 30.6 \| 5.2 \| 4.1 | 31.0 \| 6.5 \| 4.5 |
| one button held (rate while held) | 327 \| 7.9 \| 7.4 | 332 \| 11.6 \| 8.3 | 336 \| 15.3 \| 9.1 |
| riding steady 80 rpm (shift frames only) | 1.40 \| 1.13 \| 1.36 | 1.42 \| 1.28 \| 1.38 | 1.44 \| 1.42 \| 1.40 |

Per transition type in the ride (what changed in the view):

| Transition | Frames | Pages median / p95 | Per-page bytes median / p95 |
|---|---|---|---|
| cadence/power value (`ride`) | 3 032 | 5 / 6 | 95 / 143 |
| burn-in shift (once a minute) | 59 | 8 / 8 | 832 / 852 |
| level | 29 | 2 / 2 | 36 / 36 |
| screen change (LEVEL? on/off) | 3 | 7 / 8 | 518 / 844 |
| identical picture (`none`) | 29 | 0 / 0 | 0 |

Reading: while riding the ride screen is redrawn on almost every 1 Hz tick (the cadence moves by at
least 1 rpm), each time sending 1 036 bytes of which about 9 % differ page-wise. Partial updates
would cut bus time per riding hour from 73.5-75.4 s to 6.6-8.5 s with one rectangle (-89 %) or to
7.7-16.2 s per page (-78 to -90 %), over 0-300 us per transaction. The rectangle is the better
choice unless the per-transaction time turns out to be tiny. Limits of the model: a rectangle
spanning several pages has to be written from a repacked buffer (the driver takes a buffer whose
pitch equals the rectangle's width and rejects `pitch != width`; a single page's column span is
already contiguous in the page frame), and the CPU cost of that copy and of the diff (about 0.7 us
on the host per frame) is not modelled. The burn-in shift moves the whole picture, so those frames
stay full either way. Identical frames: one per level tap (the Dim -> Full brightness change redraws
the same picture) and, while a button is held at the level limit, every 4 Hz repeat (31 of 39
frames, 23 ms of bus each): an identical-frame skip removes them at no risk.

### 2.4 Core work, core timer ticks and CPU wake-ups per state (host; deterministic)

**Core timer ticks** are the expiries of the core's two timers that the app thread handles (the 1 Hz
`ArmTick` timer and the one-shot `ArmTimer`): measured by the replay, exact. They are not all the
CPU's wake-ups.

| State | Events/s | Commands/s | 1 Hz core ticks/min | One-shot core ticks/min | `ArmTimer` commands/min | Frames/min |
|---|---|---|---|---|---|---|
| idle, display off (min 5-15 after boot) | 0 | 0 | 0 | 0 | 0 | 0 |
| idle, 60 min (includes the hourly battery sample) | 0.001 | 0.001 | 0 | 0.017 | 0.017 | 0 |
| idle, display on after one tap (55 s) | 0.09 | 0.16 | 0 | 3.3 | 5.5 | 2.2 |
| riding, steady 80 rpm (min 3-13) | 3.69 | 1.04 | 60 | 1.0 | 1.0 | 1.0 |
| riding, the 60 min ride (varying cadence, taps) | 3.77 | 1.96 | 60 | 2.45 | 2.97 | 52.5 |
| buttons, 5 min of use | 1.22 | 1.59 | 0 | 39.4 | 72.8 | 21.6 |
| one button held (auto-repeat) | 4.1 | 8.0 | 0 | 240 | 246 | 234 |
| a stuck button, after its 60 s repeat limit | 0 | 0 | 0 | 0 | 0 | 0 |

**All CPU wake-ups per minute, modelled** (`perf_host.sh`, "CPU WAKE-UPS"): the core timer ticks
above, plus the app thread's watchdog-feed wake (its `take()` times out after
`CONFIG_XBIKE_WDT_FEED_INTERVAL_MS` = 20 s without an event: 3 per minute when idle, none while
events come more often), a GPIO interrupt per reed edge (2 per revolution) and per button edge,
5 SAADC conversions per battery sample (on the system work queue, 3 ms apart), and the TWIM
end-of-transaction interrupts while the display thread waits (2 per full frame today, 1 per power
command). The display thread's pass itself runs in the wake-up of the command that woke it. Not
counted: the system clock's own expiries (tickless kernel: one per armed timeout, already
covered), the reed adapter's 1 Hz sample while the magnet rests on the reed (the product's GPIO
reed only, `reed_gpio.cpp`; not in these sessions), USB in debug images.

| State | Core timers | Watchdog feed | Reed IRQ | Button IRQ | Battery SAADC | I2C (full frames) | Total without Bluetooth |
|---|---|---|---|---|---|---|---|
| idle, display off | 0 | 3.0 | 0 | 0 | 0 | 0 | **3.0** |
| idle, 60 min | 0.017 | 2.98 | 0 | 0 | 0.08 | 0 | **3.1** |
| idle, display on after a tap | 3.3 | 2.2 | 0 | 2.2 | 0 | 6.5 | **14.2** |
| riding, steady 80 rpm | 61 | 0 | 160 | 0 | 1.0 | 2.0 | **224** |
| riding, the 60 min ride | 62.4 | 0 | 162.6 | 1.0 | 1.0 | 106 | **333** |
| buttons, 5 min | 39.4 | 0.2 | 0 | 33.6 | 0 | 43.8 | **117** |
| one button held | 240 | 0 | 0 | 6 | 0 | 468 | **714** |
| a stuck button, after the limit | 0 | 3.0 | 0 | 0 | 0 | 0 | **3.0** |

**Bluetooth, a model from the configuration, not a measurement:** while a Watch is connected the
radio has a connection event every 90-105 ms (`CONFIG_BT_PERIPHERAL_PREF_MIN/MAX_INT` 72/84 x 1.25
ms, peripheral latency 0): **571-667 per minute**, if the central accepts the request. Slow
advertising (1022.5 ms, `adv_policy.h`) is 58.7 per minute; fast advertising (20 ms, 30 s after a
start) 3 000 per minute while it lasts. These are handled by the SoftDevice Controller (MPSL
interrupts), mostly without the application threads.

Observations: idle with the display off is **not** free of periodic wake-ups: the watchdog feed
wakes the app thread 3 times a minute, and a connected Watch adds about 600 connection events a
minute, two orders of magnitude more than everything else in that state. Riding costs the 1 Hz
tick, two reed interrupts per revolution and, today, two I2C interrupts per frame. A held button
wakes the core 4 times a second, as designed; a stuck one goes silent after 60 s (U14), apart from
the watchdog feed.

What the board can confirm: `tick_p` and `tick_d` count the core timer ticks, `wdt_wake` the
watchdog-feed wakes, `ev` all events (reed and button edges included), `frames` the frames; together
they check every modelled row except the Bluetooth, SAADC and TWIM interrupts, which no perf counter
sees. `cpu_pm` gives the share of time not in the idle thread (all threads and interrupts that end
in a thread switch); it cannot count wake-ups, and interrupts handled without leaving the idle
thread (most controller events) are charged to idle. Those need a current trace or a logic
analyser.

### 2.5 On the board (blanks: to be filled by the integrator, section 6)

| Metric | Baseline | Spread | Needs the display? |
|---|---|---|---|
| `AppCore::handle`, reed edge (`h_reed`) avg / max | _ | _ | no |
| `AppCore::handle`, 1 Hz tick incl. render (`h_tick`) avg / max | _ | _ | no |
| `AppCore::handle`, button edge (`h_btn`) avg / max | _ | _ | no |
| executing one event's commands (`exec`) avg / max | _ | _ | no (with the panel: plus the 1 kB mailbox copy only) |
| `render()` of the shown view (`render`) avg / max | _ | _ | no |
| reed ISR stamp -> handle (`reed_lat`) avg / max | _ | _ | no |
| button press -> DisplayFrame (`btn_frame`) avg / max | _ | _ | no |
| event queue high-water mark (`qhw`), lost events (`lost_total`) | _ | _ | no |
| CPU busy (`cpu_pm`), riding / idle | _ | _ | no |
| stack high-water app / display (`stk_app`, `stk_disp`) | _ | _ | display: yes (its stack is used by the I2C path) |
| display write of one frame, tick clock (`disp_wr`) min / avg / max | _ | _ | **yes** |
| the same on the DWT clock (`disp_wr_cpu`), cross-check | _ | _ | **yes** |
| watchdog-feed wake-ups (`wdt_wake`) per minute, idle | _ | _ | no |
| cost of the perf hook itself (`hook_ns`) | _ | _ | no |
| bytes to the display per minute (`disp_bytes`) | _ | _ | **yes** (without a panel the adapter disables itself: 0) |
| panel lit / blanked time (`panel_on_ms`, `panel_off_ms`) | _ | _ | **yes** |
| average current, idle / riding | _ | _ | needs a current meter (not in this package) |

## 3. Attempts

One row per optimization tried, kept or reverted. Numbers against section 2 (or the last kept row),
same command, same session.

| Date | Package | Commit | Idea | Metric | Method (host / board) | Runs | Baseline -> result | Verdict | Why |
|---|---|---|---|---|---|---|---|---|---|
| | | | | | | | | | |

## 4. Budgets

Proposed from the baseline. A hard budget fails the change; a soft one needs a ledger row that says
why it was worth it.

| Budget | Hard | Soft | Today |
|---|---|---|---|
| Flash, any image (application partition 784 kB; `check_uf2.py` guards the bootloader) | <= 768 kB | - | 272.9 kB (bench) |
| Flash, release | - | <= 192 kB | 172.8 kB |
| RAM, release | <= 224 kB (room for the Matter track) | <= 64 kB | 51.0 kB |
| Render, worst golden view | - | <= 6 500 pixel writes (the core test's bound); on the board <= 2 ms | 6 129; board _ |
| One frame on the bus | - | <= 30 ms (full); after R4: median while riding <= 3 ms (rectangle model: 67 B = 1.5 ms wire + 2 transactions) | 23.3 ms wire (model); board _ |
| Bus-active time per hour of riding (`ride_60min`, judged with the per-transaction time measured on the board) | - | <= 80 s now; after R4 <= 12 s (rectangle model 6.6-8.5 s over 0-300 us; per-page 7.7-16.2 s) | 73.5-75.4 s |
| Identical frames sent | - | 0 after R4 | 29 per ride hour; 4/s while a button is held at the limit |
| Core timer ticks, idle with the display off | <= 1 per minute | only the hourly battery sample | 0.017/min |
| All CPU wake-ups without Bluetooth, idle with the display off (model; board: `tick_*` + `wdt_wake`) | <= 4 per minute | - | 3.0/min (the watchdog feed) |
| Core timer ticks, riding | <= 65 per minute | - | 62.4/min (60 + 2.45) |
| All CPU wake-ups without Bluetooth, riding (model) | - | <= 240 per minute after R4 (frames cost 2 interrupts each today) | 333/min |
| Core timer ticks, button held / stuck after 60 s | <= 250 / 0 per minute | - | 240 / 0 |
| Button press -> frame (tap) | <= 250 ms | <= 200 ms | design 20 + 150 ms; board _ |
| Reed ISR -> handle latency | <= 5 ms max | <= 1 ms max | board _ |
| Lost events | 0 | - | 0 (host and simulator) |
| Queue high-water mark | <= 50 % of depth (16) | - | board _ |
| Stack high-water mark, each thread | <= 85 % | <= 75 % | board _ |

## 5. The instrumentation

`CONFIG_XBIKE_PERF_STATS` (`firmware/app/Kconfig.xbike`): default y in debug and bench, impossible
in release (depends on `CONFIG_XBIKE_DEBUG_BUILD`, and `CMakeLists.txt` stops a release
configuration that asks for it). Code: `firmware/app/src/perf_stats.{h,cpp}`; hooks in
`app_thread.cpp` (handle, execute, queue depth, DisplayFrame), `display_engine.cpp` (write,
panel power) and `main.cpp` (init). Without the option every hook is an empty inline taking
references only: the release image is unchanged, byte for byte.

The block, 10 s after boot and then every 60 s (`CONFIG_XBIKE_PERF_STATS_FIRST_S`, `_PERIOD_S`),
four lines with the same `seq`:

```
perf: seq=N v=1 up=<s> win_ms=<ms> ev=<n> cmd=<n> tick_p=<n> tick_d=<n> wdt_wake=<n> qhw=<n> lost_total=<n>
perf: seq=N h_reed=n/avg/max h_tick=... h_btn=... (every event type seen) exec=n/avg/max hook_ns=n/avg/max
perf: seq=N reed_lat=n/avg/max btn_frame=n/avg/max render=n/avg/max frames=<n> render_mismatch=<n>
perf: seq=N disp_wr=n/min/avg/max disp_wr_cpu=n/min/avg/max disp_bytes=<n> disp_err=<n> panel_on_ms=<ms> panel_off_ms=<ms> cpu_pm=<permille> stk_app=used/size stk_disp=used/size
```

Times in microseconds (`hook_ns` in nanoseconds); counters per window. Clock per timed metric:

| Metric | Clock | Why |
|---|---|---|
| `h_*`, `exec`, `render`, `hook_ns` | DWT cycle counter, 64 MHz (15.6 ns) | short spans on the CPU without sleeping; `k_cycle_get_32()` on the nRF52 is the 32 768 Hz RTC (30.5 us steps) and would round them to 0 or 30 us |
| `disp_wr` | kernel ticks, 32 768 Hz (30.5 us) | the display thread sleeps in WFI during the ~23 ms TWIM transfer, and the DWT counter is not guaranteed to count while the core sleeps: a DWT time could under-report exactly this number |
| `disp_wr_cpu` | DWT | the same span, printed only to cross-check `disp_wr` on the board |
| `reed_lat`, `btn_frame` | kernel ticks | measured from the event's timestamp, which the ISR took in ticks |
| `cpu_pm` | Zephyr thread runtime stats (RTC cycles) | already on in debug for the thread analyzer; coarse (30.5 us per switch), good to a few permille over a minute |
| `panel_on_ms`, `panel_off_ms`, `win_ms` | `k_uptime_get()` | long spans |

How `render` is measured: the core renders inside `handle()`. Rather than putting a hook into the
hardware-free core, the app thread renders the same view once more into a private buffer whenever
it executes a `DisplayFrame`, times it and compares it with the core's frame (`render_mismatch`
must stay 0). The time of that timing render and its compare is subtracted from `exec`, and
`btn_frame` is stamped before it, so neither includes the measurement's own cost. `h_tick`
includes the core's own render when the tick redraws. The core emits `DisplayFrame` whenever its UI says the panel is on, whatever the
adapter does, so this works with no display attached; on the bench the fake reed keeps the display
on (dimmed) while it pedals, so no forcing is needed and product behaviour is unchanged.

Cost: per handled event two DWT reads, one `k_uptime_ticks()` and a few additions under a spinlock.
The `handled()` hook measures its own cost on every call (`hook_ns`); the earlier estimate ("well
under 2 us") is to be replaced by that number from the board. Plus one extra render per frame
(about one a second while riding: the render cost again), excluded from `exec`. The block is
printed from a preemptible thread of its own (`CONFIG_XBIKE_PERF_STATS_THREAD_PRIORITY`, default
14, below every thread that matters), not from the system work queue, which is cooperative in this
build (priority -1) and would hold off the cooperative app thread while four long lines go out
over USB CDC; the spinlock is held only to copy the window out. Flash +5.3 kB, RAM +4.5 kB in
debug/bench (section 2.1). The hooks never run in an
interrupt and never touch the reed path: reed timestamps are exactly what they were. Enabling the
DWT sets TRCENA (debug clock domain on): a perf image is not for current measurements (a debug image
is not anyway: USB CDC costs about 140 uA).

The instrumentation is itself tested: `firmware/app/tests/perf` (native_sim) rides the bench script
into a DisplayEngine with a 23 ms fake panel and checks frames, render count and mismatches, write
count and bytes, reed latency, lost events, queue depth, panel time, the button-to-frame latency of a
tap (120 ms there) and the block format. On native_sim CPU times read 0 (simulated time does not
advance while code runs); only counts and sleeps are meaningful there.

## 6. Capturing the on-board baseline (integrator)

1. Build: `XBIKE_FW_VOLUME=<yours> firmware/scripts/build.sh ble_only bench` -> `firmware/out/ble_only-bench.uf2`
   (the fake reed pedals by itself: 20 s idle, 60 s at 60 rpm, 60 s at 90 rpm, 15 s stop, 120 s at
   80 rpm, 30 s idle, repeating). Not for a bike.
2. Flash: `firmware/scripts/flash.sh firmware/out/ble_only-bench.uf2`.
3. Capture the console for **at least 11 minutes** (two full 305 s cycles plus the boot), e.g.
   `cat /dev/cu.usbmodemXXXX > firmware/out/bench-perf.txt`. During the second cycle's 80 rpm phase
   tap "+" and "-" five times each a few seconds apart, and hold "+" once for 5 s (fills `btn_frame`
   and `h_btn`). Optionally connect the Watch (or nRF Connect) and subscribe to CSC so that the tick
   sends a notification as in a ride.
4. Keep the lines starting with `perf:` (and the thread analyzer's lines for the stacks of the
   other threads). Parse: `firmware/scripts/dev.sh --no-ncs python3 tools/fw/parse_perf.py firmware/out/bench-perf.txt`
   (`--ledger` prints rows for section 2.5, `--json` everything; the first block, 10 s after boot,
   is skipped by default).
5. Valid today with no display soldered: `h_*`, `exec`, `render`, `reed_lat`, `btn_frame` (to the
   hand-off to the adapter), `tick_p`, `tick_d`, `qhw`, `lost_total`, `cpu_pm`, `stk_app`.
   Need the display: `disp_wr`, `disp_bytes`, `panel_on_ms`/`panel_off_ms` and `stk_disp` (without
   a panel the adapter's `start()` fails and it disables itself, so these read 0).
6. With the panel fitted, cross-check the display write: `disp_wr` (tick clock) should be close to
   the 23.3 ms wire-time model plus the driver's time for two transactions; record that difference
   divided by 2 as the measured per-transaction time (it selects the column of the sensitivity
   table in 2.3). If `disp_wr_cpu` (DWT) is much smaller than `disp_wr`, the DWT counter stopped in
   WFI: use `disp_wr` only. `parse_perf.py` warns about and drops incomplete or cut blocks; a
   capture with many warnings should be repeated.
7. Fill the blanks of section 2.5 with the median of the blocks and their spread (parse_perf prints
   both), including `hook_ns`. Repeat steps 2-4 once more to state the run-to-run spread.

## 7. What this baseline does not cover

- Every on-board number (section 2.5): no board was used in R2 (the integrator owns it).
- Average current: needs a current meter (PPK2 or similar); the proxies above are not a
  substitute.
- The SSD1306 driver's time per transaction and the TWIM set-up time: the bus model gives 0, 150
  and 300 us; `disp_wr` on the board is the real total.
- Bluetooth radio events, SAADC and TWIM interrupts: modelled from the configuration, not counted.
- Host render wall times are proxies; the cost on the Cortex-M4 is the on-board `render`.
