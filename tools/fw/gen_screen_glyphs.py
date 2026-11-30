#!/usr/bin/env python3
"""Generate firmware/core/gen/screen_glyphs.h: the display's typefaces as one-bit bitmaps.

The numerals and the wordmark are one rounded face, drawn here as pen strokes (lines and elliptic arcs, a round
pen) and rasterised at each size, so the large and the medium numerals share their shapes. The captions are a
small hand-drawn bitmap face. Everything is this project's own drawing: no font file is read or embedded.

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

# ---- Stroke geometry ----------------------------------------------------------------------------------------------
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


def numeral(ch, a):
    """Strokes of a numeral on a pen-centre box 1 wide and `a` high."""
    mid = a * 0.47  # where the two bowls of 3 and 8 meet
    if ch == "0":
        r = 0.5
        return [arc(0.5, r, 0.5, r, 180, 360), line(1, r, 1, a - r), arc(0.5, a - r, 0.5, r, 0, 180),
                line(0, a - r, 0, r)]
    if ch == "1":
        return [line(0.58, 0, 0.58, a), line(0.58, 0, 0.12, a * 0.2)]
    if ch == "2":
        r = 0.5
        top = arc(0.5, r, 0.5, r, 195, 375)  # from the left, over the top, down the right
        ex, ey = top[-1]
        return [top, line(ex, ey, 0, a), line(0, a, 1, a)]
    if ch == "3":
        rt = mid / 2
        rb = (a - mid) / 2
        return [arc(0.48, rt, 0.46, rt, 205, 450), arc(0.5, mid + rb, 0.5, rb, 270, 515)]
    if ch == "4":
        # Open form: a left stem down to the crossbar, a right stem through it, and a gap between the stems.
        # (A diagonal made the medium size a solid triangle: its counter was narrower than the pen.)
        y = a * 0.6
        return [line(0, 0, 0, y), line(0, y, 1, y), line(0.85, a * 0.25, 0.85, a)]
    if ch == "5":
        rb = a * 0.35
        cy = a - rb
        bowl = arc(0.5, cy, 0.5, rb, 215, 510)
        sx, sy = bowl[0]
        return [line(0.95, 0, sx, 0), line(sx, 0, sx, sy), bowl]
    if ch == "6":
        r = 0.5
        cy = a - r
        return [arc(0.5, cy, 0.5, r, 0, 360), arc(1.05, cy, 1.05, cy, 180, 252)]
    if ch == "9":
        return [[(1 - x, a - y) for (x, y) in s] for s in numeral("6", a)]
    if ch == "7":
        return [line(0, 0, 1, 0), line(1, 0, 0.32, a)]
    if ch == "8":
        rt = mid / 2
        rb = (a - mid) / 2
        return [arc(0.5, rt, 0.43, rt, 0, 360), arc(0.5, mid + rb, 0.5, rb, 0, 360)]
    if ch == "-":
        return [line(0.12, a / 2, 0.88, a / 2)]
    raise KeyError(ch)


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


def numerals(width, height, pen):
    a = (height - pen) / (width - pen)
    return {ch: rasterise(numeral(ch, a), width, height, pen) for ch in "0123456789-"}


# ---- Wordmark: "xbike" in the same rounded pen -----------------------------------------------------------------------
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


# ---- Captions: a small hand-drawn face, 5 rows ---------------------------------------------------------------------

CAPTION = {
    "A": [".#.", "#.#", "###", "#.#", "#.#"],
    "B": ["##.", "#.#", "##.", "#.#", "##."],
    "C": [".##", "#..", "#..", "#..", ".##"],
    "D": ["##.", "#.#", "#.#", "#.#", "##."],
    "E": ["###", "#..", "##.", "#..", "###"],
    "F": ["###", "#..", "##.", "#..", "#.."],
    "G": [".##", "#..", "#.#", "#.#", ".##"],
    "H": ["#.#", "#.#", "###", "#.#", "#.#"],
    "I": ["#", "#", "#", "#", "#"],
    "J": ["..#", "..#", "..#", "#.#", ".#."],
    "K": ["#.#", "#.#", "##.", "#.#", "#.#"],
    "L": ["#..", "#..", "#..", "#..", "###"],
    "M": ["#...#", "##.##", "#.#.#", "#...#", "#...#"],
    "N": ["#..#", "##.#", "#.##", "#..#", "#..#"],
    "O": [".##.", "#..#", "#..#", "#..#", ".##."],
    "P": ["##.", "#.#", "##.", "#..", "#.."],
    "Q": [".##.", "#..#", "#..#", "#.##", ".###"],
    "R": ["##.", "#.#", "##.", "#.#", "#.#"],
    "S": [".##", "#..", ".#.", "..#", "##."],
    "T": ["###", ".#.", ".#.", ".#.", ".#."],
    "U": ["#..#", "#..#", "#..#", "#..#", ".##."],
    "V": ["#.#", "#.#", "#.#", "#.#", ".#."],
    "W": ["#...#", "#...#", "#.#.#", "##.##", "#...#"],
    "X": ["#.#", "#.#", ".#.", "#.#", "#.#"],
    "Y": ["#.#", "#.#", ".#.", ".#.", ".#."],
    "Z": ["###", "..#", ".#.", "#..", "###"],
    "0": [".#.", "#.#", "#.#", "#.#", ".#."],
    "1": [".#", "##", ".#", ".#", ".#"],
    "2": ["##.", "..#", ".#.", "#..", "###"],
    "3": ["##.", "..#", ".#.", "..#", "##."],
    "4": ["#.#", "#.#", "###", "..#", "..#"],
    "5": ["###", "#..", "##.", "..#", "##."],
    "6": [".##", "#..", "##.", "#.#", ".#."],
    "7": ["###", "..#", ".#.", ".#.", ".#."],
    "8": [".#.", "#.#", ".#.", "#.#", ".#."],
    "9": [".#.", "#.#", ".##", "..#", "##."],
    " ": ["..", "..", "..", "..", ".."],
    "-": ["...", "...", "###", "...", "..."],
    ".": [".", ".", ".", ".", "#"],
    ":": [".", "#", ".", "#", "."],
    "+": ["...", ".#.", "###", ".#.", "..."],
    "/": ["..#", "..#", ".#.", "#..", "#.."],
    "%": ["##..#", "##.#.", "..#..", ".#.##", "#..##"],
    "?": ["##.", "..#", ".#.", "...", ".#."],
    "_": ["...", "...", "...", "...", "###"],
}

# ---- Icons (hand-drawn) --------------------------------------------------------------------------------------------

ICONS = {
    # The Bluetooth rune, 5 x 8.
    "kBluetooth": ["..#..", "..##.", "#.#.#", ".###.", ".###.", "#.#.#", "..##.", "..#.."],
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

LARGE = dict(width=22, height=39, pen=5.6)
MEDIUM = dict(width=10, height=15, pen=3.0)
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
    large = numerals(**LARGE)
    medium = numerals(**MEDIUM)
    word = wordmark("xbike", **WORD)
    caption = {ch: parse(rows) for ch, rows in CAPTION.items()}
    return large, medium, word, caption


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
        "// GENERATED by tools/fw/gen_screen_glyphs.py (the project's own drawings: stroked numerals, a hand-drawn",
        "// caption face and icons). DO NOT EDIT. Regenerate with: python3 tools/fw/gen_screen_glyphs.py",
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
        ("kLarge", large, LARGE["height"], f"Large numerals: {LARGE['width']} x {LARGE['height']}, pen {LARGE['pen']}."),
        ("kMedium", medium, MEDIUM["height"],
         f"Medium numerals: {MEDIUM['width']} x {MEDIUM['height']}, pen {MEDIUM['pen']}."),
        ("kCaption", caption, 5, "Captions: 5 rows, 1 to 5 columns."),
    ):
        lines, size = emit_face(name, glyphs, height, comment)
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
