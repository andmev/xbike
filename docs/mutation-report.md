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
- **Sanitizer re-check.** Every survivor, and every mutant `-O1` proved byte-identical, is built and run
  again with ASan, UBSan and `_GLIBCXX_ASSERTIONS` at `-O0` (`--recheck-opt`): mutants that only read past an
  array or shift by a negative amount survive an unsanitized run by luck, and `-O1` may delete what is
  undefined (a side-effect-free endless loop, `coast.cpp:82`, hangs at `-O0` and is killed there). A
  "byte-identical" equivalent therefore counts only if it also survives this pass.
- **Which binary, which owner.** Only the translation units of the test binary's CMake targets are linked
  (the app project also builds the perf harness). The app tests compile the whole core, so a file is
  mutated against the suite that owns its directory: core files against the core tests.
- **Score** = killed / (killed + survived). Determinism: candidates are listed in source order and sampled per
  file with `random.Random("<seed>:<file>")`, so the same seed and `--max-per-file` give the same mutants.
- **Optimisation level.** `-O1`, measured on coast, button and journal (557 mutants, 3 jobs): `-O1` took 109 s, `-O0` 231 s (one test run 0.32 s against 1.05 s). Scores 91.2 % and 90.3 %: `-O1` proves 4 mutants equivalent by identical objects, and the one kill `-O0` adds is a hang of a side-effect-free endless loop that `-O1` deletes (`coast.cpp:82`, listed below).

## Results

Full campaign after the merges of develop, seed 1, all 3410 mutants (1272 s with 4 jobs on 4 CPUs of the
container, the -O0 sanitizer re-check of 245 survivors and equivalents included).
"Before" is the same campaign on `develop` at the start of R3, "after" is the branch with the tests below.
The "before" run predates the sanitizer re-check (with it, its 16 memory-error mutants would have counted as
killed: about 0.6 points); files that came with the merges have no "before" (the column repeats "after").

