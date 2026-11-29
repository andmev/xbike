# Testing commands

Run only what matches the files you changed. CI runs everything.

| You changed | Run |
|---|---|
| `firmware/core/**` | `firmware/scripts/test.sh` |
| `tools/fw/**` | `firmware/scripts/dev.sh --no-ncs pytest tools/fw/tests -q` and `sh tools/fw/tests/test_flash.sh` |
| `firmware/core/data/**` or generators | `python3 tools/fw/gen_power_table.py --check`, `python3 tools/fw/gen_golden.py --check` (inside `dev.sh --no-ncs`) |
| `firmware/app/**` | `firmware/scripts/build.sh ble_only` (UF2 check included) and the simulator tests in `firmware/app/tests` |
| `tools/hil/**` | `firmware/scripts/dev.sh --no-ncs pytest tools/hil/tests -q` |
| `tools/x1-home/**` | `npm test` inside a `node:22-slim` container |

Do not run coverage for the whole tree or every configuration locally; push and watch CI
(`gh run watch <id> --exit-status`). A test that times out while other suites run is not a bug until it also
fails alone.
