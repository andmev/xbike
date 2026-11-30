#!/usr/bin/env python3
"""Generate firmware/core/gen/screen_glyphs.h: the display's typefaces as one-bit bitmaps.

The numerals and the captions are typeface A, "Geometric" (docs/typography.md): every size drawn by hand on its
own pixel grid. The boot wordmark is drawn as pen strokes (lines and elliptic arcs, a round pen) and rasterised.
Everything is this project's own drawing: no font file is read or embedded. tools/fw/type_preview.py composes the
screens from these tables (the design reference of firmware/core/src/screen_render.cpp) and reviews the faces.

Usage: gen_screen_glyphs.py [--check] [--out F] [--preview] [--preview-celebration]
--check exits 1 if the header on disk differs from what would be generated; --preview prints every glyph;
--preview-celebration prints the frames of the celebration (two raised hands) as the screen shows them.
"""
import argparse
import math
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
OUT = REPO / "firmware" / "core" / "gen" / "screen_glyphs.h"

# ---- Stroke geometry (the wordmark) -------------------------------------------------------------------------------
# A glyph is a list of strokes on the pen-centre box: x in [0, 1] from left to right, y in [0, A] from top to bottom,
# where A is the box's height in units of its width (so circles stay round at every size). A stroke is a polyline;
# arcs are sampled into short segments.


def line(x0, y0, x1, y1):
    return [(x0, y0), (x1, y1)]


def arc(cx, cy, rx, ry, t0, t1, steps=48):
    """Elliptic arc from angle t0 to t1 (degrees; 0 = right, 90 = down, since y grows downwards)."""
    pts = []
    for i in range(steps + 1):
        t = math.radians(t0 + (t1 - t0) * i / steps)
        pts.append((cx + rx * math.cos(t), cy + ry * math.sin(t)))
    return pts


def rasterise(strokes, width, height, pen, box_w=None, x0=None):
    """Bitmap rows (lists of 0/1) of `strokes` drawn with a round pen of diameter `pen` pixels."""
    r = pen / 2.0
    bw = box_w if box_w is not None else width - pen
    ox = x0 if x0 is not None else r
    segs = []
    for s in strokes:
        pts = [(ox + x * bw, r + y * bw) for (x, y) in s]
        segs += list(zip(pts, pts[1:]))
    rows = []
    for j in range(height):
        row = []
        for i in range(width):
            px, py = i + 0.5, j + 0.5
            best = 1e9
            for (ax, ay), (bx, by) in segs:
                dx, dy = bx - ax, by - ay
                ll = dx * dx + dy * dy
                t = 0.0 if ll == 0 else max(0.0, min(1.0, ((px - ax) * dx + (py - ay) * dy) / ll))
                qx, qy = ax + t * dx - px, ay + t * dy - py
                best = min(best, qx * qx + qy * qy)
            row.append(1 if best <= r * r else 0)
        rows.append(row)
    return rows


# ---- Wordmark: "xbike" in a rounded pen -----------------------------------------------------------------------------
# Letters on a pen-centre grid in pixels: x-height XH, ascender ASC above it (the dot of i and the stems of b, k).


def wordmark_strokes(ch, xh, asc):
    top = 0.0
    xt = asc  # top of the x-height band
    base = asc + xh
    if ch == "x":
        w = xh * 0.82
        return w, [line(0, xt, w, base), line(w, xt, 0, base)]
    if ch == "b":
        r = xh / 2
        return 2 * r, [line(0, top, 0, base), arc(r, xt + r, r, r, 0, 360)]
    if ch == "i":
        return 0.0, [line(0, xt, 0, base), line(0, top + 0.6, 0, top + 0.6)]
    if ch == "k":
        w = xh * 0.72
        mid = xt + xh * 0.55
        return w, [line(0, top, 0, base), line(w, xt, 0, mid), line(w * 0.32, mid - xh * 0.2, w, base)]
    if ch == "e":
        r = xh / 2
        return 2 * r, [line(0, xt + r, 2 * r, xt + r), arc(r, xt + r, r, r, 0, -305)]
    raise KeyError(ch)


