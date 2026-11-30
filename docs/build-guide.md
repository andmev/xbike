# Building the Xbike device: step-by-step guide

Who this is for: you, with no electronics experience. We go slowly: **one action per step, and a check after
every stage.** If a check fails, **stop**. Do not go on. Write down what you see and ask for help (open an issue or
ask the maintainer).

The device is a small board with a **display** and **two buttons**. You set the resistance level of the bike on the
device (press "+" or "−" to match the knob), and the board sends cadence and power to your Apple Watch.

The order of work matters, and it is deliberate:

1. **Stage A, on the desk.** Solder the display and the two buttons, test everything from the USB cable. No bike, no
   battery.
2. **Stage B, on the bike.** Measure the bike's plug, build the Y adapter, connect it. Still powered from USB.
3. **Stage C, battery, last.** Only when everything works. The battery is the dangerous part, so it comes last.

Wiring diagram (open it and keep it next to you at every soldering step): [`wiring.svg`](wiring.svg).

Bringing up the release-candidate firmware at the desk, step by step: [`bench-checklist.md`](bench-checklist.md).

Firmware state today: the display and the two buttons are implemented and covered by simulator tests, in every
build (`bench`, `debug`, `release`; the product line is `ble_only`). They have not been run on a board yet:
the desk run is stage FW3.7 to FW3.9 of [`tasks/todo.md`](../tasks/todo.md), described in
[`bench-checklist.md`](bench-checklist.md). If a check does not behave as written, report it (see "What to report"
in A6). Steps marked FW4 or FW5 (the bike, the battery) are still ahead.

---

## 0. What you need and the safety rules

### Everything is already in hand
Nothing has to be bought.

| Item | Purpose |
|---|---|
| Seeed XIAO nRF52840 (the "Sense" variant is fine). A second board stays sealed in its bag as a spare | the brain of the device |
| 0.96" OLED display, 128×64, with 4 header pins (in order seen from the front: GND, VCC, SCL, SDA) | shows the level, cadence, power |
| 2 tactile buttons 12×12 mm, 4 legs each | "+" and "−" |
| LiPo battery 1S 3.7 V 1500 mAh with a protection circuit (2 wires: red, black) | power, **soldered last** |
| 2 male-to-female jumper wires (2.54 mm), one black and one red | the Y adapter in the bike plug |
| 1 kΩ resistor | protects the board input from the bike |
| Thin wire in at least two colours (about 1 m in total), a short bare wire (a cut resistor leg is fine) | wiring |
| Soldering iron, solder, flux, heat-shrink tubing (2–3 mm and 5–6 mm), masking tape | soldering |
| Multimeter ZL128B (auto-ranging) | checks |
| USB-C cable to the Mac | flashing and power |

### Safety rules (read once, obey always)
1. **Battery.** Red = "+", black = "−". If you swap them, the board burns out at once: it has no reverse-polarity
   protection.
2. **Nothing on the 5V pin.** The display takes power from the **3V3** pin only, never from 5V and never from a
   battery pad.
3. **While soldering, USB is unplugged and the battery is not connected.** You plug USB in only for the checks
   that say so.
4. Bare battery wire ends must never touch each other. Tape the ends, one at a time.
5. Charge only indoors, not next to a radiator, and do not seal the box tight.
6. Soldering iron: 320–350 °C. Touch a pad for no longer than 3 seconds, or it will lift off the board.
7. A button connects a pin to GND and nothing else. Never connect a button to 3V3 or 5V.
8. If anything smells hot or a part gets warm by itself: unplug USB, stop, ask.

### Soldering basics (for the small board)
- Fix the board and the wire so they cannot move (a "third hand", or tape to the table).
- **Tinning** means coating a clean wire end with a little solder first. Strip 2–3 mm of insulation, touch it with
  the hot iron and add a tiny amount of solder until the copper is shiny and wet. Do the same on the pad. Then
  touch the two together with the iron: the solder flows and joins them in about 2 seconds.
- Use **flux** on every joint. Use **very little solder**: a joint is a small shiny cone, not a ball.
- The pads are close together. **A blob of solder between two neighbouring pads is a short circuit.** After every
  joint look at it with a bright light, ideally with a magnifier or a phone camera zoomed in.
