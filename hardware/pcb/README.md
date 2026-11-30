# xbike main board (KiCad 10)

One two-layer board that carries the XIAO, the display, the buttons, the connectors to the bike and the
battery switch. Plan and status: [`tasks/pcb.md`](../../tasks/pcb.md). This folder holds packages P1 to P3:
the schematic, the project's own footprints and 3D models, the board layout and routing, the renders and the
STEP of the assembled board, and the tests that check wiring and layout.

| Front (faces the rider) | Back |
|---|---|
| ![Front](xbike-main/out/board_front.png) | ![Back](xbike-main/out/board_back.png) |
| ![Front, iso](xbike-main/out/board_iso_front.png) | ![Back, iso](xbike-main/out/board_iso_back.png) |

![Schematic](xbike-main/out/schematic.png)

## Files

| Path | What |
|---|---|
| `xbike-main/xbike-main.kicad_pro`, `.kicad_sch` | the project (with the board's design rules) and its one-sheet A4 schematic |
| `xbike-main/xbike-main.kicad_pcb` | the board: outline, placement, routing, ground pours (built by `tools/build_board.py`) |
| `xbike-main/xbike-main.kicad_dru` | custom design rule: 3V3 and battery tracks at least 0.5 mm |
| `xbike-main/xbike.kicad_sym` | symbol `XIAO_nRF52840_Sense` |
| `xbike-main/xbike.pretty/` | footprints `XIAO_nRF52840_THT`, `OLED_SSD1306_0.96in_I2C_1x04_P2.54mm`, `XIAO_BAT_Pads` |
| `xbike-main/xbike.3dshapes/` | block models (STEP and VRML) of the XIAO on its headers and of the display module |
| `xbike-main/sym-lib-table`, `fp-lib-table` | point KiCad at the two project libraries (`${KIPRJMOD}`) |
| `xbike-main/out/` | schematic (PDF, SVG, PNG), board renders (`board_*.png`), STEP of the assembled board |
| `tools/make_parts.py` | writes the two project footprints and their 3D models (`tools/boxmodel.py` writes STEP/VRML) |
| `tools/build_board.py` | builds the board from the schematic: placement, routing, pours, labels, design rules |
| `tools/board_facts.py` | prints the board's geometry as JSON for the layout test |
| `tests/test_netlist.py`, `tests/test_board.py` | the wiring test and the layout test |

## Open, check, test

On macOS `kicad-cli` is `/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli` and KiCad's Python (with
`pcbnew`) is `/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/bin/python3.9`
(below: `$KPY`). Nothing has to be installed besides KiCad 10.

- **Open:** KiCad 10, *File > Open Project*, `hardware/pcb/xbike-main/xbike-main.kicad_pro`.
- **ERC** (expected `Found 0 violations`) and **DRC** (expected 0 errors, 0 unconnected, 0 parity issues and
  the 10 warnings explained under "DRC"):

  ```sh
  kicad-cli sch erc --severity-all hardware/pcb/xbike-main/xbike-main.kicad_sch
  kicad-cli pcb drc --schematic-parity --severity-all hardware/pcb/xbike-main/xbike-main.kicad_pcb
  ```

