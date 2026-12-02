#!/usr/bin/env python3
"""Draw docs/wiring.svg and docs/perfboard.svg for the console-free build.

Usage (from the repository root, plain Python 3, no packages):
    python3 tools/docs/gen_wiring.py          # write both files
    python3 tools/docs/gen_wiring.py --check  # exit 1 if a file differs from what this script draws

The facts drawn here are the ones in docs/build-guide.md: XIAO nRF52840 seen component side up with USB-C to
the left; display on D4/D5, buttons on D1/D2, the grip pulse board SH601-M1 on D6/D7, the reed through 1 kOhm
on D0, nothing on 5V. Change the guide and this script together.
"""

from __future__ import annotations

import argparse
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
DOCS = ROOT / "docs"

FONT = "-apple-system, Helvetica, Arial, sans-serif"
INK = "#111111"
MUTED = "#555555"

# Wire colours, as on the prototype (the white wire is drawn grey so it shows on a white page).
C_GND = "#111111"
C_3V3 = "#d0021b"
C_SDA = "#c99a00"
C_SCL = "#1e8e3e"
C_PLUS = "#1565c0"
C_MINUS = "#9e9e9e"
C_O = "#ef6c00"
C_E = "#7b1fa2"
C_REED = "#6d4c41"


def esc(text: str) -> str:
    return text.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


class Svg:
    def __init__(self, width: int, height: int, title: str, desc: str) -> None:
        self.parts: list[str] = [
            f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {width} {height}" width="{width}" '
            f'height="{height}" font-family="{FONT}" font-size="14">',
            f"  <title>{esc(title)}</title>",
            f"  <desc>{esc(desc)}</desc>",
            f'  <rect width="{width}" height="{height}" fill="#ffffff"/>',
        ]

    def add(self, element: str) -> None:
        self.parts.append("  " + element)

    def comment(self, text: str) -> None:
        self.parts.append(f"  <!-- {esc(text)} -->")

    def text(self, x: float, y: float, s: str, size: int = 14, weight: str = "400", fill: str = INK,
             anchor: str = "start") -> None:
        self.add(f'<text x="{x:g}" y="{y:g}" font-size="{size}" font-weight="{weight}" fill="{fill}" '
                 f'text-anchor="{anchor}">{esc(s)}</text>')

    def rect(self, x: float, y: float, w: float, h: float, fill: str, stroke: str = INK, rx: float = 6,
             width: float = 2, dash: str | None = None) -> None:
        d = f' stroke-dasharray="{dash}"' if dash else ""
        self.add(f'<rect x="{x:g}" y="{y:g}" width="{w:g}" height="{h:g}" rx="{rx:g}" fill="{fill}" '
                 f'stroke="{stroke}" stroke-width="{width:g}"{d}/>')

    def wire(self, points: list[tuple[float, float]], color: str, width: float = 4,
             dash: str | None = None) -> None:
        d = "M" + " L".join(f"{x:g} {y:g}" for x, y in points)
        extra = f' stroke-dasharray="{dash}"' if dash else ""
        self.add(f'<path d="{d}" fill="none" stroke="{color}" stroke-width="{width:g}" '
                 f'stroke-linejoin="round" stroke-linecap="round"{extra}/>')

    def path(self, d: str, color: str, width: float = 4, dash: str | None = None) -> None:
        extra = f' stroke-dasharray="{dash}"' if dash else ""
        self.add(f'<path d="{d}" fill="none" stroke="{color}" stroke-width="{width:g}" '
                 f'stroke-linecap="round"{extra}/>')

    def dot(self, x: float, y: float, r: float = 5, fill: str = INK, stroke: str = INK) -> None:
        self.add(f'<circle cx="{x:g}" cy="{y:g}" r="{r:g}" fill="{fill}" stroke="{stroke}" stroke-width="1.5"/>')

    def done(self) -> str:
        return "\n".join(self.parts + ["</svg>", ""])


# --------------------------------------------------------------------------------------------------------------
# wiring.svg: the circuit
# --------------------------------------------------------------------------------------------------------------

TOP_ROW = ["5V", "GND", "3V3", "D10", "D9", "D8", "D7"]
BOTTOM_ROW = ["D0", "D1", "D2", "D3", "D4", "D5", "D6"]


