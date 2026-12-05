# Building the Xbike device: step-by-step guide

Who this is for: you, with no electronics experience. We go slowly: **one action per step, and a check after
every stage.** If a check fails, **stop**. Do not go on. Write down what you see and ask for help (open an issue or
ask the maintainer).

The device is a small board with a **display** and **two buttons**. It **replaces the bike's console**: the console
is unplugged and put away, and the device reads the pedals from the bike's reed switch and the hands from the
handlebar grips. You set the resistance level of the bike on the device (press "+" or "−" to match the knob), and
the device sends cadence and power to your Apple Watch.

The order of work matters, and it is deliberate:

1. **Stage A, on the desk, on a breadboard.** No soldering. Plug everything in with jumper wires and check it
   from the USB cable: display, buttons, the grips, the Watch, the reed switch.
2. **Stage B, on the desk, on a perfboard.** Solder the same circuit for good, one step at a time, with a
   multimeter check after each step.
3. **Stage C, on the bike.** Unplug the console, plug the reed switch and the grip board into the device. Still
   powered from USB.
4. **Stage D, battery, optional and last.** Verified 2026-12-03. The battery is the dangerous part, so it comes last.

Drawings (open them and keep them next to you):

- [`wiring.svg`](wiring.svg): what connects to what.
- [`perfboard.svg`](perfboard.svg): where each part sits on the perfboard (stage B).

Both are drawn by [`tools/docs/gen_wiring.py`](../tools/docs/gen_wiring.py); change the script, not the files.

Bringing up the firmware at the desk, test by test: [`bench-checklist.md`](bench-checklist.md).

State today: the console-free wiring in this guide was **verified on the real bike on 2026-12-02**, powered from
USB: display, buttons, the grip celebration, cadence from the reed switch, cadence and power on the Watch. The
battery (stage D) was verified on 2026-12-03 (charges to full, runs without USB); the battery reading against a
multimeter is not verified yet (stage FW5 of [`tasks/todo.md`](../tasks/todo.md)). If a check does not
behave as written, report it (see "What to report" at the end).

---

## 0. What you need and the safety rules

### Parts and tools

| Item | Purpose |
|---|---|
| Seeed XIAO nRF52840 (the "Sense" variant is fine). A second board stays sealed in its bag as a spare | the brain of the device |
| 0.96" OLED display SSD1306, 128×64, I2C, 4 header pins (in order seen from the front: GND, VCC, SCL, SDA) | shows the level, cadence, power |
| 2 tactile buttons 12×12 mm, 4 legs each | "+" and "−" |
| The grip pulse board **SH601-M1**, taken out of the console, with the handlebar grip cable still plugged into it | senses the hands on the grips |
| 1 kΩ resistor (R1) | protects the D0 input on the reed line |
| Solderless breadboard and male-to-male and male-to-female jumper wires | stage A |
| Perfboard (2.54 mm), two 1×7 female header sockets, one 1×4 female socket for the display, 6 male header pins | stage B |
| Thin insulated wire in black, red, yellow, green, blue, white, orange, purple; a piece of bare wire for the ground bus (a cut resistor leg is fine) | stage B |
| Soldering iron, solder, flux, heat-shrink tubing, masking tape | soldering |
| Multimeter ZL128B (auto-ranging) | checks |
| USB-C data cable to the Mac | flashing and power |
| Optional, stage D: LiPo battery 1S 3.7 V 1500 mAh with a protection circuit (2 wires: red, black) | power without USB, verified 2026-12-03 |

### The XIAO pins

Hold the XIAO **component side up, USB-C to the left**. Then:

| Row | Pins, starting next to the USB connector |
|---|---|
| Top row | **5V, GND, 3V3, D10, D9, D8, D7** |
| Bottom row | **D0, D1, D2, D3, D4, D5, D6** |

**Never connect 5V to anything.** It is the raw USB voltage and would destroy the display, the grip board and the
inputs.

### All the connections