- Let a joint cool for 5 seconds without moving it. Then pull the wire gently: it must not move.

---

# Stage A. On the desk (USB power only, no bike, no battery)

## A1. First power-up and flashing

This was already done once on your board, so this section is a reminder.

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
   - **Both buttons held for 10 seconds** (any current build, after the buttons are soldered). This is for the
     finished box, where RESET is hard to reach. The display counts down the last 5 seconds (`UPDATE IN 5` to
     `1`). It is implemented but its first run on a board is stage FW3.8.
3. Copy the file `firmware/out/ble_only-bench.uf2` (the "bench" build, made with
   `firmware/scripts/build.sh ble_only bench`) onto the drive, or flash it with the script. The board restarts
   by itself.

The bench build produces **simulated pedalling**, so you can test almost everything on the desk without the bike.
It is never for use on the bike. **One limit:** its fake reed pauses only 50 seconds between cycles (30 s + 20 s
without pulses), but the display turns off 60 seconds after the last pulse, so on the bench build **the display
never turns off**. To see the display turn off and wake again, flash the **release build** (nothing pedals
there) or the debug build.

**Check:** the board restarts and, on the Apple Watch, "Xbike" appears under Health Devices.

---

## A2. Solder the display

Look at [`wiring.svg`](wiring.svg), the "A2 Display" part. Four wires, four pins:

| Display pin (front view, left to right) | Goes to the board pin |
|---|---|
| GND | **GND** (through the ground bus, step A4) |
| VCC | **3V3** (right row, third from the top) |
| SCL | **D5** (left row, sixth from the top) |
| SDA | **D4** (left row, fifth from the top) |

The board seen from above with USB-C at the top: left column from top to bottom **D0, D1, D2, D3, D4, D5, D6**;
right column from top to bottom **5V, GND, 3V3, D10, D9, D8, D7**.

The display has its own 3.3 V regulator (the small part marked 662K) and its own 4.7 kΩ resistors on the bus. You
add **no** resistors and **no** capacitors. Its I2C address is 0x3C (the number 0x78 printed on it is the same
address in another notation).

**Choose how the wires meet the display's header pins.** Pick one:
- **Female jumper ends (easiest, no soldering on the display).** Take four jumper wires, cut off the male ends,
  and solder the cut ends to the board. The female ends push onto the display's header pins. Good for the first
  test; the connection can wobble, so fix it with tape in the box.
- **Soldering to the header pins.** Solder four wires straight onto the pins that are already on the display.
  A firmer connection for the final box.

**Wire length:** about **8–10 cm** each, so that the display can sit in the lid of a box later. Use four wires in
four different colours, and put a tape flag with the name (GND, VCC, SCL, SDA) on the display end of each.

Steps, one at a time:

1. USB unplugged. Cut the four wires, 8–10 cm each. Strip 2–3 mm at both ends.
2. Tin both ends of every wire (see "Soldering basics").
3. Tin the board pads you need now: **3V3, D4, D5** (not GND yet: that is step A4). Use very little solder and do
   not let a pad touch the next one.
4. Solder **VCC → 3V3**. Look at the joint. Is there any solder touching the **GND** or **D10** pad next to it?
   If yes, remove it with the iron before going on.
5. Solder **SDA → D4**. Look: nothing between D4 and D3 or D5.
6. Solder **SCL → D5**. Look: nothing between D5 and D4 or D6.
7. Attach the **GND** wire to the display, and leave its other end free for now (it goes to the ground bus in A4).
   Attach the display ends of the other three wires the same way (header pins or female ends).
8. Pull each wire gently. None may move.

**Check (multimeter on continuity, the symbol with the speaker, USB unplugged):**
- A tape-flagged wire's display end ↔ its board pad: **beeps** (VCC↔3V3, SDA↔D4, SCL↔D5).
- **3V3 ↔ the GND pad: must NOT beep.**
- **D4 ↔ D5: must NOT beep.**

If a check fails, stop. Most often it is a solder blob between two pads.

---

## A3. Solder the two buttons

Look at [`wiring.svg`](wiring.svg), the "A3 Two buttons" part.

