import subprocess
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import gen_screen_glyphs as g  # noqa: E402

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
        assert len(rows) == 5, ch
        assert len({len(r) for r in rows}) == 1, ch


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


# Digits other than "4" that already carry a solid block (stroke joins and the foot of "1" are thick). Out of scope
# for FW3.18; kept as known failures so a fix shows up as XPASS.
_KNOWN_SOLID = {("medium", "1"), ("medium", "2"), ("medium", "6"), ("medium", "9"),
                ("large", "1"), ("large", "2"), ("large", "5")}


def _numeral_cases():
    large, medium, _, _ = g.build()
    for name, face, n in (("medium", medium, 4), ("large", large, 7)):
        for ch in sorted(face):
            marks = []
            if (name, ch) in _KNOWN_SOLID:
                marks.append(pytest.mark.xfail(reason=f"{name} '{ch}' has a solid block wider than the pen (not FW3.18)"))
            yield pytest.param(face[ch], n, id=f"{name}-{ch}", marks=marks)


@pytest.mark.parametrize("bits,n", list(_numeral_cases()))
def test_numeral_has_no_solid_block_larger_than_its_pen(bits, n):
    assert not _has_solid_block(bits, n)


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
