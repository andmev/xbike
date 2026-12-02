# Coverage of the host-tested firmware code (release v1.0.0 check)

Every line and branch that the host tests do not reach, with the reason it stays. Source-based coverage
(`llvm-cov`, what `firmware/scripts/test.sh` and `firmware/scripts/test_app_host.sh` report) has no exclusion
markers like `LCOV_EXCL`, so the explanations live here, and the code is not annotated. When a new uncovered
line or branch appears, add a test, or add it here with its reason.

How to list them: after the two scripts ran, `llvm-cov export` (without `-summary-only`) of the test binary
and its `.profdata` gives every region with count 0 and every branch with one side never taken.

## Totals

| Suite | Lines before | Lines after | Branches before | Branches after |
|---|---|---|---|---|
| Core (`firmware/core`, `test.sh`) | 98.04 % (47 missed) | 98.13 % (45) | 97.33 % (35 missed) | 97.71 % (30) |
| Zephyr-free app code (`test_app_host.sh`) | 99.63 % (4) | 99.81 % (2) | 97.53 % (12) | 98.97 % (5) |

"Before" is `develop` at 997a7c6; the 99.08 % often quoted for the core is its region coverage (99.35 % after).

## Tests added for this check

| Test | What it pins (and what was not reached before) |
|---|---|
| `test_app_core_edges.cpp`: without trusted watts the CPS policy sends nothing to a link without CPS | X3: ZeroWatts and CadenceOnly fill in only for a CPS subscriber; a CSC-only link gets CSC alone (`app_core.cpp` `if (!cps) return`) |
| `test_app_coast_steps.cpp`: a step Tick cancel that did not fit the queue goes out with the next event | the cancel of a dropped fit's step Tick is retried, not forgotten (`update_timer`) |
| `test_screen_font.cpp`: the celebration lookups are bounded at both ends | `celebrate_steps()` equals `kCelebrateSteps`; a step past the last shows the last frame; a frame past the last has no pictures |
| `test_screen_render.cpp`: draw_value draws nothing for a part that holds no value | a label part never gets digits |
| `test_frame_regions.cpp`: valid() refuses empty or out-of-panel regions; split_rows with a cap below one row | each bound of `Region::valid()` (only `true` was ever seen); a cap below one row gives page-by-page writes |
| `test_pulse_probe_edges.cpp`: a fall before any rise measures no high level | a capture that starts with the line high |
| `test_ble_address.cpp` (changed) | B7 repair of an all-0 / all-1 address now runs at run time: with constant arguments the compiler folded the call, so the repair branch never ran in the test binary although the test checked its result |

The tests the mutation campaign of the same check led to: `docs/mutation-report.md`, "Release check v1.0.0".

## What stays uncovered, and why

### Implicit `default` of a switch over every enumerator

`adv_policy.cpp:6`, `app_core.cpp:23, 74, 297`, `app_core_ui.cpp:37`, `level_trust.cpp:51`, `ui_model.cpp:85`,
`ble_logic.cpp:117, 153`; also `screen_render.cpp:418-419` (`Part::kCount` and `default`, which share the
`PowerUnit` rectangle) and `ui_model.cpp:128` (`else if (BecameIdle)` of a two-value enum). llvm-cov counts the
"no case matched" path of a switch as a branch. Every enumerator has its case (`-Wswitch` keeps it so), and the
values come from the code's own enums, so the path needs an out-of-range enum value, which is undefined
behaviour. `Part::kCount` is the count sentinel, never a part to draw.

### Saturating counters

`app_events.h:360` (`CommandQueue` overflows), `journal.cpp:70` (records dropped from the RAM ring),
`ble_logic.cpp:141` (advertising start failures). Each stops at `UINT32_MAX` instead of wrapping; the other
side needs 2^32 events (years of failures), which no test can produce in reasonable time. The saturation itself
is the whole statement.

### Conditions implied by the caller

- `ui_model.h:170, 171`, `on_ &&` in `confirming()` and `celebrating()`; `ui_model.cpp:231`, `on_ &&` in
  `transition()`; `ui_model.cpp:402`, `celebrating()` after `screen == Celebrate`. The callers ask only while a
  screen other than Off is shown, which needs the display on; `transition()` runs only at a time
  `next_transition()` gave, which is a display deadline only while on. The checks keep the helpers correct on
  their own.
- `app_core_ui.cpp:43, 76`, a button `SetLevel` that does not change the level. The UI model sends `SetLevel`
  only for a level other than its mirror (`propose_level`: `if (next == level_) return`), and the mirror is the
  trusted level, refreshed at the end of every event.
