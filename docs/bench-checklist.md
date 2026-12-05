# Bench checklist: bring up the release-candidate firmware at the desk

One page, in order, for the day the display and the two buttons are soldered and the firmware runs for the first
time with them. **The bike is not connected. The battery is not soldered and stays off until the very end.**
Everything here comes from the repository; each section names its source. Where the repository does not decide
something, a box says **Owner decision** and gives the default that the firmware uses today.

How to read a step: **Do** = what you do. **See** = what you should see. **If not** = the most likely cause and
what to do. If a step fails and "If not" does not fix it, stop, write down what you see (photo), and go to
section 8 and section 9.

Sources: [`build-guide.md`](build-guide.md) (soldering stage A), [`wiring.svg`](wiring.svg),
[`../tasks/plan.md`](../tasks/plan.md) sections 4.1, 5, 10, [`../tasks/todo.md`](../tasks/todo.md) FW3.7 to FW3.9,
[`../tasks/fw3r.md`](../tasks/fw3r.md), [`apple-ble-compliance.md`](apple-ble-compliance.md),
[`perf-ledger.md`](perf-ledger.md), [`diagnostics.md`](diagnostics.md), [`screens.png`](screens.png),
[`firmware-architecture.md`](firmware-architecture.md).

Contents: 0 Desk, 1 Safety and shorts, 2 Solder, 3 Flash, 4 First light, 5 Watch with power, 6 Hardware checks,
7 Performance capture, 8 If something goes wrong, 9 What to send back, Discrepancies still open, Plan vs firmware.

---

## 0. What you need on the desk

| Item | Why |
|---|---|
| The XIAO nRF52840 board (the second board stays sealed as a spare) | the device |
| 0.96" OLED display (4 pins, front view left to right: GND, VCC, SCL, SDA) and 2 tactile buttons 12x12 mm | what you solder |
| Thin wire (two or more colours), a 3 cm piece of bare wire for the ground bus, solder, flux, soldering iron, heat-shrink, tape | soldering |
| Multimeter in continuity mode (the ZL128B), bright light or phone camera for photos | checks |
| USB-C cable (data cable, not charge-only) to the Mac | power and flashing |
| Apple Watch with Health Devices (Settings, Bluetooth), and the iPhone it belongs to | section 5 |
| Optional: LightBlue (Mac App Store) or nRF Connect (iPhone) | sections 6 and 8 (diagnostics) |
| A short loose wire with bare ends | optional: touching D0 to GND to fake two pedal turns on the release build (procedure: [`build-guide.md`](build-guide.md) A6, "Faking a pedal turn with a wire") |

**NOT on the desk yet: the LiPo battery.** Do not solder it. It is stage C of the build guide, after everything
here works.

Rules for the Mac:

- **Nothing is installed on macOS.** Every build runs through the repository's container scripts
  (`firmware/scripts/*.sh`). The only prerequisite is the container runtime: `brew install container`
  ([`README.md`](../README.md), Quick start). The first `build.sh` run downloads the pinned SDK (about 3 GB).
- All commands below are run **from the repository root**.
- **The Mac must be unlocked** while you flash. A locked Mac will not mount the `XIAO-SENSE` bootloader drive, and
  `flash.sh` then waits and fails with "No bootloader volume found".
- Only one container may use the SDK volume at a time: do not start two builds at once.

Two firmware images are used today (the files appear in `firmware/out/` after a build):

| Image | Command | File | What it is |
|---|---|---|---|
| **bench** | `firmware/scripts/build.sh ble_only bench` | `firmware/out/ble_only-bench.uf2` | debug build plus a **fake reed** that pedals by itself, plus a USB serial console. **Never for a bike.** Its display never turns off (only 50 s without pulses per cycle, against 60 s): see 4.3. |
| **release** | `firmware/scripts/build.sh ble_only release` | `firmware/out/ble_only-release.uf2` | the battery build: no USB serial, no console, no fake reed. This is the release candidate. |

(`build.sh` also accepts `debug`; the variant defaults to `release`. Source: `firmware/scripts/build.sh`,
`build_inner.sh`.)

---

## 1. Before soldering: safety and a short check

1. **Do**: read the safety rules of [`build-guide.md`](build-guide.md) section 0 once. Key ones: USB unplugged and
   battery not connected while soldering; nothing ever on the **5V** pad; the display takes power from **3V3**
   only; a button connects a pin to GND and nothing else; iron at 320 to 350 degrees C, at most 3 seconds on a pad.
   **See**: nothing to see, but you have read it. **If not**: do not start.
2. **Do**: look at the board with the multimeter before you solder anything: **3V3 pad to GND pad**, then **5V pad to
   GND pad** (USB unplugged). **See**: no beep on both. **If not**: the board itself is shorted; stop and do not use
   it (that is why a second board is in the bag).
3. **Do**: take a photo of both sides of the bare board. **See**: two photos. They are required by FW3.7 and by
   section 9.

---

## 2. Solder the display and the two buttons (FW3.7)

Follow [`build-guide.md`](build-guide.md) stage A (breadboard) and stage B (perfboard) and keep
[`wiring.svg`](wiring.svg) and [`perfboard.svg`](perfboard.svg) open. Summary
(pins checked against `firmware/app/boards/xiao_ble.overlay` and `tasks/plan.md` 4.1; they agree):

