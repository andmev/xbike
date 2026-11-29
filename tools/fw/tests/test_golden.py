import csv
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import gen_golden  # noqa: E402
from power_model import REPO, power_w  # noqa: E402

GOLD = REPO / "firmware" / "core" / "test" / "data"
COAST = GOLD / "coast"
SCRIPT = REPO / "tools" / "fw" / "gen_golden.py"
TRIALS = REPO / "tools" / "mac" / "experiments" / "data" / "spindown-C-20261129-102515" / "trials.csv"


def read_index():
    return list(csv.DictReader(open(COAST / "index.csv")))


def read_coast(name):
    lines = (COAST / name).read_text().splitlines()
    assert lines[0].startswith("# level=")
    return lines[0], [int(x) for x in lines[1:]]


def test_check_passes_on_committed_files():
    r = subprocess.run([sys.executable, str(SCRIPT), "--check"], capture_output=True)
    assert r.returncode == 0, r.stderr


def test_check_fails_when_file_altered(tmp_path):
    import shutil
    out = tmp_path / "data"
    shutil.copytree(GOLD, out)
    p = out / "power_vectors.csv"
    p.write_text(p.read_text().replace("1,20,", "1,21,", 1))
    r = subprocess.run([sys.executable, str(SCRIPT), "--check", "--out", str(out)], capture_output=True)
    assert r.returncode != 0


def test_power_vectors():
    rows = list(csv.DictReader(open(GOLD / "power_vectors.csv")))
    assert len(rows) == 16 * 23 >= 300
    for r in rows:
        want = power_w(int(r["level"]), int(r["cadence_rpm"]))
        assert abs(float(r["power_w"]) - want) <= 0.0005 + 1e-9
        assert len(r["power_w"].split(".")[1]) == 3


def test_coast_files_exist_and_index_consistent():
    idx = read_index()
    files = sorted(p.name for p in COAST.glob("coast_*.csv"))
    assert len(files) >= 90
    assert sorted(r["file"] for r in idx) == files
    for r in idx:
        head, ticks = read_coast(r["file"])
        assert f"level={int(r['level'])} run={r['run']} try={r['try']} mode={r['mode']}" in head
        assert "pulses_per_rev=1" in head
        assert len(ticks) == int(r["n_pulses"])


def test_ticks_strictly_increasing_and_start_at_zero():
    for r in read_index():
        _, ticks = read_coast(r["file"])
        assert ticks and ticks[0] == 0
        assert all(b > a for a, b in zip(ticks, ticks[1:])), r["file"]


def test_intervals_nondecreasing_apart_from_noise():
    worst = 0.0
    for r in read_index():
        _, ticks = read_coast(r["file"])
        iv = [b - a for a, b in zip(ticks, ticks[1:])]
        for a, b in zip(iv, iv[1:]):
            # a coast slows down: an interval may shrink only by gyro/interpolation noise
            assert b >= 0.85 * a, (r["file"], a, b)
            worst = max(worst, 1 - b / a)
    print("largest relative shrink of an interval:", worst)


def test_pulse_count_matches_revolutions():
    revs = {}
    for r in csv.DictReader(open(TRIALS)):
        revs[(r["run"], int(r["level"]), int(r["try"]))] = float(r["revs"])
    checked = 0
    for r in read_index():
        key = (r["run"], int(r["level"]), int(r["try"]))
        if key in revs:  # trials.csv covers runs B and C
            assert abs(int(r["n_pulses"]) - revs[key]) <= 1, (key, r["n_pulses"], revs[key])
            checked += 1
    assert checked >= 60


def test_pulses_per_rev_scales_pulse_count():
    d = gen_golden.sa.load(
        next((REPO / "tools/mac/experiments/data").glob("spindown-C-*/level01-try1.csv")), True, "hand")
    n1 = len(gen_golden.pulse_ticks(d["tt"], d["ww"], 1))
    n4 = len(gen_golden.pulse_ticks(d["tt"], d["ww"], 4))
    assert abs(n4 - 4 * d["revs"]) <= 1 and n4 > 3 * n1