def ground(s: Svg, x: float, y: float, up: bool = False) -> None:
    """A ground symbol whose stem starts at (x, y): three bars, below (or above when up)."""
    k = -1 if up else 1
    s.wire([(x, y), (x, y + k * 14)], C_GND, 3)
    for i, half in enumerate((14, 9, 4)):
        yy = y + k * (14 + i * 5)
        s.wire([(x - half, yy), (x + half, yy)], C_GND, 3)


def flag_3v3(s: Svg, x: float, y: float) -> None:
    """A 3V3 flag: stem from (x, y) up, a red bar and the label above it."""
    s.wire([(x, y), (x, y - 16)], C_3V3, 4)
    s.wire([(x - 14, y - 16), (x + 14, y - 16)], C_3V3, 4)
    s.text(x, y - 24, "3V3", 13, "700", C_3V3, "middle")


def switch(s: Svg, x: float, y_top: float, color: str) -> None:
    """A push-button symbol on a vertical wire from y_top to y_top + 60."""
    s.wire([(x, y_top), (x, y_top + 18)], color, 4)
    s.wire([(x, y_top + 42), (x, y_top + 60)], color, 4)
    s.dot(x, y_top + 18, 3.5, "#ffffff", color)
    s.dot(x, y_top + 42, 3.5, "#ffffff", color)
    s.wire([(x - 13, y_top + 12), (x - 13, y_top + 48)], INK, 3)
    s.wire([(x - 13, y_top + 30), (x - 24, y_top + 30)], INK, 3)


