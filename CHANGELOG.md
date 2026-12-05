# Changelog

All notable changes to this project are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the project uses
[Semantic Versioning](https://semver.org/) (see [docs/releasing.md](docs/releasing.md)).

## [Unreleased]

### Changed

- Docs: project history added; README, plan, build guide, bench checklist and todo brought up to date with v1.0.0.

## [1.0.0] - 2026-12-02

First stable release. Since 1.0.0-rc.1 the device has been built on a perfboard (XIAO soldered directly, 1500 mAh
LiPo) and checked on hardware running from the battery without USB.

### Changed

- Charge current is now about 100 mA by default (open question Q14 decided on 2026-12-02): `CONFIG_XBIKE_CHARGE_CURRENT_100MA`
  defaults to y and drives P0.13 LOW. `n` keeps the old 50 mA. Charging was confirmed on hardware (`charging 1`).
- `firmware/scripts/flash.sh` is more robust: after the bootloader drive is found it waits up to about 5 s until
  the drive answers, then tries the copy up to 3 times, 2 s apart. A copy right after the drive mounted failed once
  on 2026-12-02; a retry a few seconds later worked.

### Added

- Build variant `batdemo` (`firmware/scripts/build.sh ble_only batdemo`): a debug build that lowers every battery
  reading by 100 mV per minute since boot, so the battery warning, the LOW BATTERY screen and the shutdown can be
  seen on hardware without draining the cell. Test only; a release build refuses the option. LOW BATTERY was
  shown on hardware with it.

### Known limitations

- Sleep current is not measured (no microamp meter): the target of 30 uA or less when idle is an estimate, so the
  battery life per charge is not yet known. Battery reading accuracy against a multimeter is recorded in
  `docs/releasing.md`.
- The limitations of 1.0.0-rc.1 that are not about the battery still apply (see below): no full 30-minute
  workout and no pause over 10 minutes tested on the perfboard, coast-down check accuracy not measured on real
  rides, only the inSPORTline Xbike Max is modelled, no heart rate from the grips, Apple Home and Matter parked.

## [1.0.0-rc.1] - 2026-12-02

Release candidate for 1.0.0. Verified on the bike with USB power. The final 1.0.0 follows once the battery
checks in `docs/releasing.md` are done on hardware.

First release. A XIAO nRF52840 with a display and two buttons that gives an Apple Watch cadence and power from an
inSPORTline Xbike Max. Tested on a breadboard prototype on the bike and at the desk; see "Known limitations".

### Added
- Resistance level 1-16 set with two buttons and shown on a 0.96" SSD1306 OLED (128x64, I2C). The ride screen
  shows the level, rpm, watts, the Bluetooth link and the battery. All screens are in
  [docs/screens.png](docs/screens.png).
- Typeface A (rounded geometric numerals) on the display, chosen and approved on the device
  ([docs/typography.md](docs/typography.md)). The numeral 4 keeps its counter.
- Cadence and power to the Apple Watch (and other clients) as a standard Bluetooth cycling sensor: Cycling Speed
  and Cadence, Cycling Power, Battery and Device Information. Power comes from cadence and the level with the
  brake model measured on the bike.
- The device wakes on the first pedal turn and starts advertising after two revolutions; the screen comes on at
  the first revolution and the numbers show from the second. Each revolution updates the screen (median 6 ms from
  the reed edge to the frame on the bike, was 700 ms).
- Grip-touch celebration: taking hold of the grips plays a short two-hands animation, at most once per 10
  minutes. Nothing about the grips is shown as a pulse or sent anywhere.
- Battery level on the screen and over Bluetooth; LOW BATTERY screen, three red LED blinks at boot below 3.50 V
  and power-off below 3.30 V (implemented and simulator-tested; see limitations).
- Coast-down level check: after a stop the firmware compares how the flywheel coasted with the level in use and
  asks CHECK LEVEL when they disagree. It runs in small steps, so buttons and Bluetooth are never blocked.
- Boot mark (the xbike wordmark) and a 2 s CONNECTED confirmation when the Watch connects.
- INFO screen (both buttons held 2 s): firmware version, battery millivolts, reset reason, last 4 digits of the
  Bluetooth address.
- Update gesture: both buttons held 10 s (the display counts down from 5) restarts into the UF2 bootloader. A
  double press of RESET works as well.
- Power-unknown policy: when the level cannot be trusted (conflict, safe mode) no Cycling Power value is sent and
  cadence continues, so the Watch never records an invented 0 W.
- With no stored level the device uses level 1 and computes power from it; the first "+" gives 2.
- Diagnostics: a read-only Bluetooth service with status, firmware version and an event journal
  ([docs/diagnostics.md](docs/diagnostics.md)); reset reason, watchdog and crash record kept across resets.
- Release images (`ble_only`) with a UF2 safety check that cannot touch the bootloader; the firmware reports the
  tag as its version (Device Information and the INFO screen).
- Engineering: hardware-free C++17 core with host tests, sanitizers, fuzz targets, mutation sample and static
  analysis; hardware-in-the-loop bench (pulse generator); nRF Connect SDK v3.4.2 pinned in a container; CI.
- Options, both off by default: `CONFIG_XBIKE_BLE_PERIPHERAL_LATENCY_4` and `CONFIG_XBIKE_CHARGE_CURRENT_100MA`.

### Fixed
- Reed contact bounce on the nRF52840: one pedal pass gave two edges 90-120 ms apart and the level was read in
  the interrupt, so closures were misread. The line is now read after it settles (trace:
  `tools/hil/data/reed-trace-2026-12-02-breadboard.log`).
- The same bounce on the buttons: the level is read after the line settles, not in the interrupt.
- Cadence and power on the screen were up to a second late (values were set on the 1 Hz tick); each revolution
  now sets them.
- The coast-down fit no longer stops the app thread for about 128 ms after a stop (steps of 8 evaluations, max
  tick 128 ms to 2.9 ms on the board).
- A celebration that is not shown no longer uses up the 10-minute cooldown.
- A display that does not answer at start-up is retried every 5 s instead of being given up; a pending
  power-off reaches the panel, so System OFF never leaves it lit.
- A device that boots already in a warning state now signals it.

### Changed
- The stock console is no longer needed and no Y adapter is used: the reed goes through 1 kOhm to D0 and GND, and
  the device provides the pull-up itself (and switches it off while a magnet rests on the reed). Hand-grip board
  on D6/D7 is optional and used only for the celebration.
- The level is set on the device, not through Apple Home. Matter over Thread moved to a parked optional track
  (decision 2026-11-29, `docs/findings.md`).

### Known limitations
- Battery operation is not verified on hardware: no battery is fitted yet. Battery reading, charging, the low
  battery path and the sleep current (target 30 uA or less when idle) are not measured. Run the first rides on USB
  power.
- Not yet tested on the bike over a full workout: a 30-minute Indoor Cycle workout, a pause longer than 10
  minutes, and the comparison of cadence with the console. The prototype is a breadboard; there is no enclosure.
- The coast-down level check is built from 95 recorded coast-downs and simulator-tested; its accuracy on real
  rides is not yet measured.
- Apple Home and Matter are parked: not part of this release.
- Only the inSPORTline Xbike Max is modelled. Another bike needs its own brake model for power.
- Heart rate from the grips is not provided (no usable signal).

[Unreleased]: https://github.com/andmev/xbike/compare/v1.0.0...HEAD
[1.0.0]: https://github.com/andmev/xbike/compare/v1.0.0-rc.1...v1.0.0
[1.0.0-rc.1]: https://github.com/andmev/xbike/releases/tag/v1.0.0-rc.1
