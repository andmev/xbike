#!/usr/bin/env python3
"""Compose the screens in each typeface proposal (tools/fw/type_options.py) and render them as PNGs that look like the
panel: 4x, each pixel a 3 x 3 dot on a 1-px grey grid. A design aid (docs/typography.md); the firmware is not
touched. Standard library only.

    python3 tools/fw/type_preview.py            # writes docs/typography/*.png
    python3 tools/fw/type_preview.py --check    # the self-review: spurs, stems, counters, kerning; table bytes

Sheets: option_<x>.png (every screen in that option), ride_compare.png (the ride screen: current, A, B, C),
glyphs_<x>.png (every glyph of each face).
"""
import argparse
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))
import gen_screen_glyphs as gen  # noqa: E402
import pbm_to_png as png  # noqa: E402
import type_options as opts  # noqa: E402

W, H = 128, 64  # the panel; the design area is 127 x 63 (one column and row are left for the burn-in offset)
OUT = ROOT / "docs" / "typography"

LIT, LIT_DIM, DARK, GRID = 255, 120, 0, 38  # panel pixel, at dim contrast, off, the gaps between pixels
PAPER, BEZEL = 225, 70


def bits_of(rows):
    return [[1 if c == "#" else 0 for c in r] for r in rows]


class Face:
    def __init__(self, glyphs, tracking=1, kern=None):
        self.g = {ch: bits_of(rows) for ch, rows in glyphs.items()}
        self.height = len(next(iter(self.g.values())))
        self.tracking = tracking
        self.kern = kern or {}

    def width(self, ch):
        return len(self.g[ch][0])

    def advance(self, a, b, tracking):
        return self.width(a) + tracking + self.kern.get(a + b, 0)

    def text_width(self, s, tracking=None):
        t = self.tracking if tracking is None else tracking
        if not s:
            return 0
        return sum(self.advance(a, b, t) for a, b in zip(s, s[1:])) + self.width(s[-1])


