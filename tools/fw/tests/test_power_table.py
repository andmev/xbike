import re
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import gen_power_table  # noqa: E402
from power_model import DATA, REPO, load_levels, load_model, power_w  # noqa: E402

HEADER = REPO / "firmware" / "core" / "gen" / "power_table.h"
SCRIPT = REPO / "tools" / "fw" / "gen_power_table.py"
RPMS = range(20, 131, 5)


def f32(x):
    import struct
    return struct.unpack("f", struct.pack("f", float(x)))[0]


def parse_header():
    text = HEADER.read_text()
    pairs = re.findall(r"\{([-0-9.e+]+)f, ([-0-9.e+]+)f\},\s*// level (\d+)", text)
    inertia = float(re.search(r"kInertiaKgM2 = ([-0-9.e+]+)f;", text).group(1))
    wc = float(re.search(r"kWcRadS = ([-0-9.e+]+)f;", text).group(1))
    n = int(re.search(r"kNumLevels = (\d+);", text).group(1))
    return text, n, {int(l): (float(a), float(b)) for a, b, l in pairs}, inertia, wc


def test_header_matches_levels_csv():
    text, n, table, inertia, wc = parse_header()
    levels, model = load_levels(), load_model()
    assert n == 16 and sorted(table) == list(range(1, 17))
    for lvl, (a, b) in table.items():
        assert f32(a) == f32(levels[lvl]["a_rad_s2"])
        assert f32(b) == f32(levels[lvl]["b_per_s"])
    assert f32(inertia) == f32(model["inertia_kg_m2"])
    assert f32(wc) == f32(model["wc_rad_s"])


def test_header_shape():
    text = HEADER.read_text()
    assert "DO NOT EDIT" in text and "#pragma once" in text and "namespace xbike" in text
    assert sorted(re.findall(r"#include <(\w+)>", text)) == ["array", "cstdint"]
    assert generated_twice_equal()


def generated_twice_equal():
    return gen_power_table.generate() == gen_power_table.generate()


def run_check(*args):
    return subprocess.run([sys.executable, str(SCRIPT), "--check", *args], capture_output=True)


def test_check_passes_on_committed_files():
    assert run_check().returncode == 0


def test_check_fails_when_levels_altered(tmp_path):
    levels = tmp_path / "levels.csv"
    shutil.copy(DATA / "levels.csv", levels)
    text = levels.read_text().replace("0.8841", "0.9841", 1)
    assert text != levels.read_text()
    levels.write_text(text)
    assert run_check("--levels", str(levels)).returncode != 0


def test_check_fails_when_header_altered(tmp_path):
    out = tmp_path / "power_table.h"
    out.write_text(HEADER.read_text() + "// tampered\n")
    assert run_check("--out", str(out)).returncode != 0


def test_power_reproduces_levels_csv_columns():
    levels = load_levels()
    for lvl, row in levels.items():
        for rpm in (60, 80, 90):
            want = float(row[f"P{rpm}_W"])
            got = power_w(lvl, rpm)
            # P*_W columns are rounded to 0.1 W; allow 0.5 % plus that rounding
            assert abs(got - want) <= 0.005 * want + 0.05, (lvl, rpm, got, want)


def test_power_monotonic_in_level_at_fixed_cadence():
    for rpm in RPMS:
        p = [power_w(lvl, rpm) for lvl in range(1, 17)]
        assert all(b > a for a, b in zip(p, p[1:])), (rpm, p)


def test_power_monotonic_in_cadence_at_fixed_level():
    for lvl in range(1, 17):
        p = [power_w(lvl, rpm) for rpm in RPMS]
        assert all(b > a for a, b in zip(p, p[1:])), (lvl, p)