def wordmark(text, xh, asc, pen, gap):
    """One bitmap of the whole word (kerned by eye: letters `gap` pen-centre pixels apart)."""
    parts, x = [], 0.0
    for ch in text:
        w, strokes = wordmark_strokes(ch, xh, asc)
        parts += [[(x + px, py) for (px, py) in s] for s in strokes]
        x += w + gap
    total_w = x - gap
    width = int(math.ceil(total_w + pen))
    height = int(math.ceil(asc + xh + pen))
    return rasterise(parts, width, height, pen, box_w=1.0, x0=pen / 2.0)


# ---- Numerals and captions: typeface A, "Geometric" (docs/typography.md) ---------------------------------------------
# Every glyph is drawn on the pixel grid of its own size, as rows of '#' (lit) and '.' (dark); no size is scaled or
# rasterised from another. Numerals: integer monoline stems (5 px large, 3 px medium), rounds as squares with a
# 45-degree cut corner, tabular (one width per size); '-' is the "no value" mark. The rows below are the drawing.


def block(text):
    """Glyphs drawn side by side: the first line names them, every other line is one row of all of them."""
    lines = text.strip("\n").splitlines()
    names = lines[0].split()
    rows = [ln.split() for ln in lines[1:]]
    assert all(len(r) == len(names) for r in rows), "a row has a missing or extra glyph"
    return {ch: [r[i] for r in rows] for i, ch in enumerate(names)}


def caption_rows(glyphs):
    """{char: "row row ..."} -> {char: [row, ...]}."""
    return {ch: rows.split() for ch, rows in glyphs.items()}