- **Tests** (27; without KiCad they are skipped):

  ```sh
  python3 -m unittest discover -s hardware/pcb/tests -v     # or: pytest hardware/pcb/tests -q
  ```

  `test_netlist.py` exports the netlist and checks every net against the table in `tasks/pcb.md` and the
  firmware overlay, the footprints, the XIAO pads against the symbol, and ERC. `test_board.py` runs DRC with
  the schematic-parity check and checks: the board's nets equal the schematic's; the outline is within
  30 x 50 mm, two layers, 1.6 mm; every pad and part body is inside the outline (only the XIAO's USB-C and
  SW3's lever stick out, by design); the XIAO is on the back, the display and buttons on the front; the
  XIAO's USB-C end is at the board edge and its connector sticks out 1.2 mm; the antenna keep-out is on both
  layers, covers the antenna and holds no copper (pour, track, via or pad); "+" is on the right, "-" on the
  left, both below the display; J4 has a "+" by pin 1; the labels; J1 and J3 end at the bottom edge; track
  widths, vias and the board's design rules; no acute angles; ground pours on both layers.
- **Rebuild** after a change to the schematic, a footprint or a placement (it rewrites the board, refills the
  pours and drops stitching vias that no pour reaches):

  ```sh
  python3 hardware/pcb/tools/make_parts.py
  $KPY hardware/pcb/tools/build_board.py
  ```

- **Export** renders, STEP and the schematic (`out/schematic.png` is the PDF rendered 2400 px wide):

  ```sh
  cd hardware/pcb/xbike-main
  kicad-cli pcb render --side top    --quality high --background opaque -w 1600 -h 1600 --zoom 0.95 -o out/board_front.png xbike-main.kicad_pcb
  kicad-cli pcb render --side bottom --quality high --background opaque -w 1600 -h 1600 --zoom 0.95 -o out/board_back.png xbike-main.kicad_pcb
  kicad-cli pcb render --rotate=-55,0,35  --quality high --background opaque -w 1600 -h 1600 --zoom 0.8 -o out/board_iso_front.png xbike-main.kicad_pcb
  kicad-cli pcb render --rotate=235,0,-35 --quality high --background opaque -w 1600 -h 1600 --zoom 0.8 -o out/board_iso_back.png xbike-main.kicad_pcb
  kicad-cli pcb export step --subst-models --force -o out/xbike-main.step xbike-main.kicad_pcb
  kicad-cli sch export pdf -o out/xbike-main.pdf xbike-main.kicad_sch
  kicad-cli sch export svg -o out xbike-main.kicad_sch
  ```

## The board

**A sandwich, 30.0 x 49.6 mm, 2 layers, 1.6 mm, corners rounded 1 mm.** Seen from the front (the side that
faces the rider, KiCad's top layer):

- **Front:** the 0.96" display module at the top edge (its PCB flush with the board's top edge, its 1x4 header
  soldered through the board), and below it the two 12x12 buttons side by side: **"-" (SW2, D2) on the left,
  "+" (SW1, D1) on the right**, centred under the display, 1.8 mm below the module. Nothing else is on the
  front.
- **Back:** the XIAO across the upper half, with its **USB-C out of the left edge** (module end flush with
  the edge, the connector 1.2 mm beyond it: the box needs an opening there); the power switch SW3 on the
  right edge with its lever 4 mm beyond the edge (an angled switch, reachable through the side wall of the
  box); the battery connector J4 below it ("+" and "BATT" by pin 1); the battery pads J5 next to the XIAO's
  antenna end; R1 and C1 between the XIAO and the buttons; the two cable connectors along the **bottom edge,
  away from the USB-C**: J1 "REED" on the right and J3 "GRIP" on the left (seen from the back; "+ E O -" is
  printed by its pins on the front); the test pads TP1 (GND) and TP2 (3V3) on the top edge.
- **Mounting:** H1-H4 are M2 holes at the display module's four holes. One set of four M2 screws (ISO 7380
  button head, head 3.5 mm) holds the display, its 2.5 mm spacers and the board to the box. The buttons are
  placed so that their courtyards clear the lower screw heads.

Why 49.6 mm and not 48: the lower M2 screws (H3, H4) sit 25.8 mm below the top edge; the buttons' footprint
(KiCad `SW_PUSH-12mm`) reserves 7.8 mm above and below the button centre for its legs, so the buttons start
at 27.8 mm; the cable connectors (5.75 mm deep) must start below the buttons' lower legs. Width 30 mm is the
display (27.3 mm) plus the two buttons' courtyards side by side.

### Heights (from the STEP, board 1.6 mm)