| From | To | Notes |
|---|---|---|
| Display VCC | **3V3** | never 5V |
| Display GND | **GND** | |
| Display SDA | **D4** | |
| Display SCL | **D5** | no resistors: the module has its own |
| Button "+" (right on the box) | **D1**, other leg **GND** | internal pull-up, no resistor |
| Button "−" (left on the box) | **D2**, other leg **GND** | internal pull-up, no resistor |
| Grip board **+** | **3V3** | |
| Grip board **−** | **GND** | |
| Grip board **O** | **D6** (P1.11) | internal pull-up |
| Grip board **E** | **D7** (P1.12) | the device switches the board on only while you ride |
| Reed plug, one wire | **R1 1 kΩ → D0** (P0.02) | no polarity: either wire |
| Reed plug, the other wire | **GND** | |
| 5V, D3, D8, D9, D10 | nothing | |

The reed switch is a plain contact, so it has no plus or minus. The device provides the pull-up on D0 itself
(`CONFIG_XBIKE_REED_PULLUP`, on by default): no extra resistor to 3V3 is needed.

### Safety rules (read once, obey always)
1. **Nothing on the 5V pin.** The display and the grip board take power from the **3V3** pin only, never from 5V
   and never from a battery pad.
2. **While soldering or rewiring, USB is unplugged and the battery is not connected.** You plug USB in only for the
   checks that say so.
3. A button connects a pin to GND and nothing else. Never connect a button to 3V3 or 5V.
4. Soldering iron: 320–350 °C. Touch a pad for no longer than 3 seconds, or it will lift off the board.
5. If anything smells hot or a part gets warm by itself: unplug USB, stop, ask.
6. **Battery (stage D only).** Red = "+", black = "−". If you swap them, the board burns out at once: it has no
   reverse-polarity protection. Bare battery wire ends must never touch each other: tape the ends, one at a time.
   Charge only indoors, not next to a radiator, and do not seal the box tight.

### Soldering basics
- Fix the board and the wire so they cannot move (a "third hand", or tape to the table).
- **Tinning** means coating a clean wire end with a little solder first. Strip 2–3 mm of insulation, touch it with
  the hot iron and add a tiny amount of solder until the copper is shiny and wet. Then touch the wire to the pad
  with the iron: the solder flows and joins them in about 2 seconds.
- Use **flux** on every joint. Use **very little solder**: a joint is a small shiny cone, not a ball.
- **A blob of solder between two neighbouring holes is a short circuit.** After every joint look at it with a
  bright light, ideally with a magnifier or a phone camera zoomed in.
- Let a joint cool for 5 seconds without moving it. Then pull the wire gently: it must not move.

### The multimeter
- **Continuity** is the mode with the speaker symbol: the meter beeps when the two probes are joined by a wire.
  Always with USB unplugged.
- **Resistance** (Ω) shows a number; the reed path through R1 reads about 1 kΩ.

---

# Stage A. On the desk, on a breadboard (USB power, no soldering)

Everything in this stage is plugged in, so a mistake costs nothing. Unplug USB before you move any wire.

## A1. First power-up and flashing

1. Connect USB-C to the Mac. The small LED shows the board is alive.
2. To flash a program, the board must be in its **update mode**: a drive named **XIAO-SENSE** (or **XIAO BOOT**)
   appears on the Mac. There are three ways in:
   - **Double press of RESET.** Press the tiny RESET button next to the USB port twice, quickly, like a fast mouse
     double-click (the window is about half a second; a slow second press only restarts the board). This always
     works.
   - **From the Mac, while a debug or bench build is running.** Run
     `firmware/scripts/flash.sh <file.uf2>`. The script restarts the board into the update mode by itself and
     copies the file. It does **not** work with the factory program or with a release build: use the double press
     then, or run the script with `--wait 30` and double-press RESET while it waits.
   - **Both buttons held for 10 seconds** (any current build, once the buttons are connected). This is for the
     finished box, where RESET is hard to reach. The display counts down the last 5 seconds (`UPDATE IN 5` to
     `1`).
3. Copy the file `firmware/out/ble_only-bench.uf2` (the "bench" build, made with
   `firmware/scripts/build.sh ble_only bench`) onto the drive, or flash it with the script. The board restarts
   by itself.

