"""tools/fw/type_preview.py: the typeface proposals compose like the firmware does, and pass their own review."""
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import pbm_to_png as png  # noqa: E402
import type_options as opts  # noqa: E402
import type_preview as tp  # noqa: E402

SCREENS = Path(__file__).resolve().parents[3] / "firmware" / "core" / "test" / "data" / "screens"


A = tp.Layout(opts.OPTIONS["A"])

# The firmware draws option A: each golden image (firmware/core/test/data/screens, written by the core test
# test_screen_render.cpp) equals option A's composition in type_preview.py, pixel for pixel.
GOLDEN_AS_COMPOSED = [
    ("ride", lambda: A.ride(8, 85, 152)),
    ("ride_dim", lambda: A.ride(8, 85, 152)),  # Dim changes the panel's contrast, not the pixels
    ("ride_fours", lambda: A.ride(4, 44, 144)),
    ("ride_level_16", lambda: A.ride(16, 85, 152)),
    ("ride_level_0", lambda: A.ride(None, 85, 152)),
    ("ride_power_invalid", lambda: A.ride(8, 85, None)),
    ("ride_safe_mode", lambda: A.ride(8, 85, None, safe=True)),
    ("ride_connected_1", lambda: A.ride(8, 85, 152, confirm=1)),
    ("ride_connected_2", lambda: A.ride(8, 85, 152, confirm=2)),
    ("prompt", lambda: A.ride(8, 85, 152, caption="LEVEL?", ask=True)),
    ("prompt_level_16", lambda: A.ride(16, 85, 152, caption="LEVEL?", ask=True)),
    ("prompt_connected_2", lambda: A.ride(8, 85, 152, caption="LEVEL?", ask=True, confirm=2)),
    ("check_level", lambda: A.ride(8, 85, 152, caption="CHECK LEVEL", ask=True)),
    ("check_level_16", lambda: A.ride(16, 85, 152, caption="CHECK LEVEL", ask=True)),
    ("low_battery", lambda: A.low_battery(5)),
    ("low_battery_100", lambda: A.low_battery(100)),
    ("info", lambda: A.info()),
    ("info_countdown", lambda: A.update_in(5)),
]


@pytest.mark.parametrize("name, compose", GOLDEN_AS_COMPOSED, ids=[n for n, _ in GOLDEN_AS_COMPOSED])
def test_golden_image_is_option_a_as_composed(name, compose):
    _, _, bits = png.read_pbm(SCREENS / f"{name}.pbm")
    want = compose().b
    diff = next((y for y in range(tp.H) if want[y] != bits[y]), None)
    assert diff is None, (f"row {diff}\ncomposed {''.join('#' if b else '.' for b in want[diff])}\n"
                          f"golden   {''.join('#' if b else '.' for b in bits[diff])}")


def test_option_a_is_the_generators_faces():
    o = opts.OPTIONS["A"]
    assert o["large"] is tp.gen.LARGE_ROWS and o["medium"] is tp.gen.MEDIUM_ROWS and o["caption"] is tp.gen.CAPTION
    assert o["kern"] is tp.gen.KERN and o["tracking"] == tp.gen.TRACKING


def test_every_option_passes_its_review():
    ok, report = tp.review()
    assert ok, "\n".join(report)


@pytest.mark.parametrize("key", sorted(opts.OPTIONS))
def test_screens_stay_in_the_design_area(key):
    # Column 127 and row 63 are left free for the burn-in offset.
    for label, bits, _ in tp.screens(tp.Layout(opts.OPTIONS[key])):
        assert not any(bits[63]), label
        assert not any(row[127] for row in bits), label


@pytest.mark.parametrize("key", sorted(opts.OPTIONS))
def test_level_and_metrics_do_not_touch(key):
    lay = tp.Layout(opts.OPTIONS[key])
    level_right = tp.Layout.LEFT + lay.large_adv + lay.lw + 2  # two digits and the prompt box's padding
    assert lay.metric_x - level_right >= 3


def test_numeral_faces_are_tabular_and_rectangular():
    for o in opts.OPTIONS.values():
        for face in (o["large"], o["medium"]):
            heights = {len(rows) for rows in face.values()}
            widths = {len(r) for rows in face.values() for r in rows}
            assert len(heights) == 1 and len(widths) == 1


def test_inner_gaps_and_spurs_find_what_they_should():
    notch = tp.bits_of(["###", "#.#", "###", "#.#", "###"])
    assert (1, 1, 1) in tp.inner_gaps(notch)
    assert tp.spurs(tp.bits_of(["##.", "##.", "..#"])) == [(2, 2)]