- `app_core_ui.cpp:87`, `confirm_level()` with no level. The UI model never sends `ConfirmLevel` without a level:
  it selects level 1 instead (U17, `UiModel::confirm_level`). The guard keeps the contract if that changes.
- `app_core.cpp:512`, the second `budget_.allow()` right after a new budget window opened. The window has just
  used 1 of its 50 records (`JournalBudget::kMaxPerWindow`), so the note about suppressed records always fits.
- `app_core.cpp:445`, `GripPower{false}` that does not fit the queue at shutdown. `shut_down()` queues fewer than
  ten commands, and the battery sample that triggers it only a few before; the queue holds 32.
- `screen_font.cpp:162`, a picture index of 4 or more: `celebration_ok()` (a `static_assert`) refuses such
  generated data.
- `screen_render.cpp:18, 37`, a glyph without bits: `font::glyph()` gives one only for a character outside a
  numeral face (tested in `test_screen_font.cpp`), and the screens draw only digits and `--` in those faces. Such
  a glyph is 0 wide, so the loops below would draw nothing anyway; the guard keeps a null pointer from being
  read. `screen_render.cpp:89`, `text_width("")`: called only
  with fixed non-empty words. `screen_render.cpp:131`, a `Line` at its capacity: the longest Info value is 8
  characters (`static_assert(Line::kCapacity >= 8)`), the capacity 12.
- `frame_regions.h:47`, the end of the backward scan: it always stops at `s.first` at the latest, the byte
  found to differ by the forward scan.
- `adv_data.h:105`, the walk bound `off < p.len`: see `docs/mutation-report.md` (walk bounds); every payload the
  firmware builds has the structure the walk looks for.

### Arithmetic guards that need more than 2^63 ticks

`ui_model.cpp:60`, `period > kNoDeadline / next` in `next_step_at()`: an animation step deadline that would
overflow 64 bits. With 32768 ticks a second that is millions of years of uptime.

### Dead or compile-time code

- `battery.cpp:82`, the charging clamp to 99 %: below 4.15 V the table gives at most 96 % (already in
  `docs/mutation-report.md`, kept as a guard for a future table).
- `button.cpp:19-21`, the overflow of `emit()`: one call emits at most four events (in `docs/mutation-report.md`;
  the fuzz target checks `dropped_events() == 0`).
- `coast.cpp:163`, the second steadiness condition: cannot be constructed (the search is described in
  `docs/mutation-report.md`, `coast.cpp:168`, the line before a later edit).
- `screen_font.cpp:20-96` (41 lines), `stride`, `table_ok`, `bitmap_ok`, `kerning_ok`, `celebration_ok`: `constexpr`
  checks of the generated tables evaluated only inside `static_assert`. They run in the compiler; a failing one
  stops the build, so they never run in the test binary.
- `display_device.h:53, 55`, the empty default bodies of `DisplayDevice::recover()` and `idle()`: an interface
  default that does nothing; the board device and the test fakes override both.

## Simulator suites: release-relevant error paths

Checked in `firmware/app/tests/*` (native_sim):

| Error path | Covered by |
|---|---|
| The display not answering | `display`: `test_an_absent_display_disables_the_adapter`, `test_every_call_failing_backs_off`, `test_a_ride_with_a_failing_display`, `test_a_failing_display_never_holds_up_system_off`, `test_an_absent_display_does_not_delay_system_off`, `test_zephyr_panel_retries_a_failed_driver_init`, and more |
| A full event queue | `spine`: `test_tiny_queue_counts_losses_without_blocking`; a full command queue in the core: `test_app_buttons.cpp` "adversarial" cases, `test_display_link.cpp`, and the cancel retry above |
| Store load failure: corrupt or foreign data | `store`: corrupt level, crash and journal values, CRC bit flips, unreadable or other schema version, a full partition |
| Store load failure: settings cannot start | **gap**: `settings_subsys_init()` failing (`kStoreMountFailed`, writes become no-ops) is not run by the `store` suite; it would need a second native_sim configuration with a broken storage backend. The core side is covered: `spine` boots with `kStoreCorrupt | kStoreMountFailed`, and the core journals SettingsProblem (`test_app_core.cpp`). The `mounted_` guards of the writes are two lines (`store_settings.cpp` 200, 235) |
| `settings_load_subtree_direct()` returning an error | **gap**, same reason: needs a failing backend. The flag it sets (`kStoreCorrupt`) is the one the corrupt-value tests check |
