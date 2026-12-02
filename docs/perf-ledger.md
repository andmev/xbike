# Performance ledger

The project's performance rule: **measure before optimizing.** Every change made for speed, current
or size is recorded here with its baseline, its result and whether it was kept. A change that cannot
show a better number against this baseline is reverted, however good the idea sounded.

Baseline recorded on 2026-11-30 (package FW3R R2) at `develop` 9711318 plus the R2 tooling, which
changes no product behaviour (the release image is byte-for-byte the same, see section 2.1).
Package R4 (display efficiency: identical-frame skip, partial updates, smaller I2C buffer) is
measured against it with the same commands: results in section 2.6, every attempt in section 3.
Package R6 (power, CPU and size configuration audit) has its own baseline, attempts, bench checks and power
summary in section 8.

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
`frame_diff.h`: page/column diffs and the bus cost model). Since R4 it also runs the product's own
display logic (`src/adapters/display/panel_control.h`, Zephyr-free: the code the display thread
runs) on every replayed `DisplayPower` and `DisplayFrame` against a recording panel
(`recording_panel.h`: models the controller RAM, counts writes, bytes and transactions, fails
writes larger than the I2C buffer), and prints that ACTUAL traffic next to the model, plus the
candidate partial-update strategies (`region_strategies.h`) and the refresh and write-size
policies on the same sessions. It is tested by `firmware/app/tests/host/test_perf_replay.cpp`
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
| The display engine holds two 1 kB frame slots plus a 1 kB page frame (3.4 kB) and I2C a 1 025 B concat buffer. | Converting in place / one slot plus partial writes (R4) | up to 2 kB RAM (R4: -768 B, the concat buffer; the slots stay, section 3) |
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

R4 did this; the result is section 2.6. The product sends a little more than the "rectangle"
row above (6.69-8.67 instead of 6.60-8.47 s/hour) because the shift frame goes out as the whole
panel (it doubles as the periodic refresh) in 4 bands of 2 pages (the smaller I2C buffer). A
rectangle over several pages and narrower than the panel is repacked into the engine's own
mailbox slot, free once converted: no RAM.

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

### 2.5 On the board (bench image of `develop` 4751ce2, no panel fitted; details in 2.5.1)

"-" = not measured yet: everything on the I2C bus needs a panel, and the stack marks must be taken again with one.

| Metric | Baseline | Spread | Needs the display? |
|---|---|---|---|
| `AppCore::handle`, reed edge (`h_reed`) avg / max | 87.3 / 2 842 us (n 1 481) | - | no |
| `AppCore::handle`, 1 Hz tick incl. render (`h_tick`) avg / max | 868 / 128 104 us (n 720) | block averages 79 .. 2 351 us (the 128 ms tick: 2.5.1) | no |
| `AppCore::handle`, button edge (`h_btn`) avg / max | - (no press in the capture) | - | no |
| executing one event's commands (`exec`) avg / max | 6.4 / 3 021 us | - | no (with the panel: plus the 1 kB mailbox copy only) |
| `render()` of the shown view (`render`) avg / max | 2 249 / 3 068 us (n 37) | - | no |
| reed ISR stamp -> handle (`reed_lat`) avg / max | 133 / 213 us | - | no |
| button press -> DisplayFrame (`btn_frame`) avg / max | - (no press) | - | no |
| event queue high-water mark (`qhw`), lost events (`lost_total`) | 2, 0 | - | no |
| CPU busy (`cpu_pm`), riding / idle | 3 permille over the fake-reed cycle | 3 .. 6 | no |
| stack high-water app / display (`stk_app`, `stk_disp`) | 1 052 / 3 072 B, 456 / 2 048 B | - | display: yes (no panel: the display thread was idle; re-measure with a panel before sizing) |
| display write of one frame, tick clock (`disp_wr`) min / avg / max | - | - | **yes** |
| display write of the whole panel (`disp_full`) min / avg / max | - | - | **yes** |
| frames sent as a rectangle / skipped as identical per minute (`disp_part`, `disp_skip`) | - | - | **yes** |
| display bus-active s/hour and driver time per I2C transaction (`parse_perf.py`, from `disp_wr`, `disp_bytes`, `disp_tx`) | - | - | **yes** |
| the same on the DWT clock (`disp_wr_cpu`), cross-check | - | - | **yes** |
| watchdog-feed wake-ups (`wdt_wake`) per minute, idle | 0/min | - | no |
| cost of the perf hook itself (`hook_ns`) | 6 683 ns avg | - | no |
| bytes to the display per minute (`disp_bytes`) | 0 (no panel) | - | **yes** (without a panel nothing reaches the bus: 0) |
| panel lit / blanked time (`panel_on_ms`, `panel_off_ms`) | - | - | **yes** |
| average current, idle / riding | - | - | needs a current meter (not in this package) |

#### 2.5.1 On-board capture, 2026-11-30, no panel fitted

Bench build of `develop` 4751ce2 on the real XIAO nRF52840 Sense, no display fitted, 12 one-minute blocks, parsed
with `tools/fw/parse_perf.py`. The fake reed ran its 305 s cycle. Measured values:

- `AppCore::handle`: reed edge n 1 481, avg 87.3 us, max 2 842 us; tick n 720, avg 868 us, max 128 104 us (block
  averages 79 .. 2 351 us); battery sample n 3, avg 2 356 us, max 2 799 us.
- Executing one event's commands: avg 6.4 us, max 3 021 us. Perf hook cost: avg 6 683 ns.
- Reed edge ISR stamp -> handle: avg 133 us, max 213 us.
- `render()` of the shown view: n 37, avg 2 249 us, max 3 068 us.
- Rates: events 185/min (127 .. 231); commands 6.0/min; 1 Hz ticks 60/min; watchdog-feed wake-ups 0/min; frames
  3.0/min; display bytes / transactions 0 (no panel); display write errors 0; render mismatches 0.
- Event queue high-water 2; events lost 0; CPU busy 3 permille (3 .. 6).
- Stack high-water: `stk_app` 1 052 / 3 072 B, `stk_disp` 456 / 2 048 B. The display thread was idle because no
  panel answered: **re-measure with a panel before sizing any stack**.

Still unmeasured: everything on the I2C bus (frame write times, bus-active time, the per-transaction time), the
stack marks with a panel, the button rows, the average current.

**The single 128 ms tick (window around uptime 250-310 s).** It is not flash. `h_tick` times `AppCore::handle`
alone (`app_thread.cpp`: the stamps around `core_.handle()`; the commands, a store write among them, are timed
separately by `exec`, max 3 ms). The window contains the fake reed's switch to "phase idle" at 305 s: the pulses
stop, and 4 s after the last one (`CoastConfig::stop_timeout_ticks`) the next tick's `AppCore::on_tick` ->
`poll_coast` -> `CoastDetector::poll` runs the **coast analysis** (`core/src/coast.cpp` `analyse()`): for each of the
16 levels a golden-section search of 24 iterations (26 cost evaluations), each integrating the spin-down model over
256 speed steps with two float divisions per step: 16 x 26 x 256 = 106 496 steps, about 75 cycles each at 64 MHz,
about 125 ms. It runs once per stop of 4 s or more, whatever the activity state. Its result is journaled
(`CoastEstimate`, a `JournalPersist` command: a flash write, inside `exec`, not inside this 128 ms).
- **No reed pulse can be lost.** The reed ISR stamps each edge with its own time (`ReedEdge` carries it), and only
  the ISR and the higher-priority threads run while the app thread computes (it is cooperative, `K_PRIO_COOP(7)`).
  The fastest real cadence is 250 rpm = 4.2 pulses per second, i.e. at most 1 pulse (2 edges) in 128 ms, plus the
  1 Hz tick; the event queue is 32 deep (high-water 2 in this capture). Cadence and the CSC revolution data stay
  exact; only their processing waits.
- **It can coincide with a ride.** The analysis does not wait for the ride to end: any pause of 4 s or more while
  ACTIVE (a coast to a stop, a red light) triggers it, and pedalling may resume during it. On that tick the CSC
  notification is pushed first (`on_tick`: `notify()` before `poll_coast()`), but it is executed only after
  `handle()` returns, so **that cadence notification goes out up to about 128 ms late**; the Bluetooth host RX
  thread (`K_PRIO_COOP(8)`) and the system work queue also wait that long. The data stay correct (cumulative
  revolutions and event time, B1), and the controller keeps the connection; the Watch sees one late
  notification. **Open risk** (not explained away): not measured with a Watch connected; if it shows on the Watch,
  the fix is a cheaper search (fewer speed steps or iterations) or running the analysis off the app thread.