def wiring_svg() -> str:
    s = Svg(1400, 1060, "Xbike wiring: XIAO nRF52840, display, two buttons, grip pulse board, reed switch",
            "Console-free design. XIAO seen component side up, USB-C to the left. Display SDA D4, SCL D5; "
            "buttons + D1 and minus D2 to GND; grip board SH601-M1 + to 3V3, minus to GND, O to D6, E to D7; "
            "reed plug: one wire through 1 kOhm to D0, the other to GND. Nothing on 5V. Battery optional, "
            "not verified yet.")
    s.text(30, 40, "Xbike: what connects where (console-free)", 26, "700")
    s.text(30, 66, "XIAO nRF52840 seen from the component side, USB-C to the left. Steps refer to "
                   "docs/build-guide.md. Wire USB unplugged.", 15, "400", "#333333")
    s.text(30, 88, "The bike's console is unplugged and stored. There is no Y adapter: the reed plug goes "
                   "straight to the device.", 15, "400", "#333333")

    # The XIAO.
    bx, by, bw, bh = 540, 320, 290, 200
    pitch = 40
    x0 = 560
    s.comment("XIAO nRF52840")
    s.rect(500, 385, 48, 70, "#d9d9de", INK, 4)
    s.text(476, 425, "USB-C", 13, "700", INK, "end")
    s.rect(bx, by, bw, bh, "#e8f1fb", "#1565c0", 12, 3)
    s.text(bx + bw / 2, by + 95, "XIAO nRF52840", 18, "700", "#0d3c78", "middle")
    s.text(bx + bw / 2, by + 117, "component side up", 13, "400", "#0d3c78", "middle")
    for i, name in enumerate(TOP_ROW):
        x = x0 + i * pitch
        s.dot(x, by, 7, "#f5c542", INK)
        s.text(x, by + 30, name, 13, "700", INK, "middle")
    for i, name in enumerate(BOTTOM_ROW):
        x = x0 + i * pitch
        s.dot(x, by + bh, 7, "#f5c542", INK)
        s.text(x, by + bh - 18, name, 13, "700", INK, "middle")

    # 5V: never.
    s.comment("5V: nothing")
    s.wire([(x0 - 10, by - 30), (x0 + 10, by - 10)], C_3V3, 4)
    s.wire([(x0 - 10, by - 10), (x0 + 10, by - 30)], C_3V3, 4)
    s.text(x0 - 18, by - 40, "5V: never connect", 13, "700", C_3V3, "end")

    # GND and 3V3 pins.
    s.comment("GND pin to the ground bus, 3V3 pin to every 3V3 flag")
    s.wire([(x0 + pitch, by), (x0 + pitch, by - 34)], C_GND, 4)
    ground(s, x0 + pitch, by - 34, up=True)
    s.wire([(x0 + 2 * pitch, by), (x0 + 2 * pitch, by - 50)], C_3V3, 4)
    flag_3v3(s, x0 + 2 * pitch, by - 50)
    s.text(x0 + 3 * pitch + 6, by - 52, "D3, D8, D9, D10: free", 13, "400", MUTED)

    # Grip pulse board on the right.
    s.comment("grip pulse board SH601-M1: + 3V3, E D7, O D6, minus GND")
    gx, gy = 1010, 360
    s.rect(gx, gy, 200, 170, "#e9f7ee", "#1e8e3e", 12, 3)
    s.text(gx + 110, gy + 60, "grip pulse board", 15, "700", "#145c29", "middle")
    s.text(gx + 110, gy + 80, "SH601-M1", 14, "400", "#145c29", "middle")
    s.text(gx + 110, gy + 100, "(from the console)", 13, "400", "#145c29", "middle")
    s.text(gx + 110, gy + 130, "the handlebar grip", 13, "400", MUTED, "middle")
    s.text(gx + 110, gy + 146, "cable stays plugged in", 13, "400", MUTED, "middle")
    pins = {"+": gy + 25, "E": gy + 65, "O": gy + 105, "−": gy + 145}
    for name, y in pins.items():
        s.dot(gx, y, 6, "#f5c542", INK)
        s.text(gx + 14, y + 5, name, 15, "700")
    s.wire([(gx, pins["+"]), (gx - 24, pins["+"])], C_3V3, 4)
    flag_3v3(s, gx - 24, pins["+"])
    s.wire([(gx, pins["−"]), (gx - 24, pins["−"])], C_GND, 4)
    ground(s, gx - 24, pins["−"])
    d7 = x0 + 6 * pitch
    s.wire([(d7, by), (d7, by - 30), (930, by - 30), (930, pins["E"]), (gx, pins["E"])], C_E)
    s.text(938, by - 38, "D7 → E (purple)", 13, "700", C_E)
    d6 = x0 + 6 * pitch
    s.wire([(d6, by + bh), (d6, by + bh + 20), (960, by + bh + 20), (960, pins["O"]), (gx, pins["O"])], C_O)
    s.text(850, by + bh + 42, "D6 → O (orange)", 13, "700", C_O)
    s.text(gx + 220, gy + 30, "Powered only while", 13, "400", MUTED)
    s.text(gx + 220, gy + 46, "riding: D7 drives E", 13, "400", MUTED)
    s.text(gx + 220, gy + 62, "high, D6 has the", 13, "400", MUTED)
    s.text(gx + 220, gy + 78, "internal pull-up.", 13, "400", MUTED)

    # Display at the bottom right.
    s.comment("display SSD1306: SDA D4, SCL D5, VCC 3V3, GND")
    dx, dy = 690, 720
    s.rect(dx, dy, 260, 130, "#1c1c1e", INK, 8, 2)
    s.rect(dx + 30, dy + 40, 200, 74, "#0a2a4a", "#3a3a3c", 3, 2)
    s.text(dx + 130, dy + 82, "OLED 0.96\" SSD1306", 14, "700", "#9fd3ff", "middle")
    dpins = [("SDA", 720, C_SDA), ("SCL", 780, C_SCL), ("VCC", 840, C_3V3), ("GND", 900, C_GND)]
    for name, x, _c in dpins:
        s.dot(x, dy, 6, "#f5c542", INK)
        s.text(x, dy + 26, name, 13, "700", "#ffffff", "middle")
    d4, d5 = x0 + 4 * pitch, x0 + 5 * pitch
    s.wire([(d4, by + bh), (d4, dy)], C_SDA)
    s.text(d4 - 8, by + bh + 45, "D4 → SDA", 13, "700", "#8a6a00", "end")
    s.wire([(d5, by + bh), (d5, 620), (780, 620), (780, dy)], C_SCL)
    s.text(788, 650, "D5 → SCL", 13, "700", C_SCL)
    s.wire([(840, dy), (840, 690)], C_3V3, 4)
    flag_3v3(s, 840, 690)
    s.wire([(900, dy), (900, 700), (920, 700)], C_GND, 4)
    ground(s, 920, 700, up=True)
    s.text(dx, dy + 152, "Module pins, front view, left to right: GND, VCC, SCL, SDA.", 13, "400", MUTED)
    s.text(dx, dy + 170, "Drawn in the order of the perfboard socket (K to N). No resistors needed.", 13, "400", MUTED)

    # Buttons.
    s.comment("buttons: + D1, minus D2, other leg to GND")
    for name, x, color, label in (("+", x0 + pitch, C_PLUS, "D1 (blue)"), ("−", x0 + 2 * pitch, C_MINUS, "D2 (white)")):
        s.wire([(x, by + bh), (x, 600)], color)
        switch(s, x, 600, color)
        ground(s, x, 660)
        s.text(x, 718, f"“{name}”", 18, "700", INK, "middle")
    s.text(470, 742, "+ right, − left on the box", 13, "400", MUTED, "middle")
    s.text(470, 758, "12 mm tactile, diagonal legs;", 13, "400", MUTED, "middle")
    s.text(470, 774, "internal pull-ups, no resistors", 13, "400", MUTED, "middle")

    # Reed.
    s.comment("reed plug: one wire through R1 1 kOhm to D0, the other to GND; no polarity")
    d0 = x0
    ry = 580
    s.wire([(d0, by + bh), (d0, ry), (440, ry)], C_REED)
    s.add(f'<rect x="340" y="{ry - 12}" width="100" height="24" rx="4" fill="#f3e5d0" stroke="{INK}" '
          f'stroke-width="2"/>')
    s.text(390, ry + 5, "R1 1 kΩ", 13, "700", INK, "middle")
    s.wire([(340, ry), (250, ry)], C_REED)
    s.rect(160, ry - 30, 90, 100, "#fbe3e3", "#c0392b", 6, 2)
    s.dot(250, ry, 6, "#f5c542", INK)
    s.dot(250, ry + 40, 6, "#f5c542", INK)
    s.wire([(250, ry + 40), (300, ry + 40), (300, ry + 60)], C_GND, 4)
    ground(s, 300, ry + 60)
    s.text(205, ry + 95, "red 2-pin plug,", 13, "700", INK, "middle")
    s.text(205, ry + 111, "half from the flywheel", 13, "400", INK, "middle")
    s.text(205, ry + 127, "(reed switch, no polarity)", 13, "400", INK, "middle")
    s.text(400, ry - 24, "D0 (pull-up inside the chip)", 13, "700", C_REED, "middle")
    # reed switch symbol to the left of the plug
    s.wire([(160, ry), (110, ry), (110, ry + 8)], C_REED, 3)
    s.wire([(160, ry + 40), (110, ry + 40), (110, ry + 32)], C_REED, 3)
    s.wire([(104, ry + 8), (118, ry + 30)], INK, 3)
    s.text(60, ry + 25, "reed", 13, "400", MUTED, "middle")
    s.text(60, ry + 41, "switch", 13, "400", MUTED, "middle")

    # Legend and notes.
    s.comment("legend")
    lx, ly = 30, 120
    s.rect(lx, ly, 420, 150, "#f7f7f9", "#c7c7cc", 10, 1.5)
    s.text(lx + 16, ly + 26, "How to read it", 15, "700")
    ground(s, lx + 32, ly + 40)
    s.text(lx + 60, ly + 60, "= the ground bus. All of these are one wire,", 13)
    s.text(lx + 60, ly + 76, "joined to the XIAO GND pin.", 13)
    flag_3v3(s, lx + 32, ly + 130)
    s.text(lx + 60, ly + 110, "= the XIAO 3V3 pin (display VCC and grip +).", 13)
    s.text(lx + 60, ly + 126, "Wires never cross in this drawing.", 13)

    s.comment("battery: optional, not verified")
    s.rect(1010, 640, 360, 150, "#fff4e5", "#ff9500", 10, 2, "8 5")
    s.text(1026, 666, "Battery: optional, NOT VERIFIED YET (FW5)", 14, "700", "#8a4b00")
    s.text(1026, 690, "LiPo 1S 3.7 V with protection, on the BAT+ and", 13)
    s.text(1026, 706, "BAT− pads on the back of the XIAO.", 13)
    s.text(1026, 722, "Red → BAT+, black → BAT−. A swap destroys the", 13)
    s.text(1026, 738, "board. Last step only: build guide, stage D.", 13)
    s.text(1026, 762, "Until then the device runs from USB.", 13, "400", MUTED)

    s.rect(30, 950, 1340, 90, "#f7f7f9", "#c7c7cc", 10, 1.5)
    s.text(46, 976, "Summary", 15, "700")
    s.text(46, 998, "D0 ← R1 1 kΩ ← reed wire (other reed wire → GND)  ·  D1 → “+” → GND  ·  D2 → “−” → GND  ·  "
                    "D4 → SDA  ·  D5 → SCL  ·  3V3 → VCC", 13)
    s.text(46, 1018, "D6 → grip O  ·  D7 → grip E  ·  3V3 → grip +  ·  GND → grip −, display GND, buttons, "
                    "reed  ·  5V → nothing  ·  D3, D8, D9, D10 → nothing", 13)
    return s.done()


