#!/usr/bin/env python3
"""Generate golden test vectors into firmware/core/test/data/.

  power_vectors.csv   level,cadence_rpm,power_w  (16 levels x 20..130 rpm step 5)
  coast/coast_<run>_L<NN>_T<k>.csv + coast/index.csv  recorded coast-downs as reed-switch pulse
                      trains (ticks of 1/32768 s relative to the first pulse)

Usage: gen_golden.py [--check] [--pulses-per-rev N] [--out DIR] [--data-dir DIR]
--check exits 1 if the files on disk differ from what would be generated.
"""
import argparse
import csv
import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from power_model import REPO, load_levels, load_model, power_w  # noqa: E402

sys.path.insert(0, str(REPO / "tools" / "mac" / "experiments"))
import spindown_analyse as sa  # noqa: E402

OUT = REPO / "firmware" / "core" / "test" / "data"
RUNS = REPO / "tools" / "mac" / "experiments" / "data"
TICK_HZ = 32768
RPM = sa.RPM


def power_vectors():
    levels, model = load_levels(), load_model()
    rows = ["level,cadence_rpm,power_w"]
    for lvl in range(1, 17):
        for rpm in range(20, 131, 5):
            rows.append(f"{lvl},{rpm},{power_w(lvl, rpm, levels, model):.3f}")
    return {"power_vectors.csv": "\n".join(rows) + "\n"}


def pulse_ticks(tt, ww, pulses_per_rev):
    """Pulse times (integer ticks, first pulse = 0) of a coast given as samples (tt [s], ww [rad/s])."""
    step = 2 * math.pi / pulses_per_rev
    th = [0.0]
    for k in range(1, len(tt)):
        th.append(th[-1] + 0.5 * (ww[k] + ww[k - 1]) * (tt[k] - tt[k - 1]))
    ticks = []
    k = 1
    n = 0
    while True:
        target = n * step
        if target > th[-1]:
            break
        if n == 0:
            ticks.append(0)
        else:
            while k < len(th) and th[k] < target:
                k += 1
            if k >= len(th):
                break
            t = tt[k - 1] + (target - th[k - 1]) / (th[k] - th[k - 1]) * (tt[k] - tt[k - 1])
            ticks.append(round(t * TICK_HZ))
        n += 1
    return ticks


def coast_files(pulses_per_rev, data_dir):
    out, index = {}, ["file,level,run,try,mode,start_rpm,n_pulses"]
    for rd in sorted(Path(data_dir).glob("spindown-[ABC]-*")):
        run = rd.name.split("-")[1]
        modes = {}
        if (rd / "log.csv").exists():
            for r in csv.DictReader(open(rd / "log.csv")):
                modes[int(r["level"])] = r.get("mode") or "hand"
        for p in sorted(rd.glob("level*-try*.csv")):
            lvl = int(p.stem[5:7])
            tr = int(p.stem[-1])
            mode = modes.get(lvl, "hand")
            d = sa.load(p, bool(modes), mode)
            if d is None:
                continue
            ticks = pulse_ticks(d["tt"], d["ww"], pulses_per_rev)
            if any(b <= a for a, b in zip(ticks, ticks[1:])):
                raise SystemExit(f"{p}: ticks not strictly increasing")
            start = round(d["wmax"] * RPM, 1)
            name = f"coast_{run}_L{lvl:02d}_T{tr}.csv"
            head = (f"# level={lvl} run={run} try={tr} mode={mode} start_rpm={start} "
                    f"pulses_per_rev={pulses_per_rev}")
            out["coast/" + name] = head + "\n" + "".join(f"{t}\n" for t in ticks)
            index.append(f"{name},{lvl},{run},{tr},{mode},{start},{len(ticks)}")
    out["coast/index.csv"] = "\n".join(index) + "\n"
    return out


def generate(pulses_per_rev=1, data_dir=RUNS):
    files = power_vectors()
    files.update(coast_files(pulses_per_rev, data_dir))
    return files


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--pulses-per-rev", type=int, default=1)
    ap.add_argument("--out", default=str(OUT))
    ap.add_argument("--data-dir", default=str(RUNS))
    o = ap.parse_args()
    files = generate(o.pulses_per_rev, o.data_dir)
    out = Path(o.out)
    if o.check:
        bad = [n for n, t in files.items() if not (out / n).exists() or (out / n).read_text() != t]
        existing = {"coast/" + p.name for p in (out / "coast").glob("coast_*.csv")}
        bad += sorted(existing - set(files))
        if bad:
            print("out of date: " + ", ".join(bad[:5]) + (" ..." if len(bad) > 5 else ""), file=sys.stderr)
            return 1
        return 0
    (out / "coast").mkdir(parents=True, exist_ok=True)
    for p in (out / "coast").glob("coast_*.csv"):
        p.unlink()
    for n, t in files.items():
        (out / n).write_text(t)
    return 0


if __name__ == "__main__":
    sys.exit(main())
