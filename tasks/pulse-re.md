# Reverse engineering the grip pulse board (SH601-M1)

Goal: a heart rate from the bike's grips that is roughly right (within about ±5 bpm of the Watch while the rider holds
still), so the grip plates are not dead parts. Started 2026-11-29 at the owner's request; the display-only follow-up is FW3.12–FW3.14 and
FW3.17 in `tasks/todo.md`. Background: `docs/findings.md` (sections "Grip pulse board on the bench", "Pulse board driven by the stock
console", "What the pulse board looks like").

## What is known

- Header `+ E O −`: `E` is an active-high enable, `O` an open-collector output (needs a pull-up). Grip side `R C C L`.
- The chip is under epoxy (no marking, no crystal). No datasheet exists publicly.
- With `E` high and hands on the grips, `O` sends a steady train of short low pulses every ~100 ms (about 2.3 ms low).
  Nothing with hands off. On the device's 3.3 V the spacing is fixed (jitter 0.06 ms); on the console's ≈3 V it wanders
  between 100 and 111 ms.
- At wake the console sends ~30 bursts on `E` (12 pulses at 50 Hz, once a second), then holds `E` high.
- The FitShow module reported 158–160 bpm at rest, which matches the strongest rhythm in the spacing wander: probably
  noise. The owner remembers the console's own display showing a roughly normal pulse — **not yet checked against
  the Watch**.
- Every documented grip board elsewhere sends one pulse per heartbeat (width 1–200 ms). A fixed 10 Hz train is unusual.
- Our own BLE advertising disturbs `O` (long lows every 1022.5 ms): record with the radio silent.

## Result so far (2026-11-30)

Recorded against the Watch with the board on the FitShow module (`docs/findings.md`, "Pulse board on the FitShow
module, against the Watch"). `O` is an 8 slot/s stream. The module's BLE value is a fixed ramp to ~155, but the console display
shows a rough, plausible pulse, and zero groups per minute (or 480 / mean interval) roughly follow it. Strong fixed
lines at ~119 and ~160/min look like aliased 50 Hz mains pickup. **Owner's decision (2026-11-30):** never send the grip
pulse over BLE; show it on our display as a rough number. Next: match the display's formula closely enough for that.

## Final result (2026-11-30, FW3.12)

Board alone on the device: a fixed 10 Hz train (2 ms lows, 100.15 ± 0.11 ms), no beat in width or spacing. The FitShow
slot stream was the module's 8 Hz grid beating against that train (the fixed ~119/min line). **H0 holds: the board
gives no usable heart rate.** The display-only plan (FW3.13, FW3.14, FW3.17) is dropped. Left for the owner: keep the
grips without heart rate, or an ECG front-end (AD8232 or similar) on the same plates.

## Hypotheses (what could carry the beat)

- **H1 spacing:** the beat shifts the spacing of the 100 ms pulses (one longer or shorter gap per beat).
- **H2 width:** the beat changes the width of some pulses (a width code, like the Tectrix patent's 278 µs units). The
  console recording could not show it: the widths were random (0.2–8 ms low, while the high time stayed ≈100 ms).
  Correction: that listen build still had the device's internal pull-up on `O` (a bug, fixed since), so the slow-edge
  explanation is doubtful; a stiff 4.7 kΩ pull-up will tell.
- **H3 gaps:** one pulse is missing, or one long low appears, per beat.
- **H4 serial:** the train is serial data (bit lengths would be multiples of e.g. 104 µs at 9600 baud) carrying a number.
- **H5 start-up:** the board only reports beats after the console's burst pattern on `E`; our bench never sent it.
- **H0 none:** the board's output does not carry a usable beat at all; the console's display is also guessing.

## Step 0 — tools (before session 1)

- [x] **Listen build with a stiff pull-up on `O`.** (`CONFIG_XBIKE_PULSE_PROBE_LISTEN_PULLUP`; listen alone now has no pull.) Probe listen mode (drives nothing, radio silent) but with a pull-up
      on `O`, so widths are sharp. Preferred: an external 4.7 kΩ from `O` to the board's `+` (the console's supply).
      Fallback if no resistor is at hand: the device's internal pull-up (to 3.3 V; the console runs at ≈3 V, so this
      is only for a short session). Log every edge of `O` and `E` with its tick (30.5 µs resolution).
- [x] **Analysis script** `tools/hil/pulse_analyze.py` (stdlib, host tests): reads the console log and prints, per hold
      and per 10 s window: the spacing series, a histogram of low and high widths (to 30 µs), counts of missing pulses
      and long lows, a check for bit-length clusters (H4), and the rhythm in the spacing and widths near a given
      reference bpm (H1–H3). Output: for each hypothesis, the bpm it would give against the reference.
- [x] **E-pattern replay** in the bench probe (`CONFIG_XBIKE_PULSE_PROBE_E_REPLAY`): drive `E` with the console's start-up pattern (30 bursts of 12 pulses at
      50 Hz, then high), so H5 can be tested on the bench without the console.

## Session 1 — the console as reference (owner, with the LCD glass back)

Goal: find out whether the console's display is right at all (H0), and record `O` cleanly next to it.

1. Owner: put the LCD glass back on the console; the pulse board plugged into the console as stock; console on its
   batteries.
2. Owner: the device listens in parallel, as last time: device GND → board `−`, D6 → `O`, D7 → `E`. Add the 4.7 kΩ
   from `O` to `+` if available.
3. Claude: flash the listen build (`flash.sh`, no button needed), start the live view with a clock on the Mac screen.
4. Owner: start an "Indoor Cycle" workout on the Watch (dense heart-rate samples). Film with the phone, in one frame:
   the console display, the Watch, the Mac screen with the clock.
5. Protocol: 30 s hands off → hold 2 min at rest → 30 s off → 20 squats → hold 2 min (pulse falling from ~110) →
   30 s off → hold 2 min. The changing pulse in the second hold is the key: noise does not follow it.
6. Claude: read the video frames (one per second, ffmpeg in a container) into a table of time, console value, Watch
   value; run `pulse_analyze.py` on the log.

**Decision after session 1:**
- Console display differs from the Watch by more than ~10 bpm most of the time → H0: the board itself is the
  problem. Go to "If it fails".
- Console display follows the Watch → find which of H1–H4 gives the same numbers as the display. A match within
  ±3 bpm over all three holds means the encoding is found.

## Session 2 — only if needed

- Bench, no console: replay the `E` pattern (H5), hands on, record, compare with the Watch.
- Longer holds (5 min) if session 1 showed a weak rhythm that needs more data.

## When the encoding is found

- Done in the new form (2026-11-30): FW3.12 (board alone on the device), FW3.13 (core `grip_pulse`), FW3.14 (screen
  only, never sent), FW3.17 (bench) in `tasks/todo.md`.
- Filter defaults from the research: one value per beat, accept intervals 300–2000 ms, drop an interval more than 15%
  off the running median, show a value after 4–8 consistent beats, hands off after a few seconds without one. These
  numbers are our choice, not from a source.

## If it fails

Stop after session 2 at the latest. Options, the owner decides:
- replace the board with an ECG front-end module (AD8232 or similar) on the same grip plates, beats detected in our
  firmware (a purchase; more firmware work);
- keep the grips without heart rate (the Watch records it in Health anyway).
