# Coast-down level check: what it can and cannot tell (FW1.7)

Module: `firmware/core/include/xbike/coast.h`, `src/coast.cpp`; tests `test/test_coast.cpp`,
`test/test_coast_steps.cpp` (the fit in steps).
Study: `test_coast.cpp` "accuracy study" (1 pulse/rev, runs in every `firmware/scripts/test.sh`,
writes `firmware/core/build/coast_accuracy.csv`) and `firmware/core/test/tools/coast_ppr_study.sh`
(2, 4, 8 pulses/rev, generated with `tools/fw/gen_golden.py --out <tmp>`, nothing committed).

## Method

- At the stop timeout (4 s without a pulse) the coast is the trailing run of strictly lengthening
  intervals. Its first (shortest) interval is the reference: the last pedalling interval, which
  gives the start speed w0. Leading run intervals that lengthen by less than 35 % of what level 1
  would add are treated as pedalling jitter and dropped.
- For each level the free-coast model `dw/dt = -(a_L + b_L*g(w))` (`power_table.h`) is integrated
  in speed (256 steps, float) from w0 and scored against the observed pulses: squared angle error
  at every pulse time with variance `(0.05*step)^2 * n`, a penalty if the model would have made
  one more pulse before stopping, and a prior that w0 is within ~5 % of the reference
  (golden-section search over +-15 %). Best level = least cost; `level_lo..level_hi` = levels within
  cost 4 of the best; `quality` = best cost per observation.
- Result: `kEstimate` if >= 3 coast intervals and quality <= 0.2. Otherwise `kNone` with a reason:
  `kTooFewIntervals` (also what resuming pedalling produces: the lengthening run restarts),
  `kNoReference`, `kNotPlausible` (no fit, best is 1 = still pushing, or 16 = braked harder than 16),
  `kInconsistent` (no fit in between, e.g. knob turned mid-coast).
- `kHeavyOnly` rule: fewer than 3 coast intervals, quality <= 0.2, **every** level within cost 4 of
  the best is >= 12, and the reference interval is within 10 % of the one before it (the rider
  was pedalling steadily, not giving one push). In words: the crank stopped within a revolution
  or two of a known, steady cadence, which only a strong brake does.
- Cost: 16 levels x 26 model runs x (256 + k) steps, about 0.1 M float operations per stop: **128 ms
  measured** on the board (one `h_tick`, 2026-11-30), not the "few ms" first estimated. So the fit runs
  in steps of 8 model runs, one per Tick 7.8 ms apart (about 2.5 ms each, an estimate), and the result
  comes about 0.4 s after the stop is found, bit-identical to the fit in one go
  (`docs/firmware-architecture.md` 5.3, "the coast check in steps"; tests `test/test_coast_steps.cpp`).
  RAM: 512 B ring of 128 intervals, plus 512 B for the captured coast and the search state.

Replay of a recording: 10 pulses of steady pedalling at the record's start cadence, then the
recorded pulses, then a poll at the stop timeout. This assumes the rider stops pushing exactly on a
pulse and pedalled at the speed the coast starts with. The "x1.05 / x0.95" rows below repeat the
study with that reference cadence 5 % off.

**Caution, in-sample:** the level table was fitted on runs B and C. Only run A (31 records) is
unseen, and at 1 pulse/rev no run-A record has >= 4 pulses. At 2/4/8 pulses/rev all run-A
estimates are within +-1 (9, 19, 24 estimates; mean abs error 0, 0.16, 0.17), the same as B+C.
`kMaxQuality = 0.2` and the 35 % trim share were chosen looking at this data and at synthetic
knob-turn coasts, so the refusal rate is optimistic too.

## Results (95 recorded coasts, 6 per level, 5 at level 1)

`est` = estimates, `heavy` = heavy-only, mae / +-1 / +-2 over the estimates.

| level | N=1 est | heavy | N=2 est | heavy | N=4 est | heavy | N=8 est | heavy |
|---|---|---|---|---|---|---|---|---|
| 1 | 4 | 0 | 4 | 0 | 4 | 0 | 4 | 0 |
| 2 | 3 | 0 | 4 | 0 | 5 | 0 | 6 | 0 |
| 3 | 2 | 0 | 4 | 0 | 6 | 0 | 6 | 0 |
| 4 | 2 | 0 | 4 | 0 | 6 | 0 | 6 | 0 |
| 5 | 2 | 0 | 5 | 0 | 6 | 0 | 6 | 0 |
| 6 | 2 | 0 | 6 | 0 | 6 | 0 | 6 | 0 |
| 7 | 1 | 0 | 6 | 0 | 6 | 0 | 6 | 0 |
| 8 | 2 | 0 | 4 | 0 | 5 | 0 | 5 | 0 |
| 9 | 0 | 0 | 5 | 0 | 6 | 0 | 6 | 0 |
| 10 | 0 | 0 | 1 | 0 | 5 | 0 | 3 | 0 |
| 11 | 0 | 0 | 0 | 0 | 4 | 1 | 6 | 0 |
| 12 | 0 | 0 | 1 | 0 | 6 | 0 | 6 | 0 |
| 13 | 0 | 0 | 2 | 2 | 4 | 2 | 5 | 0 |
| 14 | 0 | 3 | 0 | 6 | 3 | 2 | 2 | 0 |
| 15 | 0 | 2 | 0 | 3 | 1 | 4 | 2 | 3 |
| 16 | 0 | 4 | 0 | 3 | 0 | 3 | 3 | 2 |
| **all** | **18** | **9** | **46** | **14** | **73** | **12** | **78** | **5** |
| mae / +-1 / +-2 | 0.00 / 100 % / 100 % | | 0.07 / 100 % / 100 % | | 0.10 / 100 % / 100 % | | 0.10 / 100 % / 100 % | |
| x1.05: est, heavy, +-1 | 18, 8, 100 % (mae 0.61) | | 45, 14, 95 % | | 63, 9, 95 % | | 68, 5, 100 % | |
| x0.95: est, heavy, +-1 | 9, 5, 100 % (mae 0.44) | | 31, 8, 100 % | | 50, 4, 96 % | | 70, 2, 97 % | |

