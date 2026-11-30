"""tools/fw/type_preview.py: the typeface proposals compose like the firmware does, and pass their own review."""
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import pbm_to_png as png  # noqa: E402
import type_options as opts  # noqa: E402
import type_preview as tp  # noqa: E402

SCREENS = Path(__file__).resolve().parents[3] / "firmware" / "core" / "test" / "data" / "screens"


@pytest.mark.parametrize("name, values", [("ride", (8, 85, 152)), ("ride_fours", (4, 44, 144)),
                                          ("ride_level_16", (16, 85, 152))])
def test_current_ride_matches_the_golden_image(name, values):
    # The comparison sheet shows today's screen as the firmware draws it, pixel for pixel.
    _, _, bits = png.read_pbm(SCREENS / f"{name}.pbm")
    assert tp.current_ride(*values).b == bits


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