# Large numerals, 22 x 42: the level and the prompts' values.
LARGE_ROWS = block("""
0                       1                       2                       3                       4                       5                       6                       7                       8                       9                       -
....##############....  ...........#####......  ....##############....  .....############.....  #####.................  ######################  ....##############....  ######################  .....############.....  ....##############....  ......................
...################...  ..........######......  ...################...  ....##############....  #####.................  ######################  ...################...  ######################  ....##############....  ...################...  ......................
..##################..  .........#######......  ..##################..  ...################...  #####.................  ######################  ..##################..  ######################  ...################...  ..##################..  ......................
.####################.  ........########......  .####################.  ..##################..  #####.................  ######################  .####################.  ######################  ..##################..  .####################.  ......................
######################  .......#########......  ######################  .####################.  #####.................  ######################  ######################  ######################  .####################.  ######################  ......................
######..........######  ......##########......  ######..........######  .######........######.  #####.................  #####.................  ######..........######  ...............#######  .######........######.  ######..........######  ......................
#####............#####  .....###########......  #####............#####  .#####..........#####.  #####.................  #####.................  #####............#####  ...............#######  .#####..........#####.  #####............#####  ......................
#####............#####  ....#####..#####......  #####............#####  .#####..........#####.  #####.................  #####.................  #####............#####  ..............#######.  .#####..........#####.  #####............#####  ......................
#####............#####  ....####...#####......  .................#####  ................#####.  #####............#####  #####.................  #####.................  ..............#######.  .#####..........#####.  #####............#####  ......................
#####............#####  ...........#####......  .................#####  ................#####.  #####............#####  #####.................  #####.................  ..............#######.  .#####..........#####.  #####............#####  ......................
#####............#####  ...........#####......  .................#####  ................#####.  #####............#####  #####.................  #####.................  ..............#######.  .#####..........#####.  #####............#####  ......................
#####............#####  ...........#####......  .................#####  ................#####.  #####............#####  #####.................  #####.................  .............#######..  .#####..........#####.  #####............#####  ......................
#####............#####  ...........#####......  .................#####  ................#####.  #####............#####  #####.................  #####.................  .............#######..  .#####..........#####.  #####............#####  ......................
#####............#####  ...........#####......  .................#####  ................#####.  #####............#####  #####.................  #####.................  .............#######..  .#####..........#####.  #####............#####  ......................
#####............#####  ...........#####......  .................#####  ................#####.  #####............#####  #####.................  #####.................  .............#######..  .#####..........#####.  #####............#####  ......................
#####............#####  ...........#####......  ...............#######  ................#####.  #####............#####  #####.................  #####.................  ............#######...  .#####..........#####.  #####............#####  ......................
#####............#####  ...........#####......  ..............#######.  ...............######.  #####............#####  #####.................  #####.................  ............#######...  .######........######.  #####............#####  ......................
#####............#####  ...........#####......  ..............#######.  ......###############.  #####............#####  ##################....  #####.................  ............#######...  .####################.  #####............#####  ......................
#####............#####  ...........#####......  .............#######..  ......##############..  #####............#####  ###################...  ##################....  ............#######...  ..##################..  ######..........######  ...################...
#####............#####  ...........#####......  ............#######...  ......##############..  #####............#####  ####################..  ###################...  ...........#######....  ..##################..  ######################  ...################...
#####............#####  ...........#####......  ...........#######....  ......###############.  #####............#####  #####################.  ####################..  ...........#######....  .####################.  .#####################  ...################...
#####............#####  ...........#####......  ...........#######....  ......################  #####............#####  ######################  #####################.  ...........#######....  ######################  ..####################  ...################...
#####............#####  ...........#####......  ..........#######.....  ................######  #####............#####  ................######  ######################  ...........#######....  ######..........######  ...###################  ...################...
#####............#####  ...........#####......  .........#######......  .................#####  #####............#####  .................#####  ######..........######  ..........#######.....  #####............#####  ....##################  ......................
#####............#####  ...........#####......  .........#######......  .................#####  #####............#####  .................#####  #####............#####  ..........#######.....  #####............#####  .................#####  ......................
#####............#####  ...........#####......  ........#######.......  .................#####  #####............#####  .................#####  #####............#####  ..........#######.....  #####............#####  .................#####  ......................
#####............#####  ...........#####......  .......#######........  .................#####  ######################  .................#####  #####............#####  .........#######......  #####............#####  .................#####  ......................
#####............#####  ...........#####......  ......#######.........  .................#####  ######################  .................#####  #####............#####  .........#######......  #####............#####  .................#####  ......................
#####............#####  ...........#####......  ......#######.........  .................#####  ######################  .................#####  #####............#####  .........#######......  #####............#####  .................#####  ......................
#####............#####  ...........#####......  .....#######..........  .................#####  ######################  .................#####  #####............#####  .........#######......  #####............#####  .................#####  ......................
#####............#####  ...........#####......  ....#######...........  .................#####  ######################  .................#####  #####............#####  ........#######.......  #####............#####  .................#####  ......................
#####............#####  ...........#####......  ....#######...........  .................#####  .................#####  .................#####  #####............#####  ........#######.......  #####............#####  .................#####  ......................
#####............#####  ...........#####......  ...#######............  .................#####  .................#####  .................#####  #####............#####  ........#######.......  #####............#####  .................#####  ......................
#####............#####  ...........#####......  ..#######.............  .................#####  .................#####  .................#####  #####............#####  ........#######.......  #####............#####  .................#####  ......................
#####............#####  ...........#####......  .#######..............  #####............#####  .................#####  #####............#####  #####............#####  .......#######........  #####............#####  #####............#####  ......................
#####............#####  ...........#####......  .#######..............  #####............#####  .................#####  #####............#####  #####............#####  .......#######........  #####............#####  #####............#####  ......................
######..........######  ...........#####......  ########..............  ######..........######  .................#####  ######..........######  ######..........######  .......#######........  ######..........######  ######..........######  ......................
######################  ...........#####......  ######################  ######################  .................#####  ######################  ######################  .......#######........  ######################  ######################  ......................
.####################.  ...........#####......  ######################  .####################.  .................#####  .####################.  .####################.  ......#######.........  .####################.  .####################.  ......................
..##################..  ...........#####......  ######################  ..##################..  .................#####  ..##################..  ..##################..  ......#######.........  ..##################..  ..##################..  ......................
...################...  ...........#####......  ######################  ...################...  .................#####  ...################...  ...################...  ......#######.........  ...################...  ...################...  ......................
....##############....  ...........#####......  ######################  ....##############....  .................#####  ....##############....  ....##############....  ......#######.........  ....##############....  ....##############....  ......................
""")

