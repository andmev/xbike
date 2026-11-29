# Building the Xbike bridge: step-by-step guide

Who this is for: you, with no electronics experience. We go step by step, and every step ends with a check.
If a check fails, **do not go on**. Stop and ask for help (open an issue or ask the maintainer).

Wiring diagram: [`wiring.svg`](wiring.svg).

---

## 0. What you need

### Already have
| Item | Purpose |
|---|---|
| 2 × Seeed XIAO nRF52840 (one is a spare; leave its bag sealed) | the brain of the bridge |
| LiPo 1500 mAh 494251 with a protection board (2 wires: red, black) | power |
| 1 kΩ resistor | protects the board input |
| Soldering iron, solder, thin 2-core wire, heat-shrink tubing | soldering |
| ZL128B multimeter | measuring |
| USB-C cable to a Mac | flashing and charging |

### To buy (all cheap, one order)
| Item | Quantity | Purpose |
|---|---|---|
| **2 jumper wires, male-to-female ("Dupont", 2.54 mm), one black and one red** | 2 (plus spares) | Y-adapter between the two halves of the bike's red plug. The bike cable is not cut. A matching JST-SM pair also works, but jumper wires fit the plug and are usually already at hand |
| **Resistor assortment** (1/4 W, must include **1 MΩ**) | 1 | the 1 MΩ is needed only for "Variant B" (step 1) |
| Flux (gel or pen) | 1 | clean soldering |
| Heat-shrink tubing 2–3 mm and 5–6 mm | a few | insulating each joint |
| Masking tape or a "third hand" with clamps | 1 | holds the wires while soldering |
| 3M VHB double-sided tape | 1 | mounts the enclosure to the frame |

Nothing else. We do not buy any handlebar sensors.

### Safety rules (read once)
1. **Battery.** Red = "+", black = "−". If you swap them, the board burns out instantly. The board has no reverse-polarity protection.
2. While soldering, the battery is **not connected** to the board and USB is **not connected**.
3. Bare battery wire ends must never touch each other. Tape the ends one at a time.
4. Charge only indoors, not next to a radiator.
5. Soldering iron: 320–350 °C. Touch a pad for no longer than 3 seconds, or it will lift off.

---

## 1. Measuring on the bike (10 minutes, no soldering)

This decides whether the 1 MΩ resistor is needed.

1. Find the **red 2-pin plug** between the console and the frame (the one that was continuity-tested earlier). Unplug it.
2. Set the multimeter to **DC voltage**. On a meter with a dial choose the 20 V range. An auto-ranging meter
   (such as the ZL128B) has no ranges to choose: when the **V** symbol is lit and the screen says **DC**, it is ready.
3. Press any button on the console to wake it.
4. Put the probes on the **two pins of the half that goes to the console**. Write down the number (for example "3.01 V").
   - If the number is negative, swap the probes. The pin where the **black probe** sits when the number is
     positive is **GROUND (GND)**. Mark it with a marker. The other pin is **SIGNAL**.
   - **If the meter shows no minus sign either way** (some auto-ranging meters hide it), find ground another way:
     take the batteries out of the console, switch the meter to continuity (🔊) and touch one probe to the **"−"
     contact of the battery compartment** (the spring) and the other to each plug pin in turn. The pin that beeps
     is **GND**.
5. Leave the console for **5 minutes** (it goes to sleep) and measure again.
6. Photograph the plug with the marking and record both numbers.

| Result | What it is | What to do |
|---|---|---|
| Both awake and asleep ≈ 3 V | **Variant A** | the 1 MΩ resistor is **not needed** |
| Awake ≈ 3 V, asleep ≈ 0 V | **Variant B** | the 1 MΩ resistor is needed (step 5.4) |
| Number above 3.4 V | stop | ask for help, solder nothing |

7. **Mark the plug so the wires cannot be mixed up later.** On the console half, put a dot of permanent marker
   (or a strip of tape) on the plastic right next to the **GND** pin you just found. From now on:
   **black wire = GND = the marked pin; red wire = SIGNAL = the other pin.**
8. Try the jumper wires: the male pin must sit firmly in the half with sockets, and the female end firmly on the
   half with pins. If an end wobbles, squeeze the female contact slightly or use another wire.

---

## 2. First power-up of the board (no soldering)

1. Take the board out of the bag, connect USB-C to the Mac.
2. The LED should flash. A drive named **XIAO-SENSE** or **XIAO BOOT** appears on the Mac
   (if not, double-press the tiny RESET button next to the USB port quickly, like a mouse double-click).
