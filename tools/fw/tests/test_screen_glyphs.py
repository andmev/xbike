import subprocess
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import gen_screen_glyphs as g  # noqa: E402
import type_preview as tp  # noqa: E402

SCRIPT = Path(__file__).resolve().parents[1] / "gen_screen_glyphs.py"


def test_committed_header_is_up_to_date():
    r = subprocess.run([sys.executable, str(SCRIPT), "--check"], capture_output=True)
    assert r.returncode == 0, r.stderr


def test_numerals_are_tabular_and_sized():
    large, medium, _, _ = g.build()
    for face, size in ((large, g.LARGE), (medium, g.MEDIUM)):
        for ch, bits in face.items():
            assert len(bits) == size["height"], ch
            assert all(len(row) == size["width"] for row in bits), ch
            assert any(any(row) for row in bits), ch  # nothing drawn empty


def test_caption_face_rows_are_rectangular():
    for ch, rows in g.CAPTION.items():
        assert len(rows) == g.CAPTION_HEIGHT, ch
        assert len({len(r) for r in rows}) == 1, ch
        assert 1 <= len(rows[0]) <= 5, ch  # proportional, at most 5 columns (screen_font.cpp checks it too)


def test_header_carries_the_caption_spacing():
    text = g.generate()
    assert f"kCaptionTracking = {g.TRACKING};" in text
    assert f"kValueTracking = {g.VALUE_TRACKING};" in text
    assert 'kKernPairs[] = "' + "".join(g.KERN) + '";' in text
    assert all(len(pair) == 2 and all(ch in g.CAPTION for ch in pair) for pair in g.KERN)


def test_check_fails_on_a_stale_header(tmp_path):
    out = tmp_path / "screen_glyphs.h"
    out.write_text("stale")
    r = subprocess.run([sys.executable, str(SCRIPT), "--check", "--out", str(out)], capture_output=True)
    assert r.returncode == 1
    subprocess.run([sys.executable, str(SCRIPT), "--out", str(out)], check=True)
    r = subprocess.run([sys.executable, str(SCRIPT), "--check", "--out", str(out)], capture_output=True)
    assert r.returncode == 0


def _has_solid_block(bits, n):
    h, w = len(bits), len(bits[0])
    return any(all(bits[y + j][x + i] for j in range(n) for i in range(n))
               for y in range(h - n + 1) for x in range(w - n + 1))


# The widest stroke of each size: the diagonals of 2 and 7, about 1.4 times the stem so that measured across they are
# as heavy as a stem (docs/typography.md, rule 5). A solid block one pixel wider than that is a blob at a joint.
_WIDEST_STROKE = {"large": 7, "medium": 4}


def _numeral_cases():
    large, medium, _, _ = g.build()
    for name, face in (("medium", medium), ("large", large)):
        for ch in sorted(face):
            yield pytest.param(face[ch], _WIDEST_STROKE[name] + 1, id=f"{name}-{ch}")


@pytest.mark.parametrize("bits,n", list(_numeral_cases()))
def test_numeral_has_no_solid_block_wider_than_its_widest_stroke(bits, n):
    assert not _has_solid_block(bits, n)


# ---- The self-review of tools/fw/type_preview.py --check, on the firmware's faces ------------------------------------


def _rows(bits):
    return ["".join("#" if b else "." for b in row) for row in bits]


@pytest.mark.parametrize("size", ["large", "medium"])
def test_numerals_pass_the_review(size):
    # No spurs, one connected part per digit, no dark gap under 2 px inside a digit (it fills in at Dim), every
    # vertical edge stem of the face's stem width, one width for every digit.
    large, medium, _, _ = g.build()
    face = tp.Face({ch: _rows(bits) for ch, bits in {"large": large, "medium": medium}[size].items()})
    assert tp.review_numerals(face, g.STEMS[size], size) == []


def test_caption_passes_the_review():
    # Digits tabular, every glyph a rectangle of the cap height, and no kerned or used pair touching (diagonals too).
    face = tp.Face(g.CAPTION, g.TRACKING, g.KERN)
    assert tp.review_caption(face, tp.WORDS) == []


def test_review_finds_a_spur_two_parts_and_a_narrow_gap():
    # The review itself: a stray pixel, a second part and a 1-px notch in a made-up digit are found.
    bad = {ch: list(rows) for ch, rows in g.MEDIUM_ROWS.items()}
    bad["0"] = ["#" * 11] * 3 + ["#.#" + "#" * 8] + ["#" * 11] + ["." * 11] * 12 + ["..........#"]
    problems = tp.review_numerals(tp.Face(bad), g.STEMS["medium"], "medium")
    assert any("spurs" in p for p in problems), problems
    assert any("parts" in p for p in problems), problems
    assert any("gaps under 2 px" in p for p in problems), problems


