#!/usr/bin/env python3
"""Turn the screen golden images (PBM) into PNGs a person can review.
Writes <out>/<name>.png, 4x enlarged, for every firmware/core/test/data/screens/*.pbm, and one labelled contact
sheet of all screens at 4x, docs/screens.png, grouped by family (ride, prompts, messages, motion). A screen whose
name contains "dim" is drawn with dimmer pixels, as the panel shows it at its low contrast (the image itself is
the same). Standard library only (a small zlib PNG encoder). Run in the container:

    firmware/scripts/dev.sh --no-ncs python3 tools/fw/pbm_to_png.py

The celebration's frames alone, for the owner's review (FW3.14):

    python3 tools/fw/pbm_to_png.py --match 'celebrate_*.pbm' --out docs/celebration \
        --sheet docs/celebration/sheet.png
"""
import argparse
import pathlib
import struct
import sys
import zlib

ROOT = pathlib.Path(__file__).resolve().parents[2]

LIT, DARK = 255, 0  # panel pixels: white on black, like the OLED
LIT_DIM = 120  # the same pixels at the panel's dim contrast

# Contact sheet order: families by name prefix, in this order; anything else after them, by name.
FAMILIES = ["ride", "ride_level", "ride_cadence", "ride_power", "ride_safe", "ride_battery", "ride_charging",
            "ride_not_connected", "ride_shift", "ride_dim", "prompt", "check_level", "low_battery", "info",
            "boot", "ride_connected", "prompt_connected", "celebrate", "off"]
BEZEL, PAPER, INK = 70, 225, 0  # contact sheet: frame around each panel, background, label text

# 3 x 5 label font: the characters golden image names use.
FONT = {
    "A": "010101111101101", "B": "110101110101110", "C": "011100100100011", "D": "110101101101110",
    "E": "111100110100111", "F": "111100110100100", "G": "011100101101011", "H": "101101111101101",
    "I": "111010010010111", "J": "001001001101010", "K": "101101110101101", "L": "100100100100111",
    "M": "101111111101101", "N": "110101101101101", "O": "010101101101010", "P": "110101110100100",
    "Q": "010101101110011", "R": "110101110101101", "S": "011100010001110", "T": "111010010010010",
    "U": "101101101101111", "V": "101101101101010", "W": "101101111111101", "X": "101101010101101",
    "Y": "101101010010010", "Z": "111001010100111", "0": "111101101101111", "1": "010110010010111",
    "2": "110001010100111", "3": "110001010001110", "4": "101101111001001", "5": "111100110001110",
    "6": "011100111101111", "7": "111001010010010", "8": "111101111101111", "9": "111101111001110",
    "_": "000000000000111", "-": "000000111000000", " ": "000000000000000",
}


def read_pbm(path):
    """Returns (width, height, rows of 0/1) from a P1 or P4 file."""
    data = path.read_bytes()
    tokens, pos = [], 0
    while len(tokens) < 3:  # magic, width, height; comments start with '#'
        while data[pos:pos + 1].isspace():
            pos += 1
        if data[pos:pos + 1] == b"#":
            pos = data.index(b"\n", pos)
            continue
        end = pos
        while end < len(data) and not data[end:end + 1].isspace():
            end += 1
        tokens.append(data[pos:end].decode("ascii"))
        pos = end
    magic, width, height = tokens[0], int(tokens[1]), int(tokens[2])
    if magic == "P4":
        stride = (width + 7) // 8
        body = data[pos + 1:]
        return width, height, [[(body[y * stride + x // 8] >> (7 - x % 8)) & 1 for x in range(width)]
                               for y in range(height)]
    if magic == "P1":
        bits = [int(c) for c in data[pos:].decode("ascii") if c in "01"]
        return width, height, [bits[y * width:(y + 1) * width] for y in range(height)]
    raise ValueError(f"{path}: not a PBM (magic {magic!r})")


def write_png(path, rows):
    """8-bit grayscale PNG from rows of 0..255 values."""
    height, width = len(rows), len(rows[0])
    raw = b"".join(b"\x00" + bytes(row) for row in rows)

    def chunk(kind, payload):
        return struct.pack(">I", len(payload)) + kind + payload + struct.pack(">I", zlib.crc32(kind + payload))

    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 0, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(png)


def canvas(width, height, value):
    return [[value] * width for _ in range(height)]


def paste_panel(dst, left, top, bits, scale, lit=LIT):
    for y, row in enumerate(bits):
        for x, bit in enumerate(row):
            for dy in range(scale):
                line = dst[top + y * scale + dy]
                line[left + x * scale:left + (x + 1) * scale] = [lit if bit else DARK] * scale


def family_key(name):
    """Sort key: the longest family prefix that matches, in FAMILIES order; then the name."""
    best = len(FAMILIES)
    best_len = -1
    for i, fam in enumerate(FAMILIES):
        if (name == fam or name.startswith(fam + "_")) and len(fam) > best_len:
            best, best_len = i, len(fam)
    return (best, name)


def lit_value(name):
    return LIT_DIM if "dim" in name.split("_") else LIT


def draw_label(dst, left, top, text, scale):
    for i, ch in enumerate(text.upper()):
        pattern = FONT.get(ch, FONT["-"])
        for k, bit in enumerate(pattern):
            if bit == "1":
                x, y = left + (i * 4 + k % 3) * scale, top + (k // 3) * scale
                for dy in range(scale):
                    dst[y + dy][x:x + scale] = [INK] * scale


def contact_sheet(images, columns=4, scale=4, bezel=6, margin=20, label_scale=3):
    width, height = len(images[0][1][0]), len(images[0][1])
    cell_w = width * scale + 2 * bezel + margin
    cell_h = height * scale + 2 * bezel + 6 * label_scale + margin
    rows = (len(images) + columns - 1) // columns
    sheet = canvas(columns * cell_w + margin, rows * cell_h + margin, PAPER)
    for i, (name, bits) in enumerate(images):
        left = margin + (i % columns) * cell_w
        top = margin + (i // columns) * cell_h
        for y in range(top, top + height * scale + 2 * bezel):
            sheet[y][left:left + width * scale + 2 * bezel] = [BEZEL] * (width * scale + 2 * bezel)
        paste_panel(sheet, left + bezel, top + bezel, bits, scale, lit_value(name))
        draw_label(sheet, left, top + height * scale + 2 * bezel + 3, name, label_scale)
    return sheet


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--screens", type=pathlib.Path, default=ROOT / "firmware/core/test/data/screens")
    ap.add_argument("--out", type=pathlib.Path, default=ROOT / "build/screens", help="per-screen PNGs")
    ap.add_argument("--sheet", type=pathlib.Path, default=ROOT / "docs/screens.png")
    ap.add_argument("--match", default="*.pbm", help="only these images, e.g. 'celebrate_*.pbm'")
    args = ap.parse_args(argv)

    paths = sorted(args.screens.glob(args.match), key=lambda p: family_key(p.stem))
    if not paths:
        print(f"no .pbm files in {args.screens}", file=sys.stderr)
        return 1
    images = []
    for path in paths:
        width, height, bits = read_pbm(path)
        big = canvas(width * 4, height * 4, DARK)
        paste_panel(big, 0, 0, bits, 4, lit_value(path.stem))
        write_png(args.out / f"{path.stem}.png", big)
        images.append((path.stem, bits))
    write_png(args.sheet, contact_sheet(images))
    print(f"{len(images)} screens -> {args.out}/, contact sheet {args.sheet}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