The bench build produces **simulated pedalling**, so you can test almost everything on the desk without the bike.
It is never for use on the bike. **One limit:** its fake reed pauses only 50 seconds between cycles (30 s + 20 s
without pulses), but the display turns off 60 seconds after the last pulse, so on the bench build **the display
never turns off**. To see the display turn off and wake again, flash the **release build** (nothing pedals
there) or the debug build.

## A2. Display on the breadboard

1. USB unplugged. Push the XIAO into the breadboard across the centre gap, so that each pin has its own column.
2. Push the display in, or connect it with four jumper wires: **VCC → 3V3, GND → GND, SDA → D4, SCL → D5**.
3. Plug in USB.

**Check:** the display shows the boot mark, then the ride screen. If it stays dark: SDA and SCL swapped, or VCC
not on 3V3 (see "If something does not work").

## A3. Buttons on the breadboard

A 12×12 mm tactile button has **four legs**. Inside, the two legs on one side are already joined to each other,
and the two legs on the other side are joined to each other. Pressing the button joins one side with the other.
Use **two legs that are diagonal to each other** (for example top-left and bottom-right): that pair is always the
switch, whichever way the button is turned.

**Find the right legs with the multimeter** (continuity mode): one probe on a leg, the other on the **diagonal**
leg. The meter must be **silent while the button is not pressed** and **beep only while you press it**. Mark the
pair with a dot of marker.

1. USB unplugged. Button **"+"**: one leg of the pair to **D1**, the diagonal leg to **GND**.
2. Button **"−"**: one leg of the pair to **D2**, the diagonal leg to **GND**.
3. Plug in USB.

**Check:** "+" raises the level by one, "−" lowers it by one, always between 1 and 16. Holding a button repeats the
step four times a second after about 0.6 s. If the display is off, the first press only wakes it.

## A4. The grip board and the celebration

1. USB unplugged. Leave the handlebar grip cable plugged into the grip board.
2. Connect its four-pin header **+ E O −** with female jumper wires: **+ → 3V3, − → GND, O → D6, E → D7**.
3. Plug in USB, wait for the bench build to start pedalling (about 20 s), then take hold of both grips.

**Check:** within about 1–2 seconds the display shows the short animation of two raised hands, then the ride screen
again. It does not play again for 10 minutes, and never with hands off. The board is powered only while a ride is
active: D7 switches it on, and nothing about the grips is sent to the Watch.

## A5. The reed switch on the breadboard

You can try the real reed switch before stage C with a spare reed switch or a long pair of wires to the bike.
**Use tinned wire ends** (or jumper pins), never loose copper strands: on the first try a loose strand in the
breadboard lost contact and the pulses stopped.

1. USB unplugged. One reed wire → **R1 1 kΩ** → **D0**. The other reed wire → **GND**. Either way round.
2. Flash the **debug build** (real reed input, no simulated pedalling):
   `firmware/scripts/build.sh ble_only debug`, then `firmware/scripts/flash.sh firmware/out/ble_only-debug.uf2`.
3. Close the reed switch (a magnet, or the pedals turning).

**Check:** two closings within 10 seconds start a ride: the display wakes and cadence appears.

## A6. First light and the Watch

What you should see with the bench build:

- **The display lights up** and shows the **ride screen**: the **level** in large digits, **cadence** (rpm) and
  **power** (W) in smaller digits, a battery symbol and a Bluetooth symbol (connected or not). No flicker.
- At the start of pedalling the level is shown inverted with the word **LEVEL?** for 15 seconds, or until you
  press a button.
- **Both buttons held for 2 seconds:** the information screen.
- **Both buttons held for 10 seconds:** the board restarts into the update mode and the drive appears on the Mac.
- Full brightness for 30 seconds after a press, then dimmed; it goes off 60 seconds after pedalling stops, and a
  button wakes it again.

**Pairing with the Apple Watch (once).** The device advertises **only while you pedal** (or while the bench build
pedals by itself).

