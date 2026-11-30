# Contributing

Thanks for looking. Bug reports, measurements from other bikes, documentation fixes and code are all welcome.

## Ground rules

1. **Cadence must never break.** Whatever a change does to the display, the buttons, power or battery
   handling, a reed pulse must still reach the Watch. The scenario tests check this property; keep it that way.
2. **Never touch the bootloader region.** The flash layout in `firmware/app/boards/xiao_ble.overlay` and
   `tools/fw/check_uf2.py` protect the UF2 bootloader at `0xF4000`. A board with a wiped bootloader needs a
   debug probe to recover. Changes to the layout are not accepted without a very good reason.
3. **The SDK version is pinned.** nRF Connect SDK v3.4.2 is what the firmware is built and tested on, and
   the last line with Thread and Matter on the nRF52840 (needed only by the optional Apple Home track).
   Do not bump `firmware/west.yml` above v3.4.x.
4. **Logic lives in `firmware/core`**, which has no Zephyr includes and is developed test-first. Zephyr code in
   `firmware/app` only translates hardware to events and executes commands.
5. **Tests first.** A bug found on hardware becomes a failing test before it is fixed.

## Setup

Everything runs in a container; nothing is installed on the host. See [`firmware/README.md`](firmware/README.md).

| Check | Command |
|---|---|
| Core unit tests, sanitizers, coverage gate (95 % lines, 90 % branches) | `firmware/scripts/test.sh` |
| Python tools | `firmware/scripts/dev.sh --no-ncs pytest tools/fw/tests -q` |
| Firmware build + UF2 safety check | `firmware/scripts/build.sh ble_only` |

Run only the tests for what you changed while working; CI runs everything on the pull request.

## Sending a change

1. Fork, and branch from `develop` (the default branch). `main` only receives releases.
2. Keep a pull request to one topic. Add or update tests. Update the docs your change makes untrue.
3. Commit messages: a short imperative subject (`core: reject implausibly short crank intervals`), then why.
4. Open the pull request against `develop` and fill in the template. CI must be green.
5. By contributing you agree that your work is licensed under [Apache-2.0](LICENSE).

## When a quality gate fails

- **The fuzz job found an input.** Download the `fuzz-artifacts` artefact of the run, reproduce it locally
  with `firmware/scripts/fuzz.sh` (or run `firmware/core/build/fuzz/fuzz/<target> <file>` inside
  `firmware/scripts/dev.sh --no-ncs`), commit the input under `firmware/core/test/data/fuzz/<target>/` (it is
  replayed by `test_fuzz_regressions.cpp`, so it fails first), then fix the code (or the harness, if the
  invariant was wrong) and say which in the commit message.
- **The mutation gate moved.** The `mutation` job runs a fixed sample (`--max-per-file 12 --seed 1`). A new
  survivor after your change usually means a missing test: run
  `firmware/scripts/dev.sh --no-ncs python3 tools/fw/mutate.py --files <your file>` and read
  `firmware/core/build/mutation/report.md`. Write the test, or, if the mutant cannot change behaviour, add it
  with its reason to `docs/mutation-report.md`. Changing the code changes the sample, so the score can move
  either way; lower `--min-score` in `.github/workflows/firmware.yml` only with that note, and raise it when
  the score rises.
- **Lint.** Fix the finding, or suppress it at the line (`NOLINTNEXTLINE(check)`, `cppcheck-suppress`) with
  the reason in a comment.

## Code style

- C++17, no heap, no exceptions, no RTTI in firmware code. Time is passed in as 64-bit ticks; modules never
  read a clock themselves. Warnings are errors (`-Wall -Wextra -Werror -Wconversion`).
- Python tools: standard library only, compatible with Python 3.9.
- Generated files (`firmware/core/gen/`, `firmware/core/test/data/`) are changed through their generators in
  `tools/fw/`; CI checks they are up to date.
- Documentation is in English. Say what was measured and what is an assumption.

## Reporting measurements from another bike

Open an issue with the "Bike report" template: bike model, where the reed switch is, pulses per pedal
revolution, the idle voltage on the sensor line, and, if you ran them, the coast-down data files.

## Hardware safety

LiPo cells can catch fire when shorted, reversed or overcharged. Do not publish or follow instructions that
bypass the cell's protection circuit. Never solder with the battery or USB connected.