- **Flash writes during pedalling also happen**, separately from this tick: a `CoastEstimate` record after every such
  stop, `TrustStateChanged`, `PowerClampHigh`, and `PersistLevel` after a level change by the buttons, all executed
  on the app thread while ACTIVE. Each is a few MPSL flash operations that wait for radio gaps: tens of ms while
  connected (measured here without a connection: `exec` max 3 ms); the rare NVS garbage collection (about once per
  1-2 weeks) can take up to about 1 s of wall time (`store_settings.cpp`), and every notification due meanwhile
  waits for it. With `CONFIG_SOC_FLASH_NRF_PARTIAL_ERASE` the CPU itself stalls at most about 3 ms per slice. **Open
  risk**: worst-case added delay to a cadence notification about 1 s on a garbage collection during a ride
  (queue 32 deep: about 7 s of pulses and ticks, so nothing is lost); not measured on the board.

### 2.6 After R4: display efficiency (host; `perf_host.sh`, deterministic; release sizes from `build.sh`)

Same sessions, same command, the product's own panel logic (ACTUAL DISPLAY TRAFFIC). Checked over
3 full runs: the deterministic part of the output (everything from "BUS MODEL" on) is identical.
Bus-active seconds per hour at 0 / 150 / 300 us of driver time per I2C transaction:

| Session | Before R4 | After R4 | Bytes per frame median / p95 before -> after | Frames full / rectangle / skipped (of all) |
|---|---|---|---|---|
| `ride_60min` | 73.50 / 74.45 / 75.40 | **6.69 / 7.68 / 8.67** (-91 %, -90 %, -89 %) | 1036 / 1036 -> **67 / 162** | 60 / 3063 / 29 (3152) |
| `buttons_5min` | 30.22 / 30.61 / 31.00 | 3.81 / 4.26 / 4.72 | 1036 / 1036 -> 24 / 1072 | 7 / 98 / 3 (108) |
| one button held (rate while held) | 327.4 / 331.6 / 335.8 | 7.40 / 8.26 / 9.13 | 1036 / 1036 -> 0 / 168 | 0 / 8 / 31 (39) |
| riding steady 80 rpm (shift frames only) | 1.40 / 1.42 / 1.44 | 1.45 / 1.52 / 1.59 | 1036 -> 1072 (4 writes) | 10 / 0 / 0 (10) |
| idle, display on after a tap | 3.05 / 3.09 / 3.13 | 1.58 / 1.66 / 1.74 | | 1 / 0 / 1 (2) |

Identical frames sent: 29 per ride hour and 31 of 39 while a button is held -> **0** (every
identical frame with the content known is skipped; the panel RAM rebuilt from the recorded writes
equals every frame: 0 mismatches in all sessions). The longest time without a whole-panel write
while riding: 60 s (the burn-in shift).

Budget (section 4): <= 12 s of bus-active time per riding hour, met at every column of the
sensitivity table (8.67 s at 300 us); <= 3 ms per riding frame on the bus: median 67 B =
1.5 ms of wire time + 2 transactions.

Sizes (`build.sh ble_only <variant>`):

| Image | Before R4 | After R4 | Delta |
|---|---|---|---|
| release flash | 176 944 B | 178 240 B | **+1 296 B** (+0.7 %) |
| release RAM | 52 243 B | 51 563 B | **-680 B** (the I2C buffer -768, the panel state +88) |
| debug flash / RAM | 279 260 / 71 119 B | 281 012 / 70 503 B | +1 752 / -616 B |
| bench flash / RAM | 279 976 / 81 514 B | 281 728 / 80 898 B | +1 752 / -616 B |

Cost elsewhere (deterministic or host):
- CPU per frame on the display thread (host wall time, a proxy): the conversion `to_pages` was
  921 ns; `PanelControl::show()` (conversion into the shadow, column diff, rectangle, repack) is
  1 257 ns, +36 %. On the board `disp_wr_cpu` covers it (it is stamped before the conversion).
- CPU wake-ups (section 2.4 model, TWIM interrupts now counted from the actual transactions):
  ride 333 -> 338 per minute (I2C 106 -> 111: a rectangle is still 2 transactions, and the shift
  frame is 8), one button held 714 -> 342 (I2C 468 -> 96), steady riding 224 -> 230, idle with
  the display on after a tap 14.2 -> 19.6 (the wake frame is 4 writes). The R2 budget "<= 240 per
  minute riding after R4" assumed fewer I2C interrupts per frame; partial updates cut bytes, not
  transactions, so it is not met (reed 163 + core timers 62 dominate anyway).

### 2.7 Start-up retry with no panel fitted (review A, 2026-11-30)

