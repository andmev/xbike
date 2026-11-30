#!/usr/bin/env python3
"""Generate the project's own footprints and 3D models (hardware/pcb/xbike-main/xbike.pretty, xbike.3dshapes).

    python3 hardware/pcb/tools/make_parts.py

Writes:
  xbike.pretty/XIAO_nRF52840_THT.kicad_mod             the XIAO, its pin headers soldered through the board
  xbike.pretty/OLED_SSD1306_0.96in_I2C_1x04_P2.54mm.kicad_mod   the 0.96" display module on its 1x4 header
  xbike.3dshapes/XIAO_nRF52840_THT.{wrl,step}
  xbike.3dshapes/OLED_SSD1306_0.96in_I2C.{wrl,step}

All sizes are from published drawings (sources in hardware/pcb/README.md) and must be checked on the owner's
parts; the table "To be measured" in the README lists them.
"""
import os
import uuid

from boxmodel import write_step, write_vrml

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.join(HERE, "..", "xbike-main")
PRETTY = os.path.join(PROJECT, "xbike.pretty")
SHAPES = os.path.join(PROJECT, "xbike.3dshapes")

# Colours
BLACK = (0.08, 0.08, 0.08)
GOLD = (0.85, 0.7, 0.3)
SILVER = (0.55, 0.56, 0.6)
XIAO_PCB = (0.12, 0.12, 0.14)
BLUE_PCB = (0.05, 0.22, 0.55)
GLASS = (0.18, 0.2, 0.22)
ACTIVE = (0.02, 0.02, 0.04)
CERAMIC = (0.85, 0.8, 0.65)

BOARD_T = 1.6       # our PCB
HEADER_BODY = 2.5   # plastic of a standard 2.54 mm male header

# ----------------------------------------------------------------------------------------------- XIAO
# Seeed "XIAO Series Package and PCB Design" p. 5: 17.8 x 21 mm, rows 15.24 mm apart (Seeed: 15.25), USB-C
# overhang 1.2 mm, 8.94 mm wide. Mounted on the back of our board on its own pin headers (2.5 mm plastic).
XIAO_W, XIAO_L, XIAO_T = 17.8, 21.0, 1.2
XIAO_Z0 = HEADER_BODY
XIAO_PIN_TRIM = 1.0  # pins cut to 1 mm above the far side of our board (they sit under the display)
# Antenna: the ceramic chip antenna at the end opposite USB-C, next to D7 (Seeed pin-out drawing, p. 5).
ANT = (2.75, 7.7, 6.0, 10.4)
# Copper keep-out on our board under the antenna end (both layers): the whole end beyond the last pin row.
KEEPOUT = (-6.5, 7.0, 6.5, 11.5)


def xiao_pads():
    pads = []
    for i in range(7):
        pads.append((str(i + 1), -7.62, round(-7.62 + 2.54 * i, 2)))
        pads.append((str(i + 8), 7.62, round(7.62 - 2.54 * i, 2)))
    return sorted(pads, key=lambda p: int(p[0]))


def xiao_boxes():
    b = []
    for x in (-7.62, 7.62):
        b.append(("header", (x - 1.27, -8.89, 0), (x + 1.27, 8.89, HEADER_BODY), BLACK))
    top = XIAO_Z0 + XIAO_T
    for _n, x, y in xiao_pads():
        b.append(("pin", (x - 0.32, y - 0.32, -(BOARD_T + XIAO_PIN_TRIM)), (x + 0.32, y + 0.32, top + 0.6), GOLD))
    b.append(("xiao pcb", (-XIAO_W / 2, -XIAO_L / 2, XIAO_Z0), (XIAO_W / 2, XIAO_L / 2, top), XIAO_PCB))
    b.append(("shield can", (-6.0, -3.3, top), (6.0, 6.3, top + 1.6), SILVER))
    b.append(("usb-c", (-4.47, -11.7, top), (4.47, -4.35, top + 3.2), SILVER))
    b.append(("antenna", (ANT[0], ANT[1], top), (ANT[2], ANT[3], top + 0.9), CERAMIC))
    return b


def uid(name):
    return str(uuid.uuid5(uuid.NAMESPACE_URL, "xbike/" + name))


def font(size=1.0, thick=0.15):
    return "(effects (font (size %s %s) (thickness %s)))" % (size, size, thick)