| Wire | From | To | Chip pin |
|---|---|---|---|
| Display VCC | 3V3 pad (right column, 3rd from top) | display VCC | - |
| Display GND | ground bus | display GND | - |
| Display SDA | **D4** | display SDA | P0.04, `i2c1` |
| Display SCL | **D5** | display SCL | P0.05, `i2c1` |
| Button UP "+" | **D1** to GND, two **diagonal** legs | | P0.03, pull-up inside the chip |
| Button DOWN "-" | **D2** to GND, two **diagonal** legs | | P0.28, pull-up inside the chip |
| Grip board `+` / `−` / `O` / `E` | 3V3 / GND / **D6** / **D7** | grip header | P1.11 (O), P1.12 (E); optional on the bench (build guide A4) |
| Reed (D0) | one reed wire through 1 kΩ to **D0**, the other to GND | | P0.02, pull-up inside the chip; empty on the bench unless you try the reed (build guide A5) |
| D3 (reserved), 5V, everything else | **nothing** | | |

The board has one GND pad: all grounds meet on the **ground bus** (on the perfboard, a bare wire along row 19 on
the back), build guide stage B.
The display module has its own regulator and pull-ups: add no resistors.

Steps:

1. **Do**: solder display VCC to 3V3, SDA to D4, SCL to D5 (display GND later, in step 4). After each joint look
   under a bright light. **See**: small shiny joints, no solder between neighbouring pads. **If not**: remove the
   blob with the iron before going on.
2. **Do**: for each button, find the **diagonal** pair of legs with the multimeter: silent when not pressed, beeps
   only while pressed. Solder one wire to each leg of the pair. **See**: the meter behaves as described. **If not**:
   it beeps all the time: you hold two legs of the same side; use the other diagonal.
3. **Do**: solder button UP's pin wire to **D1** and button DOWN's pin wire to **D2**. **See**: nothing touches D0,
   D3 or the neighbouring pad. **If not**: re-melt and clean.
4. **Do**: build the ground bus (build guide B2): the bare wire along row 19 on the back, then the ground wires
   (XIAO GND, display GND, both buttons) onto it. **See**: a bus that touches nothing else, and GND to 3V3 does not
   beep. **If not**: find the solder bridge to the 3V3 line.
5. **Do (check with a multimeter before power, USB unplugged, continuity mode)**: write down each result.

| # | Probes | Expected | Result |
|---|---|---|---|
| 1 | 3V3 pad to GND pad | **no beep** | |
| 2 | 5V pad to GND pad | no beep | |
| 3 | UP: D1 to GND pad | beeps **only while pressed** | |
| 4 | DOWN: D2 to GND pad | beeps **only while pressed** | |
| 5 | D1 to D2 | no beep, pressed or not | |
| 6 | D4 to D5 | no beep | |
| 7 | D4 to GND pad | no beep | |
| 8 | D5 to GND pad | no beep | |
| 9 | D4 or D5 to 3V3 pad | no beep | |
| 10 | display VCC wire end to 3V3 pad; display GND wire end to GND pad | beep | |

   **See**: all ten as in the table. **If not**: do **not** plug in USB. Look for a solder blob (most common) or a
   cold joint; compare with the diagram.
6. **Do**: take a photo of both sides of the finished assembly before power is applied. **See**: two photos.

---

## 3. Flash

### 3.1 Build (once per image)

```
firmware/scripts/build.sh ble_only bench
firmware/scripts/build.sh ble_only release
```

**See**: the script ends with the path `firmware/out/ble_only-bench.uf2` (or `-release.uf2`) after the UF2 safety
check and a size table (the release image is about 180 780 B of flash and 51 132 B of RAM, `perf-ledger.md` 2.1 and 9). **If not**: read the last error lines; the first run needs a network connection for the
SDK. If it says "Apple Container is required", run `brew install container`.

### 3.2 Flash the bench image first

```
firmware/scripts/flash.sh firmware/out/ble_only-bench.uf2
```

What the script does (read from `firmware/scripts/flash.sh`):

1. It always runs the UF2 safety check first (`tools/fw/check_uf2.py`); a file that fails is refused. There is no
   way to skip it.
2. If a bootloader drive (`/Volumes/XIAO-SENSE` or `/Volumes/XIAO-BOOT`) is already mounted, it copies the file.
3. If not, and exactly one `/dev/cu.usbmodem*` port exists, it sends the **1200-baud touch** (it opens the port at
   1200 baud and toggles DTR, `tools/fw/usb_touch.py`). A **bench or debug** image sees it and restarts into the
   bootloader by itself. The script waits up to 15 seconds for the drive, then copies the file.
4. The board reboots by itself after the copy.

**Does not work** with the factory program or a **release** image (they have no USB serial). Then use the
fallback below. If two or more `usbmodem` ports exist (for example another board), the script refuses to touch
any of them: add `--port /dev/cu.usbmodemXXXX`.

**Fallback: double press of RESET.** Press the tiny RESET button next to the USB port **twice, quickly, like a
mouse double-click** (the window is about half a second; a slow second press only restarts the board). The
`XIAO-SENSE` drive appears. Then run the same `flash.sh` command, or run it first with a wait and press RESET while
it waits:

```
firmware/scripts/flash.sh --wait 30 firmware/out/ble_only-bench.uf2
```

**See**: "Copied ... The board reboots by itself." and the drive disappears. **If not**: see section 8
("cannot enter bootloader"). Remember: Mac unlocked.

### 3.3 Which firmware is running?

