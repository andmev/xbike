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
