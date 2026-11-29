# FW2 status (board adapters, "BLE only" product) — resume from here after an interruption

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
| FW2.3 | BLE adapter: CSC, CPS, Battery, Device Info, advertising, fixed address | on-board check later | running |
| FW2.5 | battery adapter (SAADC, P0.14 LOW, charge status) + adc_emul test, LED | on-board check later | running |
| FW2.7 | settings store: level, journal, crash data; diagnostics characteristic | no | queued |
| FW2.8 | watchdog, reset reason, safe mode, low-battery boot check | on-board check later | queued |
| FW2.9 | pulse generator firmware + HIL runner + Mac BLE check tool | second board | merged (untested on boards) |
| FW2.1 🧑 | first flash: blink, console, double-RESET returns to bootloader | yes | waiting for board |
| FW2.4 🧑 | experiment X3 with the Watch | yes | waiting |
| FW2.6 🧑 | sleep current (X6) | yes | waiting |
