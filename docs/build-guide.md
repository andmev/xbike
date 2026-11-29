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
| **JST-SM 2-pin "male + female" with wires** (for example SparkFun CAB-14574) | 2 pairs | Y-adapter spliced into the bike's red plug. The bike cable is not cut |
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
2. Set the multimeter to **V⎓ (DC voltage), 20 V**.
3. Press any button on the console to wake it.
4. Put the probes on the **two pins of the half that goes to the console**. Write down the number (for example "3.01 V").
   - If the number is negative, swap the probes. The pin where the **black probe** sits when the number is
     positive is **GROUND (GND)**. Mark it with a marker. The other pin is **SIGNAL**.
5. Leave the console for **5 minutes** (it goes to sleep) and measure again.
6. Photograph the plug with the marking and record both numbers.

| Result | What it is | What to do |
|---|---|---|
| Both awake and asleep ≈ 3 V | **Variant A** | the 1 MΩ resistor is **not needed** |
| Awake ≈ 3 V, asleep ≈ 0 V | **Variant B** | the 1 MΩ resistor is needed (step 5.4) |
| Number above 3.4 V | stop | ask for help, solder nothing |

7. Try the JST-SM connectors you bought: the female must fit the bike's male plug firmly, with a click, and vice versa.

---

## 2. First power-up of the board (no soldering)

1. Take the board out of the bag, connect USB-C to the Mac.
2. The LED should flash. A drive named **XIAO-SENSE** or **XIAO BOOT** appears on the Mac
   (if not, double-press the tiny RESET button next to the USB port quickly).
3. Flash the test program: the LED blinks once per second, and the Mac sees "Xbike test" over Bluetooth.

**Check:** it blinks, so the board is alive. The second board stays in its bag.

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

## 4. Y-adapter (the bike cable is not cut)

Idea: we unplug the bike's red plug and insert a "tee" between the halves.
The console still sees the reed switch as before, and a second pair of wires goes from the tee to our board.

```
 to console ──[bike plug]──►[our FEMALE]══╗              ╔══[our MALE]◄──[bike plug]── to reed switch
                                           ║    joint     ║
                                           ╚═════╦════════╝
                                                 ║ branch ~15–20 cm
                                                 ▼  to the board (SIGNAL and GND)
```

1. Take one **female** and one **male** JST-SM with wires. Shorten the wires to ~8 cm.
2. Find which wire of the female connector goes to the pin you marked as **GND** (continuity test with the multimeter in 🔊 mode).
   Do the same for the male one. Mark both GND wires with a piece of tape.
3. Cut 2 wires of ~20 cm each for the branch (preferably different colors: **black = GND**, **white/yellow = SIGNAL**).
4. Twist the **three GND wires** together: female GND + male GND + black branch wire. Solder, insulate with heat-shrink.
5. Do the same with the **three SIGNAL wires**. Solder, insulate.
6. Cover both joints together with wide heat-shrink.

**Check (multimeter 🔊):**
- GND of the female ↔ GND of the male ↔ black wire: it beeps.
- SIGNAL the same way.
- GND ↔ SIGNAL: **no beep** (no short).
- Plug it into the bike: the console shows speed when you turn the pedals, as before.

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
- Whether the JST-SM connectors you bought fit.