| Question | Bench image | Release image |
|---|---|---|
| Does a `/dev/cu.usbmodem*` port appear (`ls /dev/cu.usbmodem*`) while the board runs? | **yes** (USB serial console) | **no** |
| Does the 1200-baud touch work? | yes | no (double RESET, or hold both buttons 10 s) |
| Does cadence show without pedalling? | **yes**: fake reed, cycle of 305 s (20 s idle, 60 s at 60 rpm, 60 s at 90 rpm, 15 s stop, 120 s at 80 rpm, 30 s idle) | no: nothing pedals |
| INFO screen firmware line (`FW ...`) | shows the version | the same text: the **screen does not tell bench from release**; the USB port does |

To read the console of the bench image: `cat /dev/cu.usbmodemXXXX` in a terminal (the name differs; use `ls`).

**Read the boot summary, not the start-up lines.** The Mac opens the USB console a moment after the board starts,
so the lines printed in the first fraction of a second (`ble: ready ...`, `display: not found ...`,
`display: panel found`) are usually lost. The bench and debug images therefore print a **boot summary** of two lines
5 s after boot and again every 60 s; every check below reads its fields:

```
boot summary: fw <version>, reset <reason>, ..., battery <mV> mV usb <0|1> charging <0|1>, ble <address> (random), up <s> s
boot summary: display <found|not found|disabled>, errors <n>, retries <n>, frames <n>; serial <16 hex>; tx power controller <n> dBm (link), advertised <n> dBm
```

`display found`: the panel answered. `display not found`: no panel answered yet; the firmware tries again every 5 s
(`retries` counts the attempts), so a panel connected later comes up by itself within 5 s. `display disabled`: an
image built without the display. `errors` counts every failed display call (each failed attempt too).
`tx power controller`: the TX power the controller reports for the latest connection; before the first connection
it reads `not read (no connection yet)`. The controller in this build cannot report its advertising power directly
(`apple-ble-compliance.md` A5); with one default power for all radio activity the link value is the same.

**At power-on** a brief flash of random pixels on the panel is possible (its memory holds noise until the
firmware clears it, a fraction of a second later): harmless.
The firmware version is also readable over Bluetooth (Device Information "Firmware Revision" and the Diagnostics
service, `diagnostics.md`).

**Owner decision (build to carry through the checklist)**: sections 4 to 6 are written for the **bench image**
(it pedals by itself) with a few tests that need the **release image**, marked "release". Default: bench first,
then flash release for those tests.

---

## 4. First light (FW3.8, experiment X8)

Flash the **bench** image (3.2). Plug in USB. Keep a stopwatch.

### 4.1 Boot mark

**Do**: plug in USB (or press RESET once). Watch the display and the small LED. **See**: the LED flashes **green**
once (150 ms) (with a battery below 3.50 V it would blink **red** instead; no battery is fitted today). The display shows the wordmark **"xbike"** (lower case, wiped in over about 4 frames, dimmed) and
goes dark after about **1.5 s**. **If not**: dark display from the start: section 8.

> **Owner decision (new): the boot mark turns the display on for 1.5 s at every power-on** (not at a boot with a
> low battery). Default: **yes**. Also: **a press during the boot mark only wakes the display**, it does not
> change the level (the boot mark is not a wake). Default: **only wake**. Both are in
> `firmware-architecture.md` 5.4 ("Motion") and perf-ledger section 9; neither is in the plan or an open question.

### 4.2 The screens and how to reach them

Compare with [`screens.png`](screens.png) (golden images; the board shows the same thing).

| Screen (name in `screens.png`) | How to reach it | What you see |
|---|---|---|
| **Ride** (`RIDE`) | the bench pedals from 20 s after boot; or any press when the display is off | caption `LEVEL`, the level large at the left, `RPM` (cadence) and `W` (power) at the right, Bluetooth rune and battery outline at top right; Bluetooth rune solid when a Watch is connected, lighter when not; level `--` and `W` `--` when no level is set |
| **LEVEL? prompt** (`PROMPT`) | when pedalling starts (about 20 s after boot) | the level dark on a lit block, caption `LEVEL?`, for 15 s or until a press |
| **No level** (`RIDE_LEVEL_0`, `PROMPT_LEVEL_0`) | first start with no stored level | level shows `--`; no power is sent; the first press selects level 1 |
| **INFO** (`INFO`) | hold **both** buttons for 2 s | `FW <version>`, `BAT <mV> MV`, `RST <reset reason number>`, `ADDR <4 hex digits>` (the end of the Bluetooth address); closes after 10 s |
| **UPDATE IN** (`INFO_COUNTDOWN`) | keep holding both buttons after INFO appears | caption `UPDATE IN` and a large number 5 down to 1; at 0 the board restarts into the bootloader |
| **CONNECTED** (`RIDE_CONNECTED_2`) | a Watch subscribes while the display is on | for 2 s: a check mark, then check mark and `CONNECTED` in the caption band |
| **LOW BATTERY** (`LOW_BATTERY`) | battery below 3.50 V (needs a battery; not testable today) | `LOW BATTERY`, percent large, empty battery outline |
| **CHECK LEVEL** (`CHECK_LEVEL`) | the level disagrees with the coast-down or plausibility check; in the first weeks only logged, not shown | not expected on the bench |
| **SAFE** (`RIDE_SAFE_MODE`) | five quick abnormal resets (safe mode) | `-- SAFE` in the power place |
| **Off** (`OFF`) | display idle timeout | black |

> **Owner decision (new): the words `CONNECTED` and `UPDATE IN`**, and **the battery symbol always visible** on the
> ride screen, were added by the screen package (R5) and are not in the plan's text. Defaults: **kept as is**
> (plan section 5 already says "a battery symbol" on the ride screen; the rest is new). Also the look
> (`screens.png`) still waits for your approval (`tasks/fw3r.md`, R5).

