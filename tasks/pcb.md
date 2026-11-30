# PCB and enclosure (started 2026-11-30)

Goal: a two-layer PCB that carries every part of the device, and a printed box designed around it, so the final
device has no loose wiring. The PCB is designed in KiCad 10 (text files in `hardware/pcb/`, checked with
`kicad-cli`); the box in Autodesk Fusion through its MCP, with every build script kept in `hardware/enclosure/`.
A perfboard prototype comes first and needs nothing from this plan; the XIAO and the display move from it to the
PCB later (both sit in sockets).

## What the PCB connects (from the firmware, `firmware/app/boards/xiao_ble.overlay`)

| Part | Connection |
|---|---|
| U1 Seeed XIAO nRF52840 Sense | in two 1x7 female sockets, 2.54 mm; USB-C reachable from the box edge |
| Reed switch (on the bike) | 2-pin connector: pin 1 through R1 1 kΩ to D0 (P0.02), pin 2 to GND |
| Button "+" | 12x12 mm tactile, D1 (P0.03) to GND (internal pull-up) |
| Button "−" | 12x12 mm tactile, D2 (P0.28) to GND (internal pull-up) |
| Display SSD1306 0.96" I2C module | 1x4 female socket: VCC to 3V3, GND, SDA to D4, SCL to D5 (pin order of the owner's module: open) |
| Grip board (SH601-M1, "+ E O −") | 4-pin connector: + to 3V3, − to GND, O to D6 (P1.11), E to D7 (P1.12) |
| LiPo 1S 1500 mAh | 2-pin JST-PH, through a slide switch to two pads wired to the XIAO's BAT+/BAT− back pads |
| D3 (P0.29) | reserved, not connected |

## Packages

| # | Package | Status |
|---|---|---|
| P1 | Schematic, project XIAO symbol and footprint, footprints for every part, ERC clean, a netlist test against the table above, PDF/SVG of the schematic | done 2026-11-30 (ERC 0, 11 netlist tests) |
| P2 | Board outline and placement | rev 0.1 done 2026-12-01: 30 x 49.6 mm sandwich (display and buttons front, XIAO back); dimensions still to be measured on the real parts |
| P3 | Routing, ground pour on both layers, DRC clean, 3D render and STEP | rev 0.1 done 2026-12-01: DRC 0 errors, 27 tests |
| P4 | Fabrication outputs (Gerbers, drill, BOM, placement), checked against the manufacturer's rules; ordering only with the owner's word | after P3 |
| P5 | Enclosure in Fusion around the PCB STEP: window, button caps, USB-C, cable exits, mount, battery; interference check; STL | after P3 and photos |
| P6 | Build guide for the PCB version | last |

## Open questions (defaults in force)

- Display pin order: the owner's module, from a photo (default GND, VCC, SCL, SDA, the most common).
- Connector to the bike's reed plug (JST-SM 2-pin, probably): default a JST-XH 2-pin on the PCB and a short adapter
  cable, so the bike's wiring stays untouched.
- XIAO in sockets (default, removable; the battery needs two short wires to its back pads) or soldered flat as a
  castellated module (the battery then goes through the PCB, but the XIAO can no longer be removed).