1. Pedal (or wait for the bench build). On the Watch open **Settings → Bluetooth**, and under **Health Devices**
   tap **Xbike**.
2. To see power during a workout: in the **Workout** app open **Indoor Cycle → ⋯ → Workout Views**, and enable a
   view that shows **power**.

**Check:** in an Indoor Cycle workout the Watch shows cadence and power, and power follows the level you set with
the buttons. Press each button 50 times: the level changes by exactly one per press, never twice.

**Faking a pedal turn with a wire (optional, only for starting a ride without pedalling, for example on the
release build where nothing pedals).** Touch a wire, bare at both ends, between pin **D0** and **GND** for about
half a second, release, and do it again within 10 seconds. Safe: D0 is an input that the firmware holds high with
its own pull-up (`CONFIG_XBIKE_REED_PULLUP=y`, the default); touching it to GND is exactly what the reed switch
does, and draws about 0.23 mA only while the wire touches. Never touch D0 to 3V3 or 5V, do not do it while the reed
switch is connected, and keep the other end of the wire away from D1 and D2 (the buttons). What happens: each touch
is one accepted pulse (the firmware ignores a second closing within 100 ms and needs the line to open between
pulses, so contact chatter counts once, and a touch longer than 5 s parks the input until it opens). Two accepted
pulses within 10 s make the device ACTIVE: it starts advertising, and the display wakes for the ride. The cadence
this gives is meaningless; it is a way to wake the device, not to measure anything.

---

# Stage B. The perfboard (soldered, still on the desk)

Do stage B only after everything in stage A works. Keep [`perfboard.svg`](perfboard.svg) open. USB is unplugged
for the whole stage, except for the last check.

## The layout

Columns are the letters printed on the board: **A at the right edge**, then B, C … Z towards the left, and **AA at the left edge** (27 columns). Rows are numbers from the top (1 … 22). Component side up.

| Part | Where |
|---|---|
| XIAO | in two 1×7 female sockets, **row 3** (5V … D7) and **row 9** (D0 … D6), starting at the **leftmost column** (AA, Z, Y, X, W, V, U), USB to the left |
| Display socket | **row 2**, columns **N, M, L, K = GND, VCC, SCL, SDA** |
| Buttons | legs 5 holes apart across and 2 down: **"−" legs in T15, O15, T17, O17**; **"+" legs in J15, E15, J17, E17**. The signal leg is the top left one (T15, J15), the ground leg the bottom right one (O17, E17); the other two stay unconnected |
| R1 1 kΩ | standing in **column AA, rows 12–16** |
| Header pins | **row 21**: reed plug in **AA21** (to R1) and **Z21** (ground); grip board in **X21, W21, V21, U21** = **+ E O −** |
| Ground bus | a bare wire along **row 19**, from Z19 to E19, on the back |

So the XIAO's 5V is at AA3 (nothing goes there), GND at Z3, 3V3 at Y3, D7 at U3; D0 at AA9, D1 at Z9, D2 at Y9, D4 at W9, D5 at V9, D6 at U9.

On the back the board is mirrored: with the board turned over like a page of a book, the USB end is on the right.

## The ten insulated wires

| # | Colour | From | To |
|---|---|---|---|
| 1 | black | XIAO GND (Z3) | ground bus (Y19) |
| 2 | black | display GND (N2) | ground bus (N19) |
| 3 | red | 3V3 (Y3) | display VCC (M2) |
| 4 | red | 3V3 (Y3) | grip header + (X21) |
| 5 | yellow | D4 (W9) | display SDA (K2) |
| 6 | green | D5 (V9) | display SCL (L2) |
| 7 | blue | D1 (Z9) | button "+" signal leg (J15) |
| 8 | white | D2 (Y9) | button "−" signal leg (T15) |
| 9 | orange | D6 (U9) | grip header O (V21) |
| 10 | purple | D7 (U3) | grip header E (W21) |

Bare links on the back: D0 (AA9) to the top of R1 (AA12); the bottom of R1 (AA16) to the reed pin AA21; the reed
pin Z21 to the bus (Z19); the grip header − (U21) to the bus (U19); each button's ground leg (O17, E17) to the bus
(O19, E19). The links in columns AA and Z run side by side: check they do not touch.