A 12×12 mm tactile button has **four legs**. Inside, the two legs on one side are already joined to each other,
and the two legs on the other side are joined to each other. Pressing the button joins one side with the other.
That is why you must use **two legs that are diagonal to each other** (for example top-left and bottom-right):
that pair is always the switch, whichever way the button is turned. Two legs on the same side would be joined
all the time, which is useless.

**Find the right legs with the multimeter** (continuity mode, before soldering anything):
1. Put one probe on one leg and the other probe on a **diagonal** leg.
2. The meter must be **silent while the button is not pressed** and **beep only while you press it**. That pair
   is your switch. If it beeps all the time, you have two legs of the same side: try the diagonal one.
3. Mark the pair you will use with a dot of marker on the button.

You need two wires per button: one to a board pin, one to the ground bus. About **8–10 cm** each, in two colours
you can tell apart; flag them "UP pin", "UP gnd", "DOWN pin", "DOWN gnd".

Steps for **button UP ("+")**:
1. Cut two wires, strip and tin both ends. Tin the two diagonal legs lightly.
2. Solder wire 1 to one leg and wire 2 to the diagonal leg. Hold each joint still for 5 seconds.
3. Solder the other end of wire 1 to the board pad **D1**. Look at the joint: nothing between D1 and D0 or D2.
4. Leave the other end of wire 2 free for now (it goes to the ground bus in A4).

Steps for **button DOWN ("−")**: the same, but wire 1 goes to **D2**. Look: nothing between D2 and D1 or D3.

The pad **D3** stays empty: it is reserved for a third button that is not fitted in this build.

**Check (continuity, USB unplugged):**
- Button UP: board pad **D1** ↔ the free end of its ground wire: **silent**; **beeps only while the button is
  pressed**.
- Button DOWN: board pad **D2** ↔ the free end of its ground wire: **silent**; **beeps only while pressed**.
- **D1 ↔ D2: must NOT beep**, pressed or not.

---

## A4. The common ground (one GND pin, many wires)

Look at the panel "A4 Common ground" in [`wiring.svg`](wiring.svg).

The board has **only one GND pin** (right column, second from the top), but four wires must end on it: the display
GND, the ground of button UP, the ground of button DOWN, and, later, the ground of the reed branch (stage B). You
solve this with a **ground bus**: one short piece of bare wire soldered to the GND pad, and every ground wire is
soldered onto that bare wire.

Steps, one at a time:
1. Take a piece of bare solid wire about **3 cm** long (a cut-off resistor leg works). Straighten it.
2. Tin the GND pad lightly. Solder one end of the bare wire to it, so that the wire lies along the board edge,
   **not touching any other pad** (the 3V3 pad is next to GND: keep the wire away from it; if needed, bend the
   wire up and away from the board).
3. Tin the bare wire along its length in three or four places, about 5 mm apart.
4. Solder the display's GND wire onto the first spot on the bus.
5. Solder button UP's ground wire onto the second spot.
6. Solder button DOWN's ground wire onto the third spot.
7. Leave the fourth spot free for the reed ground in stage B.
8. Look at the whole bus: no blob joins two spots, and the bus touches nothing else.
9. Slide heat-shrink over the bus and its joints only after the checks below, and after stage B if you prefer
   (you can also cover it with a layer of tape for now).

An alternative without a bare wire: twist the stripped ends of all the ground wires together, tin the twist as
one joint, and run one more wire from that joint to the GND pad. Insulate the joint with heat-shrink.

**A5 comes next. Do not plug in USB yet.**

---

## A5. Checks before the first power-up

USB is still **unplugged**. Multimeter on continuity (the speaker symbol). Do each check and write down the result.

| # | Probes | Expected |
|---|---|---|
| 1 | **3V3 pad ↔ GND pad** | **no beep** (a beep means a short circuit: stop and find the blob) |
| 2 | **5V pad ↔ GND pad** | no beep |
| 3 | Button UP: **D1 ↔ GND pad** | beeps **only while pressed** |
| 4 | Button DOWN: **D2 ↔ GND pad** | beeps **only while pressed** |
| 5 | **D4 (SDA) ↔ D5 (SCL)** | no beep |
| 6 | **D4 (SDA) ↔ GND pad** | no beep |
| 7 | **D5 (SCL) ↔ GND pad** | no beep |
| 8 | **D4 or D5 ↔ 3V3 pad** | no beep |
| 9 | display VCC wire end ↔ 3V3 pad; display GND wire end ↔ GND pad | beeps |

