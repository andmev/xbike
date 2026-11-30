# Changelog

All notable changes to this project are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the project uses
[Semantic Versioning](https://semver.org/) (see [docs/releasing.md](docs/releasing.md)).

## [Unreleased]

### Changed
- Firmware: the coast-down level check no longer stops the app thread for about 128 ms after every stop. The fit
  runs in steps of 8 model evaluations (about 2.5 ms each, estimated), one every 7.8 ms, so buttons, reed events
  and Bluetooth are handled in between; the result comes about 0.4 s after the stop is found and is bit-identical
  to before. A level change by button during those 0.4 s drops that coast's result, as during the coast itself;
  confirming the level already in use does not.
- Design decision (2026-11-29): the resistance level is entered **on the device with two buttons and shown on a
  0.96" OLED display** (SSD1306, I2C), instead of through Apple Home. Matter over Thread was the riskiest part
  (size, coexistence with Bluetooth, idle current). It moves to an optional, parked track and is not on the
  way to the first release; the Apple Home experiment result stays valid. The build guide and the wiring diagram
  are rewritten for the new order of work: display and buttons on the desk first, then the bike, the battery
  last. See `docs/findings.md`.

### Added
- Display hardening before first light (review A-E): a panel that does not answer at start-up (absent, loose wire,
  slow power-up) is tried again every 5 s instead of being given up until reboot, and comes up with the current
  screen; the panel gets 100 ms after power-up (`ready-time-ms`); internal pull-ups on SDA and SCL while the bus
  is active (the module's pull-ups are still expected for 400 kHz); a pending power-off reaches the panel even
  during the 5 s back-off, so System OFF never leaves it lit. Debug and bench images print a second boot-summary
  line every 60 s (display found / not found / disabled with error and retry counts, the serial number, the
  controller's TX power; the Bluetooth address is read from the stack). Bench checklist corrected (fallback flash
  command, checks that relied on lost start-up lines, the RNG address check, the way back from the bootloader,
  power-on pixels, buttons do not wake from System OFF, two hardware unknowns). Perf ledger: the first on-board
  capture (no panel) and what the one 128 ms tick is (the coast analysis after a 4 s stop, an open risk).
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
- Display and two buttons: SSD1306 adapter, button adapter, UI state machine and screen renderer in the core (51
  golden screens, boot mark, 2 s CONNECTED confirmation), the level shown and set on the device, Cycling Power sent
  by the product build; the release image is 180 780 B of flash and 51 132 B of RAM.
- Quality gates: `firmware/scripts/lint.sh` (clang-tidy, cppcheck), libFuzzer targets (`fuzz.sh`), a mutation-testing
  sample, stricter compiler warnings; build image `xbike-fw:3`.
- Options, both off by default: `CONFIG_XBIKE_BLE_PERIPHERAL_LATENCY_4` (peripheral latency 4) and
  `CONFIG_XBIKE_CHARGE_CURRENT_100MA` (charge at about 100 mA instead of about 50 mA; open question Q14).
- Low battery at boot (3.30 to 3.50 V): three red LED blinks replace the green boot flash; the LOW BATTERY screen
  is shown.

### Not yet
- The firmware has been run on the board only on the bench (boot, Bluetooth, cadence on an Apple Watch from
  simulated pedalling). The display and button firmware is implemented and tested in simulation, but has not been
  run on a board yet (the desk run is `docs/bench-checklist.md`); nothing has been tested on the bike.
  Matter integration is parked. No flashable release exists yet.
