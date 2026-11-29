# FW2 status (board adapters, "BLE only" product) — closed 2026-11-29

> FW2 is finished as far as it can be without a battery and the bike. The project was replanned the same day around
> a display and buttons on the device: continue from `tasks/todo.md`, stage FW3. Open bench checks from this file
> are carried into FW3.9, FW4 and FW5 there. This file stays as the record of how FW2 was integrated.

Integration branch: `claude/plan-knob` (pushed to `develop`). The public repo has a clean history: bring subagent work
over as a patch (`git diff <base>..<branch> | git apply --3way --index`), never with `git merge`. The board is NOT connected yet; everything below
marked "software" is built and tested in the container (xiao_ble build + native_sim tests). Steps marked 🧑 need
Andrii and the board.

Zephyr builds: each subagent uses its OWN SDK volume (`XBIKE_FW_VOLUME=xbike-ncs-<pkg>`, `XBIKE_FW_CPUS=4`),
because a volume can be mounted by one container at a time. Delete those volumes after merging.

| Package | What | Needs board | Status |
|---|---|---|---|
| FW2.0 | app spine: event queue, app thread, command dispatch, adapter interfaces, Kconfig, debug/release confs, simulator test harness | no | merged |
| FW2.2 | reed adapter (GPIO PORT/SENSE) + gpio_emul test | on-board check later | merged (simulator); board check pending |
| FW2.3 | BLE adapter: CSC, CPS, Battery, Device Info, advertising, fixed address, diagnostics service | on-board check later | merged (host tests); board check pending |
| FW2.5 | battery adapter (SAADC, P0.14 LOW, charge status) + adc_emul test, LED | on-board check later | merged (simulator); board check pending |
| FW2.7 | settings store on NVS: level, journal, crash data; diagnostics wiring | on-board reboot check later | merged (simulator) |
| FW2.8 | watchdog 60 s, reset reason, retained crash record, slow-RESET counter | on-board check later | merged (simulator) |
| FW2.9 | pulse generator firmware + HIL runner + Mac BLE check tool | second board | merged (untested on boards) |
| FW2.1 🧑 | first flash: blink, console, double-RESET returns to bootloader | yes | waiting for board |
| FW2.4 🧑 | experiment X3 with the Watch | yes | waiting |
| FW2.6 🧑 | sleep current (X6) | yes | waiting |

Open decisions (owner):
- E8: the charger's safety timer (about 10 h) ends before a 1500 mAh cell is full at the default 50 mA, and also at
  100 mA. Options: drive P0.13 LOW for 100 mA and accept a second charge cycle (replug USB), or keep 50 mA.
- Battery warning LED: three red blinks once, not repeated.
- Appearance value 0x0484 (cycling power sensor) vs 0x0483 (cadence sensor): settle in experiment X3.
- `adv_policy` stops advertising at 2 connections, so the third link (reserved for Matter commissioning) is never
  offered over this path; revisit in FW3.

Bench checks waiting for the board: see the "unverified" lists in the FW2.2, FW2.3 and FW2.5 commit messages and
`tools/hil/README.md`.

Follow-ups in the core (all done):
- DONE: journal record SettingsProblem (14) for `StoredState.flags`.
- DONE: crash fingerprint as CrashPc (15), CrashLr (16), CrashFaultHigh (17).
- DONE: JournalSuppressed (18) written when a new budget window opens (no extra flash writes beyond that one record).

CI note: on the new public repository `push` events do not start the `firmware` workflow (cause unknown);
runs are started with `gh workflow run firmware.yml --ref develop`.