## B1. Sockets

Solder the two 1×7 XIAO sockets (rows 3 and 9) and the 1×4 display socket (row 2). The XIAO is **not** in its
sockets while you solder.

**Check (continuity):** no two neighbouring socket pins beep, in all three sockets.

## B2. Ground bus

Lay the bare wire along row 19 on the back and solder it every few holes. Solder wires 1 (XIAO GND) and 2
(display GND) to it.

**Check (continuity):** XIAO GND socket pin ↔ display GND socket pin **beeps**. GND ↔ 3V3 and GND ↔ 5V **do not
beep**.

## B3. 3V3, SDA, SCL

Solder wire 3 (red, 3V3 → display VCC), wire 5 (yellow, D4 → SDA) and wire 6 (green, D5 → SCL).

**Check (continuity):** each wire beeps end to end. **3V3 ↔ GND must NOT beep.** D4 ↔ D5 must not beep.

## B4. Buttons

Solder the two buttons below the display, on their diagonal legs. Wire 7 (blue, D1 → "+"), wire 8 (white,
D2 → "−"); the other leg of each button goes to the bus.

**Check (continuity):** D1 ↔ GND beeps **only while "+" is pressed**; D2 ↔ GND only while "−" is pressed;
D1 ↔ D2 never.

## B5. R1, reed header, grip header

Solder R1 standing in column AA, rows 12–16, and the six header pins in row 21. On the back: D0 → top of R1, bottom
of R1 → one reed pin, the other reed pin → bus, grip − → bus. Then wire 4 (red, 3V3 → grip +), wire 9 (orange,
D6 → O) and wire 10 (purple, D7 → E).

**Check (multimeter):** D0 ↔ the reed pin joined to R1 reads **about 1 kΩ**; D6 ↔ O **beeps**; D7 ↔ E **beeps**;
the other reed pin ↔ GND beeps; 3V3 ↔ GND still does not beep.

**Last check (USB plugged in):** put the XIAO and the display in their sockets, plug in USB, and repeat A6 with the
bench build. Then plug the grip board into its header and repeat A4.

---

# Stage C. On the bike (still powered from USB)

## C1. Unplug the console and store it

1. Find the **red 2-pin plug** between the console and the frame. Unplug it.
2. Take the grip board out of the console with the handlebar grip cable still plugged into it (already done on
   this bike), and take the console off.
3. Put the console and its boards in a bag and keep them: the bike can go back to stock at any time.

From now on only one half of the red plug matters: **the half that comes from the flywheel** (the reed switch).

**Check (continuity, device not connected):** across the two pins of the flywheel half, **no beep with the pedals
still** (or a steady beep if the magnet happens to rest on the reed: turn the pedals a little); turn the pedals
slowly: **one beep per pedal turn** on this bike.

## C2. Connect the reed and the grips

1. USB unplugged. Push the flywheel half of the red plug onto the two **reed header pins** (row 21). Either way
   round: the reed switch has no polarity.
2. Push the grip board's header **+ E O −** onto the grip header, matching the names (+ to +, E to E, O to O,
   − to −). The grip cable stays plugged into the grip board.
3. Wrap the connections with tape so vibration cannot pull a pin out. Jumper and header pins have no latch; the
   tape is the latch.

**Check (continuity, USB unplugged):** D0 ↔ GND reads about 1 kΩ **only while the magnet closes the reed**
(turn the pedals slowly), and is open otherwise.

## C3. First ride from USB power

1. Flash the **debug build** (real reed, display and buttons, USB console):
   `firmware/scripts/build.sh ble_only debug`, then `firmware/scripts/flash.sh firmware/out/ble_only-debug.uf2`.
2. Pedal. The display wakes on the second pedal turn.
3. Start an Indoor Cycle workout on the Watch (pairing: A6).

**Check:** one pedal turn is one count: 100 slow turns counted by hand give 100 on the device (stage FW4.2). The
Watch shows cadence and power; taking hold of the grips plays the celebration.

