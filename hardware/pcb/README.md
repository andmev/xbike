# xbike main board (KiCad 10)

One two-layer board that carries the XIAO, the display, the buttons, the connectors to the bike and the
battery switch. Plan and status: [`tasks/pcb.md`](../../tasks/pcb.md). This folder holds package P1: the
schematic, the project's own XIAO symbol and footprints, and a test that checks the wiring. The board
layout (P2) comes later.

![Schematic](xbike-main/out/schematic.png)

## Files

| Path | What |
|---|---|
| `xbike-main/xbike-main.kicad_pro`, `.kicad_sch` | the project and its one-sheet A4 schematic |
| `xbike-main/xbike.kicad_sym` | symbol `XIAO_nRF52840_Sense` |
| `xbike-main/xbike.pretty/` | footprints `XIAO_nRF52840_Socket` (the XIAO in two 1x7 sockets) and `XIAO_BAT_Pads` |
| `xbike-main/xbike.3dshapes/` | a simple block model of the socketed XIAO (VRML) |
| `xbike-main/sym-lib-table`, `fp-lib-table` | point KiCad at the two project libraries (`${KIPRJMOD}`) |
| `xbike-main/out/` | the schematic as PDF, SVG and PNG |
| `tests/test_netlist.py` | the wiring test |

There is no `.kicad_pcb` yet: KiCad creates it when the board editor first opens (P2).

## Open, check, test

- **Open:** KiCad 10, *File > Open Project*, `hardware/pcb/xbike-main/xbike-main.kicad_pro`. Both project
  libraries load from the project folder; nothing has to be installed.
- **ERC** (expected: `Found 0 violations`):

  ```sh
  kicad-cli sch erc --severity-all hardware/pcb/xbike-main/xbike-main.kicad_sch
  ```

  On macOS `kicad-cli` is `/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli`.
- **Export** the schematic after a change:

  ```sh
  kicad-cli sch export pdf -o hardware/pcb/xbike-main/out/xbike-main.pdf hardware/pcb/xbike-main/xbike-main.kicad_sch
  kicad-cli sch export svg -o hardware/pcb/xbike-main/out hardware/pcb/xbike-main/xbike-main.kicad_sch
  ```

  `out/schematic.png` is the PDF rendered at 2400 px wide (any PDF viewer's export does it).
- **Wiring test:**

  ```sh
  python3 -m unittest discover -s hardware/pcb/tests -v     # or: pytest hardware/pcb/tests -q
  ```

  The test exports the netlist with `kicad-cli` into a temporary folder and checks that:
  every net holds exactly the pins of the table in `tasks/pcb.md` (R1 between the reed connector and D0,
  C1 on REED); no XIAO pin carries anything else; D3, D8, D9, D10, 5V and SW3's spare throw are
  unconnected; the XIAO pins match the port pins in `firmware/app/boards/xiao_ble.overlay` (for example
  D1 = P0.03 = BTN_UP) and in `tasks/pcb.md`; every part has the expected footprint and the footprint file
  exists; the XIAO footprint's pads sit where the symbol says; and ERC is clean.
  It finds `kicad-cli` through `$KICAD_CLI`, `PATH` or the macOS default. **Without KiCad every test is
  skipped** (one skip, no failure), so a CI runner without KiCad stays green.

## The XIAO symbol and footprint

Drawn for this project from Seeed's published drawings; Seeed's own KiCad library is not used.

- **Pin numbers** follow Seeed's schematic of the XIAO nRF52840 (symbol U4, sheet 02,
  <https://files.seeedstudio.com/wiki/XIAO-BLE/Seeed_Studio_XIAO_nRF52840_PDF.pdf>): 1..7 = D0..D6 down the
  left side, 8..14 = D7, D8, D9, D10, 3V3, GND, 5V up the right side (counter-clockwise, USB-C on top). Port
  pins from the wiki's pin map, <https://wiki.seeedstudio.com/XIAO_BLE/>.
- **Dimensions** from *Seeed Studio XIAO Series Package and PCB Design*
  (<https://www.seeedstudio.com/blog/wp-content/uploads/2022/08/Seeed-Studio-XIAO-Series-Package-and-PCB-Design.pdf>,
  pages 5 and 7): module 17.8 x 21 mm, 2 x 7 holes at 2.54 mm, rows 15.25 mm apart, centred on the outline,
  1.0 mm holes. The footprint uses 15.24 mm (0.6 in) so the holes stay on the sockets' 2.54 mm grid; the
  0.01 mm is below the drawing's precision. USB-C overhang 1.2 mm, 8.94 mm wide (same drawing; KiCad's own
  `MCU_Seeed_ESP32C3` uses the same overhang).