| | Height | Tallest part |
|---|---|---|
| Front, above the board | 8.5 mm | the buttons (KiCad's model: Wuerth 430476085716; an Omron B3F-4055 is 7.3 mm); the display: glass 5.2 mm, its header pins 5.5 mm |
| Back, below the board | 7.1 mm | J1/J3 headers (7.0 mm; a mated XH plug adds about 2 mm); the XIAO 7.0 mm (2.5 header + 1.2 PCB + 3.2 USB-C) |
| Total | 17.2 mm | |
| Footprint of the STEP | 35.2 x 49.6 mm | board 30 mm + USB-C 1.2 mm + SW3 lever 4.0 mm |

### Clearances that the layout depends on

- **XIAO pins under the display.** The XIAO's header pins come through to the front under the display
  module. **Trim them to at most 1.0 mm** (with solder) above the front surface. The display module's PCB is
  2.5 mm above the board (its header spacer), so 1.5 mm stay free, minus the height of the parts on the
  module's back (to be measured; usually under 1.2 mm). No XIAO pin is under a button (the buttons start at
  29.6 mm, the XIAO's last pin row is at 21.0 mm).
- **Display pins on the back** stick out 4.2 mm at the top edge, beside the XIAO (not under it); trimming is
  optional.
- **Order of assembly:** buttons, R1, connectors, SW3 first; then the **XIAO** (its front-side joints are
  under the display, so they must be soldered and trimmed before the display goes on); the two BAT wires go
  from the XIAO's BAT+/BAT- pads, under the module from its antenna end between the pin rows, to J5; the
  **display last** (its joints are on the back, clear of the XIAO).
- **Screw heads:** M2 heads on the back at H1-H4 need 1.75 mm radius; no track, via or pad of the back is
  within it. The 2.5 mm spacers on the front sit on solder mask only.

### XIAO antenna

The XIAO nRF52840 Sense has a ceramic chip antenna at the end opposite the USB-C, next to D7 (Seeed's pin-out
drawing, page 5 of the package PDF cited below). Seeed's package and PCB design PDF gives no keep-out
dimensions for the antenna, so the board follows the usual rule for chip antennas (no copper on any layer
under the antenna): the XIAO footprint carries a **copper keep-out on both layers over the whole antenna end
of the module**, from the last pin pair to 1 mm beyond the module (rule area, no tracks, vias, pads or pour).
The antenna faces away from the board (the XIAO is mounted component side out, 2.5 mm off the board).

**Not done as asked:** the antenna is not at a board edge. With the USB-C at one edge, the antenna end is
21 mm away; the board is 30 mm wide because of the display, so the antenna end sits 8 mm inside the right
edge. Turning the XIAO so its USB-C points up would put the display's header joints under the XIAO, which
can then no longer be soldered (see the order of assembly). The nearest copper to the keep-out is the GRIP_O
track and the battery pads J5 on the right (about 0.5 to 1 mm away, DC only).

### Design rules (JLCPCB standard 2-layer)

In the board setup (`xbike-main.kicad_pro`) and `xbike-main.kicad_dru`: clearance 0.2 mm, tracks 0.25 mm
minimum, 3V3 and battery (net class Power: `+3V3`, `/BAT+`, `/BAT+_SW`) 0.5 mm minimum, vias 0.6/0.3 mm,
annular ring 0.15 mm, copper to edge 0.3 mm, hole clearance 0.25 mm, hole to hole 0.5 mm.

### Routing

Two layers; I2C is the shortest net (SCL on the front, SDA on the back, they cross once between the
display header and the XIAO). 3V3 runs on the front along the left edge from the XIAO to the display, the
test pad and the grip connector. The buttons' traces cross under the XIAO ("-" on the front, "+" on the
back). All corners are 45 or 90 degrees. Both layers carry a GND pour, joined by about 100 stitching vias;
the antenna keep-out stays free.

### DRC

`kicad-cli pcb drc --schematic-parity --severity-all`: **0 errors, 0 unconnected items, 0 schematic parity
issues, 10 warnings**, all `silk_edge_clearance` from the library silkscreen outlines of J1 and J3: their
bodies end flush with the bottom edge (so the cables leave the board cleanly), and their outline is drawn
0.06 mm outside the body. The fab clips it at the edge; nothing else is affected. ERC: 0 violations.

## To be measured on the owner's parts

The layout uses published drawings. **Every number here is to be measured on the owner's module or part**
before the board is ordered (P4).