def line(x0, y0, x1, y1, layer, w):
    return '\t(fp_line (start %s %s) (end %s %s) (stroke (width %s) (type solid)) (layer "%s"))' % (
        round(x0, 3), round(y0, 3), round(x1, 3), round(y1, 3), w, layer)


def rect(x0, y0, x1, y1, layer, w):
    return '\t(fp_rect (start %s %s) (end %s %s) (stroke (width %s) (type solid)) (fill no) (layer "%s"))' % (
        round(x0, 3), round(y0, 3), round(x1, 3), round(y1, 3), w, layer)


def circle(x, y, r, layer, w):
    return '\t(fp_circle (center %s %s) (end %s %s) (stroke (width %s) (type solid)) (fill no) (layer "%s"))' % (
        x, y, round(x + r, 3), y, w, layer)


def text(t, x, y, layer, size=1.0, thick=0.15, rot=0):
    return '\t(fp_text user "%s" (at %s %s %s) (layer "%s") %s)' % (t, x, y, rot, layer, font(size, thick))


def pad(num, x, y, size=1.7, drill=1.0):
    shape = "rect" if num == "1" else "circle"
    return '\t(pad "%s" thru_hole %s (at %s %s) (size %s %s) (drill %s) (layers "*.Cu" "*.Mask") (remove_unused_layers no))' % (
        num, shape, x, y, size, size, drill)


def model(name):
    return ('\t(model "${KIPRJMOD}/xbike.3dshapes/%s.step"\n\t\t(offset (xyz 0 0 0))\n\t\t(scale (xyz 1 1 1))\n'
            '\t\t(rotate (xyz 0 0 0))\n\t)' % name)


def head(name, descr, tags):
    return ['(footprint "%s"' % name, "\t(version 20241229)", '\t(generator "xbike_gen")', '\t(generator_version "1.1")',
            '\t(layer "F.Cu")', '\t(descr "%s")' % descr, '\t(tags "%s")' % tags]


def write(name, lines):
    lines += ["\t(embedded_fonts no)", ")"]
    with open(os.path.join(PRETTY, name + ".kicad_mod"), "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")


def xiao_footprint():
    name = "XIAO_nRF52840_THT"
    L = head(name,
             "Seeed Studio XIAO nRF52840 (Sense) with its two 1x7 2.54 mm pin headers soldered straight through the "
             "board (no sockets); rows 15.24 mm apart (Seeed: 15.25), module 17.8 x 21 mm, USB-C end at the top, "
             "antenna end at the bottom with a copper keep-out on both layers. Dimensions: "
             "https://www.seeedstudio.com/blog/wp-content/uploads/2022/08/Seeed-Studio-XIAO-Series-Package-and-PCB-Design.pdf "
             "pages 5 and 7. Pin numbers: https://files.seeedstudio.com/wiki/XIAO-BLE/Seeed_Studio_XIAO_nRF52840_PDF.pdf "
             "sheet 02 symbol U4.",
             "XIAO nRF52840 Seeed module through-hole")
    L += ['\t(property "Reference" "REF**" (at 0 -13.2 0) (layer "F.SilkS") %s)' % font(),
          '\t(property "Value" "XIAO_nRF52840_Sense" (at 0 12.6 0) (layer "F.Fab") %s)' % font(),
          "\t(attr through_hole)"]
    L.append(rect(-8.9, -10.5, 8.9, 10.5, "F.Fab", 0.1))
    L.append(rect(-4.47, -11.7, 4.47, -4.35, "F.Fab", 0.1))
    L.append(rect(ANT[0], ANT[1], ANT[2], ANT[3], "F.Fab", 0.1))
    L.append(text("${REFERENCE}", 0, 0, "F.Fab"))
    L.append(text("USB-C", 0, -8.5, "F.Fab", 0.8, 0.12))
    L.append(text("ANT", 4.4, 9.1, "F.Fab", 0.6, 0.1))
    # Silkscreen: outline, USB-C overhang, pin 1, the antenna end.
    L.append(rect(-8.75, -10.35, 8.75, 10.35, "F.SilkS", 0.12))
    # (No silkscreen for the USB-C overhang: on this board the module's USB-C end is the board edge.)
    L.append(text("USB-C", 0, -8.9, "F.SilkS", 1.0, 0.15))
    L.append(text("XIAO", 0, -1.0, "F.SilkS", 1.2, 0.18))
    L.append(text("ANTENNA", 0, 9.9, "F.SilkS", 0.7, 0.12))
    L.append(line(-9.5, -8.62, -9.5, -6.62, "F.SilkS", 0.12))
    L.append(text("D0", -4.8, -7.62, "F.SilkS", 0.8, 0.12))
    L.append(text("5V", 4.8, -7.62, "F.SilkS", 0.8, 0.12))
    L.append(rect(-9.15, -11.95, 9.15, 10.75, "F.CrtYd", 0.05))
    for n, x, y in xiao_pads():
        L.append(pad(n, x, y))
    k = KEEPOUT
    L.append("\t(zone (net 0) (net_name \"\") (layers \"F.Cu\" \"B.Cu\") (uuid \"%s\") (name \"XIAO antenna keep-out\")"
             " (hatch full 0.5) (connect_pads (clearance 0)) (min_thickness 0.25) (filled_areas_thickness no)"
             " (keepout (tracks not_allowed) (vias not_allowed) (pads not_allowed) (copperpour not_allowed) (footprints allowed))"
             " (placement (enabled no) (sheetname \"\")) (fill (thermal_gap 0.5) (thermal_bridge_width 0.5))"
             " (polygon (pts (xy %s %s) (xy %s %s) (xy %s %s) (xy %s %s))))"
             % (uid("xiao-keepout"), k[0], k[1], k[2], k[1], k[2], k[3], k[0], k[3]))
    L.append(model(name))
    write(name, L)