A panel that does not answer at start-up is tried again every `XBIKE_DISPLAY_BACKOFF_MS` = 5 s for ever
(`display_engine.cpp` `search()`). Idle cost with **no panel fitted** (estimate from the code path, not measured):
- **Wake-ups: 12 per minute** (one display-thread wake-up per attempt; app-thread requests do not wake it).
- **Per attempt**: TWIM resume (pinctrl default state, internal pull-ups on), `device_init()` -> `ssd1306_init()`:
  the ready-time wait is an absolute 100 ms of uptime, long past; the first command (display off, 2 bytes) is
  NAKed at the address byte: start + 9 clocks + stop at 400 kHz = **about 25 us of bus time**; the driver returns
  -EIO; TWIM suspended again. CPU awake roughly 0.1 ms per attempt (two context switches, the PM calls, the
  driver's error path) -> about **1.2 ms of CPU and 0.3 ms of bus time per minute**, < 0.03 permille CPU. The
  internal pull-ups draw current only while a line is low, i.e. during those 25 us.
- Without the internal pull-ups an empty bus could float low and each attempt would wait out the 100 ms transfer
  timeout instead (still on the display thread only); review B removes that case.
- Verdict: negligible next to the 1 Hz core tick and the radio, so the fixed 5 s interval stays (no growing
  interval). Cadence and Bluetooth are unaffected: the attempts run on the display thread (preemptible priority 10,
  below the app, Bluetooth and work-queue threads), and the simulator test `test_an_absent_panel_costs_one_attempt_per_backoff` shows that a
  minute of requests and `wait_idle()` calls never waits.
- Release size: flash 180 780 -> 181 068 B (+288 B: the retry loop, the Off attempt during a pause, the device
  state reset), RAM unchanged (51 132 B). Board check: the boot summary's `retries` grows by 12 per minute with no
  panel fitted.

## 3. Attempts

One row per optimization tried, kept or reverted. Numbers against section 2 (or the last kept row),
same command, same session.

| Date | Package | Commit | Idea | Metric | Method (host / board) | Runs | Baseline -> result | Verdict | Why |
|---|---|---|---|---|---|---|---|---|---|
| 2026-11-30 | R4 | a234218 | Step 0: move the panel side of the display thread into Zephyr-free `panel_control`; the harness runs it (measurement, no behaviour change) | ride bus s/hour 0/150/300; release size | host `perf_host.sh`; `build.sh` | 3 (deterministic) | actual traffic = R2 model exactly (73.50 / 74.45 / 75.40); flash 176 944 -> 177 268 (+324), RAM 52 243 -> 52 275 (+32) | kept | the measurement of every later step rests on it |
| 2026-11-30 | R4 | 28878ca | Step 1: identical-frame skip (shadow of the panel RAM = the existing page frame; "content known" tracked; unknown after any failed call, recovery; whole write after a wake) | ride / buttons / held s/hour; identical frames sent | host | 3 | ride 73.50 / 74.45 / 75.40 -> 72.83 / 73.77 / 74.70; held 327.4 -> 67.2 (0 us); identical sent 29 -> 0 per ride hour, 31 -> 0 of 39 held; flash +120, RAM 0 | kept | deterministic gain, no RAM |
| 2026-11-30 | R4 | f2f169c | Step 2a: partial update, ONE bounding rectangle per frame | ride s/hour; bytes per frame | host, same recorded sequences | 3 | 72.83 / 73.77 / 74.70 -> 6.60 / 7.54 / 8.47; bytes median / p95 1036 / 1036 -> 67 / 162; flash +328, RAM 0 | **kept (chosen)** | best at every column except the split strategies, which cost a search per frame and several times the code for 0.2-1.2 s/hour |
| 2026-11-30 | R4 | - (harness only) | Step 2b: one write per changed page | ride s/hour | host, same sequences | 3 | 7.72 / 11.96 / 16.21 | not adopted | two transactions per page: loses to the rectangle at every column, over budget at 300 us |
| 2026-11-30 | R4 | - (harness only) | Step 2c: horizontal bands of pages (optimal grouping by DP at 150 us) | ride s/hour | host | 3 | 5.91 / 7.08 / 8.26 | not adopted | -0.21 to -0.69 s/hour vs the rectangle; a search per frame |
| 2026-11-30 | R4 | - (harness only) | Step 2d: best 2 rectangles (one page or empty-column-gap cut) | ride s/hour | host | 3 | 5.72 / 6.92 / 8.13 | not adopted | -0.34 to -0.88 s/hour (4-13 %); a cut search per frame, more code and tests |
| 2026-11-30 | R4 | - (harness only) | Step 2e: best up to 3 rectangles (guillotine) | ride s/hour | host | 3 | 5.44 / 6.67 / 7.90 | not adopted | -0.57 to -1.16 s/hour; recursive search per frame |
| 2026-11-30 | R4 | 3586a08 | Step 3: robustness: repair a lit panel left unknown (after backoff_ms), whole write after a wake, promote a rectangle >= 75 % to the whole panel, full refresh 60 s after the last whole write | ride s/hour; longest without a whole write | host (`FULL-REFRESH POLICY`) | 3 | 6.60 / 7.54 / 8.47, 3600 s -> 6.64 / 7.57 / 8.51, 60 s; flash +396, RAM +56 | kept (correctness) | a garbled panel can no longer stay garbled; costs +0.04 s/hour. Alternatives on the same sessions: every 300 s 6.61 / 7.54 / 8.48 with 300 s; every 60 s alone or promote alone the same as chosen (both together: the shift frame is the refresh, deterministically) |
| 2026-11-30 | R4 | 7f50b6e | Step 4: largest write 256 B (bands of whole pages), i2c1 concat buffer 1025 -> 257 B | release RAM; ride s/hour | `build.sh`; host (`WRITE SIZE CAP`) | 3 | RAM 52 331 -> 51 563 (-768), flash +128; s/hour 6.64 / 7.57 / 8.51 -> 6.69 / 7.68 / 8.67 | kept | 768 B of RAM for +0.05 / +0.11 / +0.16 s/hour, inside the budget |
| 2026-11-30 | R4 | - (harness only) | Step 4 alternatives: cap 512 / 128 | release RAM; ride s/hour | host | 3 | 512: -512 B, 6.65 / 7.61 / 8.56; 128: -896 B, 6.82 / 7.96 / 9.10 | not adopted | 512 saves less RAM; 128 doubles the transactions of the shift frame for 128 B more |
| 2026-11-30 | R4 | - (not built) | Drop a 1 kB buffer of the display engine (two mailbox slots + the page frame) | release RAM | design review | - | - | not done | the page frame is now the shadow the diff needs; of the two slots, the app thread fills one while the display thread converts the other, so one slot would make the app thread wait for a conversion (the mailbox's rule: it never waits). The converted slot already serves as the repack buffer |
| 2026-11-30 | R4 | 1b91f9b | Step 5: bench counters for the display (block v=2: `disp_full`, `disp_part`, `disp_skip`, `disp_tx`); `parse_perf.py` derives bus s/hour and the per-transaction time | release size | `build.sh` | 1 | release unchanged (178 240 / 51 563) | kept | needed to confirm the result on the board (section 6) |
| 2026-11-30 | review A-C | 2d64ae0 | Retry a failed display start-up every 5 s (no reboot needed), one Off attempt inside a back-off pause, internal I2C pull-ups, `ready-time-ms` 100 | idle wake-ups and bus time with no panel; release size | estimate from the code path (2.7); `build.sh` | 1 | +12 wake-ups/min, about 0.3 ms bus and 1.2 ms CPU per minute; flash 180 780 -> 181 068 (+288), RAM 0 | kept (robustness) | a loose wire or slow power-up at boot no longer costs the display until reboot |

## 4. Budgets

Proposed from the baseline. A hard budget fails the change; a soft one needs a ledger row that says
why it was worth it.

| Budget | Hard | Soft | Today |
|---|---|---|---|
| Flash, any image (application partition 784 kB; `check_uf2.py` guards the bootloader) | <= 768 kB | - | 280.9 kB (bench, after R6) |
| Flash, release | - | <= 192 kB | 173.5 kB (177 656 B after R6; 178.6 kB before) |
| RAM, release | <= 224 kB (room for the Matter track) | <= 64 kB | 49.8 kB (51 004 B after R6; 52.3 kB before) |
| Render, worst golden view | - | <= 4 500 pixel writes (the core test's bound since typeface A; 4 000 from R5, 6 500 before); on the board <= 2 ms | 4 248 (typeface A; 3 735 R5; 6 129 before); board _ |
| One frame on the bus | - | <= 30 ms (full); after R4: median while riding <= 3 ms (rectangle model: 67 B = 1.5 ms wire + 2 transactions) | 23.3 ms wire (model); board _ |
| Bus-active time per hour of riding (`ride_60min`, judged with the per-transaction time measured on the board) | - | <= 80 s now; after R4 <= 12 s (rectangle model 6.6-8.5 s over 0-300 us; per-page 7.7-16.2 s) | R4: 6.69-8.67 s (was 73.5-75.4 s); board _ |
| Identical frames sent | - | 0 after R4 | R4: 0 (was 29 per ride hour; 4/s while a button is held at the limit) |
| Core timer ticks, idle with the display off | <= 1 per minute | only the hourly battery sample | 0.017/min |
| All CPU wake-ups without Bluetooth, idle with the display off (model; board: `tick_*` + `wdt_wake`) | <= 4 per minute | - | 3.0/min (the watchdog feed) |
| Core timer ticks, riding | <= 65 per minute | - | 62.4/min (60 + 2.45) |
| All CPU wake-ups without Bluetooth, riding (model) | - | <= 240 per minute after R4 (frames cost 2 interrupts each today) | R4: 338/min (was 333): not met, see 2.6 |
| Core timer ticks, button held / stuck after 60 s | <= 250 / 0 per minute | - | 240 / 0 |
| Button press -> frame (tap) | <= 250 ms | <= 200 ms | design 20 + 150 ms; board _ |
| Reed ISR -> handle latency | <= 5 ms max | <= 1 ms max | board _ |
| One `AppCore::handle`, any event (`h_*` max) | <= 5 ms | - | coast fit step: 3 488 operations at most (core test), about 2.5 ms estimated; board _ (was 128 104 us in one `h_tick` before the fit ran in steps, section 10) |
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
perf: seq=N v=2 up=<s> win_ms=<ms> ev=<n> cmd=<n> tick_p=<n> tick_d=<n> wdt_wake=<n> qhw=<n> lost_total=<n>
perf: seq=N h_reed=n/avg/max h_tick=... h_btn=... (every event type seen) exec=n/avg/max hook_ns=n/avg/max
perf: seq=N reed_lat=n/avg/max btn_frame=n/avg/max render=n/avg/max frames=<n> render_mismatch=<n>
perf: seq=N disp_wr=n/min/avg/max disp_wr_cpu=n/min/avg/max disp_full=n/min/avg/max disp_part=<n> disp_skip=<n> disp_tx=<n> disp_bytes=<n> disp_err=<n> panel_on_ms=<ms> panel_off_ms=<ms> cpu_pm=<permille> stk_app=used/size stk_disp=used/size
```

v=2 since R4: `disp_wr` is one frame sent (its conversion, diff and every device write of it: one
for a rectangle, four for the whole panel in bands of two pages), `disp_full` the frames that
rewrote the whole panel (the clear, the first frame after a wake, the shift, the refresh, a
repair or the frame after a failure), `disp_part` the frames sent as a rectangle, `disp_skip` the
frames not sent because the panel already showed them, `disp_tx` the I2C transactions and
`disp_bytes` the bytes of the accepted writes. `parse_perf.py` reads v=1 and v=2.

Times in microseconds (`hook_ns` in nanoseconds); counters per window. Clock per timed metric:

| Metric | Clock | Why |
|---|---|---|
| `h_*`, `exec`, `render`, `hook_ns` | DWT cycle counter, 64 MHz (15.6 ns) | short spans on the CPU without sleeping; `k_cycle_get_32()` on the nRF52 is the 32 768 Hz RTC (30.5 us steps) and would round them to 0 or 30 us |
| `disp_wr`, `disp_full` | kernel ticks, 32 768 Hz (30.5 us) | the display thread sleeps in WFI during the TWIM transfer (24 ms for the whole panel), and the DWT counter is not guaranteed to count while the core sleeps: a DWT time could under-report exactly this number |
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
   Need the display: `disp_wr`, `disp_full`, `disp_part`, `disp_skip`, `disp_tx`, `disp_bytes`,
   `panel_on_ms`/`panel_off_ms` and `stk_disp` (without a panel the adapter's `start()` fails and it
   sends nothing to the bus and only retries the bring-up every 5 s, so these read 0).
6. With the panel fitted, check the display (R4). `parse_perf.py` prints "driver time per I2C
   transaction" (total `disp_wr` time minus the wire time of `disp_bytes` and `disp_tx` at 400 kHz,
   divided by `disp_tx`): record it; it selects the column of the sensitivity tables in 2.3 and
   2.6. Cross-check with `disp_full`: its average should be the 24.2 ms wire time of a whole panel
   (1072 bytes, 8 transactions) plus 8 times that per-transaction time. If `disp_wr_cpu` (DWT) is
   much smaller than `disp_wr`, the DWT counter stopped in WFI: use `disp_wr` only.
   The bench check of partial updates, over the 80 rpm phase of the second cycle (blocks whose
   window lies in it): `disp_part` about 50-60 per minute (one per cadence change), `disp_full`
   about 1 per minute (the burn-in shift; it is promoted to the whole panel), `disp_skip` low but
   counting while "+" is held at level 16, `disp_err` 0, `disp_bytes / (disp_wr n)` about 70-100
   bytes per frame sent, and "display bus-active time" from parse_perf within the 2.6 column of
   the measured per-transaction time (6.7-8.7 s/hour while riding; the bench reed's cadence is
   steadier than the ride session, so expect fewer rectangles per minute, not more). Look at the
   panel too: no stale digits, no garbage after a tap (the wake frame is whole), the picture
   moves by one pixel once a minute. `parse_perf.py` warns about and drops incomplete or cut
   blocks; a capture with many warnings should be repeated.
7. Fill the blanks of section 2.5 with the median of the blocks and their spread (parse_perf prints
   both), including `hook_ns`. Repeat steps 2-4 once more to state the run-to-run spread.

### 6.1 The display bench checks a to h (the one list)

`tasks/fw3r.md` (R4) says "bench checks a-h pending". The letters are defined here, once, from step 6 above and
section 7; [`bench-checklist.md`](bench-checklist.md) 6.2 and every other document use the same letters and
point here. Checks c, f, g and h need the capture of steps 1 to 4 (bench image, display fitted); a, b, d and e
need only the panel (d needs the release image).

| | Check | How | Pass |
|---|---|---|---|
| a | Lit from the 3V3 rail, starts reliably, no flicker | power up 10 times (unplug and replug USB) | the display starts every time; steady picture; no flicker |
| b | No stale digits, no garbage after a tap | tap each button 20 times while the cadence changes | digits always right; the first frame after a wake is whole |
| c | The panel takes the partial-update window | watch the cadence and power digits in the 80 rpm phase | only the changed digits redraw; nothing smears; `disp_err` 0 in the capture |
| d | The panel keeps its picture while blanked; the wake rewrites it | release image: press, wait until it is off, press again | no stale or half picture after the wake |
| e | The picture moves one pixel once a minute | stopwatch on a corner of the picture | one step per minute; `disp_full` about 1 per minute in the capture |
| f | Counts in the capture (80 rpm phase of the second cycle) | `parse_perf.py` | `disp_part` about 50 to 60 per minute; `disp_full` about 1; `disp_skip` low but counting while "+" is held at level 16; `disp_err` 0; `disp_bytes` per frame sent about 70 to 100 |
| g | Bus-active time and driver time per transaction | `parse_perf.py` ("driver time per I2C transaction", bus-active s per hour) | 6.7 to 8.7 s per riding hour; record the per-transaction time (the average `disp_full` is about 24.2 ms plus 8 times it) |
| h | DWT cross-check | compare `disp_wr_cpu` with `disp_wr` | similar; if `disp_wr_cpu` is much smaller the counter stops in sleep: use `disp_wr` only |

## 7. What this baseline does not cover

- Every on-board number (section 2.5): no board was used in R2 (the integrator owns it).
- Average current: needs a current meter (PPK2 or similar); the proxies above are not a
  substitute.
- The SSD1306 driver's time per transaction and the TWIM set-up time: the bus model gives 0, 150
  and 300 us; `disp_wr` on the board is the real total, and `parse_perf.py` derives the
  per-transaction time from it (section 6, step 6).
- R4 on a real panel: that the controller takes a column window and repacked rows exactly as the
  driver source says (the simulator and host tests model the RAM; no panel was attached), and
  that the RAM survives the blanked periods (the wake rewrite does not depend on it).
- Bluetooth radio events, SAADC and TWIM interrupts: modelled from the configuration, not counted.
- Host render wall times are proxies; the cost on the Cortex-M4 is the on-board `render`.

## 8. R6: power, CPU and size configuration audit (2026-11-30)

Method: one change at a time against the build before it, same command (`build.sh ble_only <variant> -p`,
NCS v3.4.2, Zephyr SDK 1.0.1), keep or revert. Builds are deterministic (section 2.1), so one build per
attempt is the measurement. No board was used: everything that only the board can show is a bench check
(8.4). This section quotes the linker's `FLASH:` / `RAM:` lines; `size_report.py` differs by a few bytes
(it counts every write-flagged section as RAM, including three small ones in flash).

### 8.1 Baseline (`develop` ad81ce9, after R4 and R7)

| Image | FLASH | RAM | `size_report.py` flash / RAM |
|---|---|---|---|
| release | 182 884 B (22.78 %) | 53 564 B (20.44 %) | 182 872 / 53 577 |
| debug | 287 620 B | 72 564 B | 287 604 / 72 525 |
| bench | 288 328 B | 82 932 B | 288 320 / 82 920 |

Release by area (`size_by_module.py`, flash / RAM in B): SoftDevice Controller + MPSL 56 533 / 10 182,
Bluetooth host 26 633 / 10 190, our app 21 659 / 20 571, our core 18 547 / 0, arch/SoC/nrfx 16 433 / 451,
crypto (CC310 platform) 8 975 / 1 141, kernel 8 872 / 7 951, settings/NVS/flash 8 576 / 842,
libc/libstdc++ 8 207 / 32, other drivers 3 585 / 296, zephyr misc 3 189 / 1 451, display driver 1 527 / 6,
I2C 1 017 / 407. Our modules (flash / RAM): app spine 2 922 / 11 088, app ble 5 884 / 968, app store
2 979 / 2 292, app display 2 248 / 5 696, app power 1 954 / 88, app reed 1 540 / 117; core app_core 4 422,
ui_model 2 608, screen_render 2 568, coast 1 830, button 1 408.

Thread stacks (configured size; each has a 128 B MPU guard on top, the size
`CONFIG_MPU_STACK_GUARD_MIN_SIZE_FLOAT` needs with FPU sharing): app 3 072, main 2 048, interrupt 2 048,
system work queue 2 048, display 2 048, Bluetooth RX 1 024, MPSL work 1 024, Bluetooth TX processor 768,
idle 320. Static buffers: SDC memory pool 5 250, display engine 3 496 (two 1 kB frame slots, the page
frame/shadow, state), AppCore 3 296, the event queue 3 072 (32 x 96 B), AppThread 1 400 (its CommandQueue:
32 x 32 B), CC310 mutex slab 1 280 (64 mutexes, fixed in nrfxlib), store adapter 1 116, HCI RX pool 1 036,
journal bytes 512, I2C concat buffer 257.

### 8.2 Attempts

| # | Idea | Baseline -> result (release FLASH / RAM, B) | Verdict | Why |
|---|---|---|---|---|
| 1 | `CONFIG_CBPRINTF_FP_SUPPORT=n` in `release.conf` (55ef7cb) | 182 884 / 53 564 -> **178 136 / 53 564 (-4 748 flash)** | **kept** | `CONFIG_FPU=y` made it default to y, which picked `PICOLIBC_IO_FLOAT` (`__d_vfprintf` + `__dtoa_engine`); the choice now falls to `PICOLIBC_IO_LONG_LONG`. Nothing formats a float: no `%f/%e/%g/%a` in `firmware/app/src` or `firmware/core/src`; release has no console and no log; the remaining `snprintk` users (`main.cpp` boot summary, Bluetooth host address/UUID strings) print integers. Debug and bench keep float printf (not battery images). |
| 1b | `CONFIG_CBPRINTF_NANO=y` on top of 1 | 178 136 -> 177 440 (-696) | reverted | 0.4 % for a formatter with fewer conversions under code we do not own (settings keys, host strings): not worth a wrong string with 18 kB left under the soft budget. |
| 2 | Event queue entries: `PackedEvent` (time, type, 4 payload bytes = 16 B) instead of the 96 B `Event`; a queued Boot (tests only: `main()` hands Boot to the core directly) keeps its payload in one side slot (420bd1b) | 178 136 / 53 564 -> **178 424 / 51 132 (+288 flash, -2 432 RAM)** | **kept** | 32 x 80 B of RAM; the reed ISR copies 16 B into the queue instead of 96. Guards: `src/event_pack.h` static_asserts the entry size (16), every payload (<= 4 B, align <= 4), the union offsets and the last `EventType` (a new type fails the build until it is checked); host test `test_event_pack.cpp` round-trips every type; simulator test `spine: test_boot_payload_through_the_compact_queue` (the Boot payload arrives whole, a second Boot while the slot is taken is dropped and counted, the slot is free after the take). |
| 2b | Boot out of the `Event` union itself (a pointer) | not built | not done | `Event::of(t, Boot)` temporaries are stored in session scripts and posted from many tests; a pointer would dangle. Attempt 2 gets the same RAM without changing the core's API. |
| 2c | `CommandQueue` capacity 32 -> the measured maximum | not built | not done | No measurement of the most commands one event produces exists (Boot emits many: journal records, battery, advertising, display); an overflow drops commands. 32 x 32 B = 1 kB is not worth that risk without a counter. `Command` is 32 B only because `ArmTimer` holds a `uint64_t` (8-byte alignment): 4 B x 32 = 128 B possible, an API change for too little. |
| 2d | Display frame buffers | - | not done | R4 reviewed it (section 3, "Drop a 1 kB buffer"): the page frame is the diff shadow and both mailbox slots are needed so the app thread never waits. |
| 3 | Thread stacks to >= 2x the measured high-water mark | - | **not done: no measurement** | No on-board high-water mark exists yet (2.5 `stk_app` / `stk_disp` and the thread analyzer lines are blank; S3). native_sim stacks are not the Cortex-M4's. Bench check R6-6 gives the numbers. |
| 4 | Regulators and clocks | - | audit, no change | `zephyr.dts`: REG1 `regulator-initial-mode = DCDC` (set by the board's `xiao_ble_common.dtsi`, restated by the overlay); REG0 `okay` with no mode (reset = LDO; the XIAO powers the chip in normal-voltage mode from its 3.3 V regulator, so REG0 is bypassed); nothing enabled beyond the board definition. `.config`: `CLOCK_CONTROL_NRF_K32SRC_XTAL=y` (LFXO 32 768 Hz) with `K32SRC_50PPM` / `ACCURACY=50`, the conservative default (no LFRC calibration timer). A tighter setting would shorten the receive windows slightly, but the board's crystal tolerance is not documented: left at 50 ppm. `CLOCK_CONTROL_MPSL=y`: HFXO is requested by MPSL for the radio; none of our drivers requests it (QSPI asks for HFCLK192M only on nRF53, `nrf_qspi_nor.c`; TWIM, SAADC, GPIO, WDT need no HFXO); USB requests it in debug images only. |
| 5a | Unused peripheral: RNG (`&rng` disabled in the overlay, 1b56551) | 178 424 / 51 132 -> **177 656 / 51 004 (-768 flash, -128 RAM)** | **kept** | The release image instantiated gpio0/1, adc, clock, crypto (CC310), **rng**, wdt, flash controller, i2c1 + ssd1306, qspi + p25q16h, bt_hci_sdc. The entropy source is CryptoCell (`zephyr,entropy = &cryptocell`), which the SoftDevice Controller uses (`nrf/subsys/bluetooth/controller/hci_driver.c`, `DT_CHOSEN(zephyr_entropy)`); the RNG instance had no user and ran the RNG at boot to fill its pools. |
| 5b | CryptoCell platform (8.2 kB flash, 1.1 kB + the 1.3 kB mutex slab of RAM) | chosen entropy -> `&rng`: size unchanged | not possible by configuration | `NRF_CC3XX_PLATFORM` stays selected by nrf_security and the controller. Not pursued: it is the controller's random source. |
| 5c | UART, SPI, I2C0, PDM, IMU, USB, QSPI, SAADC | - | audit, nothing to do | Release compiles no UART (`SERIAL=n`; uart0 disabled in the overlay), no SPI (`CONFIG_SPI` unset; the board's spi2 node has no driver), no i2c0/PDM driver (board `xiao_ble`, not `xiao_ble/nrf52840/sense`: no IMU or microphone nodes), no USB stack (`USB_DEVICE_STACK_NEXT=n`). QSPI flash: deep power-down at boot (`power.init_early()`, `has-dpd`), never touched again. SAADC: `nrfx_saadc` enables the peripheral per conversion and disables it at END (`nrfx_saadc.c`): on only during the boot measurement and the 5-sample bursts. The Sense board's IMU (supply from P1.08) and microphone (supply from P1.10) get no power: neither pin is configured, both stay in the reset state (input, buffer disconnected); bench check R6-5. The 1200 baud touch needs the USB stack, so it exists in debug and bench only; a release image reaches the bootloader by the 10 s two-button gesture or a double RESET. |
| 6 | Tickless idle and periodic wake-ups | - | audit, no change | `TICKLESS_KERNEL=y`; on the nRF52 the idle thread sleeps in System ON (WFI) with the RTC running; Zephyr has no deeper power states on this SoC, so `CONFIG_PM` is not needed. Periodic sources in a release image, from the sources: the app thread's 20 s watchdog-feed timeout (3/min idle), the 1 Hz `ArmTick` while riding, the reed adapter's 1 Hz sample only while the magnet rests on the reed, the watchdog adapter's 1 s uptime refresh only in the first 12 s after boot, the boot summary work once at 5 s (rescheduled only in debug builds), advertising (1022.5 ms slow, 20 ms for 30 s after a start). No LFRC calibration (LFXO). This matches the 2.4 model. The simulator cannot list wake-up sources (native_sim time is not the RTC); the 2.4 host model stays the reference. |
| 7a | LTO (`CONFIG_LTO=y` + `CONFIG_ISR_TABLES_LOCAL_DECLARATION=y`) | 178 424 -> 166 132 (-12 292 flash), RAM unchanged | reverted (not adopted) | A large gain, but there is no flash pressure (22 % used, 18 kB under the soft budget), the SDC/MPSL libraries are prebuilt anyway, and a whole-program compiler change cannot be verified without the board. With LTO the `rodata` output section carries the W flag, so `size_report.py` reports it (6.9 kB) as RAM; the linker's `RAM:` line is right. Recipe if flash ever runs short: those two lines in `release.conf`, then the full bench checklist. |
| 7b | `-O2` for the whole release image (`CONFIG_SPEED_OPTIMIZATIONS=y`) | 178 424 / 51 132 -> 220 048 / 51 260 (+41 624 flash) | reverted | Over the 192 kB soft budget, and no evidence that the CPU matters (about 3.7 events/s while riding, each a few tens of microseconds; on-board `h_*` pending). `-O2` for the core alone (`target_compile_options`) gave an identical image (Zephyr's `-Os` comes later on the command line); not pursued. |
| 7c | Stack canaries (`CONFIG_STACK_CANARIES=y`) | 178 424 / 51 132 -> 180 624 / 51 136 (+2 200 flash, +4 RAM, a load and compare per protected function) | not adopted, cost stated | Release keeps `HW_STACK_PROTECTION` (the MPU guard on every stack: catches a stack running into the next region), the Bluetooth host asserts (`BT_ASSERT=y`, without messages) and the fault fingerprint; `CONFIG_ASSERT=n` (the core does not assert, it handles every input). Canaries would also catch a local buffer overrun inside a frame; no code of ours writes a stack buffer with an untrusted length. Open question (8.5). |
| 8a | Peripheral latency 4 as an option, default off (3c1aaa0) | release unchanged (178 424 / 51 132; `.config` latency 0) | **kept (switch only)** | `CONFIG_XBIKE_BLE_PERIPHERAL_LATENCY_4` (Kconfig.xbike, default n) is now the only way to change the requested latency: it sets `CONFIG_BT_PERIPHERAL_PREF_LATENCY` (no longer set in `prj.conf`; Zephyr's default is 0), and a static_assert rejects setting the Zephyr symbol directly (checked: that build fails). With y the `.config` has latency 4 and the image builds. Model: 3.4-3.7x fewer connection events while connected (`apple-ble-compliance.md`); the current is bench check H9. |
| 8b | Controller TX power, PHY, buffers | - | audit, no change | TX power 0 dBm: fixed by the compliance doc (advertised as TX Power Level). PHY: 2M supported, the peripheral starts no PHY update (`BT_AUTO_PHY_PERIPHERAL_NONE`), a central's 2M request is accepted (less air time per packet). Buffers: justified in `prj.conf` (3 links x 2 notifications); the host event pool (10 x 68 B) is the default; nothing measured shows waste. The controller library is the peripheral-only variant. |
| 9 | Charge current option, default today's (74a310b) | release unchanged (178 424 / 51 132); with y 178 488 (+64) | **kept (switch only)** | `CONFIG_XBIKE_CHARGE_CURRENT_100MA` (default n: P0.13 never driven, about 50 mA). y drives P0.13 LOW from an EARLY init: about 100 mA (Q14, `docs/findings.md`). Literal pin numbers, so `check_p014.py` proves it is not P0.14 (passes). |

### 8.3 Result

| Image | Before R6 (FLASH / RAM) | After R6 | Delta |
|---|---|---|---|
| release | 182 884 / 53 564 | **177 656 / 51 004** | **-5 228 flash (-2.9 %), -2 560 RAM (-4.8 %)** |
| debug | 287 620 / 72 564 | 286 968 / 70 004 | -652 / -2 560 |
| bench | 288 328 / 82 932 | 287 668 / 80 372 | -660 / -2 560 |

Release after R6 by area: SDC/MPSL 56 533 / 10 182, Bluetooth host 26 633 / 10 190, our app 21 939 / 18 095,
our core 18 547 / 0, arch/SoC/nrfx 16 405 / 451, crypto 8 233 / 1 071, libc/libstdc++ **3 459** / 32 (was
8 207); the event queue buffer is **512** B (was 3 072). `size_by_module.py` still lists `__l_vfprintf`
(1 158 B, picolibc's integer printf) under "printf with floating point" because it matches every `vfprintf`;
no float printf is left.

### 8.4 Bench checks (R6)

| # | Check | How | Pass |
|---|---|---|---|
| R6-1 | Idle current of the release image | PPK2 on the battery input, release image, display asleep, no Watch, 5 min after boot | within the 5.6 budget (10-30 uA plus the display's sleep current): confirms DC/DC, LFXO, QSPI deep power-down, no USB, IMU and microphone unpowered |
| R6-2 | Event queue with 16-byte entries | bench image, perf block over two cycles (section 6) | `lost_total` 0, `qhw` <= 16, `reed_lat` as before, cadence on the Watch as before; boot as before (Boot is handled directly) |
| R6-3 | RNG disabled | release image, connect the Watch and nRF Connect | advertising and connections as before; the address unchanged (it comes from FICR) |
| R6-4 | Charge current option | USB current meter, partly empty cell: release default, then `CONFIG_XBIKE_CHARGE_CURRENT_100MA=y` | default about 50 mA, option about 100 mA (95.6-107.4 mA); Q14 decided 2026-12-02: y is now the default |
| R6-5 | Sense IMU and microphone stay off | voltmeter on P1.08 and P1.10 (expect about 0 V), and the R6-1 current | if the idle current is above budget, try P1.08/P1.10 driven LOW in a test image (a pin-map change: the owner decides) |
| R6-6 | Stack high-water marks | debug image, 11 min capture with the thread analyzer lines (section 6, step 4), panel fitted, a Watch connected | every stack <= 75 % (section 4); then size each stack to >= 2x its worst mark and record it here |
| R6-7 | USB cost of a debug image, unplugged | PPK2, debug image on battery, USB unplugged | record it (5.6: about 140 uA with CDC); release is not affected (no USB stack) |
| H9 | Latency 4 | `apple-ble-compliance.md` H9 with `CONFIG_XBIKE_BLE_PERIPHERAL_LATENCY_4=y` | as written there; make it the default only if it passes and the current drops |

### 8.5 What the firmware now does for power

- Regulator: REG1 in DC/DC (board default, restated in the overlay). Clocks: 32.768 kHz crystal (LFXO, 50 ppm
  setting, no calibration timer); the 32 MHz crystal runs only when MPSL asks for it (radio events), and for
  USB in debug images.
- Sleep: tickless kernel; the CPU sleeps in System ON between events. Periodic wake-ups without a rider: the
  20 s watchdog-feed timeout (3/min) and slow advertising (about 59/min, in the controller); riding adds the
  1 Hz tick, two GPIO interrupts per revolution and the display's I2C transactions (2.4, 2.6).
- Peripherals: SAADC on only during conversions; QSPI flash in deep power-down from boot; no UART, SPI, USB,
  PDM, IMU or RNG driver in release; the IMU and microphone supplies (P1.08, P1.10) never driven; LEDs off;
  GPIO edges through PORT/SENSE, not GPIOTE IN channels; the reed pull-up parked while the magnet rests on the
  reed; System OFF below 3.30 V.
- Bluetooth: 0 dBm, 90-120 ms requested, latency 0 (4 behind `CONFIG_XBIKE_BLE_PERIPHERAL_LATENCY_4`, H9),
  peripheral-only controller library.
- Size: release 177 656 B flash, 51 004 B RAM. Charging: about 50 mA at that time (100 mA behind
  `CONFIG_XBIKE_CHARGE_CURRENT_100MA`; since Q14 was decided on 2026-12-02 100 mA is the default).
- Open questions for the owner: stack canaries in release (+2.2 kB, 7c); LTO if flash
  ever runs short (7a).

## 9. R5: the new look of the screens (2026-11-30)

Same commands as section 2 (`perf_host.sh`, deterministic sessions; `build.sh ble_only release -p`), before = `develop`
2eb2a86 (after R6), after = the R5 branch. What changed: rounded tabular numerals and a caption face instead of the
5 x 7 font and the seven-segment digits, a two-band grid whose medium numbers sit inside two controller pages each,
the boot mark and the "connected" confirmation (`docs/firmware-architecture.md` 5.4).

| Measure | Before | After | Change |
|---|---|---|---|
| `ride_60min`: median / p95 bytes per frame actually sent | 67 / 162 | 62 / 122 | -7 % / -25 % |
| `ride_60min`: bus-active s/hour at 0 / 150 / 300 us per transaction | 6.69 / 7.68 / 8.67 | 6.38 / 7.37 / 8.36 | -4.6 % to -3.6 % (budget was +15 %) |
| `ride_60min`: frames per minute, identical frames skipped | 52.53, 29 | 52.53, 29 | none (the model's redraw rules did not change) |
| `ride_60min`: changed pages per frame median / p95 (cadence and power) | 5 / 6 | 4 / 4 | the medium numbers stay inside pages 2-3 and 5-6 |
| `buttons_5min`: bus-active s/hour 0 / 300 us | 3.81 / 4.72 | 5.34 / 6.24 | +1.5 s/hour of button use: a level step rewrites the large level (5 pages x 47 columns, 122 B median instead of 24) |
| one button held: bus-active s/hour 0 / 300 us | 7.40 / 9.13 | 8.95 / 10.67 | same cause; only while held |
| Render, ride: pixel writes / fill() calls / host ns | 2 057 / 195 / 2 065 | 1 105 / 234 / 2 822 | half the pixels; one fill per horizontal run of a glyph row, so more calls and +37 % host time (still a few tens of us on the board, a guess) |
| Render, worst golden view (`prompt_worst_case`): pixel writes | 6 129 | 3 735 | the core test's bound lowered from 6 500 to 4 000 |
| Release image (`build.sh ble_only release -p`): flash / RAM | 177 656 B / 51 004 B | 180 748 B / 51 129 B | +3 092 B flash (budget 6 kB): 2 290 B of generated glyph tables less the old 5 x 7 font (528 B) and segment tables, plus the new drawing and model code; +125 B RAM (model and view state) |

Bound per one-step change (core test "a change of one step rewrites a small, bounded region", one rectangle of
pages x columns as the panel logic sends it): cadence or power +-1 at most 68 B (2 pages x 34 columns; 20 B when only
the units digit changes), level +-1 at most 235 B (5 pages x 47 columns), at either burn-in offset.

Cost of the motion (bounded, never while idle; the model's `ticks_until_deadline` is `kNoDeadline` once each ends):

| Animation | Frames | Bytes on the bus | Wire time | Core timer wake-ups | When |
|---|---|---|---|---|---|
| Boot mark (1.5 s, dimmed) | 4 (whole panel first, then 3 wipe steps of at most 3 pages x 16 columns) + DisplayPower Dim and Off | at most 1 072 + 3 x 60 + 7 = 1 259 | about 28 ms | 4 | once per power-on (not at a low-battery boot) |
| "Connected" confirmation (2 s) | 3 (check, check and word, marks again), page 0 only, at most 48 columns | at most 3 x 60 = 180 | about 4 ms | 2 | once per Watch subscription while the display is on |
| Celebration (FW3.14, 2 s; hands on the grips) | 9 (8 steps 250 ms apart, then the ride screen again). Changed pages x columns per step, one rectangle, from the golden pictures: ride -> rise 8 x 123, rise -> up 8 x 77, up -> joy A 5 x 115, joy A <-> joy B 8 x 115 (5 times), joy B -> ride 8 x 123 | about 7 x 1 072 (a rectangle of >= 75 % of the panel goes out as the whole panel) + 652 + 611 = 8 767 | about 197 ms | 8 | only when shown: ride screen on top, display on; at most once per 10 minutes |

The ride sessions subscribe the Watch before the display is on, so they contain no confirmation; the session numbers
above are therefore the steady-state cost. Kept.

The celebration costs about the bus time of 8 burn-in shifts, at most 6 times an hour. The ride sessions contain no
grip activity, so the session numbers above do not include it; `test_app_grip.cpp` pins one frame per step and none
between.

FW3.18 (the open numeral 4, 2026-11-30) changed one pinned number of `test_perf_replay.cpp` ("perf baseline:
ride_60min"): the median bytes per frame of the per-page model (harness only, not the product's strategy) 87 -> 88.
Cause: the new strokes of the 4 change different columns when a 4 comes or goes; the same test built with the old
glyph tables gives 87 again. Every other pinned number is unchanged, among them the product's one-rectangle median /
p95 (62 / 122 B) and the bus-active seconds per hour.

## 10. The coast fit in steps (2026-11-30)

Measured on the board (bench image, `perf:` `h_tick` max): one `AppCore::handle(Tick)` took **128 104 us**, every
other Tick about 0.1 ms. Cause, by code reading: `CoastDetector::analyse` ran to completion inside the first Tick 4 s
after the last reed pulse, after every stop of 4 s or more: 16 levels x 26 cost evaluations x (256 + k) integration
steps. While it ran the cooperative app thread handled nothing, and nothing below it ran (Bluetooth host RX, the
system work queue, the display thread).

Change (`docs/firmware-architecture.md` 5.3, "the coast check in steps"): the fit is resumable; each handled Tick does
at most `AppConfig::coast_evals_per_step` = 8 cost evaluations, and while a fit is in progress the core asks for a
`Tick{Deadline}` 256 ticks (7.8 ms) after each step. Results bit-identical to the fit in one go (core tests
`test_coast_steps.cpp`, `test_app_coast_steps.cpp`; `fuzz_coast`).

The cost is counted, not timed (`CoastDetector::last_poll_ops()`: one per integration step, coast interval visited,
capture loop pass and bracket pass), so the bound is deterministic and is a core test:

| Measure | Before | After | How known |
|---|---|---|---|
| Cost evaluations in one handled event | 416 (the whole fit) | at most 8 | core test, every Tick of whole rides (`test_app_coast_steps.cpp`) |
| Operations in one handled event, worst case | 416 x 384 + 416 = 160 160 | at most 8 x 384 + 416 = 3 488 (`max_ops_per_poll(8)`), checked on every step, also of the longest possible coast (126 intervals) | core test (`test_coast_steps.cpp`, "longest coast") |
| Time of that event on the board | 128 104 us measured (`h_tick` max) | **2 946 us measured** (`h_tick` max over 12 one-minute blocks, bench image of `develop` 82784c4, fake reed with stops; a block with a stop shows 52 one-shot Ticks, i.e. the 52 steps ran) | measured on the board |
| Stop found -> result | 0 (same Tick) | 51 gaps of 7.8 ms = 0.398 s in core time (test); on the board each gap starts after its step: about 51 x (7.8 + 2.5) ms = 0.53 s | core test; board estimate |
| Core timer wake-ups per stop | 0 extra | +51 one-shot Ticks (52 steps, the first in the Tick that finds the stop), only after a stop; the 1 Hz Tick may take one of them | core test (`test_app_coast_steps.cpp`) |
| Release image (`build.sh ble_only release -p`): flash / RAM | 180 780 B / 51 132 B | 181 280 B / 51 769 B | +500 B flash; +637 B RAM (512 B captured coast, the search state and the 16 level costs) |

The sessions of section 2.4 have no stop inside their windows (the ride ends with the window), so their numbers do
not change: `test_perf_replay.cpp` pins them and passes unchanged. A ride with a stop every few minutes adds about
51 one-shot Ticks per stop, for example 10 stops per hour: 0.14 per minute on top of 62.4 (budget <= 65).

Other work in a single event, by code reading (not changed here): the render of a changed view (at most 4 500 pixel
writes, section 2.2, tens to a few hundred us), the buttons' catch-up after a late wake (at most about 240 repeat steps
of a held button, well under 1 ms), the UI model's walk over its few timed transitions, and constant-time power,
cadence, trust, battery and journal updates; at boot only, the 64-record journal deserialisation. None comes near
5 ms. The list with bounds is in `docs/firmware-architecture.md` 3.3, "time per event".

Bench check (to add to the integrator's list when the bench is next run): ride, stop for 5 s, and read `h_tick` max in
the next `perf:` block: expected about 2.5 ms (it was 128 ms), and `tick_d` up by about 51 per stop.

### 10.1 On-board confirmation (2026-11-30, bench image of `develop` 82784c4, no panel fitted)

Same method as 2.5 (12 one-minute `perf:` blocks, `tools/fw/parse_perf.py`). Before -> after the stepped fit:

| Counter | 4751ce2 (one-Tick fit) | 82784c4 (stepped fit) |
|---|---|---|
| `AppCore::handle`, tick: max | 128 104 us | **2 946 us** |
| `AppCore::handle`, tick: avg | 868 us | 702 us |
| `AppCore::handle`, reed edge: avg / max | 87.3 / 2 842 us | 92.1 / 2 789 us |
| reed edge ISR stamp -> handle: avg / max | 133 / 213 us | 163 / 244 us |
| one-shot timer Ticks per minute (range) | 1..1 | 1..52 (the 52 steps of one fit) |
| event queue high-water / events lost | 2 / 0 | 2 / 0 |
| CPU busy, permille | 3 (3..6) | 4 (4..6) |
| stack high-water `stk_app` | 1052 / 3072 B | 1052 / 3072 B |
| stack high-water `stk_disp` | 456 / 2048 B | 504 / 2048 B (start-up retries every 5 s, no panel) |

The longest single event on the app thread is now under 3 ms. The remaining ~2.8 ms maxima of reed edges and battery
samples are older and unchanged; they are within the 5 ms budget.

## 11. Typeface A, "Geometric" (2026-11-30)

The owner chose option A of `docs/typography.md`: numerals 22 x 42 and 11 x 18 drawn on their own grids, 5 x 7
captions with tracking and kerning, and the grid of `tools/fw/type_preview.py` (the level and the medium numbers on
one baseline, row 61). Same commands as section 2 (`perf_host.sh`, deterministic sessions), before = `develop`
d24e3c9, after = the typeface A branch. Host ns are medians of 7 repeats of one run each (proxies).

| Measure | Before | After | Change |
|---|---|---|---|
| Render, worst golden view (`prompt_worst_case`): pixel writes / fills / host ns | 3 735 / 313 / 7 553 | 4 248 / 397 / 8 725 | +13.7 % / +27 % / +15.5 % (budget about +20 %); the core test's bound 4 000 -> 4 500 |
| Render, ride: pixel writes / fills / host ns | 1 105 / 234 / 2 761 | 1 319 / 283 / 3 393 | +19 % / +21 % / +23 %: larger numerals and captions (more lit runs) |
| Render, LEVEL? prompt: pixel writes / host ns | 2 268 / 3 859 | 2 538 / 4 680 | +12 % / +21 % |
| Render, INFO: pixel writes / host ns | 295 / 1 724 | 520 / 2 942 | 7-row captions; still the cheapest screen but one |
| `ride_60min`: changed pages per frame median / p95 | 4 / 4 | 6 / 6 | cadence (rows 19-36) and power (rows 43-60) now span three pages each: the design puts them on the level's top and baseline, not on page boundaries |
| `ride_60min`: bytes per frame actually sent, median / p95 | 62 / 122 | 78 / 156 | +26 % / +28 % |
| `ride_60min`: bus-active s/hour at 0 / 300 us per transaction (product logic) | 6.38 / 8.36 | 7.52 / 9.50 | +1.1 s/hour; within the 12 s/hour budget |
| `ride_60min`: per-page model median / p95 bytes; bbox model median / p95 | 88 / 134; 62 / 122 | 123 / 177; 78 / 156 | harness models, same cause |
| `buttons_5min`: pages p95, per-page median bytes, bbox s/hour at 300 us | 6, 163, 5.72 | 7, 142, 6.22 | a level step: six pages at p95 (rows 19-60) |
| `state_riding`: pages per shift frame median | 7 | 8 | the body reaches row 61 after the shift (page 7) |
| Frames per minute, identical frames skipped, wake-ups | 52.53, 29 | 52.53, 29 | none (the model did not change) |
| Demo image (`build.sh ble_only demo -p`): flash / RAM | - | 295 192 B / 70 975 B | glyph tables +244 B (2 110 -> 2 354, `type_preview.py --check`) plus 23 B of spacing tables; release not rebuilt here |

Bound per one-step change (core test "a change of one step rewrites a small, bounded region"): cadence or power +-1
at most 111 B (3 pages x 37 columns; measured worst 102), level +-1 at most 282 B (6 pages x 47 columns; measured
282), the confirmation at most one page of the status part's 71 columns. `test_perf_replay.cpp`'s pinned numbers
were updated to the after column in the same commit. Kept: the owner's choice of face; the extra bus time is about
1 s per hour of riding.

## 12. The ride screen follows each revolution (2026-12-02)

Measured on the bike with `CONFIG_XBIKE_TRACE_RIDE` (27 revolutions): revolution -> next frame with its rpm median
700 ms, p95 3.1 s; the first rpm on the screen 6.3 s after the first revolution, at revolution 3. Cause: `notify()`
set the values the ride screen shows, and it runs only on the 1 Hz Tick. Now every completed revolution while ACTIVE
sets them in its own `handle` (`AppCore::ride_values()`, the one computation for both paths), so the frame of that
handle carries them; the Tick still sets them too (the predictive decay). DECISION: the notifications, the clamp
journal and the trust machine's power samples (P8) stay on the 1 Hz Tick only: one P8 sample per revolution would
start and restart its 30 s and 5 s timers at other moments. The core test `test_app_ride_screen.cpp` pins the CSC
and CPS bytes with their times, and the journal, of a scripted ride (30 to 250 rpm, a level change, a P8 CONFLICT,
a stop) to the digests taken before the change: unchanged.

Same commands as section 2 (`perf_host.sh`, `test_perf_replay.cpp`), before = `develop` 3a18542.

| Measure | Before | After | Change |
|---|---|---|---|
| Revolution -> frame with its rpm (core scenario, 200 revolutions at 72-90 rpm, 0-3 % interval jitter): median / p95 | 427 ms / 1.71 s | 0 / 0 (the same handle) | the panel write is all that is left |
| First rpm on the screen | revolution 3, 1.75 s after the first | revolution 2, 0.75 s after the first | an interval of 3 s or more still shows nothing (Cadence stop timeout) |
| `ride_60min`: frames per hour (per minute) | 3 152 (52.5) | 4 242 (70.7) | +35 %: about one per revolution (81 rpm average); a revolution that leaves cadence and power as shown draws nothing |
| `ride_60min`: identical frames, sent | 29, 0 | 29, 0 | none |
| `ride_60min`: bytes per frame actually sent, median / p95 | 78 / 156 | 78 / 156 | none (the same digits change) |
| `ride_60min`: bus-active s/hour at 0 / 150 / 300 us per transaction (product logic) | 7.52 / 8.51 / 9.50 | 9.59 / 10.91 / 12.22 | **+2.1 / +2.4 / +2.7 s/hour; 300 us is 0.22 s over the soft 12 s budget** |
| Frames per second, core scenarios (jittered, worst case: every revolution a new value), 60 s each at 30 / 90 / 250 rpm | - | 27 / 76 / 252 frames (0.44 / 1.25 / 4.15 per s) | at most one per revolution, Ticks included; core test bound 5 per s |
| Core timer Ticks, ride | 59.98 + 2.45 per minute | 59.98 + 2.45 per minute | none: no timer is added |

The budget of section 4 is soft and judged with the per-transaction time measured on the board (`board _`): met up
to 150 us per transaction, 0.22 s (1.8 %) over at 300 us. `test_perf_replay.cpp` pins the after column and keeps the
`<= 12 s` guard on the 150 us column. Owner decision pending: accept the soft overrun for a cadence that is no longer
up to a second late, or have the board's per-transaction time measured first.

### 12.1 Measured on the bike (2026-12-02)

The same check before and after section 12, on the real bike: the breadboard prototype, the debug build with
`CONFIG_XBIKE_TRACE_RIDE`, and the reed through 1 kOhm to D0. The latency is from a closing reed edge to the next
display frame with a non-zero cadence.

| Build | Revolutions | Median | p95 | First number on screen |
|---|---|---|---|---|
| Before (3a18542, values on the 1 Hz tick) | 27 | 700 ms | 3.1 s | revolution 3, 6.3 s after the first |
| After (aa0ace1, values on each revolution) | 43 | 6 ms | 1.19 s | revolution 2, 6 ms after it |

The p95 tail after the change comes from revolutions whose values did not change, which send no new frame, and from
the slow start and stop. The owner's account matches: the screen comes on at the first revolution and the numbers
at the second.

The bus-time budget: `ride_60min` now models 10.91 s/hour at 150 us per transaction, or 12.22 s/hour at 300 us,
which is 0.22 s over the soft 12 s. DECISION: the overrun is accepted. It is under 0.01 % of the hour on a bus that
is otherwise idle, against a latency gain the rider sees on every revolution. The board's perf line puts the median
partial frame at about 3.6 ms for 5 transactions (`disp_wr`, `disp_tx`), so a transaction there is well under
300 us.