| Part | What | Value used | Source |
|---|---|---|---|
| Display | PCB size | 27.30 x 27.80 mm | lcdwiki MC096GX drawing [1] |
| Display | PCB thickness; panel (glass) thickness | 1.2 mm; 1.5 mm | [1] |
| Display | header pins: pitch, row from the top edge, outer pins from the sides | 2.54 mm; 1.50 mm; 9.84 mm (centred) | [1] |
| Display | header spacer (plastic) height; pin length; pins above the module | 2.5 mm; 11.3 mm; 1.8 mm | [1] (spacer: standard header) |
| Display | mounting holes: diameter; pad; centres from the edges | 2.0 mm; 3.5 mm; 2.0 mm (23.3 x 23.8 mm apart) | [1]; EastRising ER-OLEDM0.96-1 datasheet [2] |
| Display | panel (glass): size; top edge below the PCB's top edge | 26.70 x 19.27 mm; 4.27 mm | [1] |
| Display | active area: size; top below the panel's top; horizontal | 21.74 x 10.86 mm; 2.10 mm; centred | [1] |
| Display | flex cable on the bottom edge: width; from the left edge | 14.0 mm; 6.65 mm | [1] |
| Display | height of the parts on the module's back | not in the drawings | - |
| Display | pin order (front view, left to right) | GND, VCC, SCL, SDA | owner's module (confirmed) |
| XIAO | module, pin rows, USB-C overhang | 17.8 x 21 mm; 15.24 mm; 1.2 mm | Seeed package PDF [3] |
| XIAO | PCB thickness; shield can; USB-C height | 1.2 mm; 1.6 mm; 3.2 mm | typical, not in [3] |
| XIAO | header spacer height | 2.5 mm | standard header (Seeed 320020159) |
| XIAO | antenna position | end opposite USB-C, by D7 | pin-out drawing in [3] |
| Buttons | body height with plunger | 8.5 mm (model) / 7.3 mm (B3F-4055) | KiCad model; Omron datasheet |
| Battery | plug polarity (J4 pin 1 = BAT+) | Adafruit / JST-PH convention | see "Open questions" |

[1] <https://www.lcdwiki.com/res/MC096GX/MC096GX-size-EN.jpg> (page: <https://lcdwiki.com/0.96inch_OLED_Module_MC096GX>)
[2] <https://www.buydisplay.com/download/manual/ER-OLEDM0.96-1_Series_Datasheet.pdf>
[3] <https://www.seeedstudio.com/blog/wp-content/uploads/2022/08/Seeed-Studio-XIAO-Series-Package-and-PCB-Design.pdf>

## The XIAO and display footprints

- **XIAO** (`xbike:XIAO_nRF52840_THT`, drawn for this project from Seeed's drawings; Seeed's own KiCad
  library is not used). The owner's XIAO has its pin headers soldered; they go straight through the board (no
  sockets). Pin numbers follow Seeed's schematic of the XIAO nRF52840 (symbol U4, sheet 02,
  <https://files.seeedstudio.com/wiki/XIAO-BLE/Seeed_Studio_XIAO_nRF52840_PDF.pdf>): 1..7 = D0..D6 down the
  left side, 8..14 = D7, D8, D9, D10, 3V3, GND, 5V up the right side (counter-clockwise, USB-C on top). Port
  pins from the wiki's pin map, <https://wiki.seeedstudio.com/XIAO_BLE/>. Dimensions from [3], pages 5 and 7:
  2 x 7 holes at 2.54 mm, rows 15.25 mm apart (the footprint uses 15.24 mm so the holes stay on the headers'
  2.54 mm grid), 1.0 mm holes. The footprint carries the antenna keep-out. It is placed on the back.
- **Display** (`xbike:OLED_SSD1306_0.96in_I2C_1x04_P2.54mm`): a 1x4 pin-header footprint (1.0 mm holes, 1.7 mm
  pads; pin 1 GND, 2 VCC, 3 SCL, 4 SDA) with the module's outline, panel, active area and holes on F.Fab. Its
  courtyard covers the header only: the module floats 2.5 mm above the board over other parts' joints, and
  `test_board.py` checks that it clears the buttons.
- **Battery pads:** the XIAO's BAT+ / BAT- pads are on its back, facing the board. `J5` (`XIAO_BAT_Pads`)
  gives two pads beside the module's antenna end for two short wires. In Seeed's schematic the BAT- pad
  (`GND0`) is the board's GND, so J5 pin 2 is simply GND.
- **3D models:** block models (header spacers, pins, PCB, shield can, USB-C, antenna; display PCB, glass,
  active area, flex, header) from `tools/make_parts.py`, as STEP (used by the footprints, the renders and the
  board STEP) and VRML. Heights marked "typical" in the table above are not from a drawing.

## Decisions in the schematic

- **H1..H4:** M2 holes at the display module's holes, non-plated and not connected. The box is plastic,
  there is no chassis to ground, and a bare hole keeps the screw heads off copper.
