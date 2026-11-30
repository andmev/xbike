# Mutation testing of the host-tested firmware code (FW3R package R3)

Line coverage of the core was 99.8 % before this work, yet earlier reviews found behaviour the tests did not
pin. Mutation testing measures that directly: change the code in small ways and see whether a test fails.
This report gives the results of the full campaign (every mutant, no sampling), the tests it led to, and every
mutant that still survives with the reason it is left.

## The tool

`tools/fw/mutate.py` (stdlib Python, unit tests in `tools/fw/tests/test_mutate.py`). Run it inside the
container: `firmware/scripts/dev.sh --no-ncs python3 tools/fw/mutate.py [--files X ...] [--max-per-file N]
[--seed S] [--jobs J] [--min-score P]`. Report: `firmware/core/build/mutation/report.{md,json}`.

- **What is mutated.** Every file under `firmware/core/src` and `firmware/app/src` that a host test binary
  actually compiles or includes (found from the compiler's dependency files, not from a list): 25 core files
  and 12 app adapter files. A file in both suites is mutated against the core tests.
- **Operators.** Relational (`<`/`<=`, `>`/`>=`, `==`/`!=`), arithmetic (`+`/`-`, `+=`/`-=`), increment
  (`++`/`--`), logical (`&&`/`||`), negation removal (`!`), integer constants (0 and 1 swapped, n to n + 1,
  hex and suffixes kept), `true`/`false`, `std::min`/`std::max`, and deletion of single-line assignment,
  increment, call and `return` statements. A lexer blanks comments, string and character literals,
  preprocessor lines and `static_assert(...)` first; `<` and `>` count as comparisons only with spaces on
  both sides (the code style), so template brackets are not touched.
- **Build.** CMake configures each suite once (`compile_commands.json`); the tool then compiles the same
  translation units itself without sanitizers or coverage and with `-O1`, once, into a reusable directory.
  A mutant never touches the source tree: the mutated file is mapped over the original with clang's
  `-ivfsoverlay`, only the dependent units are recompiled, and the binary is relinked. Mutants whose object
  files are byte-identical to the originals are **equivalent (TCE)**: the compiler proved they change nothing.
- **Run.** The doctest binary with `--abort-after=1`, timeout 10 x the baseline run (at least 5 s). A
  hang counts as killed and is recorded as a timeout. A mutant that does not compile is excluded.
- **Sanitizer re-check.** Every survivor is built and run again with ASan, UBSan and `_GLIBCXX_ASSERTIONS`
  (the test build's sanitizers plus bounds-checked `std::array`). Mutants that only read past an array or
  shift by a negative amount survive an unsanitized run by luck; 16 were killed only by this pass.
- **Score** = killed / (killed + survived). Determinism: candidates are listed in source order and sampled per
  file with `random.Random("<seed>:<file>")`, so the same seed and `--max-per-file` give the same mutants.
- **Optimisation level.** `-O1`, measured on coast, button and journal (557 mutants, 3 jobs): `-O1` took 109 s, `-O0` 231 s (one test run 0.32 s against 1.05 s). Scores 91.2 % and 90.3 %: `-O1` proves 4 mutants equivalent by identical objects, and the one kill `-O0` adds is a hang of a side-effect-free endless loop that `-O1` deletes (`coast.cpp:82`, listed below).

## Results

Full campaign, seed 1, all mutants (503 s with 3 jobs on 3 CPUs of the container, sanitizer re-check included).
"Before" is the same campaign on `develop` at the start of R3, "after" is the branch with the tests below.
The "before" run predates the sanitizer re-check (with it, its 16 memory-error mutants would have counted as
killed: about 0.6 points); the "after" run has 4 more mutants because the static-analysis fixes added explicit
`!= 0u` bit tests.

| Module | Mutants | Killed | Survived | No compile | Equivalent (TCE) | Timeouts | Score before | Score after |
|---|---|---|---|---|---|---|---|---|
| `app/src/adapters/ble/ble_address.h` | 65 | 49 | 3 | 13 | 0 | 0 | 94.2 % | 94.2 % |
| `app/src/adapters/ble/ble_logic.cpp` | 107 | 89 | 9 | 9 | 0 | 0 | 89.8 % | 90.8 % |
| `app/src/adapters/ble/ble_logic.h` | 21 | 12 | 9 | 0 | 0 | 0 | 57.1 % | 57.1 % |
| `app/src/adapters/ble/diagnostics.cpp` | 42 | 38 | 4 | 0 | 0 | 0 | 90.5 % | 90.5 % |
| `app/src/adapters/ble/diagnostics.h` | 11 | 11 | 0 | 0 | 0 | 0 | 100.0 % | 100.0 % |
| `app/src/adapters/display/frame_convert.h` | 24 | 23 | 0 | 1 | 0 | 0 | 91.3 % | 100.0 % |
| `app/src/adapters/pulse_probe_math.h` | 105 | 76 | 25 | 4 | 0 | 0 | 73.3 % | 75.2 % |
| `app/src/adapters/pulse_probe_replay.h` | 27 | 24 | 2 | 1 | 0 | 0 | 92.3 % | 92.3 % |
| `app/src/adapters/reed/pullup_policy.cpp` | 42 | 32 | 5 | 3 | 2 | 0 | 86.5 % | 86.5 % |
| `app/src/adapters/reed/pullup_policy.h` | 6 | 4 | 1 | 1 | 0 | 0 | 80.0 % | 80.0 % |
| `app/src/adapters/usb/touch_logic.h` | 14 | 13 | 0 | 1 | 0 | 0 | 100.0 % | 100.0 % |
| `app/src/adapters/watchdog/reset_logic.h` | 97 | 82 | 9 | 5 | 1 | 0 | 90.1 % | 90.1 % |
| `core/src/activity.cpp` | 37 | 27 | 5 | 4 | 1 | 0 | 75.0 % | 84.4 % |
| `core/src/adv_policy.cpp` | 67 | 57 | 1 | 8 | 1 | 0 | 82.8 % | 98.3 % |
| `core/src/app_core.cpp` | 290 | 269 | 11 | 5 | 5 | 4 | 79.6 % | 96.1 % |
| `core/src/app_core_home.cpp` | 25 | 25 | 0 | 0 | 0 | 0 | 96.0 % | 100.0 % |
| `core/src/app_core_ui.cpp` | 74 | 65 | 5 | 4 | 0 | 1 | 68.6 % | 92.9 % |
| `core/src/battery.cpp` | 94 | 82 | 7 | 4 | 1 | 4 | 91.0 % | 92.1 % |
| `core/src/button.cpp` | 103 | 90 | 5 | 7 | 1 | 24 | 91.6 % | 94.7 % |
| `core/src/cadence.cpp` | 29 | 24 | 3 | 1 | 1 | 0 | 85.2 % | 88.9 % |
| `core/src/canvas.h` | 28 | 28 | 0 | 0 | 0 | 0 | 85.7 % | 100.0 % |
| `core/src/coast.cpp` | 209 | 173 | 29 | 7 | 0 | 3 | 80.2 % | 85.6 % |
| `core/src/cps_codec.cpp` | 21 | 11 | 3 | 1 | 6 | 0 | 78.6 % | 78.6 % |
| `core/src/crank.cpp` | 15 | 14 | 0 | 1 | 0 | 0 | 100.0 % | 100.0 % |
| `core/src/csc_codec.cpp` | 6 | 5 | 0 | 0 | 1 | 0 | 100.0 % | 100.0 % |
| `core/src/debounce.cpp` | 21 | 19 | 1 | 1 | 0 | 0 | 95.0 % | 95.0 % |
| `core/src/display_link.cpp` | 17 | 15 | 1 | 1 | 0 | 1 | 81.2 % | 93.8 % |
| `core/src/home_level_map.cpp` | 27 | 20 | 3 | 3 | 1 | 0 | 87.0 % | 87.0 % |
| `core/src/journal.cpp` | 225 | 208 | 4 | 10 | 3 | 1 | 90.6 % | 98.1 % |
| `core/src/level_trust.cpp` | 98 | 91 | 2 | 5 | 0 | 0 | 95.7 % | 97.8 % |
| `core/src/power_model.cpp` | 16 | 12 | 2 | 2 | 0 | 0 | 85.7 % | 85.7 % |
| `core/src/screen_draw.h` | 1 | 1 | 0 | 0 | 0 | 0 | 100.0 % | 100.0 % |
| `core/src/screen_font.cpp` | 119 | 117 | 1 | 1 | 0 | 0 | 48.3 % | 99.2 % |
| `core/src/screen_font.h` | 4 | 3 | 1 | 0 | 0 | 0 | 75.0 % | 75.0 % |
| `core/src/screen_render.cpp` | 271 | 250 | 13 | 6 | 2 | 7 | 93.8 % | 95.1 % |
| `core/src/ticks.cpp` | 6 | 3 | 0 | 2 | 1 | 0 | 100.0 % | 100.0 % |
| `core/src/ui_model.cpp` | 212 | 185 | 5 | 21 | 1 | 27 | 90.5 % | 97.4 % |
| **total** | 2576 | 2247 | 169 | 132 | 28 | 72 | **84.8 %** | **93.0 %** |

**Core: 84.5 % before (294 survivors), 94.6 % after (102 survivors: 77 equivalent, 25 accepted, below).**

App adapter logic: 86.2 % before (72 survivors), 87.1 % after (67 survivors, not addressed here, below).

Killed only by the sanitizer re-check: 16. Timeouts (hangs) count as killed: 72.

## Tests added

All in `firmware/core/test` (62 test cases, all green on the original code; the mutants they were written
for are killed in the final campaign). Corner-case IDs from
`docs/firmware-architecture.md` section 7 where one applies.

| File | What it pins |
|---|---|
| `test_activity.cpp` | restart after idle needs two fresh pulses even when the start window exceeds the idle timeout; two pulses with the same timestamp pair up |
| `test_adv_policy.cpp` | B11 a third link beyond the limit changes nothing, dropping back to the limit stays Off; DisconnectAll once per set of links, again for new links or a new ride; the link count saturates at 255; the deadline is 0 after the Fast window |
| `test_button.cpp` | U5 repeat phase after a slightly late and an exactly-one-period-late poll (no catch-up) |
| `test_cadence.cpp` | R4 an interval one tick shorter than 250 rpm is ignored |
| `test_canvas.cpp` | the fill hook counts exactly the pixels written; nothing for fills beside the panel or empty fills |
| `test_coast.cpp` | P5 identical pedalling intervals are a reference and an estimate's reason is kOk; one interval alone has no reference, also right after a reported coast; a pulse exactly one stop timeout later starts afresh; the 10 % steadiness boundary from both sides |
| `test_display_link.cpp` | D14 `power_off` on a full queue reports failure and is retried |
| `test_journal.cpp` | `at()` past the newest record is all zeros (also in a wrapped ring); clamps at exactly 15 and 255; the reserved header byte; an empty journal deserializes; deserializing into a wrapped ring keeps order; S2 the crash-loop rotation |
| `test_level_trust.cpp` | `on_boot` and a plausibility CONFLICT reset the coast streaks |
| `test_screen_font.cpp` (new) | glyph sizes (5 x 7, the narrow signs), no bits outside a glyph, both ends of the lower-case mapping, the standard seven-segment digits, icon sizes |
| `test_screen_render.cpp` | INFO numbers keep a leading 1; a battery percent above 100 is drawn as 100 |
| `test_ui_model.cpp` | D15 the pixel-shift walk over six steps and no step at the moment the display goes off; a zero shift period; U32 an INFO timeout across a shift in one poll; U12 countdown deadlines; U36 a message mid-hold consumes the hold and repeats keep the display bright |
| `test_app_core.cpp` | the MatterState journal record |
| `test_fuzz_regressions.cpp` (new) | replays every committed fuzz crash input (`test/data/fuzz/app_core/`) through the fuzz driver |
| `test_app_core_edges.cpp` (new) | unused journal arguments are 0 for every record type; E5 a boot below 3.30 V; the suppressed-records note saturates and is the record persisted; level 1 is a valid stored level; P5 heavy-only coasts agree with a heavy level; the ride screen and display after a ride; P3 once per excursion and not at the limit; subscriptions per characteristic; the CPS policy adds nothing to real watts; battery level and LED edges; the boot battery state is the baseline; E11 shutdown order; S2 the crash history rewritten when only some entries changed and not when none did; the battery schedule after boot and after a ride; S9 one LevelSet per settled change, also while its write waits; the INFO fields; U17; confirming level 1; P11 a confirm during a coast; D14 bootloader order; the decoded first fuzz finding (restart during a pulse burst) |

## Surviving mutants

### Equivalent (no observable difference)

| Where | Mutant | Why it cannot change behaviour |
|---|---|---|
| `activity.cpp:13, 24, 36` | delete `have_first_ = false`; `true` at 24 | while ACTIVE `have_first_` is never read, and every way out of ACTIVE (13, 36) clears it |
| `activity.cpp:17` | `>` to `>=` | assigns the value it already has |
| `adv_policy.cpp:59` | `force` true | Fast to Slow is a change anyway; `force` only matters for a Fast restart |
| `app_core.cpp:114` (2) | `== 0 ? 1` constants | Crank and CoastDetector map 0 pulses per revolution to 1 themselves; the guard is redundant |
| `app_core.cpp:167` | delete `level_to_persist_ = restored` | read only while `level_pending_`, which is always set together with it |
| `app_core.cpp:206, 207` | delete `ride_rpm_ = 0`, `ride_watts_ = 0` in `became_idle` | idle comes 10 min after the last pulse; the last Tick before it already set both to 0 (cadence stops after 3 s) |
| `app_core.cpp:241` (2) | delete or `1` for `ride_watts_ = 0` | read only while watts are allowed (`power_valid`); otherwise the screen draws "--" |
| `app_core.cpp:361` | delete `return` after `shut_down` | `service_flash` then finds flash writes forbidden: it only appends to the RAM journal, which System OFF discards |
| `app_core.cpp:466` | keep `armed_deadline_` when there is no deadline | the adapter's one-shot timer is only replaced by a new ArmTimer; the stale value only skips re-arming for a later deadline, and the armed Tick then re-arms |
| `app_core_ui.cpp:61` | delete the `set_status` after a UI step | `refresh_ui()` at the end of the same event sets the status again before anything reads the view |
| `app_core_ui.cpp:107, 108` (3) | restart bookkeeping after `EnterBootloader` | the ArmTimer for the retry is already queued by `ui_step`, and after `EnterBootloader` the chip resets |
| `app_core_ui.cpp:117` | clamp to 101 | `Battery::percent()` never exceeds 100 |
| `battery.cpp:42` | `>` to `>=` in the insertion sort | only the order of equal values changes |
| `battery.cpp:82` (2) | `99` to `100` in the charging clamp | while charging and below 4.15 V the table gives at most 96 %: the clamp is dead code (kept as a guard for a future table) |
| `battery.cpp:86, 87, 90, 91` | boundaries of the table search | at an exact table voltage both paths return that entry's percent; starting at 0 only adds a step |
| `button.cpp:20, 21` (3) | the overflow branch of `emit()` | unreachable: one call emits at most four events (press, repeat, BothHeld2s, BothHeld10s); the fuzz target checks `dropped_events() == 0` |
| `button.cpp:42, 43` | `start_held` without `raw_since` / Silent | `raw_since` is only read while raw and stable differ; an Idle and a Silent key behave the same (no timer, no chord, nothing on release) |
| `cadence.cpp:15, 17` | first-revolution `return`, `<` to `<=` | the fall-through reaches `dt < kMinInterval` and returns the same way |
| `cadence.cpp:47` | `>` to `>=` at 250 rpm | returns 250 either way |
| `coast.cpp:124` (2), `132` | ring start 0 or 1; first-pulse `return` | any start index is a valid ring; the fall-through returns at `ticks <= last_` |
| `coast.cpp:168` (3) | the second steadiness condition (`ref` longer than `prev`) | unreachable for a heavy-only result: a longer reference is part of the lengthening run unless trimmed, and trimming needs growth only a slow cadence gives, where no level is heavy |
| `cps_codec.cpp:6` (2), `9` | `0`/`<=`/`>=` at the clamp limits | the limit value itself is returned either way |
| `debounce.cpp:14` | `<` to `<=` | an equal timestamp is rejected by the dead time too (dead time > 0) |
| `display_link.cpp:13` | delete `return` for an Off view | the next line returns, `redraw_` was just cleared |
| `home_level_map.cpp:7, 9, 21` | clamp boundaries | assign the value they already have |
| `journal.cpp:40, 65, 94` | `>` to `>=` at 255 / UINT32_MAX | the limit itself is kept either way |
| `journal.cpp:111` | delete `clear()` on a zero type | `deserialize` already cleared at its start; the count is set only on success |
| `level_trust.cpp:53` | `>` to `>=` | the difference is 0 either way |
| `level_trust.cpp:59` | delete `return Neutral` | falls into the LightOnly case, which returns Neutral for the same levels |
| `power_model.cpp:17, 18` | `> 0` to `>= 0`; `>` to `>=` at 130 rpm | 0 rpm gives 0 W through the formula; the clamp keeps 130 |
| `screen_font.cpp:60`, `screen_font.h:13` | array sizes + 1 | unused extra element |
| `screen_render.cpp:53, 68, 72` | text buffer sizes and the overflow branch | the longest line fits (static_assert); the branch is never taken |
| `screen_render.cpp:90, 99` (3) | eight segment bars | bit 7 of a segment pattern is never set, so the eighth bar is never read |
| `screen_render.cpp:147` | `+` to `-` for the battery nub | the nub's x offset is 0 in both icons |
| `screen_render.cpp:150, 262` | rounding `+51`, percent 1 for the empty battery | `12 x percent` is even (never ends in 49); the empty battery always draws 0 % |
| `screen_render.cpp:171, 181, 183` | one more digit cell | only raises the limit for "--"; level (1..16) and percent (0..100) are bounded before |
| `screen_render.cpp:211` | centre with `/ 3` | every centred string is as wide as the picture, so the margin rounds to the same column |
| `ui_model.cpp:79, 80` (3) | chord and INFO state at BothHeld10s | the next thing is the restart into the bootloader |
| `ui_model.cpp:230` | keep `visible_` in `pause()` | every `pause()` is followed by `resume()`, which overwrites it |
| `ui_model.cpp:320` | `>=` to `>` at the restart time | 0 seconds left round to 0 either way |

### Not killed, accepted

| Where | Mutant | Why it stays |
|---|---|---|
| `coast.cpp` 13, 14, 49, 64, 67 (2), 68, 71 (2), 73, 82, 85, 86, 99 (2), 100, 114, 190, 194, 206, 211, 213, 224 (23) | integration steps (256 to 257), golden-section iterations, the midpoint `w - h/2` to `w + h/2`, the interpolation window, ties in float comparisons, `min` to `max` of two converged costs, the trim reference level, the "model stopped" penalty (82; at `-O0` this mutant hangs and is killed) | the coast fit is specified by its outcome (level, bracket, kind, reason) on the exact-model and recorded coasts, within the tolerances of `test_coast.cpp`; these mutants move the fitted cost slightly but not the outcome. Killing them would mean pinning implementation-internal floating-point values, which the architecture does not specify. Exact float ties (`<` against `<=`) have probability 0 |
| `app_core.cpp:463` | `>=` to `>` for a deadline exactly 1 s away while ACTIVE | an extra ArmTimer for the instant the 1 Hz Tick comes anyway: one redundant wake-up, no behaviour change; constructing the exact tie needs a UI deadline aligned to the Tick phase |
| `app_core.cpp:469` | `ArmTimer{1}` instead of `{0}` for a deadline already due | the retry comes one tick (30 us) later |

### App adapter logic: reported, not addressed

The app host tests (`firmware/app/tests/host`) are outside this package's files. Their survivors are listed in
the generated report; the main groups:

67 survivors in 12 files (score 87.1 %, 86.2 % before; the 6 the sanitizer re-check killed are counted as killed):

- `pulse_probe_math.h` (25): default member values of the statistics and counters, `reset()`, the
  `n == 0` early return, the 60000 ms rounding: the bench probe's arithmetic, tested on recorded logs only.
- `ble_logic.h` / `ble_logic.cpp` (9 + 9): default member values (`csc`, `cps`, `interval_units`, `epoch`),
  `running_interval_ = 0` after a disconnect or a failed start, `++epoch_`, `kRetryMs` (B4): no test reads a
  fresh `LinkTable` slot or the retry delay.
- `reset_logic.h` (9): the `RESET_*` cause bits and the retained-RAM magic must equal Zephyr's `hwinfo` values;
  only a Zephyr build can check that (a `static_assert` in the adapter), the host tests use the same constants.
- `pullup_policy.{h,cpp}` (6): clearing stale timers and `line_closed_` on paths the replay tests do not reach.
- `diagnostics.cpp` (4): the reserved bytes 2 and 3 of the diagnostics record are not checked to be 0.
- `ble_address.h` (3), `pulse_probe_replay.h` (2): the array size, the loop direction of the address check,
  and the end-of-replay marker.

Estimate to close them: about half a day of host tests in `firmware/app/tests/host` (a follow-up package).

## Defects and findings

No defect in product code was found: every mutant that showed a real gap was a missing test, and the
fuzz targets found nothing in the core.

Found and fixed (test infrastructure):

1. **The app host test `no_zephyr_includes` could never fail.** A missing space joined two paths in
   `firmware/app/tests/host/CMakeLists.txt`; grep could not open the joined name, exited 2, and the negated
   check passed whatever the files held. Fixed, and both such checks now fail when grep cannot read a file.
2. **The scenario Sim (`test/scenario.h`) miscounted a pulse around a restart into the bootloader.** Found by
   `fuzz_app_core` twice: `crash-9e63f04c` (a pulse counted although the device was already off: accepted 23,
   sent 24) and, after the first fix, `crash-d5661e4a` (the event that delivered the closing edge itself ended
   in the restart: accepted 2, sent 1). Both inputs are committed in `test/data/fuzz/app_core/` and replayed by
   `test_fuzz_regressions.cpp`; they failed before the fix and pass now. The cadence checker could otherwise
   report false failures (or hide a real loss) in any scenario that ends in the bootloader.

Observations for the owner (behaviour kept, pinned by tests, not changed here):

- Booting straight into WARNING (3.40 to 3.50 V) never blinks the battery LED: the LED reacts to state changes
  and the boot measurement is the baseline (`app_core edges: the battery state measured at boot is the
  baseline`). The display still shows LOW BATTERY at every wake.
- A boot below 3.30 V journals Boot and LowBatteryShutdown in RAM only (flash writes are forbidden there, E6);
  System OFF follows at once, so those two records never reach flash.
- `Battery::percent()`'s charging clamp to 99 % is dead code with today's table (at most 96 % below 4.15 V).
- `AppCore::on_boot` maps 0 pulses per revolution to 1, as Crank and CoastDetector already do.

## CI

The `mutation` job in `.github/workflows/firmware.yml` runs a deterministic sample (`--max-per-file 12
--seed 1`, 406 mutants) and fails below 89.5 % (this sample scored 91.1 % here, minus a margin
of 1.5 points for timing-dependent timeouts). Raise the gate when the score rises.
