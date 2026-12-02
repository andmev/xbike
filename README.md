# xbike

**A coin-sized Bluetooth sensor that gives an Apple Watch cadence and power from an inSPORTline Xbike Max.**

[![firmware](https://github.com/andmev/xbike/actions/workflows/firmware.yml/badge.svg)](https://github.com/andmev/xbike/actions/workflows/firmware.yml)
[![release](https://img.shields.io/github/v/release/andmev/xbike?include_prereleases)](https://github.com/andmev/xbike/releases)
[![License: Apache-2.0](https://img.shields.io/badge/license-Apache--2.0-blue.svg)](LICENSE)

![All screens of the display](docs/screens.png)

A Seeed XIAO nRF52840 reads the bike's reed switch (one pulse per pedal revolution). To an Apple Watch it looks
like a standard Bluetooth cycling sensor, so every Indoor Cycle workout records cadence and power. The bike cannot
measure its resistance level, so you tell the device the level with **two buttons**; a **0.96" OLED display** shows
it next to the knob. No iPhone app, no cloud, no account, no hub.

## Features

- Level 1-16 set with two buttons and shown on the display; level 1 if none was ever set.
- Cadence and power on the Apple Watch (Cycling Speed and Cadence and Cycling Power services). Power is computed
  from cadence and the level with a brake model measured on the bike ([findings](docs/findings.md)).
- Wakes on the first pedal turn; the screen shows the numbers from the second revolution.
- Coast-down level check: after a stop the device compares the flywheel's coast with the level you set and asks
  CHECK LEVEL if they disagree ([accuracy](docs/coast-accuracy.md)).
- When the level cannot be trusted, no power value is sent (cadence continues), so Health never gets an invented
  0 W.
- Battery level, LOW BATTERY screen, boot mark, CONNECTED confirmation, INFO screen.
- A short hands-up celebration when you take hold of the grips (needs the bike's grip board; at most once per 10
  minutes; nothing about the grips is sent).
- Firmware update with no tools: hold both buttons for 10 seconds, copy a file.
- Read-only diagnostics over Bluetooth ([diagnostics](docs/diagnostics.md)).

![The celebration animation, four frames](docs/celebration/sheet.png)

## What you need

| Part | Notes |
|---|---|
| Seeed XIAO nRF52840 (plain or Sense) | the board |
| 0.96" SSD1306 OLED, 128x64, I2C, 4 pins | the display |
| 2 tactile buttons, 12x12 mm | "+" and "-" |
| 1 kOhm resistor | in series with the reed signal |
| Perfboard (or breadboard), wire, heat-shrink | the prototype so far is on a breadboard |
| USB-C cable and a USB power source | power for now |
| LiPo 1S with protection circuit (1500 mAh used here) | optional for now: battery operation is not verified yet |

## Wiring

Display: GND, 3V3, SDA to D4, SCL to D5. Buttons between D1 (+) or D2 (-) and GND. The reed signal goes through
the 1 kOhm resistor to D0, the other reed wire to GND; the device pulls the line up itself. Grip board (optional):
D6 and D7. Step by step, with checks: [`docs/build-guide.md`](docs/build-guide.md); diagram: [`docs/wiring.svg`](docs/wiring.svg).
Note: the guide and the diagram still show the earlier wiring with the console and a Y adapter in places; the
wiring above is current. **Read the battery safety rules before fitting a battery**: there is no reverse-polarity
protection.

## Install

1. From [Releases](https://github.com/andmev/xbike/releases) download `xbike-<version>-ble_only.uf2` and `SHA256SUMS`.
2. Check: `shasum -a 256 -c SHA256SUMS`.
3. Connect the board over USB and press RESET twice quickly. A drive named `XIAO-SENSE` (or similar) appears.
4. Copy the `.uf2` onto the drive. The board restarts by itself.

Later updates: hold both buttons for 10 seconds (the display counts down), then copy the new file.

## Pair with the Apple Watch

1. Pedal two revolutions: the device advertises only while you ride.
2. On the Watch: Settings, Bluetooth, Health Devices; choose "Xbike". The display shows CONNECTED.
3. Start an Indoor Cycle workout. To see power, enable it in the workout views (Workout, Workout Views).

## Using it

- Set the knob, then press "+" or "-" until the display shows the same level. The first press after the display
  dims only wakes it.
- Hold both buttons for 2 seconds for the INFO screen (firmware version, battery, reset reason, address).
- Hold both buttons for 10 seconds to restart into update mode.
- The display dims and then turns off when you stop pedalling, and wakes on the next pedal turn or press.

## Status and known limitations

Version 1.0.0 works at the desk and on a breadboard prototype on the bike. Honestly not done yet:

- **Battery operation is not verified**: no battery is fitted, so the battery reading, charging, the low-battery
  path and the sleep current have not been measured. Use USB power.
- A full 30-minute workout, a long pause, and a cadence comparison with the console are still ahead; there is no
  enclosure yet.
- The coast-down check is built from recorded coast-downs; its accuracy on real rides is not yet measured.
- Apple Home and Matter are parked and not part of this release.
- Only the inSPORTline Xbike Max is modelled.

Details: [CHANGELOG](CHANGELOG.md), [`tasks/todo.md`](tasks/todo.md).

## Development

Nothing is installed on your machine except a container runtime (on macOS: `brew install container`).

```bash
firmware/scripts/test.sh             # core unit tests, sanitizers, coverage gate
firmware/scripts/lint.sh             # clang-tidy and cppcheck
firmware/scripts/build.sh ble_only   # firmware build; the first run downloads the pinned SDK (~3 GB)
```

CI runs the full suites ([`.github/workflows/firmware.yml`](.github/workflows/firmware.yml)). Details:
[`firmware/README.md`](firmware/README.md), [`docs/firmware-architecture.md`](docs/firmware-architecture.md),
[`docs/bench-checklist.md`](docs/bench-checklist.md), [`docs/releasing.md`](docs/releasing.md).

| Path | What |
|---|---|
| [`firmware/`](firmware/) | hardware-free C++17 core with host tests, and the Zephyr application |
| [`docs/`](docs/) | architecture, build guide, findings, performance ledger |
| [`tools/`](tools/) | UF2 checker, generators, bench, macOS Bluetooth tools |
| [`tasks/`](tasks/) | plan and task list |

## Will it work with another bike?

Probably, if the bike has a reed switch or another once-per-revolution contact you can reach. Cadence works as
is. Power needs a brake model for your bike: the measurement method and scripts are in
[`docs/findings.md`](docs/findings.md) and [`tools/mac/experiments/`](tools/mac/experiments/). Reports from
other bikes are very welcome — see [CONTRIBUTING](CONTRIBUTING.md).

## Contributing, security, license

- [CONTRIBUTING.md](CONTRIBUTING.md) — how to build, test and send changes
- [SECURITY.md](SECURITY.md) — how to report a vulnerability
- [CHANGELOG.md](CHANGELOG.md) and [releasing](docs/releasing.md)
- Licensed under [Apache-2.0](LICENSE). Third-party notices: [NOTICE](NOTICE).

This is an independent hobby project. It is not affiliated with or endorsed by inSPORTline, Apple, Seeed Studio
or Nordic Semiconductor. Apple Watch, Apple Home, Apple Health and Fitness+ are trademarks of Apple Inc.
You modify your equipment at your own risk.