# Medium numerals, 11 x 18: cadence and power.
MEDIUM_ROWS = block("""
0            1            2            3            4            5            6            7            8            9            -
..#######..  ....####...  ..#######..  ..#######..  ###........  ###########  ..#######..  ###########  ..#######..  ..#######..  ...........
.#########.  .#######...  .#########.  .#########.  ###........  ###########  .#########.  ###########  .#########.  .#########.  ...........
###########  .##..###...  ###########  ###########  ###........  ###########  ###########  ###########  ###########  ###########  ...........
####...####  .....###...  ####....###  ####...####  ###........  ###........  ####...####  .......####  ####...####  ####...####  ...........
###.....###  .....###...  ........###  ........###  ###........  ###........  ###........  .......####  ###.....###  ###.....###  ...........
###.....###  .....###...  .......####  ........###  ###.....###  ###........  ###........  ......####.  ###.....###  ###.....###  ...........
###.....###  .....###...  ......####.  .......####  ###.....###  ###........  ###........  ......####.  ####...####  ###.....###  ...........
###.....###  .....###...  .....####..  ...########  ###.....###  #########..  #########..  ......####.  ###########  ####...####  .#########.
###.....###  .....###...  .....####..  ...########  ###.....###  ##########.  ##########.  .....####..  .#########.  ###########  .#########.
###.....###  .....###...  ....####...  ...########  ###.....###  ###########  ###########  .....####..  ###########  .##########  .#########.
###.....###  .....###...  ...####....  .......####  ###.....###  .......####  ####...####  .....####..  ####...####  ..#########  ...........
###.....###  .....###...  ..####.....  ........###  ###########  ........###  ###.....###  .....####..  ###.....###  ........###  ...........
###.....###  .....###...  ..####.....  ........###  ###########  ........###  ###.....###  ....####...  ###.....###  ........###  ...........
###.....###  .....###...  .####......  ........###  ###########  ........###  ###.....###  ....####...  ###.....###  ........###  ...........
####...####  .....###...  #####......  ####...####  ........###  ####...####  ####...####  ....####...  ####...####  ####...####  ...........
###########  .....###...  ###########  ###########  ........###  ###########  ###########  ...####....  ###########  ###########  ...........
.#########.  .....###...  ###########  .#########.  ........###  .#########.  .#########.  ...####....  .#########.  .#########.  ...........
..#######..  .....###...  ###########  ..#######..  ........###  ..#######..  ..#######..  ...####....  ..#######..  ..#######..  ...........
""")

# Captions, 7 rows (cap height 7): 5 wide, 1-px stems, rounds as squares with one pixel cut from each corner, slashed
# zero; I, '-' and the signs narrower (proportional). Spacing comes from the tracking and the kerning table below:
# the glyphs carry no side bearings.
CAPTION = caption_rows({
    "A": ".###. #...# #...# ##### #...# #...# #...#",
    "B": "####. #...# #...# ####. #...# #...# ####.",
    "C": ".###. #...# #.... #.... #.... #...# .###.",
    "D": "####. #...# #...# #...# #...# #...# ####.",
    "E": "##### #.... #.... ####. #.... #.... #####",
    "F": "##### #.... #.... ####. #.... #.... #....",
    "G": ".###. #...# #.... #.### #...# #...# .####",
    "H": "#...# #...# #...# ##### #...# #...# #...#",
    "I": "### .#. .#. .#. .#. .#. ###",
    "J": "....# ....# ....# ....# ....# #...# .###.",
    "K": "#...# #..#. #.#.. ##... #.#.. #..#. #...#",
    "L": "#.... #.... #.... #.... #.... #.... #####",
    "M": "#...# ##.## #.#.# #.#.# #...# #...# #...#",
    "N": "#...# #...# ##..# #.#.# #..## #...# #...#",
    "O": ".###. #...# #...# #...# #...# #...# .###.",
    "P": "####. #...# #...# ####. #.... #.... #....",
    "Q": ".###. #...# #...# #...# #.#.# #..#. .##.#",
    "R": "####. #...# #...# ####. #.#.. #..#. #...#",
    "S": ".###. #...# #.... .###. ....# #...# .###.",
    "T": "##### ..#.. ..#.. ..#.. ..#.. ..#.. ..#..",
    "U": "#...# #...# #...# #...# #...# #...# .###.",
    "V": "#...# #...# #...# #...# .#.#. .#.#. ..#..",
    "W": "#...# #...# #...# #.#.# #.#.# ##.## #...#",
    "X": "#...# #...# .#.#. ..#.. .#.#. #...# #...#",
    "Y": "#...# #...# .#.#. ..#.. ..#.. ..#.. ..#..",
    "Z": "##### ....# ...#. ..#.. .#... #.... #####",
    "0": ".###. #...# #..## #.#.# ##..# #...# .###.",
    "1": "..#.. .##.. ..#.. ..#.. ..#.. ..#.. .###.",
    "2": ".###. #...# ....# ...#. ..#.. .#... #####",
    "3": "##### ...#. ..#.. .###. ....# #...# .###.",
    "4": "#.... #.... #..#. #..#. ##### ...#. ...#.",
    "5": "##### #.... ####. ....# ....# #...# .###.",
    "6": "..##. .#... #.... ####. #...# #...# .###.",
    "7": "##### ....# ...#. ..#.. ..#.. ..#.. ..#..",
    "8": ".###. #...# #...# .###. #...# #...# .###.",
    "9": ".###. #...# #...# .#### ....# ...#. .##..",
    " ": ". . . . . . .",
    ".": ". . . . . . #",
    ":": ". . # . . # .",
    "-": "... ... ... ### ... ... ...",
    "+": "..... ..#.. ..#.. ##### ..#.. ..#.. .....",
    "/": "....# ...#. ...#. ..#.. .#... .#... #....",
    "?": ".###. #...# ....# ...#. ..#.. ..... ..#..",
    "%": "##..# ##..# ...#. ..#.. .#... #..## #..##",
})