# --------------------------------------------------------------------------------------------------------------
# perfboard.svg: the prototype layout
# --------------------------------------------------------------------------------------------------------------

COLS = 27  # AA (left edge), Z, Y ... B, A (right edge): as printed on the board
ROWS = 22
P = 26  # hole pitch in px
OX, OY = 90, 150  # centre of hole A1


def col_name(i: int) -> str:
    """Column index from the left -> the letter printed on the board: 0 -> AA, 1 -> Z, ..., 26 -> A."""
    return "AA" if i == 0 else chr(ord("Z") - (i - 1))


def col_index(name: str) -> int:
    return 0 if name == "AA" else 1 + ord("Z") - ord(name)


def hole(name: str) -> tuple[float, float]:
    """'AA12' -> pixel centre."""
    letters = "".join(ch for ch in name if ch.isalpha())
    row = int(name[len(letters):])
    return OX + col_index(letters) * P, OY + (row - 1) * P


def perfboard_svg() -> str:
    width = OX + COLS * P + 380
    height = OY + ROWS * P + 110
    s = Svg(width, height, "Xbike prototype on a perfboard: layout",
            "Perfboard seen from the component side, columns as printed on the board (A at the right edge, AA at the "
            "left). XIAO in two 1x7 female sockets in rows 3 and 9, columns AA to U, USB to the left. Display socket "
            "row 2, columns N, M, L, K (GND, VCC, SCL, SDA). Buttons: minus T15/O17, plus J15/E17. R1 in column AA, "
            "rows 12 to 16. Header pins in row 21: reed AA and Z, grip board X, W, V, U (+ E O -). Ground bus along "
            "row 19 on the back. Ten insulated wires.")
    s.text(30, 40, "Xbike prototype on a perfboard", 26, "700")
    s.text(30, 66, "Component side. Columns as printed on the board: A at the right edge, AA at the left; rows 1 ... 22 from the top. "
                   "Steps and checks: docs/build-guide.md, stage B.", 15, "400", "#333333")
    s.text(30, 90, "Every hole is exact: the same layout as the build guide, stage B.", 15, "400", "#333333")

    # Board and holes.
    s.rect(OX - P, OY - P, COLS * P + P, ROWS * P + P, "#f3e2b8", "#a8864a", 8, 2)
    for c in range(COLS):
        name = col_name(c)
        s.text(OX + c * P, OY - P - 8, name, 11, "700", MUTED, "middle")
    for r in range(1, ROWS + 1):
        s.text(OX - P - 8, OY + (r - 1) * P + 4, str(r), 11, "700", MUTED, "end")
    holes = []
    for c in range(COLS):
        for r in range(ROWS):
            holes.append(f'<circle cx="{OX + c * P}" cy="{OY + r * P}" r="3.2" fill="#ffffff" '
                         f'stroke="#b08d4f" stroke-width="1"/>')
    s.add('<g id="holes">' + "".join(holes) + "</g>")

    # Ground bus on the back, row 19.
    s.comment("ground bus: bare wire on the back along row 19")
    y19 = hole("AA19")[1]
    s.wire([(hole("Z19")[0], y19), (hole("E19")[0], y19)], "#7f7f7f", 5, "10 6")
    s.text(hole("E19")[0] + 14, y19 + 5, "row 19: bare-wire ground bus (back)", 13, "700", INK)

    # XIAO in sockets.
    s.comment("XIAO in two 1x7 female sockets, rows 3 and 9, columns AA to U")
    ax, ay = hole("AA3")
    gx, gy = hole("U9")
    s.rect(ax - 46, (ay + gy) / 2 - 20, 36, 40, "#d9d9de", INK, 3)  # USB-C body, overhangs to the left
    s.rect(ax - 16, ay - 18, gx - ax + 32, gy - ay + 36, "#e8f1fb", "#1565c0", 8, 2.5)
    s.text((ax + gx) / 2, (ay + gy) / 2 - 4, "XIAO nRF52840", 13, "700", "#0d3c78", "middle")
    s.text((ax + gx) / 2, (ay + gy) / 2 + 12, "in sockets, USB left", 11, "400", "#0d3c78", "middle")
    s.text(ax - 28, (ay + gy) / 2 + 4, "USB", 10, "700", INK, "middle")
    for i, name in enumerate(TOP_ROW):
        x, y = hole(f"{col_name(i)}3")
        s.dot(x, y, 5, "#f5c542", INK)
        s.text(x, y - 10, name, 10, "700", "#0d3c78", "middle")
    for i, name in enumerate(BOTTOM_ROW):
        x, y = hole(f"{col_name(i)}9")
        s.dot(x, y, 5, "#f5c542", INK)
        s.text(x, y + 20, name, 10, "700", "#0d3c78", "middle")

    # Display socket, row 2, K..N = SDA, SCL, VCC, GND.
    s.comment("display socket row 2: N GND, M VCC, L SCL, K SDA")
    kx, ky = hole("N2")
    nx, _ = hole("K2")
    s.rect(kx - 14, ky - 14, nx - kx + 28, 28, "#2c2c2e", INK, 4)
    for col, name in zip("NMLK", ("GND", "VCC", "SCL", "SDA")):
        x, y = hole(f"{col}2")
        s.dot(x, y, 5, "#f5c542", INK)
        s.text(x, y - 18, name, 10, "700", INK, "middle")
    s.text(nx + 22, ky + 4, "display socket (the module plugs in here)", 12, "700", INK)

    # Buttons below the display (approximate).
    s.comment("buttons below the display: signal leg top left, ground leg bottom right")
    buttons = {"−": ("T15", "O17"), "+": ("J15", "E17")}
    for name, (a, b) in buttons.items():
        x1, y1 = hole(a)
        x2, y2 = hole(b)
        s.rect(x1 - 8, y1 - 8, x2 - x1 + 16, y2 - y1 + 16, "#3a3a3c", INK, 4)
        s.add(f'<circle cx="{(x1 + x2) / 2:g}" cy="{(y1 + y2) / 2:g}" r="15" fill="#111111" stroke="#8e8e93" '
              f'stroke-width="2"/>')
        s.text((x1 + x2) / 2, y2 + 30, f"“{name}”", 15, "700", INK, "middle")
        for h in (a, b):
            s.dot(*hole(h), 3.5, "#f5c542", INK)

    # R1 standing in column AA, rows 12 to 16.
    s.comment("R1 1 kOhm in column AA, rows 12 to 16")
    r_top, r_bot = hole("AA12"), hole("AA16")
    s.wire([r_top, (r_top[0], r_top[1] + 22)], "#8e8e93", 3)
    s.wire([(r_bot[0], r_bot[1] - 22), r_bot], "#8e8e93", 3)
    s.rect(r_top[0] - 9, r_top[1] + 22, 18, r_bot[1] - r_top[1] - 44, "#e6c9a0", INK, 6, 1.5)
    s.dot(*r_top, 4, "#f5c542", INK)
    s.dot(*r_bot, 4, "#f5c542", INK)
    s.text(r_top[0] + 18, (r_top[1] + r_bot[1]) / 2 + 5, "R1 1 kΩ", 13, "700", INK)

    # Header pins, row 21.
    s.comment("header pins row 21: grip + E O minus, reed 2 pins")
    header = {"X21": "+", "W21": "E", "V21": "O", "U21": "−", "AA21": "reed", "Z21": "reed"}
    for h, name in header.items():
        x, y = hole(h)
        s.rect(x - 9, y - 9, 18, 18, "#1c1c1e", INK, 2, 1)
        s.dot(x, y, 3.5, "#f5c542", INK)
        s.text(x, y + 26, name, 11, "700", INK, "middle")
    s.text((hole("X21")[0] + hole("U21")[0]) / 2, hole("X21")[1] + 46, "grip board header", 12, "700",
           "#145c29", "middle")
    s.text((hole("AA21")[0] + hole("Z21")[0]) / 2, hole("AA21")[1] + 46, "reed plug", 12, "700", C_REED,
           "middle")

    # Links on the back (thin dashed): reed path and grounds.
    s.comment("links on the back")
    back = "#7f7f7f"
    a9 = hole("AA9")
    s.wire([a9, r_top], back, 2, "5 4")
    s.wire([r_bot, hole("AA21")], back, 2, "5 4")
    s.wire([hole("Z21"), (hole("Z21")[0], y19)], back, 2, "5 4")
    s.wire([hole("U21"), (hole("U21")[0], y19)], back, 2, "5 4")
    for h in ("O17", "E17"):
        x, _ = hole(h)
        s.wire([hole(h), (x, y19)], back, 2, "5 4")

    # The ten insulated wires.
    s.comment("the ten insulated wires")

    def curve(a: str, b: str, color: str, bend: float, label: str) -> None:
        (x1, y1), (x2, y2) = hole(a), hole(b)
        mx, my = (x1 + x2) / 2 + bend, (y1 + y2) / 2 - abs(bend) * 0.3
        s.path(f"M{x1:g} {y1:g} Q {mx:g} {my:g} {x2:g} {y2:g}", "#00000033", 7)
        s.path(f"M{x1:g} {y1:g} Q {mx:g} {my:g} {x2:g} {y2:g}", color, 4)
        lx, ly = 0.25 * x1 + 0.5 * mx + 0.25 * x2, 0.25 * y1 + 0.5 * my + 0.25 * y2
        s.add(f'<circle cx="{lx:g}" cy="{ly:g}" r="10" fill="#ffffff" stroke="{color}" stroke-width="2.5"/>')
        s.text(lx, ly + 4, label, 11, "700", INK, "middle")

    curve("Z3", "Y19", C_GND, -60, "1")
    curve("N2", "N19", C_GND, 90, "2")
    curve("Y3", "M2", C_3V3, 40, "3")
    curve("Y3", "X21", C_3V3, -160, "4")
    curve("W9", "K2", C_SDA, -40, "5")
    curve("V9", "L2", C_SCL, -10, "6")
    curve("Z9", "J15", C_PLUS, -30, "7")
    curve("Y9", "T15", C_MINUS, -50, "8")
    curve("U9", "V21", C_O, -40, "9")
    curve("U3", "W21", C_E, 30, "10")

    # Wire list.
    tx = OX + COLS * P + 30
    ty = OY - 10
    s.text(tx, ty, "Insulated wires (component side)", 15, "700")
    rows = [
        ("1", C_GND, "black", "XIAO GND → bus"),
        ("2", C_GND, "black", "display GND → bus"),
        ("3", C_3V3, "red", "3V3 → display VCC"),
        ("4", C_3V3, "red", "3V3 → grip +"),
        ("5", C_SDA, "yellow", "D4 → display SDA"),
        ("6", C_SCL, "green", "D5 → display SCL"),
        ("7", C_PLUS, "blue", "D1 → “+” button"),
        ("8", C_MINUS, "white", "D2 → “−” button"),
        ("9", C_O, "orange", "D6 → grip O"),
        ("10", C_E, "purple", "D7 → grip E"),
    ]
    for i, (num, color, cname, what) in enumerate(rows):
        y = ty + 28 + i * 24
        s.wire([(tx, y - 5), (tx + 30, y - 5)], color, 5)
        s.text(tx + 40, y, f"{num}  {cname}: {what}", 13)
    y = ty + 28 + len(rows) * 24 + 16
    s.text(tx, y, "On the back (dashed grey)", 15, "700")
    notes = [
        "D0 → R1 top (AA12)",
        "R1 bottom (AA16) → reed pin",
        "other reed pin → bus",
        "grip − → bus",
        "each button's other leg → bus",
        "bus row 19 → wires 1 and 2",
    ]
    for i, n in enumerate(notes):
        s.text(tx, y + 24 + i * 20, n, 13)
    y = y + 24 + len(notes) * 20 + 16
    s.text(tx, y, "Never: anything on 5V (hole A3).", 13, "700", C_3V3)
    s.text(tx, y + 20, "The XIAO's GND pin is B3, 3V3 is C3.", 13)
    return s.done()


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--check", action="store_true", help="fail if a file differs instead of writing it")
    args = ap.parse_args()
    outputs = {DOCS / "wiring.svg": wiring_svg(), DOCS / "perfboard.svg": perfboard_svg()}
    stale = []
    for path, content in outputs.items():
        if args.check:
            if not path.exists() or path.read_text(encoding="utf-8") != content:
                stale.append(path.relative_to(ROOT))
        else:
            path.write_text(content, encoding="utf-8")
            print(f"wrote {path.relative_to(ROOT)}")
    if stale:
        print("out of date (run python3 tools/docs/gen_wiring.py): " + ", ".join(map(str, stale)))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
