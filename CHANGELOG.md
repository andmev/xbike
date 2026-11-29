# Changelog

All notable changes to this project are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the project uses
[Semantic Versioning](https://semver.org/) (see [docs/releasing.md](docs/releasing.md)).

## [Unreleased]

### Changed
- Design decision (2026-11-29): the resistance level is entered **on the device with two buttons and shown on a
  0.96" OLED display** (SSD1306, I2C), instead of through Apple Home. Matter over Thread was the riskiest part
  (size, coexistence with Bluetooth, idle current). It moves to an optional, parked track and is not on the
  way to the first release; the Apple Home experiment result stays valid. The build guide and the wiring diagram
  are rewritten for the new order of work: display and buttons on the desk first, then the bike, the battery
  last. See `docs/findings.md`.

### Added
- Firmware core library (`firmware/core`): debounce, crank counters, cadence estimator, CSC and Cycling Power
  codecs, power model, Home level mapping, battery state, coast-down level estimator, level trust state
  machine, activity and advertising policy, diagnostic journal, and `AppCore` with full-ride scenario tests.
- Build and test environment in a container; nRF Connect SDK v3.4.2 pinned by commit.
- UF2 safety checker and a flash layout that keeps the bootloader untouched.
- Brake model and power table measured on the bike; golden test data from 95 recorded coast-downs.
- Apple Home experiment: the level is exposed as a Matter Thermostat (setpoint 1–16).
- CI: core tests with sanitizers and coverage gate, Python tools, firmware build.

- Zephyr application for the XIAO nRF52840: event queue and app thread around the core; reed input on the
  low-power GPIO SENSE path; Bluetooth CSC, Cycling Power, Battery, Device Information and a read-only
  diagnostics service; battery measurement with the divider pin guarded; settings storage on NVS; watchdog,
  reset reason and a retained crash record. Release and debug build variants.
- Hardware-in-the-loop bench: pulse-generator firmware for a second board and Mac-side check tools.

### Not yet
- The firmware has been run on the board only on the bench (boot, Bluetooth, cadence on an Apple Watch from
  simulated pedalling). The display and button firmware is not written yet; nothing has been tested on the bike.
  Matter integration is parked. No flashable release exists yet.