---

# Stage D. Battery (optional, verified 2026-12-03) ⚠️

This stage was **verified on 2026-12-03**: the battery charges to full (4177 mV after rest) and runs the board
without USB. Not verified yet: the battery reading against a multimeter (stage FW5 of
[`tasks/todo.md`](../tasks/todo.md)). Do it only when stages A to C work. Look at the battery panel of [`wiring.svg`](wiring.svg). The
**BAT+** and **BAT−** pads are on the **back** of the XIAO (small gold squares with labels).

1. **Disconnect USB.**
2. If the battery wires end in a plug, cut **one wire at a time** (red first, tape it, then black). Never cut both
   wires at once: the scissors would short the battery.
3. Multimeter on DC voltage: red probe on the red wire, black probe on the black wire. It must read
   **+3.3 … +4.2 V** (with a plus sign). If it reads negative, the wire colours are swapped: stop and ask for help.
4. Strip 2 mm of each wire, apply flux, tin them.
5. Tin the BAT+ and BAT− pads.
6. Slide heat-shrink onto the wires beforehand.
7. **Red → BAT+.** Check the label once more. Solder.
8. **Black → BAT−.** Solder.
9. Check that there is no solder blob between the pads.

**Check:**
- Without USB the board runs from the battery (the display lights up when you press a button).
- Connect USB: the small charging indicator lights up.
- After a few hours the battery voltage (multimeter on the wires) rises.

**A full charge from empty needs USB to be replugged once.** The charger chip has a safety timer of about 10 hours
that stops charging before a 1500 mAh cell is full (about 30 to 45 percent at the default current). Charging
stops by itself, and the charging light goes out. Unplug USB and plug it in again: the timer starts a new cycle.
An empty cell may need two or three such plug-ins. Details: [`findings.md`](findings.md), "Charger safety timer".
Charge indoors only.

---

# If something does not work

| Symptom | Check in this order |
|---|---|
| **Display dark** | 1. Is a current bench, debug or release build flashed (all contain the display program)? 2. VCC ↔ 3V3 beeps, display GND ↔ GND beeps (USB unplugged). 3. SDA is on **D4** and SCL on **D5**, not swapped. 4. Display pins in the right order: GND, VCC, SCL, SDA seen from the front. 5. The display fully pushed into its socket. 6. Measure 3.3 V between 3V3 and GND with USB connected. |
| **Display shows garbage or a frozen picture** | Almost always SDA and SCL swapped, or a loose wire; re-check B3. A long wire (over about 15 cm) can also disturb it: shorten. Report with a photo. |
| **A button does nothing** | USB unplugged: does the pin ↔ GND beep **only while pressed**? If it beeps always, you used legs of the same side (A3). If it never beeps, a joint is cold: re-solder. Is "+" on D1 and "−" on D2? The first press with the display off only wakes it. |
| **A button acts twice** | Contact bounce is handled by the firmware (20 ms debounce). Report it with how fast you pressed; check the joint is firm and the leg pair is correct. |
| **No celebration on the grips** | Only during a ride, and at most once per 10 minutes. Grip header matched by name (+ 3V3, − GND, O D6, E D7)? D6 ↔ O and D7 ↔ E beep (B5)? Grip cable fully plugged into the grip board? |
| **The Watch does not list "Xbike"** | The device advertises only while you pedal: pedal (or wait for the bench build), then open Health Devices again. Is another phone or Mac connected to it? Reflash the bench build (A1). |
| **No cadence on the bike** | Debug or release build flashed (not bench)? The flywheel half of the red plug pushed fully onto the reed header? D0 ↔ GND reads about 1 kΩ only while the magnet passes (C2)? On a breadboard: tinned wire ends, no loose strands (A5). |

## What to report

- Which check failed (stage and step), with what the meter showed.
- What you see on the display (nothing, a faint glow, garbage, a frozen picture), with a photo.
- Whether the board's LED is on and whether the Mac sees the board.
- Photos of both sides of the perfboard, and of the connection at the bike.
