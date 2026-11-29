# Changelog

All notable changes to this project are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and the project uses
[Semantic Versioning](https://semver.org/) (see [docs/releasing.md](docs/releasing.md)).

## [Unreleased]

### Added
- Firmware core library (`firmware/core`): debounce, crank counters, cadence estimator, CSC and Cycling Power
  codecs, power model, Home level mapping, battery state, coast-down level estimator, level trust state
  machine, activity and advertising policy, diagnostic journal, and `AppCore` with full-ride scenario tests.
- Build and test environment in a container; nRF Connect SDK v3.4.2 pinned by commit.
- UF2 safety checker and a flash layout that keeps the bootloader untouched.
- Brake model and power table measured on the bike; golden test data from 95 recorded coast-downs.
- Apple Home experiment: the level is exposed as a Matter Thermostat (setpoint 1–16).
- CI: core tests with sanitizers and coverage gate, Python tools, firmware build.

### Not yet
- Board adapters (reed input, Bluetooth, battery), Matter integration. No flashable release exists yet.