# ----------------------------------------------------------------------------------------------- display
# Common 0.96" 128x64 I2C SSD1306 module, drawing of the lcdwiki MC096GX (https://www.lcdwiki.com/res/MC096GX/MC096GX-size-EN.jpg):
# PCB 27.30 x 27.80, header pins 9.84 mm from each side edge (centred, 4 x 2.54 mm), header row 1.50 mm below
# the top edge; panel (glass) 26.70 x 19.27 starting 4.27 mm below the top edge; active area 21.74 x 10.86,
# 2.10 mm below the panel's top; holes 2 mm (pads 3.5 mm), centres 2.0 mm from the edges (EastRising ER-OLEDM0.96-1:
# 23.3 x 23.8 mm apart); PCB 1.2 mm, panel 1.5 mm.
OLED_W, OLED_H = 27.30, 27.80
OLED_PIN_FROM_SIDE = 9.84
OLED_PIN_FROM_TOP = 1.50
OLED_HOLE_FROM_EDGE = 2.0
OLED_PANEL = (26.70, 19.27, 4.27)
OLED_ACTIVE = (21.74, 10.86, 2.10)
OLED_PCB_T, OLED_PANEL_T = 1.2, 1.5
OLED_HEADER_PIN = 11.3  # total pin length (drawing)
OLED_PIN_ABOVE = 1.8    # short end above the module's PCB


def oled_frame():
    """Module outline in footprint coordinates (origin at pin 1, pins along +x)."""
    left = -OLED_PIN_FROM_SIDE
    top = -OLED_PIN_FROM_TOP
    return left, top, left + OLED_W, top + OLED_H


def oled_holes():
    l, t, r, b = oled_frame()
    e = OLED_HOLE_FROM_EDGE
    return [(round(l + e, 3), round(t + e, 3)), (round(r - e, 3), round(t + e, 3)),
            (round(l + e, 3), round(b - e, 3)), (round(r - e, 3), round(b - e, 3))]


def oled_boxes():
    l, t, r, b = oled_frame()
    pw, ph, ptop = OLED_PANEL
    aw, ah, atop = OLED_ACTIVE
    z1 = HEADER_BODY
    z2 = z1 + OLED_PCB_T
    z3 = z2 + OLED_PANEL_T
    px0 = l + (OLED_W - pw) / 2
    ax0 = l + (OLED_W - aw) / 2
    bx = [("header", (-1.27, -1.27, 0), (8.89, 1.27, HEADER_BODY), BLACK)]
    top = z2 + OLED_PIN_ABOVE
    for i in range(4):
        x = 2.54 * i
        bx.append(("pin", (x - 0.32, -0.32, top - OLED_HEADER_PIN), (x + 0.32, 0.32, top), GOLD))
    bx.append(("module pcb", (l, t, z1), (r, b, z2), BLUE_PCB))
    bx.append(("panel", (px0, t + ptop, z2), (px0 + pw, t + ptop + ph, z3), GLASS))
    bx.append(("active area", (ax0, t + ptop + atop, z3), (ax0 + aw, t + ptop + atop + ah, z3 + 0.05), ACTIVE))
    # The panel's flex cable folds round the bottom edge of the module.
    bx.append(("flex", (l + 6.65, b - 0.3, z1 + 0.3), (l + 6.65 + 14.0, b + 0.2, z3 - 0.2), (0.75, 0.5, 0.15)))
    return bx