- **Silkscreen and courtyard** show the module outline, the USB-C end (overhang and label) and pin 1 (D0).
- **3D model:** a block model (two 8.5 mm sockets, the module 11 mm above the board, the USB-C shell, the
  shield can). Heights are typical values, good enough for the enclosure's first check, not exact.
- **Battery pads:** the XIAO's BAT+ / BAT- pads are on its back, out of reach of the sockets. `J5`
  (`XIAO_BAT_Pads`) gives two pads near the module for two short wires. In Seeed's schematic the BAT- pad
  (`GND0`) is the board's GND, so J5 pin 2 is simply GND.

## Decisions in the schematic

- **H1..H4:** M2.5 holes, non-plated and not connected. The box is plastic, there is no chassis to ground,
  and a bare hole keeps the screws off copper.
- **PWR_FLAG on GND:** the battery and USB reach GND only through passive pins, so ERC needs the flag.
  +3V3 is driven by the XIAO's 3V3 pin (a power output in the symbol) and needs none.
- **C1** (100 nF, REED to GND) is marked DNP: a footprint for EMI filtering, fitted only if the reed line
  turns out noisy.
- **SW3** is an SPDT slide switch used as SPST in BAT+. With it off the XIAO still runs from USB, but the
  battery is not charged.

## Parts to buy

Typical part numbers; any equivalent with the same footprint works.

| Ref | Part | Typical part number | Footprint (KiCad) |
|---|---|---|---|
| U1 | Seeed Studio XIAO nRF52840 Sense, with its two 1x7 male headers | Seeed 102010469 (headers: Seeed 320020159) | `xbike:XIAO_nRF52840_Socket` |
| (U1) | 2 x female socket 1x7, 2.54 mm, 8.5 mm tall | generic; e.g. Samtec SSW-107-01-T-S | (part of U1's footprint) |
| J1 | JST-XH 2-pin vertical header, reed | JST B2B-XH-A (cable: XHP-2 + SXH-001T-P0.6) | `JST_XH_B2B-XH-A_1x02_P2.50mm_Vertical` |
| J2 | female socket 1x4, 2.54 mm, display | generic; e.g. Samtec SSW-104-01-T-S | `PinSocket_1x04_P2.54mm_Vertical` |
| J3 | JST-XH 4-pin vertical header, grip board | JST B4B-XH-A (cable: XHP-4 + SXH-001T-P0.6) | `JST_XH_B4B-XH-A_1x04_P2.50mm_Vertical` |
| J4 | JST-PH 2-pin vertical header, battery | JST B2B-PH-K-S | `JST_PH_B2B-PH-K_1x02_P2.00mm_Vertical` |
| J5 | two short wires, 26 AWG silicone, to the XIAO's BAT+/BAT- pads | - | `xbike:XIAO_BAT_Pads` |
| SW1, SW2 | 12 x 12 mm THT tactile switch, pins 12.5 x 5.0 mm, with caps | Omron B3F-4055, or generic "TS-1212" | `SW_PUSH-12mm` |
| SW3 | slide switch SPDT, 2.0 mm pitch, with mounting lugs | C&K OS102011MS2QN1 | `SW_Slide_SPDT_Straight_CK_OS102011MS2Q` |
| R1 | resistor 1 kOhm, 1/4 W, axial | Yageo MFR-25FBF52-1K | `R_Axial_DIN0207_L6.3mm_D2.5mm_P7.62mm_Horizontal` |
| C1 | 100 nF ceramic, 2.5 mm pitch, **not fitted** | any 50 V X7R radial | `C_Disc_D3.0mm_W1.6mm_P2.50mm` |
| TP1, TP2 | bare test pads, nothing to buy | - | `TestPoint_THTPad_D2.0mm_Drill1.0mm` |
| H1..H4 | M2.5 screws, length set by the box (P5) | - | `MountingHole_2.7mm_M2.5` |
| - | LiPo 1S 1500 mAh with a JST-PH 2.0 plug | - | - |

The common SS12D00 slide switch does **not** fit SW3's footprint (different pin pitch and no lugs); change
the footprint if you use one.

## Open questions

1. **Display pin order.** J2 defaults to 1 GND, 2 VCC, 3 SCL, 4 SDA, the most common order. Some modules
   are VCC, GND, SCL, SDA. Confirm from a photo of the owner's module before the PCB is ordered.
2. **Battery polarity.** J4 follows the Adafruit / JST-PH convention (pin 1 = BAT+, red), but sellers
   differ. Measure the actual battery's plug first; the board gets a "+" by J4 pin 1 on the silkscreen (P2).
3. **Sockets or castellated.** Default: the XIAO sits in sockets (removable; the battery needs the two J5
   wires). Soldering it flat as a castellated module would route the battery through the PCB, but the XIAO
   could no longer be removed.
4. **Reed connector.** J1 is a JST-XH 2-pin with an adapter cable to the bike's plug (probably JST-SM).
