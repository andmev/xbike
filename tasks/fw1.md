# FW1 status (core modules, TDD) — resume from here after an interruption

Integration branch: `claude/plan-knob` (pushed to `develop`). Each package: implementer subagent in its own worktree,
merged here, `firmware/scripts/test.sh` run once after each merge. Max three at a time.

| Package | Modules | Batch | Status |
|---|---|---|---|
| FW1.1 | debounce, crank | 1 | merged |
| FW1.3 | csc_codec, cps_codec | 1 | merged |
| FW1.4 | power_model | 1 | merged |
| FW1.2 | cadence | 2 | merged |
| FW1.5 | home_level_map (Thermostat setpoint ↔ level) | 2 | merged |
| FW1.6 | battery | 2 | merged |
| FW1.7 | coast (level estimate from coast-downs) | 3 | merged |
| FW1.8 | level_trust | 3 | merged |
| FW1.9 | activity, adv_policy | 3 | merged |
| FW1.10 | journal, app_core + scenarios | 4 (after all) | merged |

Notes for later stages:
- FW2.3 (BLE adapter): Zephyr stops connectable advertising when a link is established; `adv_policy` reports no change on a connect below max, so the adapter must restart advertising itself after a connect.
- `debounce`: dead time counts from the last ACCEPTED closing; a sustained 86 ms noise train would pass every second closing. Revisit once pulses per revolution are known (T0.5).
- FW1.10 decisions to confirm with Andrii (marked `// DECISION:` in `app_core.cpp`): hourly battery sample when idle; only watchdog/fault resets count towards safe mode; Matter init failure behaves as ble_only; level cleared on Matter factory reset.
- Not implemented yet: counting 5 slow RESET presses for a Matter reset (belongs to FW3.3).
- Coast record A_L01_T2 is cut off by the 8 s recording window (fake stop); kept in the set, refused by the estimator.