def oled_footprint():
    name = "OLED_SSD1306_0.96in_I2C_1x04_P2.54mm"
    l, t, r, b = oled_frame()
    pw, ph, ptop = OLED_PANEL
    aw, ah, atop = OLED_ACTIVE
    L = head(name,
             "Common 0.96 inch 128x64 SSD1306 I2C OLED module (27.3 x 27.8 mm), its 1x4 2.54 mm pin header soldered "
             "straight through the board (no socket). Pin 1 GND, 2 VCC, 3 SCL, 4 SDA (front view, left to right). "
             "Outline, panel, active area, header and holes from https://www.lcdwiki.com/res/MC096GX/MC096GX-size-EN.jpg; "
             "to be measured on the real module. The module's four 2 mm holes are not part of this footprint: the board "
             "has M2 holes H1-H4 at the same places.",
             "OLED SSD1306 0.96 I2C display module pin header")
    L += ['\t(property "Reference" "REF**" (at %s %s 0) (layer "F.Fab") %s)' % (round((l + r) / 2, 3), round(t + 3.2, 3), font()),
          '\t(property "Value" "OLED SSD1306 I2C" (at %s %s 0) (layer "F.Fab") %s)' % (round((l + r) / 2, 3), round(b - 2.5, 3), font()),
          "\t(attr through_hole)"]
    L.append(rect(l, t, r, b, "F.Fab", 0.1))
    px0 = l + (OLED_W - pw) / 2
    ax0 = l + (OLED_W - aw) / 2
    L.append(rect(px0, t + ptop, px0 + pw, t + ptop + ph, "F.Fab", 0.1))
    L.append(rect(ax0, t + ptop + atop, ax0 + aw, t + ptop + atop + ah, "F.Fab", 0.1))
    for x, y in oled_holes():
        L.append(circle(x, y, 1.0, "F.Fab", 0.1))
        L.append(circle(x, y, 1.75, "F.Fab", 0.1))
    L.append(text("DISPLAY 0.96in (glass side up)", round((l + r) / 2, 3), round(t + ptop + ph / 2 + 3.5, 3), "F.Fab", 0.8, 0.12))
    # Silkscreen: the module's outline between the corner holes (the top edge is the board edge), pin names.
    # (No module outline on the silkscreen: it would cross the pads of the parts under the module.)
    for i, lab in enumerate(("GND", "VCC", "SCL", "SDA")):
        L.append(text(lab, round(2.54 * i, 2), 2.15, "F.SilkS", 0.6, 0.1))
    L.append(text("DISPLAY", round((l + r) / 2, 3), round(b - 4.0, 3), "F.SilkS", 1.0, 0.15))
    # Courtyard: the pin header only. The module itself floats 2.5 mm above the board on the header, over the
    # XIAO's trimmed pins and other back-side parts' joints, so its outline is drawn on F.Fab (above) and its
    # clearance to the buttons is checked by hardware/pcb/tests/test_board.py instead.
    L.append(rect(-1.27 - 0.5, -1.27 - 0.5, 8.89 + 0.5, 1.27 + 0.5, "F.CrtYd", 0.05))
    for i in range(4):
        L.append(pad(str(i + 1), round(2.54 * i, 2), 0))
    L.append(model("OLED_SSD1306_0.96in_I2C"))
    write(name, L)


def main():
    xiao_footprint()
    oled_footprint()
    write_vrml(os.path.join(SHAPES, "XIAO_nRF52840_THT.wrl"), xiao_boxes(),
               "Block model of a Seeed XIAO nRF52840 Sense on its pin headers, pins trimmed (xbike, make_parts.py).")
    write_step(os.path.join(SHAPES, "XIAO_nRF52840_THT.step"), xiao_boxes(), "XIAO_nRF52840_THT")
    write_vrml(os.path.join(SHAPES, "OLED_SSD1306_0.96in_I2C.wrl"), oled_boxes(),
               "Block model of a 0.96in SSD1306 I2C OLED module on its pin header (xbike, make_parts.py).")
    write_step(os.path.join(SHAPES, "OLED_SSD1306_0.96in_I2C.step"), oled_boxes(), "OLED_SSD1306_0.96in_I2C")
    print("footprints and models written")


if __name__ == "__main__":
    main()