- **PWR_FLAG on GND:** the battery and USB reach GND only through passive pins, so ERC needs the flag.
  +3V3 is driven by the XIAO's 3V3 pin (a power output in the symbol) and needs none.
- **C1** (100 nF, REED to GND) is marked DNP: a footprint for EMI filtering, fitted only if the reed line
  turns out noisy.
- **SW3** is an SPDT slide switch used as SPST in BAT+, the angled version (lever parallel to the board, out
  of the right edge). With it off the XIAO still runs from USB, but the battery is not charged.

## Parts to buy

Typical part numbers; any equivalent with the same footprint works.

| Ref | Part | Typical part number | Footprint (KiCad) |
|---|---|---|---|
| U1 | Seeed Studio XIAO nRF52840 Sense, with its two 1x7 male headers soldered (no sockets) | Seeed 102010469 (headers: Seeed 320020159) | `xbike:XIAO_nRF52840_THT` |
| J1 | JST-XH 2-pin vertical header, reed | JST B2B-XH-A (cable: XHP-2 + SXH-001T-P0.6) | `JST_XH_B2B-XH-A_1x02_P2.50mm_Vertical` |
| J2 | 0.96" SSD1306 I2C OLED module, with its 1x4 male header soldered (no socket) | generic 27.3 x 27.8 mm module | `xbike:OLED_SSD1306_0.96in_I2C_1x04_P2.54mm` |
| J3 | JST-XH 4-pin vertical header, grip board | JST B4B-XH-A (cable: XHP-4 + SXH-001T-P0.6) | `JST_XH_B4B-XH-A_1x04_P2.50mm_Vertical` |
| J4 | JST-PH 2-pin vertical header, battery | JST B2B-PH-K-S | `JST_PH_B2B-PH-K_1x02_P2.00mm_Vertical` |
| J5 | two short wires, 26 AWG silicone, to the XIAO's BAT+/BAT- pads | - | `xbike:XIAO_BAT_Pads` |
| SW1, SW2 | 12 x 12 mm THT tactile switch, pins 12.5 x 5.0 mm, with caps | Omron B3F-4055, or generic "TS-1212" | `SW_PUSH-12mm` |
| SW3 | slide switch SPDT, angled (right-angle), 2.0 mm pitch, with mounting lugs | C&K OS102011MA1QN1 | `SW_Slide_SPDT_Angled_CK_OS102011MA1Q` |
| R1 | resistor 1 kOhm, 1/4 W, axial | Yageo MFR-25FBF52-1K | `R_Axial_DIN0207_L6.3mm_D2.5mm_P7.62mm_Horizontal` |
| C1 | 100 nF ceramic, 2.5 mm pitch, **not fitted** | any 50 V X7R radial | `C_Disc_D3.0mm_W1.6mm_P2.50mm` |
| TP1, TP2 | bare test pads, nothing to buy | - | `TestPoint_THTPad_D2.0mm_Drill1.0mm` |
| H1..H4 | 4 x M2 screw, ISO 7380 button head (3.5 mm head), length set by the box (P5); 4 x M2 spacer 2.5 mm (or nylon washers) between display and board | - | `MountingHole_2.2mm_M2_ISO7380` |
| - | LiPo 1S 1500 mAh with a JST-PH 2.0 plug | - | - |

The common SS12D00 slide switch does **not** fit SW3's footprint (different pin pitch and no lugs); change
the footprint if you use one.

## Open questions

1. **Battery polarity.** J4 follows the Adafruit / JST-PH convention (pin 1 = BAT+, red), but sellers
   differ. Measure the actual battery's plug first; the board has a "+" by J4 pin 1.
2. **Reed connector.** J1 is a JST-XH 2-pin with an adapter cable to the bike's plug (probably JST-SM).
3. **Board length 49.6 mm** instead of about 48 mm (see "The board"). A shorter board needs a smaller button
   footprint or button-to-screw spacing below KiCad's courtyard, or display screws in only the top holes.
4. **Antenna not at the edge** (see "XIAO antenna"). Accept, or make the board 21 mm narrow at the XIAO's
   end (the display would then overhang).
5. **SW3's "on" position** depends on which throw the slider joins to the common pin; check on the part and
   mark ON on the box.