**Orientation check (X8)**: the picture must be upright and not mirrored. **If not**: tell the developer which way
it is wrong (upside down, mirrored left to right, mirrored top to bottom): the fix is two lines in
`firmware/app/boards/xiao_ble.overlay` (`segment-remap`, `com-invdir`), not a soldering fault.

### 4.3 Button rules of plan section 5: tick-box tests

Run these in order. Use the stopwatch. "Level" is the large number.

| # | Rule | Do | See | Pass |
|---|---|---|---|---|
| 1 | **First press only wakes** (Q11) | Let the display go dark (see test 9; in the bench use the 4.1 boot mark: right after the boot mark ends and before pedalling starts, 1.5 s to 20 s after boot), then press UP once | the display wakes at full brightness; the level does **not** change | [ ] |
| 2 | Short press steps the level | with the display on and no prompt shown, press UP, then DOWN | +1, then -1; never below 1 or above 16 | [ ] |
| 3 | No stored level (first start) | on a board with no stored level, press UP once | `--` becomes **1**; no power is sent until then | [ ] |
| 4 | Exactly one step per press | press each button 50 times (FW3.8 acceptance in `tasks/todo.md`; the build guide A6 says the same) | each press changes the level by exactly 1, never 2 | [ ] UP [ ] DOWN |
| 5 | Hold repeats | hold UP | first repeat after about **0.6 s**, then **4 per second**, stops at 16; hold DOWN: stops at 1 | [ ] |
| 6 | Prompt: first press only confirms | wait for `LEVEL?` (pedalling start) and press UP once | the prompt closes, the level is **unchanged**; a second press changes it | [ ] |
| 7 | Prompt expires | let `LEVEL?` sit | it closes by itself after **15 s** | [ ] |
| 8 | Both held 2 s = INFO | press both buttons together (within 150 ms of each other) and hold | after **2 s** the INFO screen; it closes after 10 s or a press; **no level change** from the chord | [ ] |
| 9 | Dim after 30 s | press a button, watch | full brightness; after **30 s** without a press it dims (while pedalling it stays on, dimmed) | [ ] |
| 10 | Off after 60 s (**release** image) | release image, nothing pedalling: press a button, then leave it | full, dim after 30 s, **off 60 s** after the last press | [ ] |
| 11 | Pixel shift each minute | look at a fixed spot (a corner of the level digit) for 3 minutes | the whole picture moves by one pixel about once per minute | [ ] |
| 12 | Both held 10 s = bootloader | hold both buttons; INFO appears at 2 s; `UPDATE IN 5 ... 1` counts the last 5 s | the display goes off, the board restarts, the drive `XIAO-SENSE` appears on the Mac. **To get back:** press RESET once (the bootloader starts the installed firmware again), or copy an image with `flash.sh` (3.2) | [ ] |
| 13 | Buttons held at boot do nothing | hold both buttons while plugging in USB | no bootloader; normal boot (U16) | [ ] |
| 14 | Cadence stays steady while pressing | pair the Watch (section 5) or use nRF Connect on CSC, then press fast for 20 s | one CSC notification per second, no gap in the revolution counter | [ ] |
| 15 | Console shows no display errors (bench) | `cat /dev/cu.usbmodemXXXX` for 2 minutes while pressing; read the boot summary (3.3) at the start and at the end | both summaries say `display found, errors 0, retries 0`; **no** `display: ... failed` or `display: ... errors in a row` lines | [ ] |

Important about the bench image and the 60 s rule: the fake reed script leaves only **50 s** without a pulse
between cycles (30 s closing idle + 20 s opening idle), which is **less than 60 s**, so with the bench image the
display **never goes off** (limitation described in `firmware-architecture.md` 3.5 and `build-guide.md` A1; see "Discrepancies still open", item 1). Test 10 therefore needs the release image.
With the release image nothing pedals: the display stays dark until you press a button.