class Canvas:
    def __init__(self):
        self.b = [[0] * W for _ in range(H)]

    def fill(self, x, y, w, h, v=1):
        for j in range(max(0, y), min(H, y + h)):
            for i in range(max(0, x), min(W, x + w)):
                self.b[j][i] = v

    def blit(self, x, y, bits, v=1):
        for j, row in enumerate(bits):
            for i, bit in enumerate(row):
                if bit and 0 <= x + i < W and 0 <= y + j < H:
                    self.b[y + j][x + i] = v

    def text(self, face, x, y, s, tracking=None, v=1):
        t = face.tracking if tracking is None else tracking
        for k, ch in enumerate(s):
            self.blit(x, y, face.g[ch], v)
            if k + 1 < len(s):
                x += face.advance(ch, s[k + 1], t)
        return x + (face.width(s[-1]) if s else 0)

    def rounded(self, x, y, w, h, insets=(2, 1), v=1):
        for i, inset in enumerate(insets):
            self.fill(x + inset, y + i, w - 2 * inset, 1, v)
            self.fill(x + inset, y + h - 1 - i, w - 2 * inset, 1, v)
        self.fill(x, y + len(insets), w, h - 2 * len(insets), v)

    def outline(self, x, y, w, h, stroke=1, nub=(1, 3)):
        """A battery: an outline with its corners cut, a terminal nub on the right, centred."""
        self.rounded(x, y, w, h, insets=(1,) * stroke)
        self.rounded(x + stroke, y + stroke, w - 2 * stroke, h - 2 * stroke, insets=(1,) * (stroke - 1) or (0,), v=0)
        self.fill(x + w, y + (h - nub[1]) // 2, nub[0], nub[1])


# ---- Status marks, shared by the options: drawn on the caption's cap height (7 rows) ---------------------------------

RUNE = bits_of(["..##.", "#.#.#", ".###.", "..#..", ".###.", "#.#.#", "..##."])
BOLT = bits_of(["..##", ".##.", "##..", "####", "..##", ".##.", "##.."])
CHECK = bits_of(["......#", ".....#.", "#...#..", ".#.#...", "..#...."])
BATTERY_W = 12  # body; the nub is one more column


# ---- The grid of an option -------------------------------------------------------------------------------------------


class Layout:
    """Margins 2 px (the design area is 127 x 63); the caption band rows 1..7; the body ends on the baseline row 61
    (exclusive), two rows above the design area's edge, so the prompt's box fits under it."""
    LEFT, RIGHT = 2, 125
    CAP_TOP = 1
    BASELINE = 61
    UNIT_GAP = 3  # a number's right edge to its unit

    def __init__(self, o):
        self.o = o
        self.large = Face(o["large"])
        self.medium = Face(o["medium"])
        self.cap = Face(o["caption"], o["tracking"], o["kern"])
        self.lw, self.lh = self.large.width("0"), self.large.height
        self.mw, self.mh = self.medium.width("0"), self.medium.height
        self.large_adv = self.lw + o["large_gap"]
        self.medium_adv = self.mw + o["medium_gap"]
        self.level_top = self.BASELINE - self.lh
        # The unit column: wide enough for the widest unit, ending at the right margin; units start on one column.
        self.unit_x = self.RIGHT - max(self.cap.text_width(u) for u in ("RPM", "W", "SAFE"))
        self.metric_right = self.unit_x - self.UNIT_GAP
        self.metric_x = self.metric_right - (2 * self.medium_adv + self.mw)
        self.cadence_top = self.level_top
        self.power_top = self.BASELINE - self.mh

    def number(self, c, face, adv, x, top, value, cells, left=False, v=1):
        s = "--" if value is None or value >= 10 ** cells else str(value)
        first = 0 if left else cells - len(s)
        for i, ch in enumerate(s):
            c.blit(x + (first + i) * adv, top, face.g[ch], v)
        return x + (first + len(s) - 1) * adv + face.width("0")

    def status(self, c, battery=76, connected=True, charging=False, confirm=None, caption=""):
        bx = self.RIGHT - 1 - BATTERY_W
        if confirm:
            word_x = self.RIGHT - self.cap.text_width("CONNECTED")
            check_x = word_x - 3 - len(CHECK[0])
            # DECISION (proposal): the word only when it clears the caption by a word space; else the check alone.
            fits = self.LEFT + self.cap.text_width(caption) + 6 <= check_x
            if confirm == 2 and fits:
                c.text(self.cap, word_x, self.CAP_TOP, "CONNECTED")
                c.blit(check_x, self.CAP_TOP + 2, CHECK)
            else:
                c.blit(self.RIGHT - len(CHECK[0]), self.CAP_TOP + 2, CHECK)
            return
        c.outline(bx, self.CAP_TOP, BATTERY_W, 7, 1, (1, 3))
        c.fill(bx + 2, self.CAP_TOP + 2, ((BATTERY_W - 4) * battery + 50) // 100, 3)
        x = bx - 3
        if charging:
            x -= len(BOLT[0])
            c.blit(x, self.CAP_TOP, BOLT)
            x -= 2
        x -= len(RUNE[0])
        if connected:
            c.blit(x, self.CAP_TOP, RUNE)
        else:
            for j, row in enumerate(RUNE):
                for i, bit in enumerate(row):
                    if bit and (x + i + self.CAP_TOP + j) % 2 == 0:
                        c.fill(x + i, self.CAP_TOP + j, 1, 1)

    def unit(self, c, top, height, s):
        c.text(self.cap, self.unit_x, top + height - self.cap.height, s)

    # ---- Screens ----

    def ride(self, level, cadence, power, caption="LEVEL", ask=False, confirm=None, safe=False):
        c = Canvas()
        c.text(self.cap, self.LEFT, self.CAP_TOP, caption)
        self.status(c, confirm=confirm, caption=caption)
        if ask:
            digits = 2 if level is None or level >= 10 else 1
            w = (digits - 1) * self.large_adv + self.lw
            c.rounded(self.LEFT - 2, self.level_top - 3, w + 4, self.lh + 5)
        self.number(c, self.large, self.large_adv, self.LEFT, self.level_top, level, 2, left=True, v=0 if ask else 1)
        self.number(c, self.medium, self.medium_adv, self.metric_x, self.cadence_top, cadence, 3)
        self.unit(c, self.cadence_top, self.mh, "RPM")
        self.number(c, self.medium, self.medium_adv, self.metric_x, self.power_top, None if safe else power, 3)
        self.unit(c, self.power_top, self.mh, "SAFE" if safe else "W")
        return c

    def low_battery(self, percent):
        c = Canvas()
        c.text(self.cap, self.LEFT, self.CAP_TOP, "LOW BATTERY")
        end = self.number(c, self.large, self.large_adv, self.LEFT, self.level_top, percent, 3, left=True)
        c.text(self.cap, end + self.UNIT_GAP, self.BASELINE - self.cap.height, "%")
        s = self.o["box_stroke"]
        bw, bh = 28, 14
        c.outline(self.RIGHT - 2 - bw, self.level_top + (self.lh - bh) // 2, bw, bh, s, (2, 6))
        return c

    def info(self):
        c = Canvas()
        c.text(self.cap, self.LEFT, self.CAP_TOP, "INFO")
        lines = [("FW", "0.3.0-DEV"), ("BAT", "3912 MV"), ("RST", "4"), ("ADDR", "3C7A")]
        value_x = self.LEFT + max(self.cap.text_width(k) for k, _ in lines) + 5
        for k, (label, value) in enumerate(lines):
            top = self.BASELINE - self.cap.height - 12 * (len(lines) - 1 - k)
            c.text(self.cap, self.LEFT, top, label)
            c.text(self.cap, value_x, top, value, self.o["value_tracking"])
        return c

    def update_in(self, seconds):
        c = Canvas()
        c.text(self.cap, self.LEFT, self.CAP_TOP, "UPDATE IN")
        self.number(c, self.large, self.large_adv, self.LEFT, self.level_top, seconds, 1, left=True)
        return c


# ---- The current screens (tools/fw/gen_screen_glyphs.py and firmware/core/src/screen_render.cpp), for comparison -----


def current_ride(level, cadence, power):
    large, medium, _, caption = gen.build()
    c = Canvas()
    x = 2
    for ch in "LEVEL":
        c.blit(x, 2, caption[ch])
        x += len(caption[ch][0]) + 1
    c.blit(105, 0, gen.parse(gen.ICONS["kBluetooth"]))
    c.fill(113, 1, 10, 1)
    c.fill(113, 6, 10, 1)
    c.fill(112, 2, 1, 4)
    c.fill(123, 2, 1, 4)
    c.fill(124, 3, 1, 2)
    c.fill(114, 3, (8 * 76 + 50) // 100, 2)

    def num(face, x0, top, value, cells, adv, left):
        s = str(value)
        first = 0 if left else cells - len(s)
        for i, ch in enumerate(s):
            c.blit(x0 + (first + i) * adv, top, face[ch])

    num(large, 2, 16, level, 2, 25, True)
    num(medium, 73, 16, cadence, 3, 12, False)
    num(medium, 73, 40, power, 3, 12, False)
    for top, unit in ((16, "RPM"), (40, "W")):
        x = 110
        for ch in unit:
            c.blit(x, top + 10, caption[ch])
            x += len(caption[ch][0]) + 1
    return c


# ---- Rendering -------------------------------------------------------------------------------------------------------


def panel_pixels(bits, lit=LIT, scale=4):
    """Rows of grey values: each pixel a (scale-1) square dot, the last row and column of its cell the grid."""
    out = []
    for row in bits:
        line = []
        for bit in row:
            line += [lit if bit else DARK] * (scale - 1) + [GRID]
        for _ in range(scale - 1):
            out.append(list(line))
        out.append([GRID] * len(line))
    return out


def sheet(cells, columns, title=None, scale=4, bezel=6, margin=16, label_scale=2):
    """cells: [(label, bits, lit)] laid out in `columns`; labels under each panel."""
    pw = max(len(b[0]) for _, b, _ in cells) * scale
    cell_w = pw + 2 * bezel + margin
    rows = [cells[i:i + columns] for i in range(0, len(cells), columns)]
    row_h = [max(len(b) for _, b, _ in r) * scale + 2 * bezel + 6 * label_scale + margin for r in rows]
    top0 = margin + (8 * label_scale if title else 0)
    img = png.canvas(columns * cell_w + margin, top0 + sum(row_h), PAPER)
    if title:
        png.draw_label(img, margin, margin // 2, title, label_scale)
    for i, (label, bits, lit) in enumerate(cells):
        left, top = margin + (i % columns) * cell_w, top0 + sum(row_h[:i // columns])
        bw, bh = len(bits[0]) * scale + 2 * bezel, len(bits) * scale + 2 * bezel
        for y in range(top, top + bh):
            img[y][left:left + bw] = [BEZEL] * bw
        for j, line in enumerate(panel_pixels(bits, lit, scale)):
            img[top + bezel + j][left + bezel:left + bezel + len(line)] = line
        png.draw_label(img, left, top + bh + 3, label, label_scale)
    return img


def screens(lay):
    return [
        ("ride 8 85 152", lay.ride(8, 85, 152).b, LIT),
        ("ride 16 100 999", lay.ride(16, 100, 999).b, LIT),
        ("ride 4 44 144", lay.ride(4, 44, 144).b, LIT),
        ("ride dim", lay.ride(8, 85, 152).b, LIT_DIM),
        ("prompt 16", lay.ride(16, 85, 152, caption="LEVEL?", ask=True).b, LIT),
        ("check level 8", lay.ride(8, 85, 152, caption="CHECK LEVEL", ask=True).b, LIT),
        ("ride safe mode", lay.ride(8, 85, None, safe=True).b, LIT),
        ("prompt connected", lay.ride(8, 85, 152, caption="LEVEL?", ask=True, confirm=2).b, LIT),
        ("low battery 5", lay.low_battery(5).b, LIT),
        ("low battery 100", lay.low_battery(100).b, LIT),
        ("info", lay.info().b, LIT),
        ("update in 5", lay.update_in(5).b, LIT),
    ]


def glyph_strip(face, chars, gap=2):
    h = face.height
    out = [[] for _ in range(h)]
    for ch in chars:
        for j in range(h):
            out[j] += face.g[ch][j] + [0] * gap
    return [[0] * len(out[0])] + [[0] * gap + r for r in out] + [[0] * len(out[0])]


def render_all(out_dir):
    out_dir.mkdir(parents=True, exist_ok=True)
    written = []
    rides = [(8, 85, 152), (16, 100, 999), (4, 44, 144)]
    compare = []
    for r in rides:
        compare.append((f"current {r[0]} {r[1]} {r[2]}", current_ride(*r).b, LIT))
        for key, o in opts.OPTIONS.items():
            compare.append((f"{key} {o['name']}", Layout(o).ride(*r).b, LIT))
    compare.append(("current dim", current_ride(8, 85, 152).b, LIT_DIM))
    for key, o in opts.OPTIONS.items():
        compare.append((f"{key} dim", Layout(o).ride(8, 85, 152).b, LIT_DIM))
    path = out_dir / "ride_compare.png"
    png.write_png(path, sheet(compare, 4, "ride - current - a - b - c"))
    written.append(path)
    for key, o in opts.OPTIONS.items():
        lay = Layout(o)
        path = out_dir / f"option_{key.lower()}.png"
        png.write_png(path, sheet(screens(lay), 3, f"option {key} - {o['name']}"))
        written.append(path)
        caps = "".join(ch for ch in o["caption"])
        letters = "".join(ch for ch in caps if ch.isalpha())
        others = "".join(ch for ch in caps if not ch.isalpha())
        cells = [("large", glyph_strip(lay.large, "0123456789-"), LIT),
                 ("medium", glyph_strip(lay.medium, "0123456789-"), LIT),
                 ("caption a-m", glyph_strip(lay.cap, letters[:13]), LIT),
                 ("caption n-z", glyph_strip(lay.cap, letters[13:]), LIT),
                 ("caption digits signs", glyph_strip(lay.cap, others), LIT)]
        path = out_dir / f"glyphs_{key.lower()}.png"
        png.write_png(path, sheet(cells, 1, f"glyphs {key} - {o['name']}", scale=6))
        written.append(path)
    return written


# ---- Self-review -----------------------------------------------------------------------------------------------------


def runs(seq):
    """(start, length) of every run of 1s."""
    out, start = [], None
    for i, v in enumerate(list(seq) + [0]):
        if v and start is None:
            start = i
        elif not v and start is not None:
            out.append((start, i - start))
            start = None
    return out


def spurs(bits):
    """Lit pixels with at most one lit 4-neighbour: a stray pixel or a one-pixel spike."""
    h, w = len(bits), len(bits[0])
    out = []
    for y in range(h):
        for x in range(w):
            if bits[y][x]:
                n = sum(1 for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1))
                        if 0 <= x + dx < w and 0 <= y + dy < h and bits[y + dy][x + dx])
                if n <= 1:
                    out.append((x, y))
    return out


def parts(bits):
    """Number of 8-connected lit parts."""
    h, w = len(bits), len(bits[0])
    seen, n = set(), 0
    for y in range(h):
        for x in range(w):
            if bits[y][x] and (x, y) not in seen:
                n += 1
                stack = [(x, y)]
                seen.add((x, y))
                while stack:
                    px, py = stack.pop()
                    for dx in (-1, 0, 1):
                        for dy in (-1, 0, 1):
                            q = (px + dx, py + dy)
                            if 0 <= q[0] < w and 0 <= q[1] < h and bits[q[1]][q[0]] and q not in seen:
                                seen.add(q)
                                stack.append(q)
    return n


def inner_gaps(bits):
    """(length, x, y) of the dark runs with ink on both sides, along the rows and the columns inside the glyph's box
    (counters, apertures, a notch between strokes); (x, y) is the run's first pixel. The outermost rows and columns
    are left out: a nick in the outline (the waist of 8) can fill in at Dim without closing anything."""
    out = []
    h, w = len(bits), len(bits[0])
    for y in range(1, h - 1):
        lit = runs(bits[y])
        out += [(b[0] - (a[0] + a[1]), a[0] + a[1], y) for a, b in zip(lit, lit[1:])]
    for x in range(1, w - 1):
        lit = runs([bits[y][x] for y in range(h)])
        out += [(b[0] - (a[0] + a[1]), x, a[0] + a[1]) for a, b in zip(lit, lit[1:])]
    return out


def edge_stems(bits, wide):
    """Widths of the vertical stems on the glyph's left and right edges, row by row (bars, at least `wide` long, and
    the rows next to them are skipped: there a stem turns into a bar; so are diagonals and curves)."""
    bar_rows = {y for y, row in enumerate(bits) if any(n >= wide for _, n in runs(row))}
    out = []
    for y, row in enumerate(bits):
        if any(abs(y - b) <= 4 for b in bar_rows):
            continue
        above = runs(bits[y - 1]) if y > 0 else []
        below = runs(bits[y + 1]) if y + 1 < len(bits) else []
        for start, n in runs(row):
            # A vertical stem: the same run in the rows above and below (a diagonal shifts, a curve widens).
            if (start == 0 or start + n == len(row)) and (start, n) in above and (start, n) in below:
                out.append(n)
    return out


def review_numerals(face, stem, size):
    problems = []
    widths = {len(b[0]) for b in face.g.values()}
    if len(widths) != 1:
        problems.append(f"not tabular: widths {sorted(widths)}")
    for ch, bits in face.g.items():
        if spurs(bits):
            problems.append(f"{size} {ch}: spurs at {spurs(bits)[:4]}")
        if parts(bits) != 1:
            problems.append(f"{size} {ch}: {parts(bits)} parts")
        small = [(x, y) for n, x, y in inner_gaps(bits) if n < 2]
        if small:
            problems.append(f"{size} {ch}: gaps under 2 px (fill in at Dim) at {small[:4]}")
        if ch not in "17-":
            odd = sorted({n for n in edge_stems(bits, len(bits[0]) // 2) if n != stem})
            if odd:
                problems.append(f"{size} {ch}: edge stems of {odd} px (stem {stem})")
    return problems


def review_caption(face, words):
    problems = []
    digits = {face.width(d) for d in "0123456789"}
    if len(digits) != 1:
        problems.append(f"caption digits not tabular: {sorted(digits)}")
    for ch, bits in face.g.items():
        if len(bits) != face.height or len({len(r) for r in bits}) != 1:
            problems.append(f"{ch!r}: not a {face.height}-row rectangle")
    pairs = set(face.kern) | {a + b for w in words for a, b in zip(w, w[1:])}
    for pair in sorted(pairs):
        a, b = face.g[pair[0]], face.g[pair[1]]
        dx = face.advance(pair[0], pair[1], face.tracking)
        touching = any(a[y][x] and 0 <= x + d - dx < len(b[0]) and b[y + e][x + d - dx]
                       for y in range(face.height) for x in range(len(a[0]))
                       for d in (0, 1) for e in (-1, 0, 1) if 0 <= y + e < face.height)
        if touching:
            problems.append(f"pair {pair!r} touches")
    return problems


def table_bytes(faces):
    """Bytes in flash as gen_screen_glyphs.emit_face lays a face out: packed rows, widths, 16-bit offsets, chars."""
    total = 0
    for glyphs in faces:
        for bits in glyphs.values():
            total += len(gen.pack(bits)) + 1 + 2 + 1
    return total


WORDS = ["LEVEL", "LEVEL?", "CHECK LEVEL", "LOW BATTERY", "INFO", "UPDATE IN", "CONNECTED", "SAFE", "RPM", "FW",
         "BAT", "RST", "ADDR", "0.3.0-DEV", "3912 MV", "3C7A", "100%"]


def review():
    report, ok = [], True
    large, medium, _, caption = gen.build()
    current = table_bytes([large, medium, {k: gen.parse(v) for k, v in gen.CAPTION.items()}])
    def as_face(glyphs):
        return Face({k: ["".join("#" if b else "." for b in r) for r in v] for k, v in glyphs.items()})

    findings = (review_numerals(as_face(large), gen.LARGE["pen"], "large")
                + review_numerals(as_face(medium), gen.MEDIUM["pen"], "medium"))
    report.append(f"current: large {len(large['0'][0])}x{len(large['0'])}, medium {len(medium['0'][0])}x"
                  f"{len(medium['0'])}, caption 3x5: {current} bytes of glyph tables; {len(findings)} findings by the "
                  "same review (for comparison, not a failure)")
    report += [f"  current: {p}" for p in findings]
    for key, o in opts.OPTIONS.items():
        lay = Layout(o)
        stems = o.get("stems", {})
        problems = (review_numerals(lay.large, stems.get("large", 0), "large")
                    + review_numerals(lay.medium, stems.get("medium", 0), "medium")
                    + review_caption(lay.cap, WORDS))
        size = table_bytes([lay.large.g, lay.medium.g, lay.cap.g])
        report.append(f"{key} {o['name']}: large {lay.lw}x{lay.lh}, medium {lay.mw}x{lay.mh}, caption "
                      f"{lay.cap.height} rows: {size} bytes ({size - current:+d})")
        report += [f"  {key}: {p}" for p in problems]
        ok = ok and not problems
    return ok, report


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--check", action="store_true", help="the self-review only; exit 1 on a finding")
    ap.add_argument("--out", type=Path, default=OUT)
    args = ap.parse_args(argv)
    ok, report = review()
    print("\n".join(report))
    if args.check:
        return 0 if ok else 1
    for path in render_all(args.out):
        print(path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