# Stem widths (vertical) of the numerals, checked by type_preview.py --check.
STEMS = dict(large=5, medium=3)
# Pixels between the letters of an all-caps label, and between the characters of a value (digits, a version).
TRACKING = 2
VALUE_TRACKING = 1
# Kerning: (left, right) -> pixels added to the advance. Only pairs whose facing sides leave a hole the tracking
# cannot close; type_preview.py --check verifies that no kerned or used pair touches.
KERN = {"LT": -1, "LV": -1, "LY": -1, "TJ": -1, "T.": -1, "P.": -1, "F.": -1}

# ---- Icons (hand-drawn) --------------------------------------------------------------------------------------------

ICONS = {
    # The Bluetooth rune, 5 x 7: the caption's cap height.
    "kBluetooth": ["..##.", "#.#.#", ".###.", "..#..", ".###.", "#.#.#", "..##."],
    # Charging: a small bolt, 4 x 7.
    "kBolt": ["..##", ".##.", "##..", "####", "..##", ".##.", "##.."],
    # The "connected" confirmation: a check mark, 7 x 5.
    "kCheck": ["......#", ".....#.", "#...#..", ".#.#...", "..#...."],
}

# ---- Celebration: two raised hands (FW3.14) --------------------------------------------------------------------------
# Our own drawing: open palms raised high, fingers apart. One hand is drawn (the one on the viewer's left, its thumb
# towards the centre); the renderer mirrors it for the other. Shapes, in pixels on the hand's box: ellipses and
# capsules (a segment with a round end of radius r), filled; a cut is a band cleared again (the sleeve's cuff). Solid
# silhouettes: no counters that could fill in at one bit.

HAND_SIZE = dict(width=34, height=61)
HAND_PARTS = [
    ("ell", 15.5, 31.0, 9.0, 10.5),          # palm
    ("cap", 15.0, 36.0, 14.5, 45.0, 6.5),    # wrist
    ("cap", 10.0, 32.0, 2.5, 14.0, 2.7),     # little finger
    ("cap", 12.0, 25.0, 8.5, 6.0, 2.9),      # ring finger
    ("cap", 16.5, 24.0, 17.0, 3.0, 3.0),     # middle finger
    ("cap", 21.0, 26.0, 25.5, 7.0, 2.9),     # index finger
    ("cap", 21.5, 35.0, 31.0, 23.0, 3.0),    # thumb, towards the centre
    ("rect", 5.0, 47.0, 26.0, 61.0),         # the sleeve
]
HAND_CUTS = [("rect", 0.0, 46.0, 34.0, 47.0)]  # a dark line between the wrist and the cuff of the sleeve


def _inside(px, py, part):
    kind = part[0]
    if kind == "ell":
        _, cx, cy, rx, ry = part
        return ((px - cx) / rx) ** 2 + ((py - cy) / ry) ** 2 <= 1.0
    if kind == "rect":
        _, x0, y0, x1, y1 = part
        return x0 <= px < x1 and y0 <= py < y1
    _, ax, ay, bx, by, r = part
    dx, dy = bx - ax, by - ay
    ll = dx * dx + dy * dy
    t = 0.0 if ll == 0 else max(0.0, min(1.0, ((px - ax) * dx + (py - ay) * dy) / ll))
    qx, qy = ax + t * dx - px, ay + t * dy - py
    return qx * qx + qy * qy <= r * r


