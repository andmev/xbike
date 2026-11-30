# Fuzzing the core (FW3R package R3)

`firmware/scripts/fuzz.sh [seconds] [target...]` builds the libFuzzer targets in `firmware/core/fuzz/` with
clang `-fsanitize=fuzzer,address,undefined` and `_GLIBCXX_ASSERTIONS` and runs them in parallel; any crash,
sanitizer report, invariant violation or timeout fails. `XBIKE_FUZZ_COVERAGE=1` then replays each target's
corpus through a coverage build. CI runs every target for 60 s.

| Target | What it drives | Invariants |
|---|---|---|
| `fuzz_reed` | Debounce, Crank, Cadence: arbitrary edges, clock jumps, time going backwards | counters move by one per revolution, the 16-bit counter is the 32-bit one mod 2^16 (R6), cadence finite and within 0..250 rpm (R4), 0 after the stop timeout (R7) |
| `fuzz_ui` | Buttons, UiModel, render: edges, activity, pulses, statuses, time jumps; any view at any offset | level 0..16, brightness Off iff screen Off, shift inside the 2 x 2 square, no write outside the frame (U29), at most 4 events per call and none dropped, deadlines that advance |
| `fuzz_coast` | CoastDetector: arbitrary pulse streams and configurations | every result self-consistent (kind, reason, level bracket, intervals), never NaN (P9) |
| `fuzz_journal` | Journal::deserialize and the store adapter's value codec: arbitrary bytes | round trips, a rejected journal is empty, decoded values within their documented ranges |
| `fuzz_app_core` | the whole AppCore through the scenario Sim (`app_core_driver.h`) | cadence never blocked, no command-queue overflow, no deadline in the past |
| `fuzz_grip` | GripTouch (`grip_driver.h`): level reports, polls, resets, clock jumps, time going backwards, odd configurations, celebrations confirmed or not | Touched and Released alternate and match `touched()`, celebrate only with a Touched and exactly when none was confirmed within the cooldown, no deadline while not touched |

## Results

Ten-minute runs per target (R3, 4 CPUs of the container): `fuzz_reed` 119 M executions, `fuzz_journal` 407 M,
`fuzz_ui` 545 k, `fuzz_coast` 440 k, `fuzz_app_core` 72 k. No finding in the core. `fuzz_app_core` found two
defects of the test harness (the scenario Sim miscounted a pulse around a restart into the bootloader); both
inputs are in `firmware/core/test/data/fuzz/app_core_v1/` and replayed by `test_fuzz_regressions.cpp` with
the decoding they were found with (`run_app_core_v1`); `crash-9e63f04c` still fails on the Sim before its fix.
`fuzz_grip` (CI, 60 s) found a defect of its own invariant: it measured the cooldown from the input's start
tick, which GripTouch never sees when the clock goes back before the first call; it now uses the grip's clock
(`firmware/core/test/data/fuzz/grip/crash-ecc8b106`, also a seed).

**Throughput of `fuzz_app_core`.** An input simulates the device pulse by pulse and Tick by Tick. The driver
now caps simulated time per operation (idle <= 70 s, bursts <= 3.5 s) and ends a ride after 60 s without a
pulse instead of 10 min (the same states, a tenth of the Ticks). Same seeds, fresh corpus, 120 s, one
process: 175 -> 354 executions per second. The rest is the cost of AppCore, the Sim and the sanitizers per
event.

**Coverage reached** (60 s runs from the committed seeds, `XBIKE_FUZZ_COVERAGE=1`; of the core code linked
into each target, plus `store_codec.cpp` for `fuzz_journal`):

| Target | Lines | Branches |
|---|---|---|
| `fuzz_reed` | 97.1 % | 96.7 % |
| `fuzz_ui` | 99.5 % (93.2 % after the screens redesign) | 93.9 % (86.3 %) |
| `fuzz_coast` | 98.5 % | 98.6 % |
| `fuzz_journal` | 67.7 % | 59.9 % |
| `fuzz_app_core` | 86.1 % | 78.7 % |

After the screens redesign `fuzz_ui` also drives `on_boot()` and `ble_subscribed` and renders the Boot
screen and both animations; a 60 s run reached the boot mark in 19 072 of 50 834 inputs and the CONNECTED
confirmation in 2 634 (printed at exit, `fuzz_ui reach:`).

`fuzz_journal` links the whole journal module (budget, crash loop, packing) but drives only the decoders;
`fuzz_app_core` does not reach the optional Home track (it boots the product, `matter_enabled = false`) and
rarely the 10 s bootloader gesture combined with a full queue.

## When the fuzz job fails

See CONTRIBUTING.md, "When a quality gate fails": reproduce, commit the input under
`firmware/core/test/data/fuzz/<target>/` (replayed by `test_fuzz_regressions.cpp`, so it fails first), fix.