3. Flash the test program: the LED blinks once per second, and the Mac sees "Xbike test" over Bluetooth.

**Check:** it blinks, so the board is alive. The second board stays in its bag.

**Flashing later (no RESET presses needed in most cases).** Run `firmware/scripts/flash.sh <file.uf2>`. If the
board is running one of our debug or bench programs, the script restarts it into flashing mode by itself and copies
the file; it prints what it is doing. This does **not** work with the factory program or with a release build: then
press RESET twice quickly, or run the script with `--wait 30` and press RESET twice while it waits.

---

## 3. Solder the battery ⚠️

The **BAT+** and **BAT−** pads are on the **back** of the board (small gold squares with labels).

1. Disconnect USB.
2. If the battery wires end in a plug, cut **one wire at a time** (red first, tape it, then black).
   Never cut both wires at once: the scissors would short the battery.
3. Multimeter 20 V⎓: red probe on the red wire, black probe on the black wire. It must read **+3.3…4.2 V** (with a plus sign).
   If it reads negative, the wire colors are swapped: ask for help.
4. Strip 2 mm of each wire, apply flux, tin them (coat with solder).
5. Tin the BAT+ and BAT− pads.
6. Slide heat-shrink onto the wires beforehand (if it slips onto the pad that is not a disaster, but tape the joint with Kapton/tape).
7. **Red → BAT+.** Check the label once more. Solder.
8. **Black → BAT−.** Solder.
9. Check that there is no solder blob between the pads.

**Check:**
- Without USB the board blinks (it runs from the battery).
- Connect USB: a small **green/red charging indicator** lights up.
- After a few hours the battery voltage (multimeter on the wires) rises.

---

## 4. Y-adapter from two jumper wires (the bike cable is not cut)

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
2. In the middle of the black jumper, remove about 5 mm of insulation **without cutting the copper**
   (score the insulation all the way round in two places with a knife and peel the ring off).
3. Cut a black branch wire of ~20 cm. Strip 5 mm at one end, wrap it around the bare spot, solder it, and cover the
   joint with heat-shrink or tape. Put a flag of tape on the far end and write **GND** on it.
4. Do the same with the red jumper and a white or yellow branch wire. Flag the far end **SIGNAL**.
5. Plug in: black jumper onto the **marked GND pin** of the console half, its other end onto either pin of the
   reed-switch half. Red jumper onto the two remaining pins.
6. Wrap the whole joint (both halves and the jumper ends) with tape so vibration cannot pull a pin out and bare
   metal cannot touch. Jumper pins have no latch; the tape is the latch.

**Check (multimeter, continuity 🔊, board not connected yet):**
- Black branch end ↔ the marked GND pin of the console half: it beeps.
- White/yellow branch end ↔ the other pin of the console half: it beeps.
- Black branch ↔ white/yellow branch with the pedals still: **no beep**. Turn the pedals slowly: it beeps once per
  pass of the magnet. (That is the reed switch closing; it also tells you how many pulses one pedal turn gives.)
- The console shows speed when you turn the pedals, as before.

---

## 5. Branch → board

View of the board **from above, USB-C at the top**. Left pins from top to bottom: **D0**, D1, D2, D3, D4, D5, D6.
Right pins from top to bottom: 5V, **GND**, **3V3**, D10, D9, D8, D7.

1. **1 kΩ resistor** in the break of the white (SIGNAL) wire: wire → resistor → short wire → **D0**.
   Insulate the resistor with heat-shrink.
2. Black (GND) → **GND** (right row, second from the top).
3. Solder nothing to **5V** or to any other pin.
4. **Variant B only:** a **1 MΩ** resistor between **D0** and **3V3** (directly on the board, legs short,
   one leg together with the wire at D0, the other at 3V3).

**Check:**
- Continuity: D0 ↔ GND **does not beep**.
- Plug the tee into the bike and power the bridge: on every pedal turn the LED blinks (test firmware).

---

## 6. What happens next (no action from you)
- Firmware: cadence on the Watch, sleep/wake, battery shown in Health Devices.
- Then Home: a "Bike" device in Home, resistance level from iPhone/Watch/Siri.
- Enclosure for a 3D printer.

## What to report after step 1
- The two voltages (awake / asleep) and a photo of the plug with the GND marking.
- Whether the jumper wires sit firmly in both halves of the plug.
- How many beeps you count for one full turn of the pedals.
