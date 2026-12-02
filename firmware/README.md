# Xbike bridge firmware

Firmware for the Seeed XIAO nRF52840 bridge. Architecture: [`docs/firmware-architecture.md`](../docs/firmware-architecture.md).
Tasks: [`tasks/todo.md`](../tasks/todo.md).

## Nothing is installed on macOS

Every compiler and tool runs in a Linux container started with [Apple Container](https://github.com/apple/container)
(`brew install container` is the only host requirement). The Nordic SDK lives in a container volume, not in the Mac's file system.

| Thing | Where | Remove with |
|---|---|---|
| Image `xbike-fw:3` (Ubuntu 24.04, clang 18, clang-tidy, cppcheck, cmake, west 1.4.0, Zephyr SDK 1.0.1 ARM toolchain) | Apple Container image store | `container image delete xbike-fw:3` |
| Volume `xbike-ncs` (west workspace: nRF Connect SDK v3.4.2, ccache, build trees; about 3 GB) | Apple Container volume | `container volume delete xbike-ncs` |

## Commands (run from macOS)

| Command | What it does |
|---|---|
| `firmware/scripts/test.sh` | core unit tests with ASan + UBSan and the coverage gate (95 % lines, 90 % branches) |
| `firmware/scripts/test_app_host.sh` | host tests of the Zephyr-free adapter logic (`app/tests/host`) with ASan + UBSan and the same coverage gate |
| `firmware/scripts/lint.sh` | static analysis of the core and the Zephyr-free app helpers: clang-tidy (`firmware/.clang-tidy`) and cppcheck; any finding fails |
| `firmware/scripts/fuzz.sh [seconds] [target...]` | libFuzzer targets in `core/fuzz/` (default 60 s each, in parallel); crashes land in `core/build/fuzz/artifacts/`, reproduce with `core/build/fuzz/fuzz/<target> <file>` |
| `firmware/scripts/dev.sh --no-ncs python3 tools/fw/mutate.py [--files X] [--max-per-file N] [--seed S] [--jobs J]` | mutation testing of the host-tested code; report in `core/build/mutation/report.{md,json}`, results in [`docs/mutation-report.md`](../docs/mutation-report.md) |
| `firmware/scripts/dev.sh --no-ncs pytest tools/fw/tests -q` | tests of the Python tools |
| `firmware/scripts/build.sh ble_only [debug\|release\|bench]` | builds one configuration and variant (default `release`), checks the UF2, prints flash/RAM use, writes `firmware/out/ble_only-<variant>.uf2` (and `.dts`) |
| `firmware/scripts/test_zephyr.sh [suite]` | Zephyr-level tests (L2): every ztest suite in `app/tests/` built for `native_sim/native/64` and run in the container |
| `firmware/scripts/flash.sh firmware/out/ble_only-release.uf2` | re-checks the UF2 and copies it to the board; see "Flashing" below for the automatic bootloader entry and `--wait` |
| `firmware/scripts/perf_host.sh [--json /repo/firmware/out/x.json]` | host performance baseline: render cost per golden view, display traffic and partial-update potential, wake-ups per state ([`docs/perf-ledger.md`](../docs/perf-ledger.md)) |
| `firmware/scripts/dev.sh --no-ncs python3 firmware/scripts/size_by_module.py <zephyr.elf>` | flash and RAM by area and by our module, largest symbols, surprises (reads `zephyr.map` next to the ELF) |
| `firmware/scripts/dev.sh` | a shell inside the container, in the west workspace |

Screen golden images (`core/test/data/screens/*.pbm`): after an intended change of the look, rewrite them with `firmware/scripts/dev.sh --no-ncs env XBIKE_UPDATE_GOLDEN=1 sh /repo/firmware/scripts/test_core.sh`,
then `firmware/scripts/dev.sh --no-ncs python3 tools/fw/pbm_to_png.py` redraws the contact sheet `docs/screens.png` (and 4x PNGs in `build/screens/`) for review.

The first `build.sh` or `test_zephyr.sh` fetches the SDK into the volume (several minutes). Only one container may use
the `xbike-ncs` volume at a time; `--no-ncs` runs do not mount it and can run in parallel. To work beside another
session, give each its own volume and fewer CPUs: `XBIKE_FW_VOLUME=xbike-ncs-mine XBIKE_FW_CPUS=4 firmware/scripts/build.sh ...`.

## Configurations

A build is a configuration plus a variant, merged over the common `app/prj.conf`:

| File | What it sets |
|---|---|
| `app/prj.conf` | C++17, UF2 output, DT code partition, `CONFIG_SYS_CLOCK_TICKS_PER_SEC=32768` (event times are kernel ticks) |
| `app/ble_only.conf` | `CONFIG_XBIKE_MATTER=n`: reed, BLE, battery, sleep. The current product line: reed, Bluetooth (CSC and Cycling Power), display and two buttons (FW3, implemented and simulator-tested; not yet run on a board). A `full.conf` with Matter would belong to the optional, parked Apple Home track |
| `app/release.conf` | the battery build: no USB stack, no console, no logging, no asserts |
| `app/bench.conf` | `debug` plus `CONFIG_XBIKE_BENCH_FAKE_REED=y` and the grips (`CONFIG_XBIKE_GRIP=y`, FW3.14: hold both grips during the scripted ride for the celebration): a scripted fake reed (`src/adapters/reed_fake.cpp`) for a board with nothing wired to the reed pin. Repeats 20 s idle, 60 s at 60 rpm, 60 s at 90 rpm, 15 s stop, 120 s at 80 rpm, 30 s idle (310 revolutions per 305 s). Phase changes are logged. Impossible in release (Kconfig dependency on `CONFIG_XBIKE_DEBUG_BUILD` plus a CMake check). Not for a bike. The cycle leaves only 50 s without pulses (30 s + 20 s), less than the 60 s after which the display turns off, so on this variant the display never turns off; test display-off with the release variant. `ble_only` sends Cycling Power since FW3.4 once a level is set, so power is exercised too. |
| `app/probe.conf` | the `probe` variant (`build.sh <config> probe`): `bench` with the grip pulse-board probe (`src/adapters/pulse_probe.cpp`) on D6/D7 instead of the grips as a touch sensor (`CONFIG_XBIKE_GRIP=n`, `CONFIG_XBIKE_PULSE_PROBE=y`; they share the pins). |
| `app/debug.conf` | USB CDC console and log (`CONFIG_XBIKE_LOG_LEVEL_DBG`), asserts, thread analyzer every 60 s, `perf:` counters every 60 s (`CONFIG_XBIKE_PERF_STATS`, parsed by `tools/fw/parse_perf.py`; also in bench, never in release); not for the battery (USB CDC alone costs about 140 uA) |

Application options live in `app/Kconfig.xbike` (also used by the tests): `CONFIG_XBIKE_MATTER`,
`CONFIG_XBIKE_PULSES_PER_REV` (default 1), `CONFIG_XBIKE_REED_PULLUP` (default y: the device's own pull-up, switched off while the magnet rests on the reed;
n for a bike that keeps its console),
`CONFIG_XBIKE_EVENT_QUEUE_DEPTH` (32), `CONFIG_XBIKE_APP_STACK_SIZE` (2048), `CONFIG_XBIKE_APP_THREAD_PRIORITY`
(-9: cooperative, above the Bluetooth host RX thread and the CHIP thread, below the SoftDevice Controller RX thread),
`CONFIG_XBIKE_WDT_FEED_INTERVAL_MS` (20000), `CONFIG_XBIKE_BLE_PERIPHERAL_LATENCY_4` (default n: latency 0; y requests 4, bench check H9) and
`CONFIG_XBIKE_CHARGE_CURRENT_100MA` (default y since Q14 was decided: P0.13 driven LOW, about 100 mA charging; n leaves it undriven, about 50 mA). The display and battery options are in `app/Kconfig.xbike`.

## The application spine (`app/src/`)

- `event_queue.{h,cpp}`: the single `k_msgq`, depth 32, of 16-byte `PackedEvent` entries (`src/event_pack.h`; the core's `xbike::Event` is unpacked on the app thread). `post_event()` / `post_event_from_isr()` never block;
  a full queue drops the event and counts it (`event_queue().lost()`). `now_ticks()` = `k_uptime_ticks()`.
- `app_thread.{h,cpp}`: the only thread that touches `AppCore`: event -> `AppCore::handle` -> commands -> adapters ->
  watchdog feed. `ArmTick` / `ArmTimer` are two `k_timer`s that post `Tick` events.
- `adapters/<name>.h`: one interface per adapter (`ble_cycling`, `home`, `store`, `led`, `power`, `reed`, `watchdog`);
  each header lists the events it posts and the commands it executes. `adapters/<name>_null.cpp` is a logging stub;
  a real adapter replaces its stub's line in `app/CMakeLists.txt`.
- `main.cpp`: start order of architecture 5.6: P0.14 LOW, reset reason, boot battery measurement, store load, the Boot
  event (handled before any radio: below 3.30 V the device goes to System OFF), watchdog and adapters, app thread.

## Pinned versions — do not upgrade

- **nRF Connect SDK v3.4.2**, commit `f0b8ad4c737745efc407b294d99fbc2279ea09a1` in [`west.yml`](west.yml).
  **Never move above v3.4.x**: it is the last SDK line with Thread and Matter on the nRF52840 (needed only by the optional Apple Home track).
- Zephyr SDK 1.0.1 and west 1.4.0 (the versions sdk-nrf v3.4.2 names in `scripts/tools-versions-linux.yml`).
- Board target `xiao_ble`.

## Flash layout and the bootloader

The board is flashed over USB by its UF2 bootloader, which sits at `0xF4000`–`0xFFFFF`. Overwriting it bricks the
board (recovery needs a debug probe). Three guards:

1. [`app/boards/xiao_ble.overlay`](app/boards/xiao_ble.overlay) defines the layout; the linker cannot place code past `0xEAFFF`.
2. [`tools/fw/check_uf2.py`](../tools/fw/check_uf2.py) rejects any UF2 with a block outside `0x27000`–`0xEAFFF`;
   `build.sh` and `flash.sh` always run it and have no skip flag.
3. `tools/fw/tests/test_partitions.py` compares the built devicetree with the table in the architecture document.

## Flashing

`flash.sh [--wait N] [--port /dev/cu.usbmodemXXXX] <file.uf2>` always checks the UF2 first. Then:

1. If the bootloader drive (XIAO-SENSE) is already mounted, it copies the file.
2. Otherwise, if exactly one `/dev/cu.usbmodem*` port exists, it sends the Arduino "1200 baud touch" (open the port
   at 1200 baud, raise and drop DTR; `tools/fw/usb_touch.py`, standard library only) and waits up to 15 s for the
   drive. Our **debug and bench** firmware reacts by restarting into the UF2 bootloader
   (`app/src/adapters/usb_bootloader_touch.cpp`, Kconfig `XBIKE_USB_BOOTLOADER_TOUCH`; it writes `0x57` to the
   GPREGRET register and resets). With two or more ports it touches nothing (one may be another board): pass `--port`.
3. If no drive appears, it says so: press RESET twice quickly, like a mouse double-click. `--wait N` makes the script
   wait up to N seconds for the drive, so you can press RESET meanwhile.

Caveat: the touch works **only while one of our debug/bench builds is running**. A release image has no USB stack, and
the factory firmware answers the 1200 baud touch by entering the bootloader's serial-only mode, which has no drive
(observed). In those cases use the double press of RESET. The bootloader keeps the watchdog fed while it waits, so
there is no time limit for the copy.

## Layout

- `core/` — hardware-free C++17 logic, tested on the host (no Zephyr includes allowed).
- `core/data/`, `core/gen/` — measured brake model and the generated `power_table.h` (`tools/fw/gen_power_table.py`).
- `core/test/data/` — golden power vectors and 95 recorded coast-downs as reed-pulse trains (`tools/fw/gen_golden.py`).
- `app/` — the Zephyr application and its configurations (see above).
- `app/tests/<suite>/` — ztest suites for `native_sim/native/64` (L2), run by `scripts/test_zephyr.sh` and in CI.