- Heavy-only is never given below true level 12 at N = 1, 2, 8 (true levels 13-16); at N = 4 once
  for a level-11 coast (`level_lo` 12). Levels 10-16 (42 records): N=1 0 estimates + 9 heavy;
  N=2 4 + 14; N=4 23 + 12; N=8 27 + 5, every estimate within +-1.
- Refused records with N >= 4 include the gross outliers (mostly `kInconsistent`): A_L01_T2 is
  cut off by the 8 s recording window, so its "stop" is fake and it would read as level 9-10;
  C_L09_T1 and C_L10_T2 fit poorly at every N.
- More pulses also make the check stricter: at N=8, 12 of 95 records are refused as inconsistent
  (quality > 0.2) because the model's own +-5-9 % spread shows up over many pulses.

Synthetic checks (`test_coast.cpp`, model integrated independently with RK4 in double):
exact-model coasts from 60/80/100 rpm give the exact level for all 16 levels at 8 pulses/rev; at
1 pulse/rev 12 of 48 give an estimate (all exact), 6 heavy-only, the rest too few intervals.
Knob 3 -> 9 mid-coast is refused at 1, 2, 4, 8 pulses/rev. Deceleration half of level 1 and
1.5x level 16 are `kNotPlausible`. Feet on the pedals (+30 % constant friction) over-estimate by
1.4 levels on average (never under). 1 % pedalling jitter before the coast: within +-1.

## What is achievable

- **1 pulse/rev (today):** a level only for levels 1-8 coasted from about 70-100+ rpm (>= 4
  pulses); there it is exact on this data. Levels 9-16 never give 3 coast intervals; a coast from
  a steady >= ~60 rpm that stops within a revolution reads "heavy (>= 12)". Levels 9-11 and slow
  coasts at any level give nothing. The original wording ("+-1 on 1-11 for >= 90 % of records")
  cannot hold: only 18 of 95 records carry enough pulses.
- **2 pulses/rev** adds levels 9 (and some 10-13) but 10-16 remain mostly heavy-only.
- **4 pulses/rev** is the smallest that makes the check useful at 10-16: 23 estimates + 12
  heavy-only of 42 records there, all estimates within +-1. **8** adds little (27 + 5).

Recommended acceptance wording: "On the recorded coasts at 1 pulse/rev, coasts at levels 1-9
with >= 4 pulses give an estimate within +-1 in >= 90 % of cases; no estimate is off by more than
2; heavy-only is never reported for a true level below 12; coasts with < 3 coast intervals give no
level." (Regression floors in the study test.) For a flywheel sensor with >= 4 pulses/rev:
"estimate for >= 75 % of records at all levels, >= 90 % of estimates within +-1".

## Not covered / risks

- The rider stopping the crank with the feet is indistinguishable from a strong brake: heavy-only
  and over-estimates. Feet resting on the pedals also over-estimate (+30 % friction: +1.4 levels).
- Releasing mid-revolution, or pedalling jitter above ~2 %, mixes pedalling into the first coast
  interval and biases the level upwards; only 1 % jitter is tested.
- The reference cadence error matters: -5 % halves the number of estimates at 1 pulse/rev.

## Recommended defaults for `CONFLICT` (shadow mode first, 5.3)

- Use only `kEstimate` and `kHeavyOnly`; ignore every `kNone`.
- Estimate disagrees when `|level - entered| >= 3` **and** `entered` is outside
  `[level_lo - 1, level_hi + 1]`. Heavy-only disagrees when `entered <= level_lo - 3` (e.g.
  entered <= 9 while the coast says >= 12). "Light" when entered >= 12: an estimate <= 9.
- Declare `CONFLICT` after 2 disagreeing results in a row (no agreeing one in between), as 5.3
  says; a single result never changes anything. Do not auto-correct from heavy-only results.
- Log every result (kind, reason, level, lo, hi, intervals, quality, start rpm) in shadow mode
  (task FW4.6) to re-check these thresholds on real rides.
