# Testing commands

Run only what matches the files you changed. CI runs everything.

| You changed | Run |
|---|---|
| `firmware/core/**` | `firmware/scripts/test.sh` |
| `tools/fw/**` | `firmware/scripts/dev.sh --no-ncs pytest tools/fw/tests -q` and `sh tools/fw/tests/test_flash.sh` |
| `firmware/core/data/**` or generators | `python3 tools/fw/gen_power_table.py --check`, `python3 tools/fw/gen_golden.py --check` (inside `dev.sh --no-ncs`) |
| `firmware/app/**` | `firmware/scripts/build.sh ble_only` (UF2 check included) and the simulator tests in `firmware/app/tests` |
| `firmware/core/**` or `firmware/app/tests/host/**`, static analysis | `firmware/scripts/lint.sh` (clang-tidy and cppcheck, zero findings; CI runs it); `firmware/scripts/test_app_host.sh` for the app host tests |
| input handling of the core (targets `fuzz_reed`, `fuzz_ui`, `fuzz_coast`, `fuzz_journal`, `fuzz_app_core`, `fuzz_grip`) | `firmware/scripts/fuzz.sh 20 <target>` (a short run; CI runs 60 s per target) |
| a mutation gate failure (CI job `mutation`) | `firmware/scripts/dev.sh --no-ncs python3 tools/fw/mutate.py --files <file> --max-per-file 12 --seed 1` (CONTRIBUTING.md) |
| screen look (`screen_render`, fonts) | `XBIKE_UPDATE_GOLDEN=1` rewrites the 51 golden images (`firmware/README.md`); review `docs/screens.png` |
| `tools/hil/**` | `firmware/scripts/dev.sh --no-ncs pytest tools/hil/tests -q` |
| `tools/x1-home/**` | `npm test` inside a `node:22-slim` container |

Do not run coverage for the whole tree or every configuration locally; push and watch CI
(`gh run watch <id> --exit-status`). A test that times out while other suites run is not a bug until it also
fails alone.