**If any check fails, stop.** Do not plug in USB. Look at the joints under a bright light and compare with the
diagram.

---

## A6. First light with the bench firmware

1. Flash the bench build (A1). It contains the display and the button program (all current builds do). If the
   display stays dark, see the troubleshooting table at the end: wiring first. The LED still flashes green once
   at boot (red blinks instead if the battery is below 3.50 V; no battery is fitted yet).
2. Connect USB-C to the Mac, with the display and buttons soldered and checks A5 passed.

What you should see with the finished bench firmware (specification in [`tasks/plan.md`](../tasks/plan.md),
section 5):

- **The display lights up** and shows the **ride screen**: the **level** in large digits, **cadence** (rpm) and
  **power** (W) in smaller digits, a battery symbol and a Bluetooth symbol (connected or not). No flicker.
- At the start of simulated pedalling the level is shown inverted with the word **LEVEL?** for 15 seconds, or until
  you press a button.
- **Button UP:** level +1. **Button DOWN:** level −1. Always between 1 and 16. **Holding** a button repeats the
  step four times a second after about 0.6 s.
- If the display is **off**, the first press only **wakes** it and does not change the level.
- **Both buttons held for 2 seconds:** the information screen.
- **Both buttons held for 10 seconds:** the board restarts into the update mode and the drive appears on the Mac.
- Full brightness for 30 seconds after a press, then dimmed; it goes off 60 seconds after the simulated pedalling
  stops, and a button wakes it again.
- The Apple Watch still lists "Xbike" and shows cadence while you press buttons quickly.

**Check:** press each button 50 times (the acceptance of stage FW3.8 in [`tasks/todo.md`](../tasks/todo.md)): the
level changes by exactly one per press, never twice.

**Faking a pedal turn with a wire (optional, only for starting a ride without pedalling, for example on the
release build where nothing pedals).** Touch a wire, bare at both ends, between pad **D0** and the **GND pad**
(or the ground bus) for about half a second, release, and do it again within 10 seconds. Safe: D0 is an input
that the firmware holds high with its own pull-up (`CONFIG_XBIKE_REED_PULLUP=y`, the default); touching it to
GND is exactly what the reed switch does, and draws about 0.23 mA only while the wire touches. Never touch D0 to
3V3 or 5V, do not do it while the Y adapter is connected to the bike, and keep the other end of the wire away from
D1 and D2 (the buttons). What happens: each touch is one accepted pulse (the firmware ignores a second closing
within 100 ms and needs the line to open between pulses, so contact chatter counts once, and a touch longer than
5 s parks the input until it opens). Two accepted pulses within 10 s make the device ACTIVE: it starts
advertising, and the display wakes for the ride. The cadence this gives is meaningless (two pulses seconds apart); it
is a way to wake the device, not to measure anything.

**What to report if it does not work:**
- what you see on the display (nothing, a faint glow, garbage, a frozen picture), with a photo;
- the results of checks A5 (which number failed);
- whether the board's LED is on and whether the Mac sees the board;
- a photo of both sides of the board before power was applied.

---

# Stage B. On the bike (still powered from USB)

Do stage B only after the checkpoint of stage A: level from buttons, screens, cadence on the Watch, all from USB.

## B1. Measuring the bike's plug (10 minutes, no soldering)

This decides whether an extra 1 MΩ resistor is needed.

**What we measured on this bike** (inSPORTline Xbike Max, 2026-11-29): the line holds about **3.05 V even while
the console sleeps** (this is called **Variant A**), so the extra resistor is **not needed**; and the reed switch
gives **1 pulse per pedal revolution**. If you build this on the same bike, you can repeat the measurement as a
check. **For another bike, do the measurement below and decide from the table.**

