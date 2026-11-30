# xbike

**Get an exercise bike that Apple doesn't know about into Apple Health and Fitness+ — with real cadence and power.**

A coin-sized board (Seeed XIAO nRF52840, about 10 EUR) taps the reed switch of an
[inSPORTline Xbike Max](https://www.insportline.eu/) with a Y adapter. The bike's own console keeps working.
To an Apple Watch the board looks like a standard Bluetooth cycling sensor, so the Watch records cadence and
power in every Indoor Cycle workout. The bike cannot measure its resistance level, so you tell the device the
level with **two buttons** and a small **display** on the device, next to the resistance knob. No iPhone app,
no cloud, no account, no hub.

[![firmware](https://github.com/andmev/xbike/actions/workflows/firmware.yml/badge.svg)](https://github.com/andmev/xbike/actions/workflows/firmware.yml)
[![License: Apache-2.0](https://img.shields.io/badge/license-Apache--2.0-blue.svg)](LICENSE)

> **Status: work in progress.** The firmware runs on the board, and an Apple Watch shows cadence from the bench
> build (simulated pedalling). The display and buttons are the next stage. Nothing has been tested on the bike
> yet, and there is no release yet. See [the roadmap](#roadmap).

## How it works

```
 bike console ◄──┐
                 ├── Y adapter ── reed switch at the flywheel
 XIAO nRF52840 ◄─┘
   │  Bluetooth LE: Cycling Speed & Cadence + Cycling Power
   │   ▲  ▲
   │   │  └── two buttons "+" / "−" (resistance level 1–16)
   │   └───── 0.96" OLED display (level, cadence, power, battery)
   ▼
 Apple Watch ──► Apple Health / Fitness+
```

- **Cadence** comes straight from the reed switch.
- **Power** is computed from cadence and the resistance level, using a brake model measured on the real bike
  with coast-down runs ([findings](docs/findings.md)). The bike has no level sensor, so you turn the knob and
  press "+" or "−" on the device to match; the display always shows the level in use. The firmware
  cross-checks it against how fast the flywheel coasts down ([accuracy](docs/coast-accuracy.md)).
- **Battery:** a 1500 mAh LiPo; the design target is at least a month per charge.

## What is in this repository

| Path | What |
|---|---|
| [`firmware/`](firmware/) | The firmware: hardware-free C++17 core with host tests, and the Zephyr application ([README](firmware/README.md)) |
| [`docs/firmware-architecture.md`](docs/firmware-architecture.md) | Architecture, key decisions, 70+ catalogued corner cases, test strategy |
| [`docs/build-guide.md`](docs/build-guide.md) | Step-by-step hardware build for beginners, with a [wiring diagram](docs/wiring.svg) |
| [`docs/bench-checklist.md`](docs/bench-checklist.md) | One-page desk checklist for the first bring-up of the release candidate: soldering checks, flashing, first light, Watch, hardware checks |
| [`docs/findings.md`](docs/findings.md) | What was measured on the bike: Bluetooth behavior, brake model, power table, the Apple Home experiment and the design decision |
| [`tools/fw/`](tools/fw/) | Firmware tooling: UF2 safety checker, power-table, golden-data and screen-glyph generators, mutation testing, performance-capture parser |
| [`tools/hil/`](tools/hil/) | Hardware-in-the-loop bench (second board as a pulse generator) |
| [`tools/mac/`](tools/mac/) | macOS Bluetooth tools and the measurement scripts used for the findings |
| [`tools/x1-home/`](tools/x1-home/) | Virtual Matter device from the Apple Home experiment (optional track) |
| [`tasks/`](tasks/) | The plan and the task list with acceptance criteria |
| [`reports/`](reports/), [`research_notes/`](research_notes/) | Background research with sources |

## Quick start (developers)

Nothing is installed on your machine except a container runtime. On macOS:

```bash
brew install container            # Apple Container
firmware/scripts/test.sh          # core unit tests, sanitizers, coverage gate
firmware/scripts/lint.sh          # clang-tidy and cppcheck over the core (zero findings)
firmware/scripts/build.sh ble_only   # firmware build; first run downloads the pinned SDK (~3 GB)
```

On Linux, use Docker with the same image; the CI workflow shows the exact commands
([`.github/workflows/firmware.yml`](.github/workflows/firmware.yml)). Details: [`firmware/README.md`](firmware/README.md).

## Hardware

- Seeed XIAO nRF52840 (the plain or the Sense variant)
- 0.96" SSD1306 OLED display, 128×64, I2C (4 pins: GND, VCC, SCL, SDA)
- Two 12×12 mm tactile buttons
- Single-cell LiPo with a protection circuit (1500 mAh used here), soldered last
- 1 kΩ resistor, two male-to-female jumper wires for the Y adapter, wire, heat-shrink

Follow [`docs/build-guide.md`](docs/build-guide.md). **Read the battery safety rules first**: a reversed LiPo
destroys the board instantly, and a shorted one is a fire hazard.

## Roadmap

| Stage | Content | State |
|---|---|---|
| FW0 | Toolchain in a container, test harness, CI, bootloader protection, golden data, Apple Home experiment | done |
| FW1 | Core logic, test-first: debounce, crank counters, cadence, Bluetooth codecs, power model, battery, level trust, coast-down check, app core | done |
| FW2 | Board adapters and the Bluetooth product; cadence on an Apple Watch from the bench build | done |
| FW3 | Display and two buttons, tested on the desk from USB (level from buttons, screens, power on the Watch) | implemented and simulator-tested (51 golden screens); the desk run on a board is next ([bench checklist](docs/bench-checklist.md)) |
| FW4 | On the bike: Y adapter, real reed switch, comparison with the console, real rides, enclosure | planned |
| FW5 | Battery soldered last, sleep current, first release | planned |
| Optional | The level also settable from Apple Home and Siri (Matter over Thread) | parked; not on the way to the first release |

Task details: [`tasks/todo.md`](tasks/todo.md).

## Will it work with another bike?

Probably, if the bike has a reed switch or another once-per-revolution contact you can reach. Cadence works as
is. Power needs a brake model for your bike: the measurement method and scripts are in
[`docs/findings.md`](docs/findings.md) and [`tools/mac/experiments/`](tools/mac/experiments/). Reports from
other bikes are very welcome — see [CONTRIBUTING](CONTRIBUTING.md).

## Contributing, security, license

- [CONTRIBUTING.md](CONTRIBUTING.md) — how to build, test and send changes
- [SECURITY.md](SECURITY.md) — how to report a vulnerability
- [CHANGELOG.md](CHANGELOG.md) and [releases](docs/releasing.md)
- Licensed under [Apache-2.0](LICENSE). Third-party notices: [NOTICE](NOTICE).

This is an independent hobby project. It is not affiliated with or endorsed by inSPORTline, Apple, Seeed Studio
or Nordic Semiconductor. Apple Watch, Apple Home, Apple Health and Fitness+ are trademarks of Apple Inc.
You modify your equipment at your own risk.
