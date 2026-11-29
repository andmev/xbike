import pathlib
import random

import pytest

import scenario as sc

COAST_DIR = pathlib.Path(__file__).resolve().parents[3] / "firmware" / "core" / "test" / "data" / "coast"


def intervals(ticks):
    return [b - a for a, b in zip(ticks, ticks[1:])]


# ---- file format

def test_format_round_trip(tmp_path):
    ticks = [0, 100, 20000, 4294967295]
    p = tmp_path / "t.csv"
    sc.write_ticks(str(p), ticks, "hello")
    text = p.read_text()
    assert text.startswith("# hello\n")
    assert sc.read_ticks(str(p)) == ticks


def test_parse_ignores_comments_and_blank_lines():
    assert sc.parse_ticks("# a\n\n0\n  5 \n# b\n9\n") == [0, 5, 9]


@pytest.mark.parametrize("text", ["1\n1\n", "5\n3\n", "x\n", "-1\n", "4294967296\n", "1.5\n"])
def test_parse_rejects_bad_files(text):
    with pytest.raises(ValueError):
        sc.parse_ticks(text)


def test_reads_the_coast_files_of_the_core_tests():
    files = sorted(COAST_DIR.glob("coast_*.csv"))
    assert len(files) > 50
    for f in files:
        ticks = sc.read_ticks(str(f))
        assert ticks[0] == 0
    s = sc.from_coast_file(str(files[0]))
    assert s.n_pulses == len(sc.read_ticks(str(files[0])))


# ---- builders

def test_steady_intervals_and_segment():
    s = sc.steady(rpm=60, revs=100)
    assert s.n_pulses == 100
    assert s.ticks[0] == 0
    assert all(i == 32768 for i in intervals(s.ticks))
    assert s.segments == [sc.Segment(0, 99, 60)]
    assert s.duration_s == pytest.approx(99.0)


def test_steady_rounding_does_not_drift():
    s = sc.steady(rpm=77, revs=5000)
    mean = (s.ticks[-1] - s.ticks[0]) / 4999
    assert mean == pytest.approx(60 * 32768 / 77, abs=0.01)
    assert max(intervals(s.ticks)) - min(intervals(s.ticks)) <= 1


def test_pulses_per_rev():
    s = sc.steady(rpm=60, revs=10, pulses_per_rev=2)
    assert all(i == 16384 for i in intervals(s.ticks))


def test_ramp_cadence_rises_and_ends_steady():
    s = sc.ramp(40, 120, revs=100, hold=10)
    assert s.n_pulses == 120
    iv = intervals(s.ticks)
    assert iv[0] == pytest.approx(60 * 32768 / 40, abs=1)
    assert iv[-1] == pytest.approx(60 * 32768 / 120, abs=1)
    ramp_iv = iv[10:110]
    assert all(b <= a + 1 for a, b in zip(ramp_iv, ramp_iv[1:]))  # intervals shrink
    assert [(x.first, x.last, x.rpm) for x in s.segments] == [(0, 9, 40), (110, 119, 120)]


def test_stop_start_has_pauses_and_segments_do_not_span_them():
    s = sc.stop_start(rpm=60, revs_each=20, pauses_s=(10, 30))
    assert s.n_pulses == 20 + 2 * 21
    iv = intervals(s.ticks)
    assert max(iv) == 30 * 32768
    assert sorted(i for i in iv if i > 40000) == [10 * 32768, 30 * 32768]
    for seg in s.segments:
        inside = iv[seg.first:seg.last]
        assert all(i == 32768 for i in inside)
    assert len(s.segments) == 3


def test_jitter_is_bounded_and_deterministic():
    a = sc.jittered(80, 300, 5, seed=3)
    b = sc.jittered(80, 300, 5, seed=3)
    c = sc.jittered(80, 300, 5, seed=4)
    assert a.ticks == b.ticks and a.ticks != c.ticks
    nominal = 60 * 32768 / 80
    iv = intervals(a.ticks)
    assert all(nominal * 0.95 - 1 <= i <= nominal * 1.05 + 1 for i in iv)
    assert len(set(iv)) > 50
    assert a.segments == []


def test_long_scenario_has_10000_pulses_varying_cadence_and_pauses():
    s = sc.long_varying()
    assert s.n_pulses == 10000
    iv = intervals(s.ticks)
    assert min(iv) >= sc.MIN_GAP_TICKS
    rpms = {round(seg.rpm) for seg in s.segments}
    assert len(rpms) >= 8
    assert max(iv) >= 20 * 32768  # at least one 20 s pause
    for seg in s.segments:
        assert seg.last < s.n_pulses
        assert max(iv[seg.first:seg.last]) - min(iv[seg.first:seg.last]) <= 1


def test_long_scenario_short_version():
    s = sc.long_varying(revs=500)
    assert s.n_pulses == 500
    assert s.segments[-1].last <= 499


def test_scenarios_never_violate_the_generator_gap_limit():
    for s in (sc.steady(120, 50), sc.ramp(), sc.stop_start(), sc.jittered(120, 100, 10), sc.long_varying(2000)):
        assert min(intervals(s.ticks)) >= sc.MIN_GAP_TICKS, s.name


def test_scenario_constructor_validates():
    with pytest.raises(ValueError):
        sc.Scenario("bad", [5, 5])


# ---- expectations

def test_expected_revs_and_cadence_over_time():
    s = sc.steady(rpm=60, revs=10)
    t = s.ticks
    assert sc.expected_revs_at(t, -1) == 0
    assert sc.expected_revs_at(t, 0) == 1
    assert sc.expected_revs_at(t, 32767) == 1
    assert sc.expected_revs_at(t, 32768) == 2
    assert sc.expected_revs_at(t, 10**9) == 10
    assert sc.expected_cadence_at(t, 0) == 0.0
    assert sc.expected_cadence_at(t, 32768) == pytest.approx(60.0)
    assert sc.expected_cadence_at(sc.steady(60, 10, pulses_per_rev=2).ticks, 100000, pulses_per_rev=2) == \
        pytest.approx(60.0)
    assert sc.expected_interval_cadence(t, 2, 6) == pytest.approx(60.0)


def test_segment_of():
    segs = [sc.Segment(0, 9, 40), sc.Segment(20, 29, 80)]
    assert sc.segment_of(segs, 2, 5) == segs[0]
    assert sc.segment_of(segs, 8, 12) is None
    assert sc.segment_of(segs, 20, 29) == segs[1]


def test_command_line(tmp_path, capsys):
    out = tmp_path / "x.txt"
    assert sc.main(["steady", "--rpm", "90", "--revs", "12", "--out", str(out)]) == 0
    assert len(sc.read_ticks(str(out))) == 12
    assert "12 pulses" in capsys.readouterr().out
    assert sc.main(["jitter"]) == 0