1. Find the **red 2-pin plug** between the console and the frame. Unplug it.
2. Set the multimeter to **DC voltage**. On a meter with a dial choose the 20 V range. An auto-ranging meter (such
   as the ZL128B) has no ranges to choose: when the **V** symbol is lit and the screen says **DC**, it is ready.
3. Press any button on the console to wake it.
4. Put the probes on the **two pins of the half that goes to the console**. Write down the number (for example
   "3.01 V").
   - If the number is negative, swap the probes. The pin where the **black probe** sits when the number is
     positive is **GROUND (GND)**. The other pin is **SIGNAL**.
   - **If the meter shows no minus sign either way** (some auto-ranging meters hide it), find ground another way:
     take the batteries out of the console, switch the meter to continuity (speaker symbol) and touch one probe
     to the **"−" contact of the battery compartment** (the spring) and the other to each plug pin in turn. The
     pin that beeps is **GND**.
5. Leave the console for **5 minutes** (it goes to sleep) and measure again.
6. Photograph the plug and record both numbers.

| Result | What it is | What to do |
|---|---|---|
| Both awake and asleep ≈ 3 V | **Variant A** | the 1 MΩ resistor is **not needed** (this bike) |
| Awake ≈ 3 V, asleep ≈ 0 V | **Variant B** | a 1 MΩ resistor from D0 to 3V3 is needed (step B4) |
| Number above 3.4 V | stop | solder nothing, ask for help |

## B2. Mark the ground pin

On the console half of the plug, put a dot of permanent marker (or a strip of tape) on the plastic right next to
the **GND** pin you just found. From now on: **black wire = GND = the marked pin; red wire = SIGNAL = the other
pin.**

Try the jumper wires: the male pin must sit firmly in the half with sockets, and the female end firmly on the half
with pins. If an end wobbles, squeeze the female contact slightly or use another wire.

## B3. The Y adapter from two jumper wires (the bike cable is not cut)

Look at the "B Y adapter" part of [`wiring.svg`](wiring.svg).

Idea: the bike's red plug stays unplugged, and two jumper wires bridge its two halves. In the middle of each
jumper a branch wire is soldered on and goes to our board. The console still sees the reed switch as before.

```
 console half                                   reed-switch half
  GND pin (marked) ───── black jumper ──┬────────── one pin
  SIGNAL pin ─────────── red jumper ────│──┬─────── the other pin
                                        │  │
                              black branch  white/yellow branch (~15–20 cm)
                                        ▼  ▼
                                      to the board: GND and SIGNAL
```

**Does polarity matter?**
- **On the console half: yes.** The black jumper must be on the pin you marked as GND, the red one on the other
  pin. If they are swapped, nothing burns, but the board will not see the pulses.
- **On the reed-switch half: no.** The reed switch is a plain contact with no plus or minus. The two jumpers can go
  on its two pins either way round. Just make sure each jumper sits on its own pin and the two do not touch.

Steps:

1. Take one **black** and one **red** male-to-female jumper wire.
2. In the middle of the black jumper, remove about 5 mm of insulation **without cutting the copper** (score the
   insulation all the way round in two places with a knife and peel the ring off).
3. Cut a black branch wire of about 20 cm. Strip 5 mm at one end, wrap it around the bare spot, solder it, and
   cover the joint with heat-shrink or tape. Put a flag of tape on the far end and write **GND** on it.
4. Do the same with the red jumper and a white or yellow branch wire. Flag the far end **SIGNAL**.
5. Plug in: black jumper onto the **marked GND pin** of the console half, its other end onto either pin of the
   reed-switch half. Red jumper onto the two remaining pins.
6. Wrap the whole joint (both halves and the jumper ends) with tape so vibration cannot pull a pin out and bare
   metal cannot touch. Jumper pins have no latch; the tape is the latch.

**Check (multimeter, continuity, board not connected yet):**
- Black branch end ↔ the marked GND pin of the console half: it beeps.
- White/yellow branch end ↔ the other pin of the console half: it beeps.
- Black branch ↔ white/yellow branch with the pedals still: **no beep**. Turn the pedals slowly: it beeps once per
  pass of the magnet (that is the reed switch closing; on this bike it is once per pedal turn).
- The console shows speed when you turn the pedals, as before.

## B4. Branch to the board