def fill_holes(bits):
    """Lights every dark pixel that the dark around the picture cannot reach (4-neighbour): the end of a gap between
    two fingers that the raster closed off, which would read as a speck of noise."""
    h, w = len(bits), len(bits[0])
    outside = set()
    stack = [(x, y) for y in range(h) for x in range(w) if (x in (0, w - 1) or y in (0, h - 1)) and not bits[y][x]]
    outside.update(stack)
    while stack:
        x, y = stack.pop()
        for nx, ny in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
            if 0 <= nx < w and 0 <= ny < h and not bits[ny][nx] and (nx, ny) not in outside:
                outside.add((nx, ny))
                stack.append((nx, ny))
    return [[1 if bits[y][x] or (x, y) not in outside else 0 for x in range(w)] for y in range(h)]


def hand():
    w, h = HAND_SIZE["width"], HAND_SIZE["height"]
    return fill_holes([[1 if any(_inside(i + 0.5, j + 0.5, p) for p in HAND_PARTS)
                        and not any(_inside(i + 0.5, j + 0.5, c) for c in HAND_CUTS) else 0
                        for i in range(w)] for j in range(h)])


# The marks around the hands, hand-drawn. Shake marks are drawn for the left side and mirrored on the right.
CELEBRATE_MARKS = {
    # A twinkle, 7 x 7.
    "kSparkle": ["...#...", "...#...", "..###..", "#######", "..###..", "...#...", "...#..."],
    # A small spark, 5 x 5.
    "kSpark": ["..#..", "..#..", "#####", "..#..", "..#.."],
    # Shake marks beside a hand: two arcs, 6 x 9.
    "kShake": ["..#..#", ".#..#.", "#..#..", "#..#..", "#..#..", "#..#..", "#..#..", ".#..#.", "..#..#"],
}

# The pictures, in the design area (127 x 63, before the burn-in offset). Items: (picture, x, y, mirrored); the
# hand is mirrored on the right; a mark is mirrored on the right side of the screen. Pictures: 0 the hand,
# 1 the twinkle, 2 the small spark, 3 the shake marks.
HAND_L, HAND_R = 25, 127 - 25 - HAND_SIZE["width"]
HAND_UP = 2  # top of the fingers, hands up
HAND_RISE = 18  # lower, rising into place (cut by the panel's bottom edge)
HAND_BOUNCE = 1  # a little higher: the hands shake with joy


def _hands(y):
    return [(0, HAND_L, y, 0), (0, HAND_R, y, 1)]


CELEBRATE_FRAMES = [
    ("rise", _hands(HAND_RISE)),
    ("up", _hands(HAND_UP)),
    ("joy_a", _hands(HAND_UP) + [(3, HAND_L - 9, 12, 0), (3, HAND_R + HAND_SIZE["width"] + 3, 12, 1),
                                 (1, 6, 4, 0), (1, 114, 26, 0), (2, 61, 6, 0), (2, 10, 34, 0), (2, 112, 8, 0)]),
    ("joy_b", _hands(HAND_UP - HAND_BOUNCE) + [(3, HAND_L - 9, 20, 0), (3, HAND_R + HAND_SIZE["width"] + 3, 20, 1),
                                               (1, 114, 2, 0), (1, 6, 26, 0), (2, 61, 2, 0), (2, 112, 36, 0),
                                               (2, 10, 10, 0)]),
]
# The order the frames are shown in, one step each (UiConfig::celebrate_step_ticks apart): rise, up, then joy
# alternating.
CELEBRATE_STEPS = [0, 1, 2, 3, 2, 3, 2, 3]


def celebration():
    """(hand bits, {mark name: bits})."""
    return hand(), {name: parse(rows) for name, rows in CELEBRATE_MARKS.items()}


def compose_frame(frame, width=127, height=63):
    hand_bits, marks = celebration()
    pictures = [hand_bits] + [marks[n] for n in CELEBRATE_MARKS]
    out = [[0] * width for _ in range(height)]
    for pic, x, y, mirrored in CELEBRATE_FRAMES[frame][1]:
        bits = pictures[pic]
        for j, row in enumerate(bits):
            for i, v in enumerate(row[::-1] if mirrored else row):
                if v and 0 <= x + i < width and 0 <= y + j < height:
                    out[y + j][x + i] = 1
    return out


# ---- Sizes ------------------------------------------------------------------------------------------------------------