| Module | Mutants | Killed | Survived | No compile | Equivalent (TCE) | Timeouts | Score before | Score after |
|---|---|---|---|---|---|---|---|---|
| `app/src/adapters/ble/adv_data.h` | 128 | 79 | 4 | 44 | 1 | 0 | 95.2 % | 95.2 % |
| `app/src/adapters/ble/battery_status.h` | 85 | 75 | 2 | 7 | 1 | 1 | 97.4 % | 97.4 % |
| `app/src/adapters/ble/ble_address.h` | 65 | 50 | 2 | 13 | 0 | 0 | 94.2 % | 96.2 % |
| `app/src/adapters/ble/ble_logic.cpp` | 107 | 93 | 5 | 9 | 0 | 0 | 89.8 % | 94.9 % |
| `app/src/adapters/ble/ble_logic.h` | 21 | 16 | 5 | 0 | 0 | 0 | 57.1 % | 76.2 % |
| `app/src/adapters/ble/conn_params.h` | 127 | 121 | 1 | 4 | 1 | 0 | 99.2 % | 99.2 % |
| `app/src/adapters/ble/diagnostics.cpp` | 42 | 42 | 0 | 0 | 0 | 0 | 90.5 % | 100.0 % |
| `app/src/adapters/ble/diagnostics.h` | 11 | 10 | 1 | 0 | 0 | 0 | 100.0 % | 90.9 % |
| `app/src/adapters/ble/serial_number.h` | 243 | 231 | 8 | 3 | 1 | 0 | 96.7 % | 96.7 % |
| `app/src/adapters/display/display_device.h` | 31 | 13 | 11 | 7 | 0 | 0 | 54.2 % | 54.2 % |
| `app/src/adapters/display/frame_convert.h` | 30 | 29 | 0 | 1 | 0 | 0 | 91.3 % | 100.0 % |
| `app/src/adapters/display/frame_regions.h` | 77 | 62 | 6 | 5 | 4 | 0 | 91.2 % | 91.2 % |
| `app/src/adapters/display/panel_control.cpp` | 88 | 73 | 8 | 7 | 0 | 0 | 90.1 % | 90.1 % |
| `app/src/adapters/display/panel_control.h` | 21 | 11 | 8 | 2 | 0 | 0 | 57.9 % | 57.9 % |
| `app/src/adapters/pulse_probe_math.h` | 105 | 91 | 10 | 4 | 0 | 0 | 73.3 % | 90.1 % |
| `app/src/adapters/pulse_probe_replay.h` | 27 | 25 | 1 | 1 | 0 | 0 | 92.3 % | 96.2 % |
| `app/src/adapters/reed/pullup_policy.cpp` | 42 | 34 | 3 | 3 | 2 | 0 | 86.5 % | 91.9 % |
| `app/src/adapters/reed/pullup_policy.h` | 6 | 4 | 1 | 1 | 0 | 0 | 80.0 % | 80.0 % |
| `app/src/adapters/usb/touch_logic.h` | 14 | 13 | 0 | 1 | 0 | 0 | 100.0 % | 100.0 % |
| `app/src/adapters/watchdog/reset_logic.h` | 97 | 87 | 4 | 5 | 1 | 0 | 90.1 % | 95.6 % |
| `app/src/event_pack.h` | 13 | 5 | 0 | 5 | 3 | 0 | 100.0 % | 100.0 % |
| `core/src/activity.cpp` | 37 | 27 | 5 | 4 | 1 | 0 | 75.0 % | 84.4 % |
| `core/src/adv_policy.cpp` | 67 | 57 | 1 | 8 | 1 | 0 | 82.8 % | 98.3 % |
| `core/src/app_core.cpp` | 305 | 284 | 11 | 5 | 5 | 5 | 79.6 % | 96.3 % |
| `core/src/app_core_home.cpp` | 25 | 25 | 0 | 0 | 0 | 0 | 96.0 % | 100.0 % |
| `core/src/app_core_ui.cpp` | 74 | 65 | 5 | 4 | 0 | 1 | 68.6 % | 92.9 % |
| `core/src/battery.cpp` | 94 | 82 | 7 | 4 | 1 | 4 | 91.0 % | 92.1 % |
| `core/src/button.cpp` | 103 | 90 | 5 | 7 | 1 | 24 | 91.6 % | 94.7 % |
| `core/src/cadence.cpp` | 29 | 24 | 3 | 1 | 1 | 0 | 85.2 % | 88.9 % |
| `core/src/canvas.h` | 28 | 28 | 0 | 0 | 0 | 0 | 85.7 % | 100.0 % |
| `core/src/coast.cpp` | 209 | 174 | 28 | 7 | 0 | 3 | 80.2 % | 86.1 % |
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
| `core/src/screen_font.cpp` | 119 | 115 | 3 | 1 | 0 | 0 | 48.3 % | 97.5 % |
| `core/src/screen_font.h` | 4 | 3 | 1 | 0 | 0 | 0 | 75.0 % | 75.0 % |
| `core/src/screen_render.cpp` | 271 | 250 | 13 | 6 | 2 | 7 | 93.8 % | 95.1 % |
| `core/src/ticks.cpp` | 6 | 3 | 0 | 2 | 1 | 0 | 100.0 % | 100.0 % |
| `core/src/ui_model.cpp` | 212 | 185 | 5 | 21 | 1 | 25 | 90.5 % | 97.4 % |
| **total** | 3410 | 2972 | 183 | 216 | 39 | 72 | **86.8 %** | **94.2 %** |

**Core: 84.5 % before (294 survivors), 94.6 % after R3's tests (103 survivors: 79 equivalent, 24 accepted,
below).** After the screens redesign merged from develop (new `screen_render.cpp`, `screen_font.cpp`, generated
glyphs, boot mark and CONNECTED confirmation in `ui_model.cpp`) the full campaign of 3513 mutants gave the core
93.3 % (131 survivors, 28 of them new in `screen_render.cpp` and 13 in `ui_model.cpp`, plus 3 in `screen_draw.h`
and 2 in `screen_font.h` found by the sample). They are now triaged: 24 killed by new tests, 22 documented below
as equivalent. Full campaign now (seed 1, 3513 mutants, 2342 s with 4 jobs): all 94.3 % (183 survivors), **core
94.6 % (106 survivors)**; `screen_render.cpp` 95.7 % (15 survivors, all equivalent), `ui_model.cpp` 97.0 % (7,
all equivalent), `screen_font.cpp`, `screen_font.h` and `screen_draw.h` 100 %. The table above is from the
campaign before the redesign.

**App adapter logic, the 12 files of the first campaign: 86.2 % before (72 survivors), 94.5 % after (29
survivors, below).** The files that came with the merges (R7 Bluetooth helpers, R4 display regions and panel
control, event_pack.h) score 93.3 % on their own tests; they belong to those packages and are listed in the report.