On the release image, ride-start tests can be done by touching a wire from **D0** to **GND** twice within 10 s
(a fake pedal turn; electrical safety and what it does: [`build-guide.md`](build-guide.md) A6, "Faking a pedal
turn with a wire"). The wire must touch only D0 and GND, never 3V3 or 5V.

**FW3.8 acceptance (todo.md)**: display shows the ride screen from the 3V3 rail without flicker; contrast full and
dim are visible (tests 9 and 2); blanks 60 s after the ride stops and wakes on a button (tests 1 and 10); 50
presses one step each (test 4); hold repeat (5); INFO (8); both held 10 s restarts into the update mode (12);
console has no display errors and cadence stays 1 Hz while pressing (14, 15).

### 4.4 Tick-list of first light

- [ ] 4.1 boot mark and LED green flash seen
- [ ] picture upright, not mirrored; no flicker; text sharp
- [ ] dim is readable in the room (dim contrast `0x10`, full `0xFF`; see Owner decision below)
- [ ] tests 1 to 15 above

> **Owner decision (not in the plan): contrast values.** Full = `0xFF`, dim = `0x10` ("the lowest value that stays
> readable"), chosen at first light. Default: as is. Tell the developer if dim is too dark or too bright
> (`XBIKE_DISPLAY_CONTRAST_DIM` in `firmware/app/Kconfig.xbike`).

> **Owner decisions Q9 to Q14 and Q15 (plan section 10), defaults used by this firmware**
>
> | Q | Question | Default in the firmware |
> |---|---|---|
> | Q9 | two buttons or three (MODE) | **two**; D3 reserved |
> | Q10 | display while riding | **stays on, dimmed** (about 10 to 13 percent of the battery per month, instead of 2 to 3 percent) |
> | Q11 | first press with the display off | **only wakes** |
> | Q12 | text | **English, few words** |
> | Q13 | where the box sits on the bike | where the stock console was (decide before FW4) |
> | Q14 | charge current | **decided 2026-12-02: 100 mA**; the firmware charges at **about 100 mA** by default (`CONFIG_XBIKE_CHARGE_CURRENT_100MA=y`, pin P0.13 driven LOW); `n` gives about 50 mA |
> | Q15 | grip heart rate to the Watch | **no** (shown on the display later) |
>
> Write "ok" or your change next to each in section 9. Q13 and Q14 do not affect the bench.

### 4.5 FW3.8 tick-off

- [ ] FW3.7: continuity checks passed, photos taken
- [ ] FW3.8: all three acceptance bullets (see above)

---

## 5. Apple Watch with power (FW3.9, experiment X3)

Use the **bench** image so the cadence is real data. Plug into USB. Pair **after** you have set a level.

1. **Do**: make sure the display shows the ride and set a level with the buttons (say 8). **See**: the level shows
   8 and `W` shows a number (power is sent only when a level is set). **If not**: with `--` there is no power by
   design: press UP once.
2. **Do**: on the Watch open **Settings, Bluetooth, Health Devices** (the path used in
   `apple-ble-compliance.md` H7 and `findings.md`). Wait for the board to advertise: it starts about 20 s after boot
   (when the first pedal pulses begin), fast for 30 s, then slowly. **See**: **Xbike** in the list. **If not**:
   section 8 ("Watch does not see Xbike"). No pairing code is asked: the device has no pairing (`CONFIG_BT_SMP=n`).
3. **Do**: tap **Xbike** to connect it. **See**: on the device display, `CONNECTED` with a check mark for 2 s
   (only if the display is on at that moment; with the display off nothing is shown), and the Bluetooth rune turns
   solid. **If not**: wait for the next advertising; tap again.
4. **Do**: start an **Indoor Cycle** workout on the Watch. **See**: **cadence** moves with the bench script (60,
   90, stop, 80 rpm) and **power** appears. Record what the Watch shows for power, and compare with the display.
   **If not**: no power but cadence: check that the level is not `--`; record it.
5. **Do**: change the level with the buttons during the workout (several steps up, then down). **See**: the power on
   the Watch follows within a few seconds. Record the numbers (level, W on the display, W on the Watch).
6. **Do**: observe **what the Watch shows when power stops while cadence goes on**. This happens when no level is
   set (the display shows `--`). Flashing keeps the stored level (every update method keeps storage), and the
   repository documents no way to clear it from the buttons, so this case exists only on a board that never stored
   a level (first start, FW3.8 test 3). **If the board already has a level, write "could not test"** and do not
   invent a way. **See**: with the default policy (`CpsPolicy::Suppress`: no Cycling Power Measurement is sent
   when the level is unknown) the Watch shows cadence and no power. Record exactly what it shows (zero, dashes,
   nothing, an alert).
7. **Do**: end the workout, leave the Watch near the board, and watch whether the connection stays outside a
   workout (Health Devices shows "Connected"). Record it.

> **Owner decision (FW3.9): the "power unknown" policy.** The specification has no "no data" value for power. The
> default is `Suppress`: send **no** power while the level is unknown (no level, CHECK LEVEL conflict, safe mode)
> and let cadence go through CSC. The alternatives `ZeroWatts` and `CadenceOnly` exist in the code. After your
> observations in step 6 the choice is written into `firmware-architecture.md` 5.2.

FW3.9 acceptance: [ ] Watch shows power; [ ] it changes with the buttons; [ ] what it shows without a level is
recorded; [ ] whether it stays connected outside a workout is recorded; [ ] policy chosen.

---

## 6. Bluetooth, display and power checks

Fill the "Result" column. Mark pass or fail and write a number where one is asked.

### 6.1 Bluetooth hardware checks H1 to H9 and one extra

Source: `apple-ble-compliance.md`, "Hardware checks", and the "Manual Bluetooth check" of
[`tools/hil/README.md`](../tools/hil/README.md). Use the **debug** image for the console lines (the bench image is
a debug image and shows them too). The Mac listener (`tools/hil/build.sh`, then
`open -W -n --stdout /tmp/xbike.log --stderr /tmp/xbike.log tools/hil/build/XbikeCheck.app --args --duration 30 --name Xbike; cat /tmp/xbike.log`) is built once; the first time macOS asks to let XbikeCheck use Bluetooth: allow it.
On the bench image the device is ACTIVE (advertising) whenever the fake reed pedals.

| # | Check | How | Pass | Result |
|---|---|---|---|---|
| H1 | TX Power Level on air is 0 dBm | run XbikeCheck; read the boot summary (3.3) | `found` line has `"tx_power":0`; after XbikeCheck has connected, boot summary `tx power controller 0 dBm (link), advertised 0 dBm` (the two equal; `not read (no connection yet)` after a connection, or a `ble: link <n> TX power not readable` line = the read failed: report it). Cross-check: nRF Connect on the iPhone, phone about 1 m from the board, shows TX Power Level 0 dBm and RSSI roughly -45 to -65 dBm | |
| H2 | New Device Information fields | XbikeCheck `device_info` lines, run twice across a reflash | `serial` 16 hex digits (same as `serial <S>` in the boot summary, 3.3), `hardware` `xiao_ble/nrf52840`, `software` `NCS 3.4.2`; serial unchanged after reflash | |
| H3 | Battery Level Status | the `2BED` line at connect | on USB: `"wired_power":"yes"`, and `charge_state` `charging` or `discharging_inactive`, `charge_level` `unknown` (on the battery: `discharging_active`, `good`). Plug or unplug USB during the run: a new `2BED` line, and no `2A19` line unless the percent changed. **No battery is fitted today: do the on-the-battery half after stage C.** | |
| H4 | What the central grants | console about 5 s after connecting | line `ble: link <n> params <i> x 1.25 ms, latency <l>, timeout <t>0 ms`; with the Mac expect `<i>` 72 to 96 (90 to 120 ms); **repeat with the Watch in a workout and write what it grants** | |
| H5 | Data length before the MTU exchange | console, per connection | `data length request 69 octets (0)` (or `(-120)`), then `data length tx 69 rx 69 octets`, then `ATT MTU tx <x> rx <y>`; no `latency mode not set` warning. If the MTU line comes first: write it down, not a failure | |
| H6 | All three advertising channels, ADV_IND | needs a sniffer (nRF Sniffer); `found` has `"connectable":true` | **skip tomorrow unless you own a sniffer**; write "skipped" | |
| H7 | Battery shown on the Watch / iPhone | after a ride: Watch Settings, Bluetooth, Health Devices, Xbike; iPhone Batteries widget | write what appears (the report could not verify it) | |
| H8 | DIS strings in Health | Health app, a cycling sample, Source/Device | write which of serial, hardware, firmware, software appear | |
| H9 | Latency 4 (R6) | build with `CONFIG_XBIKE_BLE_PERIPHERAL_LATENCY_4=y` (`Kconfig.xbike`, default n); no `latency mode not set`; CSC lines still arrive once a second with no growing delay; current with a Watch (needs a current meter, owner has none: Q4); repeat H4 and a reconnect | **optional tomorrow**: needs a rebuild with that option and a current meter; write "not done" | |
| RNG | **Advertising, connecting and the static address still work after the RNG peripheral was disabled in the overlay (entropy comes from CryptoCell)** | **bench** image (the same overlay as release, and it has the console). Do this three times: power-cycle (unplug and plug USB), wait for advertising, connect the Watch or nRF Connect, read the boot summary (3.3) and write the `ble <address>` | the device **advertises**, the Watch **connects**, and the `ble <address>` in the boot summary is **identical across three power cycles** | 1: ____ 2: ____ 3: ____ |

(The INFO screen's `ADDR` is computed from the chip's factory ID by the firmware, not read from the Bluetooth stack,
so it cannot change and proves nothing here; the boot summary's address is the one the stack actually uses.)

### 6.2 Display checks a to h

The eight checks are defined once, with a pass criterion each, in [`perf-ledger.md`](perf-ledger.md) section 6.1
(they are what `tasks/fw3r.md` R4 calls "bench checks a-h"). Use the same letters here; write the result in the
last column. Checks c, f, g and h need the on-board capture of section 7; d needs the release image.

| # | Check (pass criterion: `perf-ledger.md` 6.1) | Result |
|---|---|---|
| a | Lit from the 3V3 rail, starts reliably, no flicker | |
| b | No stale digits, no garbage after a tap | |
| c | The panel takes the partial-update window | |
| d | The panel keeps its picture while blanked; the wake rewrites it | |
| e | The picture moves one pixel once a minute | |
| f | Counts in the capture (80 rpm phase of the second cycle) | |
| g | Bus-active time and driver time per transaction | |
| h | DWT cross-check | |

### 6.3 Power and size checks R6-1 to R6-7

Source: `perf-ledger.md` section 8.4. **Most need a current meter (PPK2) or a battery; the owner has neither today
(Q4 default: no meter). Do what you can and write "not possible" for the rest.**

| # | Check | How | Pass | Result |
|---|---|---|---|---|
| R6-1 | Idle current of the release image | PPK2 on the battery input, release image, display asleep, no Watch, 5 min after boot | within the budget of plan 5.6 (10 to 30 uA plus the display's sleep current) | |
| R6-2 | Event queue with 16-byte entries | bench image, perf blocks over two cycles (section 7) | `lost_total` 0, `qhw` at most 16, `reed_lat` as before, cadence on the Watch as before | |
| R6-3 | RNG disabled | bench image (same overlay as release; it has the boot summary), connect the Watch and nRF Connect | advertising and connections as before; the boot summary's `ble <address>` unchanged (see the RNG row in 6.1) | |
| R6-4 | Charge current (Q14 decided: 100 mA) | USB current meter, partly empty cell, default then `CONFIG_XBIKE_CHARGE_CURRENT_100MA=n` | default about 100 mA (95.6 to 107.4), then about 50 mA; needs a battery and a meter | |
| R6-5 | Sense IMU and microphone stay off | voltmeter on P1.08 and P1.10 | about 0 V (these are small pads on the Sense variant; only if you can reach them) | |
| R6-6 | Stack high-water marks | bench image, 11 min capture with the thread analyzer lines (section 7), display fitted, a Watch connected | every stack at most 75 % | |
| R6-7 | USB cost of a debug image on battery | PPK2, debug image, USB unplugged | record the number (about 140 uA expected) | |
| R6-8 | Battery warning, LOW BATTERY and shutdown without draining the cell | `firmware/scripts/build.sh ble_only batdemo`, flash `firmware/out/ble_only-batdemo.uf2` with a charged cell fitted, then **unplug USB** (USB present counts as charging and keeps the state OK). Every reading is lowered by 100 mV per minute since boot | the battery symbol shows the warning below 3.50 V, then the LOW BATTERY screen, then the display goes off and the chip enters System OFF after about (V - 3.3 V) / 0.1 V minutes (a cell at 3.9 V: about 6 min); plugging USB in wakes it. Never ride with this image | |

---

## 7. On-board performance capture

Source: `perf-ledger.md` section 6, `tools/fw/parse_perf.py`. The bench image prints four `perf:` lines 10 s
after boot and then every 60 s on the USB serial port. Not available in a release image.

1. **Do**: flash the bench image (3.2) and note the port: `ls /dev/cu.usbmodem*`.
2. **Do**: capture for **at least 11 minutes** (two full 305 s cycles plus the boot):
   `cat /dev/cu.usbmodemXXXX > firmware/out/bench-perf.txt`
3. **Do**: during the **second** cycle's 80 rpm phase, tap "+" and "-" five times each a few seconds apart, and hold
   "+" once for 5 s. Optionally connect the Watch (or nRF Connect, subscribed to CSC) first so the tick sends a
   notification as in a ride.
4. **Do**: stop the capture (Ctrl-C). Parse:
   `firmware/scripts/dev.sh --no-ncs python3 tools/fw/parse_perf.py firmware/out/bench-perf.txt`
   Add `--ledger` for the rows of `perf-ledger.md` section 2.5, or `--json` for everything. The first block (10 s
   after boot) is skipped by default.
5. **Time**: about 11 minutes of capture, a few seconds to parse. Repeat once to see the run-to-run spread.
6. **Output file**: `firmware/out/bench-perf.txt` (raw text; keep the `perf:` lines and the thread analyzer lines).

**See**: a table with per-metric medians. `parse_perf.py` warns about incomplete blocks on stderr and drops them;
if there are many warnings, capture again. **If not**: empty file: wrong port or the board runs a release image.

Sanity limits (from the budgets table): `lost_total` 0; `render_mismatch` 0; `disp_err` 0; each stack at most 75 %.

---

## 8. If something goes wrong

| Symptom | Likely cause | What to do |
|---|---|---|
| **No display** (dark, but the LED flashes green at boot and the Watch sees Xbike) | the adapter found no panel: the boot summary (3.3) says `display not found` with `retries` growing every 5 s; power or wiring. The firmware keeps trying: fix the wiring with USB unplugged, and after plugging in the panel should come up within 5 s, or after RESET | USB unplugged: VCC wire to 3V3 and GND to GND beep; SDA on **D4**, SCL on **D5** (not swapped); display pins in order GND, VCC, SCL, SDA seen from the front; female wires pushed fully. With USB: 3.3 V between the 3V3 and GND pads. The firmware runs fine without the display by design. A module sold as SSD1306 may be an SH1106: tell the developer |
| **Garbage or a frozen picture** | almost always SDA and SCL swapped, a loose wire, or wires longer than about 15 cm; sometimes a different controller | re-check A2 and the wire length; power-cycle; send a photo. A picture that stays wrong until restart means the panel lost its configuration (loose wire); the firmware cannot re-initialise it |
| **Picture shifted sideways by 2 columns, garbage in a thin stripe at one edge** | the module is an SH1106 (132 columns) sold as SSD1306 (open unknown, see "Unknowns" below) | not a wiring fault; send a photo; the developer switches the devicetree to `sinowealth,sh1106` with `segment-offset = <2>` |
| **Upside down or mirrored** | orientation is set in the devicetree | not a fault; report which way |
| **A button does nothing** | cold joint, wrong legs (same side), wrong pin, or the display was off (first press only wakes) | USB unplugged: pin to GND beeps **only while pressed**? Always beeps: wrong legs. Never: cold joint. UP is D1, DOWN is D2 |
| **A button steps twice** | contact problem; debounce is 20 ms in the firmware | check the joint and the diagonal legs; report how fast you pressed |
| **Watch does not see "Xbike"** | the device is not advertising: it advertises only while ACTIVE (two reed pulses within 10 s) | the **bench** image pedals by itself about 20 s after boot: wait, then re-open Health Devices. On the release image nothing pedals: touch D0 to GND twice (build guide A6). Make sure no phone or Mac is holding the connection (two links max, the Watch needs a free one); try `XbikeCheck` or nRF Connect to see if it advertises at all |
| **Cannot enter the bootloader** | Mac locked; a release image (no 1200-baud touch); two `usbmodem` ports; a charge-only cable; double press too slow | unlock the Mac; use the double RESET (fast, about 0.5 s apart); or hold **both buttons 10 s**; or `flash.sh --wait 30 <file>` and press RESET twice while it waits; `--port` if two ports. The drive is `XIAO-SENSE` or `XIAO-BOOT` |
| **Buttons do not wake a board that switched itself off** (low battery) | by design: System OFF clears every pin wake source (`power_hw_nrf.cpp`); only **RESET** or **plugging in USB** wakes it | press RESET or plug in USB |
| **Board resets in a loop** | a short circuit, power sag, or the firmware's safe mode after five quick abnormal resets | unplug; check A5 shorts; read the journal (below); after five quick abnormal resets the ride screen shows `SAFE` |

**Reading the journal and diagnostics** (works with the **bench or release** image; no cable needed):

1. Make the board advertise (bench: wait for the fake reed; release: touch D0 to GND twice, build guide A6).
2. In LightBlue (Mac) or nRF Connect (iPhone) connect to `Xbike`, open the service
   `D74D0001-454D-4FFA-975D-351F2BCBEB86`, read **Status** (`...0002...`), **Firmware version** (`...0003...`) and
   **Journal** (`...0004...`), and copy each as hex.
3. Decode with the two `python3 -c` lines of [`diagnostics.md`](diagnostics.md) ("Reading it from a Mac"). The Status
   byte 1 is the reset reason (0 power-on, 1 RESET pin, 2 software, 3 watchdog, 4 fault, 5 wake from System OFF);
   the INFO screen's `RST` number is the same code. Journal types 13 (watchdog), 15 to 17 (crash) and 19
   (bootloader requested) matter most.
4. On the bench image the **USB console** also shows everything: `cat /dev/cu.usbmodemXXXX`.

---

## 9. What to send back

Photos and files (put them in one folder):

1. Photos of both sides of the bare board and of the finished assembly (before power), and the wiring against
   `wiring.svg`.
2. The results of the table in section 2, step 5 (which number failed, if any).
3. A photo or short video of each screen: boot mark, ride, `LEVEL?`, INFO, `UPDATE IN`, `CONNECTED`; plus whether
   the picture is upright.
4. The tick-boxes of 4.3 (all 15 tests with pass or fail, and anything odd), the 4.4 list, and your answers on the
   Owner decisions (Q9 to Q15, contrast, boot mark, press during the boot mark, `CONNECTED` and `UPDATE IN`, battery
   symbol, the screens' look).
5. Section 5: what the Watch showed (power, level changes, no level, outside a workout), plus Watch screenshots, and
   the connection parameters (H4).
6. The tables of section 6 with the Result column filled in, including the three `ble <address>` values of the RNG row.
7. `firmware/out/bench-perf.txt`, the output of `parse_perf.py` (with `--ledger`), and the console log of any
   failure (`cat /dev/cu.usbmodemXXXX`).
8. For any failure: the hex of Status and Journal (section 8), the firmware image used (bench or release) and its
   version (INFO screen).

---

## Discrepancies still open

Most of the disagreements found while writing this checklist were resolved at their source (chord window 150 ms,
INFO content, `ble_only` sends power since FW3.4, 50 button presses, the display firmware's state, the a to h list in
`perf-ledger.md` 6.1, the D0 to GND procedure in the build guide). Two things remain genuinely undecided:

1. **The bench image never blanks the display, but FW3.8 asks for it.** `todo.md` FW3.8 says the display "blanks
   60 s after the simulated ride stops". The fake reed (`firmware/app/src/adapters/reed_fake.cpp`) leaves 30 s +
   20 s = 50 s without pulses between cycles, and the display turns off 60 s after the last pulse. So only the
   release image (no pedalling) can show the 60 s rule; section 4.3 test 10 uses it, and the limitation is stated
   in `firmware-architecture.md` and `build-guide.md`. Owner decision: either the acceptance text of FW3.8 is
   reworded ("on the release image") or the script's idle times grow to more than 60 s. Neither was changed.
2. **Charge current default (Q14).** Decided 2026-12-02: 100 mA. The firmware charges at about 100 mA by default
   (`CONFIG_XBIKE_CHARGE_CURRENT_100MA=y`); `n` gives about 50 mA. Measure it with R6-4.

Not derivable from the repository: how the Watch looks for the power field and what the Watch grants as
connection parameters (both are the point of FW3.9 and H4); how long a full build takes (it is not stated).

## Unknowns to observe on the bench

1. **Does the Seeed UF2 bootloader sample D0, D1 or D2 at power-on?** The firmware ignores buttons held at boot
   (test 13), but the bootloader runs first and its pin use on this board is not documented. Observation: with USB
   unplugged, hold **UP** and plug in USB: does the `XIAO-SENSE` drive appear (instead of a normal boot)? Repeat
   holding **DOWN**, then with D0 touched to GND. Write down yes or no for each. A "yes" means a held button at
   power-on enters the bootloader (press RESET once to get back).
2. **SSD1306 or SH1106?** Modules sold as SSD1306 are sometimes SH1106 (132-column RAM). Symptom: the picture is
   shifted by 2 columns with garbage at one edge (section 8). Report it with a photo.

## Plan vs firmware

`tasks/plan.md` section 5 (the specification) and the firmware differ in these places. The plan was **not**
edited; the owner decides for each whether the plan or the firmware changes.

1. **No stored level:** resolved 2026-12-02. The owner decided that level 1 is **assumed** (marked ASSUMED) and
   power is sent from it; the plan section 5 now says so. The older behaviour (`--` as the level and `--` for
   power until a press) is no longer current.
2. **Boot mark:** the plan has none; the firmware shows the wordmark "xbike" for 1.5 s at power-on (R5), and a
   press during it only wakes the display.
3. **Connection banner:** the plan has only a Bluetooth symbol; the firmware shows a check mark and the word
   `CONNECTED` for 2 s when a Watch subscribes (R5), and `UPDATE IN <n>` during the bootloader countdown.
4. **Grip heart rate:** the plan (decided 2026-11-29) alternates power and heart rate every 3 s in the
   bottom-right field; the firmware has no heart-rate input or display field (Q15 default: not sent to the Watch).
5. **Firmware update by both buttons:** the plan says "release build"; the firmware does it in every build
   (release, debug, bench).
6. **Low battery at boot:** the plan has no LED rule; the firmware blinks the LED red three times at boot below
   3.50 V instead of the green flash (`firmware-architecture.md` 5.6, E10).