LARGE = dict(width=22, height=42)
MEDIUM = dict(width=11, height=18)
CAPTION_HEIGHT = 7
WORD = dict(xh=11.0, asc=6.0, pen=3.0, gap=4.6)


def parse(rows):
    return [[1 if c == "#" else 0 for c in r] for r in rows]


def pack(bits):
    width = len(bits[0]) if bits else 0
    stride = (width + 7) // 8
    out = []
    for row in bits:
        for b in range(stride):
            v = 0
            for k in range(8):
                x = b * 8 + k
                if x < width and row[x]:
                    v |= 0x80 >> k
            out.append(v)
    return out


def emit_face(name, glyphs, height, comment):
    chars = "".join(glyphs)
    widths, offsets, data = [], [], []
    for ch in chars:
        bits = glyphs[ch]
        assert len(bits) == height, (name, ch)
        widths.append(len(bits[0]))
        offsets.append(len(data))
        data += pack(bits)
    esc = chars.replace("\\", "\\\\").replace('"', '\\"')
    lines = [f"// {comment}"]
    lines.append(f"inline constexpr std::uint8_t {name}Bits[] = {{")
    for i in range(0, len(data), 16):
        lines.append("    " + ", ".join(f"0x{v:02X}" for v in data[i:i + 16]) + ",")
    lines.append("};")
    lines.append(f"inline constexpr std::uint8_t {name}Widths[] = {{{', '.join(map(str, widths))}}};")
    lines.append(f"inline constexpr std::uint16_t {name}Offsets[] = {{{', '.join(map(str, offsets))}}};")
    lines.append(f'inline constexpr char {name}Chars[] = "{esc}";')
    lines.append(f"inline constexpr std::uint8_t {name}Height = {height};")
    return lines, len(data) + len(widths) + 2 * len(offsets) + len(chars)


def emit_bitmap(name, bits, comment):
    data = pack(bits)
    return [f"// {comment}",
            f"inline constexpr std::uint8_t {name}Bits[] = {{{', '.join(f'0x{v:02X}' for v in data)}}};",
            f"inline constexpr std::uint8_t {name}Width = {len(bits[0])};",
            f"inline constexpr std::uint8_t {name}Height = {len(bits)};"], len(data)


def build():
    large = {ch: parse(rows) for ch, rows in LARGE_ROWS.items()}
    medium = {ch: parse(rows) for ch, rows in MEDIUM_ROWS.items()}
    word = wordmark("xbike", **WORD)
    caption = {ch: parse(rows) for ch, rows in CAPTION.items()}
    return large, medium, word, caption


def emit_spacing():
    """The captions' tracking and kerning table."""
    pairs = "".join(KERN)
    assert all(len(p) == 2 for p in KERN)
    esc = pairs.replace("\\", "\\\\").replace('"', '\\"')
    out = ["// Caption spacing: pixels between the letters of a label and between the characters of a value; the kerning",
           "// pairs (two characters each, upper case) and the pixels each adds to the advance.",
           f"inline constexpr std::uint8_t kCaptionTracking = {TRACKING};",
           f"inline constexpr std::uint8_t kValueTracking = {VALUE_TRACKING};",
           f'inline constexpr char kKernPairs[] = "{esc}";',
           f"inline constexpr std::int8_t kKern[] = {{{', '.join(str(v) for v in KERN.values())}}};"]
    return out, len(pairs) + 1 + len(KERN) + 2


