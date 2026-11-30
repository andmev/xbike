import subprocess
import sys
from pathlib import Path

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