def test_medium_four_is_open_between_its_stems_above_the_crossbar():
    _, medium, _, _ = g.build()
    bits = medium["4"]
    w = g.MEDIUM["width"]
    # The crossbar is the first row that is lit from the left edge to the right stem.
    bar = next(y for y, row in enumerate(bits) if all(row[: w - 1]))
    assert bar > 0
    two_stem_rows = 0
    for y in range(bar):
        row = bits[y]
        assert row[0], f"row {y}: no left stem"
        if row[w - 2]:  # the right stem has started
            two_stem_rows += 1
            first_gap = next((x for x in range(w) if not row[x]), None)
            assert first_gap is not None and any(row[first_gap:]), y
    assert two_stem_rows > 0


# ---- The celebration (FW3.14) ----------------------------------------------------------------------------------------


def _components(bits, value):
    """Connected regions (4-neighbour) of pixels equal to `value`: lists of (x, y)."""
    h, w = len(bits), len(bits[0])
    seen, out = set(), []
    for y in range(h):
        for x in range(w):
            if bits[y][x] != value or (x, y) in seen:
                continue
            stack, comp = [(x, y)], []
            seen.add((x, y))
            while stack:
                cx, cy = stack.pop()
                comp.append((cx, cy))
                for nx, ny in ((cx + 1, cy), (cx - 1, cy), (cx, cy + 1), (cx, cy - 1)):
                    if 0 <= nx < w and 0 <= ny < h and (nx, ny) not in seen and bits[ny][nx] == value:
                        seen.add((nx, ny))
                        stack.append((nx, ny))
            out.append(comp)
    return out


def test_hand_is_a_clean_silhouette_without_counters_or_specks():
    hand, _ = g.celebration()
    h, w = len(hand), len(hand[0])
    assert (w, h) == (g.HAND_SIZE["width"], g.HAND_SIZE["height"])
    # No dark hole inside the hand (it would fill in at one bit), and no lit speck apart from it.
    for comp in _components(hand, 0):
        assert any(x in (0, w - 1) or y in (0, h - 1) for x, y in comp), "a closed counter"
    assert all(len(c) > 20 for c in _components(hand, 1)), "a lit speck"
    # No lone pixel: every lit pixel has a lit neighbour across and a lit neighbour up or down.
    for y in range(h):
        for x in range(w):
            if hand[y][x]:
                across = (x > 0 and hand[y][x - 1]) or (x < w - 1 and hand[y][x + 1])
                along = (y > 0 and hand[y - 1][x]) or (y < h - 1 and hand[y + 1][x])
                assert across and along, (x, y)


def test_hand_fingers_are_apart():
    hand, _ = g.celebration()
    # Five runs of lit pixels across a row near the fingertips: four fingers and a gap between each (the thumb is
    # lower).
    runs = lambda row: sum(1 for i, v in enumerate(row) if v and (i == 0 or not row[i - 1]))  # noqa: E731
    assert max(runs(hand[y]) for y in range(0, 20)) == 4
    assert max(runs(hand[y]) for y in range(18, 30)) == 2  # the thumb apart from the hand


def test_celebration_frames_fit_and_alternate():
    assert g.CELEBRATE_STEPS[:2] == [0, 1]
    assert all(0 <= f < len(g.CELEBRATE_FRAMES) for f in g.CELEBRATE_STEPS)
    assert all(a != b for a, b in zip(g.CELEBRATE_STEPS, g.CELEBRATE_STEPS[1:]))  # every step a new picture
    hand, marks = g.celebration()
    widths = [len(hand[0])] + [len(m[0]) for m in marks.values()]
    for _, items in g.CELEBRATE_FRAMES:
        for pic, x, y, mirrored in items:
            assert 0 <= x and x + widths[pic] <= 127 and 0 <= y < 63 and mirrored in (0, 1)
    frames = [g.compose_frame(f) for f in range(len(g.CELEBRATE_FRAMES))]
    assert len({str(f) for f in frames}) == len(frames)  # four different pictures
    # Up without marks is symmetric: the right hand is the left one mirrored.
    up = frames[1]
    assert all(row == row[::-1] for row in up)


def test_preview_celebration_prints_every_frame():
    r = subprocess.run([sys.executable, str(SCRIPT), "--preview-celebration"], capture_output=True, text=True,
                       check=True)
    assert r.stdout.count("celebration frame") == len(g.CELEBRATE_FRAMES)
    assert r.stdout.count("\n") == len(g.CELEBRATE_FRAMES) * 64