def emit_celebration():
    """The hand, the marks and the frame tables of the celebration."""
    hand_bits, marks = celebration()
    out, total = [], 0
    lines, size = emit_bitmap("kHand", hand_bits, "Celebration: a raised open hand (the left one; mirrored for the right).")
    out += lines + [""]
    total += size
    for name, bits in marks.items():
        lines, size = emit_bitmap(name, bits, f"Celebration mark: {name[1:].lower()}.")
        out += lines + [""]
        total += size
    first, items = [0], []
    for _, frame in CELEBRATE_FRAMES:
        items += frame
        first.append(len(items))
    out += ["// Celebration frames: frame f draws kCelebrateItems[kCelebrateFirst[f] .. kCelebrateFirst[f + 1]), each",
            "// {picture, x, y, mirrored} in design coordinates; pictures: 0 kHand, "
            + ", ".join(f"{i + 1} {n}" for i, n in enumerate(CELEBRATE_MARKS)) + ".",
            "// Frames: " + ", ".join(f"{i} {n}" for i, (n, _) in enumerate(CELEBRATE_FRAMES)) + ".",
            f"inline constexpr std::uint8_t kCelebrateFrameCount = {len(CELEBRATE_FRAMES)};",
            f"inline constexpr std::uint8_t kCelebrateFirst[] = {{{', '.join(map(str, first))}}};",
            "inline constexpr std::uint8_t kCelebrateItems[][4] = {"]
    for i in range(0, len(items), 6):
        out.append("    " + " ".join("{%d, %d, %d, %d}," % it for it in items[i:i + 6]))
    out += ["};",
            "// The frame shown at each step of the celebration.",
            f"inline constexpr std::uint8_t kCelebrateStepFrame[] = {{{', '.join(map(str, CELEBRATE_STEPS))}}};"]
    total += len(first) + 4 * len(items) + len(CELEBRATE_STEPS) + 1
    return out, total


def generate():
    large, medium, word, caption = build()
    out = [
        "// GENERATED by tools/fw/gen_screen_glyphs.py (the project's own drawings: typeface A, \"Geometric\", the",
        "// wordmark, icons and the celebration). DO NOT EDIT. Regenerate with: python3 tools/fw/gen_screen_glyphs.py",
        "// Every bitmap: rows top first, (width + 7) / 8 bytes per row, most significant bit = leftmost pixel.",
        "#pragma once",
        "",
        "#include <cstdint>",
        "",
        "namespace xbike::font::gen {",
        "",
    ]
    total = 0
    for name, glyphs, height, comment in (
        ("kLarge", large, LARGE["height"],
         f"Large numerals: {LARGE['width']} x {LARGE['height']}, stems {STEMS['large']} px."),
        ("kMedium", medium, MEDIUM["height"],
         f"Medium numerals: {MEDIUM['width']} x {MEDIUM['height']}, stems {STEMS['medium']} px."),
        ("kCaption", caption, CAPTION_HEIGHT, f"Captions: {CAPTION_HEIGHT} rows, 1 to 5 columns."),
    ):
        lines, size = emit_face(name, glyphs, height, comment)
        out += lines + [""]
        total += size
    lines, size = emit_spacing()
    out += lines + [""]
    total += size
    lines, size = emit_bitmap("kWordmark", word, "The boot mark: the product name, lower case, in the numerals' pen.")
    out += lines + [""]
    total += size
    for name, rows in ICONS.items():
        lines, size = emit_bitmap(name, parse(rows), name[1:] + " icon.")
        out += lines + [""]
        total += size
    lines, size = emit_celebration()
    out += lines + [""]
    total += size
    out += [f"// Table bytes in all: {total}.", "", "}  // namespace xbike::font::gen", ""]
    return "\n".join(out)


def preview():
    large, medium, word, caption = build()
    for title, face in (("large", large), ("medium", medium)):
        print(title)
        h = len(face["0"])
        for y in range(h):
            print("  ".join("".join("#" if b else "." for b in face[ch][y]) for ch in "0123456789-"))
    print("caption")
    chars = list(caption)
    for i in range(0, len(chars), 16):
        for y in range(CAPTION_HEIGHT):
            print("  ".join("".join("#" if b else "." for b in caption[ch][y]) for ch in chars[i:i + 16]))
        print()
    print("wordmark")
    for row in word:
        print("".join("#" if b else "." for b in row))


def preview_celebration():
    for f, (name, _) in enumerate(CELEBRATE_FRAMES):
        print(f"celebration frame {f} ({name}), shown at steps "
              + ", ".join(str(i) for i, k in enumerate(CELEBRATE_STEPS) if k == f))
        for row in compose_frame(f):
            print("".join("#" if b else "." for b in row))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--preview", action="store_true")
    ap.add_argument("--preview-celebration", action="store_true", help="print the celebration's frames as composed")
    ap.add_argument("--out", default=str(OUT))
    o = ap.parse_args()
    if o.preview or o.preview_celebration:
        if o.preview:
            preview()
        if o.preview_celebration:
            preview_celebration()
        return 0
    text = generate()
    out = Path(o.out)
    if o.check:
        if not out.exists() or out.read_text() != text:
            print(f"out of date: {out}", file=sys.stderr)
            return 1
        return 0
    out.write_text(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