Killed only by the sanitizer re-check: 23. Timeouts (hangs) count as killed: 72.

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
| `test_screen_font.cpp` (new) | glyph sizes (5 x 7, the narrow signs), no bits outside a glyph, both ends of the lower-case mapping, the standard seven-segment digits, icon sizes; the row layout `(width + 7) / 8` and the default glyph |
| `test_screen_render.cpp` | INFO numbers keep a leading 1; a battery percent above 100 is drawn as 100; (triage of the redesign) the battery fill is the rounded eighth for every percent, a level outside 1..16 is `--`, the Status, unit and Caption parts are exactly as large as their marks, the design area is the panel less the offset |
| `test_ui_model.cpp` | D15 the pixel-shift walk over six steps and no step at the moment the display goes off; a zero shift period; U32 an INFO timeout across a shift in one poll; U12 countdown deadlines; U36 a message mid-hold consumes the hold and repeats keep the display bright; (triage of the redesign) the confirmation also on LEVEL? and CHECK LEVEL, nothing confirmed at tick 0, a wake ends the boot mark for good, a zero confirmation step is one tick, the last boot frame boundary at the end of time |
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
| `app_core.cpp:206, 207` | delete `ride_rpm_ = 0`, `ride_watts_ = 0` in `became_idle` | equivalent under the adapter contract: the adapter delivers the 1 Hz Tick for as long as ArmTick is on (3.2, `scenario.h`); idle comes 10 min after the last pulse, so the Ticks of those minutes already set both to 0 (cadence is 0 after 3 s, power with it). With lost Ticks they would stay stale; the Tick contract is what makes them redundant |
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
| `coast.cpp:168` (3) | the second steadiness condition (`ref` longer than `prev`) | cannot be constructed: a reference longer than the interval before it is part of the lengthening run unless the trim moves past it, which needs growth below `1 + 0.35 x decel(level 1) x step / w^2` (1.125 at 50 rpm, 1.04 at 100 rpm); a 12 % longer untrimmed reference therefore needs <= 50 rpm, where no heavy-only result exists. A search over 30..130 rpm, growth 11..25 % and 0..2 coast pulses found no heavy-only result whose reference was the longer interval (the reviewer's suggested test cannot be built) |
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
| `screen_render.cpp:18` | `columns = 255` to 256 | the default only caps `min(width, columns)`; no glyph is 255 wide |
| `screen_render.cpp:28` | `end = col + 0` | the loop starts at a lit pixel, so `end` advances at once: same run |
| `screen_render.cpp:38, 39, 40` (4) | `blit_light` from row 1; `col <= width`; `-` for `+` in the checkerboard parity | the Bluetooth rune is drawn only at x = 99 and 105 (odd): its row 0 has one lit pixel (col 2) at an odd sum, so it is never drawn; `col == width` reads the zero padding bit (width 5, `padding_clear` is tested); `col` and `-col`, `row` and `-row` have the same parity |
| `screen_render.cpp:105, 109, 136, 149` (5) | `Line` capacity 25, `<=`; digit buffers 5 | the longest Info line is 24 characters (static_assert) and never reaches the cap; a number has at most three digits |
| `screen_render.cpp:162` | `i <= d.count` in `draw_number` | the extra character is the NUL of `text`: a face without it gives an empty glyph (tested), nothing is drawn |
| `screen_render.cpp:203` | percent field of 4 cells | the field is left-aligned and the percent is clamped to 100: no difference below 1000 |
| `screen_render.cpp:254` | `+ 51` in the battery fill | `8 x percent + 50` is never 99 modulo 100 (it is even), so the quotient is the same for every percent (all 101 checked by the test) |
| `screen_render.cpp:310` (2) | `kBootSteps + 1`, `kBootSteps - 0` in the boot mark's step | any step from `kBootSteps - 1` up gives a wipe width of at least the whole mark, and the blit caps it at the mark's width |
| `screen_font.cpp:53`, `75` | width of ':' 2 to 3; height of the cross 7 to 8 | ':' is drawn by no screen (only an unusual firmware version string could hold one); an eighth row of the cross is zero. The font test now pins the documented contract (5 x 7, narrower signs), not every width |
| `ui_model.cpp:101, 102` (3) | chord and INFO state at BothHeld10s | equivalent under the adapter contract: `EnterBootloader` resets the chip (D14) and AppCore retries it at once until it fits the queue (`next_deadline()` returns now while it is pending); no later input reaches this model |
| `ui_model.cpp:270` | keep `visible_` in `pause()` | every `pause()` is followed by `resume()`, which overwrites it |
| `ui_model.cpp:381` | `>=` to `>` at the restart time | 0 seconds left round to 0 either way |
| `ui_model.cpp:65` | `max(boot_ticks, 1)` to `max(boot_ticks, 0)` in the boot step clamp | only differs for `boot_ticks == 0`, and then the mark is never shown (`booting()` needs `at < boot_until_` = `at < t`), so the step length is never read |
| `ui_model.cpp:238` | `boot_until_ = 1` instead of 0 in `wake()` | `booting()` also needs the display off; right after a wake it is on until `at + keep` > 0, so the difference (tick 0 only) is reachable only with a zero-length keep time |

### Not killed, accepted

| Where | Mutant | Why it stays |
|---|---|---|
| `coast.cpp` 13, 14, 49, 64, 67 (2), 68, 71 (2), 73, 85, 86, 99 (2), 100, 114, 190, 194, 206, 211, 213, 224 (22) | integration steps (256 to 257), golden-section iterations, the midpoint `w - h/2` to `w + h/2`, the interpolation window, ties in float comparisons, `min` to `max` of two converged costs, the trim reference level (82, the "model stopped" penalty, hangs at `-O0` and is now killed by the re-check) | the coast fit is specified by its outcome (level, bracket, kind, reason) on the exact-model and recorded coasts, within the tolerances of `test_coast.cpp`; these mutants move the fitted cost slightly but not the outcome. Killing them would mean pinning implementation-internal floating-point values, which the architecture does not specify. Exact float ties (`<` against `<=`) have probability 0 |
| `app_core.cpp:463` | `>=` to `>` for a deadline exactly 1 s away while ACTIVE | an extra ArmTimer for the instant the 1 Hz Tick comes anyway: one redundant wake-up, no behaviour change; constructing the exact tie needs a UI deadline aligned to the Tick phase |
| `app_core.cpp:469` | `ArmTimer{1}` instead of `{0}` for a deadline already due | the retry comes one tick (30 us) later |

### App adapter logic: what survives

New host tests: `firmware/app/tests/host/test_pulse_probe_edges.cpp` (empty and reset state, median of five,
bpm rounding, the 128-sample cap) and `test_adapter_edges.cpp` (three BLE slots and index 3 refused
everywhere, the 1 s retry (B4), the running interval, stale starts, stop bookkeeping, the diagnostics
reserved bytes, the retained magic "XBWD" and a checksum over every byte, no fingerprint without a fault,
stale pull-up timers (R15), the local name rule (ADG 57.4), the AD structure walk, Battery Level Status
equality and set order, connection-parameter limits, the static random address (B7), the probe replay's
final hold). The remaining survivors of the 12 files:

| Where | Mutant | Why it stays |
|---|---|---|
| `reset_logic.h:17, 18, 22` (4) | the `RESET_*` cause bits | killed by the firmware build: `watchdog_nrf.cpp` static_asserts them against Zephyr's hwinfo values; the host cannot see them |
| `ble_logic.h:20`, `ble_address.h:22` | `kMaxLinks`, the address size | killed by the firmware build (static_asserts against `CONFIG_BT_MAX_CONN` and `bt_addr_t`) |
| `ble_logic.h:43, 44, 62, 92, 95`; `pulse_probe_math.h:59, 60, 65, 66, 76 (2), 137, 138`; `pullup_policy.h:92` | default values | never read before they are assigned (a slot is read only when used; `epoch` is an opaque token compared for equality; `last_rise_` only with `have_rise_`; the summary assigns every field) |
| `ble_logic.cpp:54` | `<=` in `targets()` | `wants(3)` checks `connected(3)` first, which is false without reading a slot |
| `ble_logic.cpp:88` | `--epoch_` | only equality with the captured epoch matters |
| `pulse_probe_math.h:28, 31` | sort start and tie order | the first iteration is a no-op; equal values keep any order |
| `pulse_probe_replay.h:31` | `>=` to `>` at the event count | event `count` is the final hold either way (the formula gives the same values) |
| `pullup_policy.cpp:9, 43, 58` | timer resets | `start()` ends in `on_edge`, which sets the timer; the decision for a stale timer is returned before it is read again; the early-timer deadline is the one already armed |
| `adv_data.h:105, 114, 124` (4) | walk bounds | for every payload `encode_adv_payload` builds: the walk past the end returns `len` either way, and the fixed Flags structure `{2, 0x01, 0x06}` makes a walk started at byte 1 land on byte 3 |
| `diagnostics.h:22` | record size 33 | the buffer is larger, the 32 encoded bytes the same |

## Defects and findings

One defect in product code, found in review of a test this campaign had pinned as a decision:

0. **E10: a device that booted already in WARNING never signalled it.** The battery LED reacted to state
   changes only and the boot measurement was the baseline, so a start below 3.50 V gave no red blinks.
   Test first (`app_core edges: E10 booting straight into WARNING signals it once`: one BatteryWarning, no
   BootFlash, LOW BATTERY at the first wake, no BatteryState record, no repeat per sample), then `on_boot`
   treats the boot as a transition from OK for the signal: the red blinks replace the green boot flash
   (`// DECISION:` in `app_core.cpp`; no BatteryState record, the Boot record holds the voltage). The
   architecture's 5.6 and E10 rows now say so. The fuzz targets found nothing in the core.

Found and fixed (test infrastructure):

1. **The app host test `no_zephyr_includes` could never fail.** A missing space joined two paths in
   `firmware/app/tests/host/CMakeLists.txt`; grep could not open the joined name, exited 2, and the negated
   check passed whatever the files held. Fixed, and both such checks now fail when grep cannot read a file.
2. **The scenario Sim (`test/scenario.h`) miscounted a pulse around a restart into the bootloader.** Found by
   `fuzz_app_core` twice: `crash-9e63f04c` (a pulse counted although the device was already off: accepted 23,
   sent 24) and, after the first fix, `crash-d5661e4a` (the event that delivered the closing edge itself ended
   in the restart: accepted 2, sent 1). Both inputs are committed in `test/data/fuzz/app_core_v1/` and replayed (with the decoding they were found
   with, `run_app_core_v1`) by
   `test_fuzz_regressions.cpp`; they failed before the fix and pass now. The cadence checker could otherwise
   report false failures (or hide a real loss) in any scenario that ends in the bootloader.

Observations for the owner (behaviour kept, pinned by tests, not changed here):

- A boot below 3.30 V journals Boot and LowBatteryShutdown in RAM only (flash writes are forbidden there, E6);
  System OFF follows at once, so those two records never reach flash.
- `Battery::percent()`'s charging clamp to 99 % is dead code with today's table (at most 96 % below 4.15 V).
- `AppCore::on_boot` maps 0 pulses per revolution to 1, as Crank and CoastDetector already do.

## Release check v1.0.0: the files changed since 2026-11-30

A targeted campaign on the core files changed since 2026-11-30, plus `app_core_ui.cpp` and `cadence.cpp`:
`firmware/scripts/dev.sh --no-ncs python3 tools/fw/mutate.py --suite core --files core/src/grip_touch.cpp
core/src/ui_model.cpp core/src/screen_render.cpp core/src/level_trust.cpp core/src/app_core.cpp
core/src/app_core_home.cpp core/src/app_core_ui.cpp core/src/screen_font.cpp core/src/screen_font.h
core/src/cadence.cpp --max-per-file 20 --seed 1` (194 mutants, 220 s with 3 jobs). `power_model.cpp` has not
changed since then. Uncovered lines and branches of the same check: `docs/coverage-report.md`.

| Module | Mutants | Killed | Survived | No compile | Equivalent (TCE) | Timeouts | Score before | Score after |
|---|---|---|---|---|---|---|---|---|
| `core/src/app_core.cpp` | 20 | 18 | 2 | 0 | 0 | 0 | 90.0 % | 90.0 % |
| `core/src/app_core_home.cpp` | 20 | 19 | 1 | 0 | 0 | 0 | 95.0 % | 95.0 % |
| `core/src/app_core_ui.cpp` | 20 | 17 | 1 | 2 | 0 | 0 | 88.9 % | 94.4 % |
| `core/src/cadence.cpp` | 20 | 16 | 2 | 1 | 1 | 0 | 88.9 % | 88.9 % |
| `core/src/grip_touch.cpp` | 20 | 17 | 1 | 0 | 2 | 0 | 83.3 % | 94.4 % |
| `core/src/level_trust.cpp` | 20 | 18 | 1 | 1 | 0 | 0 | 94.7 % | 94.7 % |
| `core/src/screen_font.cpp` | 20 | 2 | 1 | 8 | 9 | 0 | 66.7 % | 66.7 % |
| `core/src/screen_font.h` | 14 | 13 | 0 | 1 | 0 | 0 | 100.0 % | 100.0 % |
| `core/src/screen_render.cpp` | 20 | 18 | 2 | 0 | 0 | 0 | 90.0 % | 90.0 % |
| `core/src/ui_model.cpp` | 20 | 17 | 1 | 2 | 0 | 1 | 94.4 % | 94.4 % |
| **total** | 194 | 155 | 12 | 15 | 12 | 1 | **91.0 %** | **92.8 %** |

`screen_font.cpp` scores low on a small sample because 17 of its 20 mutants fall in the `constexpr` table
checks, which run only inside `static_assert`: they either break the build (no compile) or do not change the
binary (equivalent).

Killed by new tests (3):

| Where | Mutant | Test |
|---|---|---|
| `app_core_ui.cpp:123` | `any_subscriber(false)` to `(true)`: only a CPS subscription counts for the screen | `test_app_core_edges.cpp`: a subscription to CSC alone or CPS alone shows the connected confirmation |
| `grip_touch.cpp:9` | `<=` to `<` in `made_safe`: a release equal to the maximum spacing is kept | `test_grip_touch.cpp`: odd configurations are made safe (a release equal to the maximum spacing) |
| `grip_touch.cpp:72` | delete `line_low_ = false` in `reset()` | `test_grip_touch.cpp`: after reset() with the line low, the first low report is a pulse |

Also added, though no sampled mutant needed them: `app_core edges: level 16 is a valid stored level`, and
`app_buttons: bootloader under queue pressure while idle` (no 1 Hz Tick to fall back on).

The 12 survivors, all equivalent:

| Where | Mutant | Why it cannot change behaviour |
|---|---|---|
| `app_core.cpp:15` | `>=` to `>` at `kMinLevel` in `valid_level` | a restored level 1 then counts as "none", and `LevelTrust::on_boot` gives the default level, which is 1, ASSUMED: the same |
| `app_core.cpp:224` | delete `ride_rpm_ = 0` in `became_idle` | already listed as `app_core.cpp:206` (the line moved): the Ticks of the 10 minutes before idle set it to 0 |
| `app_core_home.cpp:46` | `trust_.on_boot(0)` to `on_boot(1)` after a Matter factory reset | 0 is "not set", which gives the default level 1, ASSUMED; 1 gives the same level and state |
| `app_core_ui.cpp:110` | `return true` when EnterBootloader did not fit | the queue is then full: every push that `update_timer`, `sync_grip_power` and the display flush would make fails too, and none of them changes state on a failed push. The retry comes from the next handled event as before |
| `cadence.cpp:15, 17` | first-revolution `return`, `<` to `<=` | already listed |
| `grip_touch.cpp:29` | delete `run_ = 0` on a Released | the next pulse comes more than `release_ticks` after the last, and `made_safe` keeps that above the maximum spacing: it is outside the window and sets `run_ = 1` itself |
| `level_trust.cpp:59` | delete `return Neutral` | already listed |
| `screen_font.cpp:162` | `item[0] < 4` to `<= 4` | `celebration_ok()` (a `static_assert`) refuses any picture index of 4 or more in the generated table |
| `screen_render.cpp:27` | `end = col + 0` | already listed as `screen_render.cpp:28` (the line moved) |
| `screen_render.cpp:57` | `-` for `+` in the checkerboard parity | already listed as `screen_render.cpp:38-40` (moved): the same parity |
| `ui_model.cpp:108` | delete `chord_held_ = false` at BothHeld10s | already listed as `ui_model.cpp:101, 102` (moved): the chip resets into the bootloader |

## CI

The `mutation` job in `.github/workflows/firmware.yml` runs a deterministic sample (`--max-per-file 12
--seed 1`; after the screens redesign 526 mutants in 46 files, 302 s locally on 4 CPUs with the -O0 re-check)
and fails below 90.0 %. The sample scored 91.1 % before the redesign, 90.5 % right after it (the new screen and
boot/confirmation code brought its own survivors) and 91.6 % with the tests of this triage (423 killed, 39 survived);
the gate went from 89.5 to 89.0 for the redesign and is 90.0 now, keeping the 1.5-point margin
for timing-dependent timeouts. What to do when it moves: CONTRIBUTING.md, "When a quality gate fails".
Fuzzing: `docs/fuzzing.md`.
