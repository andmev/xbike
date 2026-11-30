# FW3R status: hardening, efficiency and Apple-first polish before first light

Owner's request (2026-11-30): a reference-quality firmware for flashing tomorrow; nothing may let the rider down;
maximum test coverage; efficient use of the processor, with a deep focus on the display; as "Apple-first" as the
platform legitimately allows. Rules for this stage: measure before optimizing (`docs/perf-ledger.md` records every
attempt, kept or reverted); every package is independently reviewed with mutation runs before merge; cadence must
never be blocked.

Integration branch: `claude/plan-knob`, pushed to `develop`. Subagent work comes in by normal merge (all branches
descend from the clean public history). At most three packages at a time; one board, used only by the integrator.

| Package | What | Needs board | Status |
|---|---|---|---|
| R1 | Research: what Apple Watch / iPhone really offer a Bluetooth cycling accessory; Apple's accessory design guidelines; what is and is not legitimate (no imitation of Apple's proprietary pairing) | no | done: `research_notes/Xbike bridge firmware research/apple_integration_2026.md` |
| R2 | Baseline measurements: flash/RAM by module, render cost, bus bytes per frame, wake-ups per state (simulator), and on the board: thread stacks, render time, CPU load | yes | merged (host baseline in `docs/perf-ledger.md`; on-board numbers being captured) |
| R3 | Test hardening: mutation campaign tool over the core, fuzz targets (codecs, coast, journal, UI), static analysis in CI, stricter warnings | no | merged, reviewed: mutation tool (core 94.6 % after the screen-code triage, CI sample gate 90.0), five fuzz targets, clang-tidy + cppcheck, stricter warnings, boot-into-WARNING defect fixed |
| R4 | Display efficiency: partial updates (only changed regions), identical-frame skip, bounded bus time; measured before/after | no (bench check later) | merged, reviewed: ride bus-active 73.5–75.4 → 6.7–8.7 s per hour, median 67 B per frame, identical frames skipped; release 182 884 B flash, 53 564 B RAM; display suite 31/31 (`docs/perf-ledger.md`); bench checks a–h pending |
| R5 | Screens in an Apple-like visual language (rounded digits, calm layout, connection banner and boot mark), golden images | no | merged, reviewed (approve after 5 follow-ups): rounded tabular numerals, level-first ride layout, boot mark, 2 s CONNECTED confirmation; release 180 748 B flash, 51 132 B RAM; ride bus 6.38–8.36 s per hour; owner still to approve the look (`docs/screens.png`) |
| R6 | Power and CPU configuration audit for the nRF52840 (regulators, clocks, unused peripherals, Bluetooth connection parameters, compiler settings), each change measured | partly | merged, reviewed (approve, 8/8 mutations caught): release 182 884 → 177 656 B flash, 53 564 → 51 004 B RAM; latency 4 and 100 mA charge behind options, default off; bench checks R6-1…R6-7, H9, and a Bluetooth check that the disabled RNG peripheral is not needed by the controller (`docs/perf-ledger.md` section 8) |
| R7 | Bluetooth compliance with Apple's guidelines and richer standard services where the Watch uses them | no | merged, reviewed (`docs/apple-ble-compliance.md`; hardware checks H1–H9 pending) |
| R8 | Release candidate: version, checked UF2s, tomorrow's bench checklist | yes | candidate images built and checked from develop 82784c4 (release 181 740 B flash / 51 772 B RAM; all suites, lint, fuzz, mutation and UF2 checks green, CI green); pre-flash integration review done and its findings fixed (display start-up retry, I2C pull-ups, Off during back-off, visible diagnostics, checklist); coast fit split into steps (tick max 128 ms -> 2.9 ms on the board); TX power read per link. On the board without a panel: boots, advertises, retries the display every 5 s. NOT done: anything with the panel and buttons (not soldered yet), Watch checks, version tag `v0.3.0-rc.1` (publishes a GitHub release, waits for the owner) |