USB unplugged. Look at the main drawing in [`wiring.svg`](wiring.svg), the left side.

1. Put the **1 kΩ resistor** in the break of the white/yellow (SIGNAL) wire: wire → resistor → short wire →
   board pad **D0**. Insulate the resistor with heat-shrink.
2. Solder the black (GND) branch to the **fourth spot of the ground bus** (step A4). Not to a second pad: the board
   has only one GND pin.
3. Solder nothing to **5V** or to any other pin.
4. **Variant B only:** a 1 MΩ resistor between **D0** and **3V3**. This bike does not need it.

**Check (continuity, USB unplugged):**
- **D0 ↔ GND pad: no beep** (with the pedals still).
- **3V3 ↔ GND pad: no beep.**

## B5. First ride from USB power

1. Plug the Y adapter into the bike's plug as in B3. Connect USB-C from the Mac to the board.
2. Pedal slowly: with the bench build you would see simulated pedalling, so flash the **debug build** (real reed,
   display and buttons, USB console) for the bike:
   `firmware/scripts/build.sh ble_only debug`, then `firmware/scripts/flash.sh firmware/out/ble_only-debug.uf2`.
3. The display wakes on the first pedal turn (from firmware stage FW4.2).

**Check:** one pedal turn is one count: 100 slow turns counted by hand give 100 on the device (stage FW4.2). The
cadence on the device and on the Watch matches the console within about 2 rpm.

---

# Stage C. Battery, last ⚠️

Only when stages A and B work, with the Watch and the bike. Look at the "C LAST step" panel of
[`wiring.svg`](wiring.svg). The **BAT+** and **BAT−** pads are on the **back** of the board (small gold squares
with labels).

1. **Disconnect USB.**
2. If the battery wires end in a plug, cut **one wire at a time** (red first, tape it, then black). Never cut both
   wires at once: the scissors would short the battery.
3. Multimeter on 20 V DC: red probe on the red wire, black probe on the black wire. It must read **+3.3 … +4.2 V**
   (with a plus sign). If it reads negative, the wire colours are swapped: stop and ask for help.
4. Strip 2 mm of each wire, apply flux, tin them.
5. Tin the BAT+ and BAT− pads.
6. Slide heat-shrink onto the wires beforehand (if it slips onto the pad that is not a disaster, but tape the joint).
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
| **Display dark** | 1. Is a current bench, debug or release build flashed (all contain the display program)? 2. VCC wire end ↔ 3V3 pad beeps, GND wire end ↔ GND pad beeps (USB unplugged). 3. SDA is on **D4** and SCL on **D5**, not swapped. 4. Display pins in the right order: GND, VCC, SCL, SDA seen from the front. 5. Wires from female ends pushed fully onto the header pins. 6. Measure 3.3 V between the 3V3 pad and the GND pad with USB connected. |
| **Display shows garbage or a frozen picture** | Almost always SDA and SCL swapped, or a loose wire; re-check A2. A long wire (over about 15 cm) can also disturb it: shorten. Report with a photo. |
| **A button does nothing** | USB unplugged: does the pin ↔ GND pad beep **only while pressed**? If it beeps always, you used legs of the same side (A3). If it never beeps, a joint is cold: re-solder. Is the right button on D1 (UP) and D2 (DOWN)? The first press with the display off only wakes it. |
| **A button acts twice** | Contact bounce is handled by the firmware (20 ms debounce, implemented in FW3.1). Report it with how fast you pressed; check the joint is firm and the leg pair is correct. |
| **The Watch does not list "Xbike"** | Is the board running (display or LED)? Open Health Devices on the Watch and look again. Is another phone or Mac connected to it? Reflash the bench build (A1). |
| **No cadence on the bike** | USB connected and the debug build flashed? Black jumper on the **marked GND pin**? D0 ↔ GND must not beep with the pedals still, and must beep once per turn when the magnet passes (B3 check). Repeat the B3 and B4 checks. Is the 1 kΩ resistor in the SIGNAL wire? |

## What to report after stage B1
- The two voltages (awake / asleep) and a photo of the plug with the GND marking.
- Whether the jumper wires sit firmly in both halves of the plug.
- How many beeps you count for one full turn of the pedals.
