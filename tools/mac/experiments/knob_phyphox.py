#!/usr/bin/env python3
"""Guided knob test: reads the iPhone magnetometer through phyphox remote access.

Usage: knob_phyphox.py <phyphox-url> <run-name> <levels...>
Example: knob_phyphox.py http://<phone-ip> A 1-16
         knob_phyphox.py http://<phone-ip> B 1-16 15-1
For each level it says (Ukrainian voice) which level to set, waits for the knob
to settle, records ~3 s of samples and writes a CSV plus a per-level summary.
"""
import csv, json, statistics, subprocess, sys, time, urllib.request
from pathlib import Path

SETTLE_S = 3.0
RECORD_S = 3.0


def say(text):
    subprocess.run(["/usr/bin/say", "-v", "Lesya", text])


def api(base, path):
    with urllib.request.urlopen(base + path, timeout=3) as r:
        return json.load(r)


def read(base):
    d = api(base, "/get?magX&magY&magZ")["buffer"]
    return tuple(d[k]["buffer"][0] for k in ("magX", "magY", "magZ"))


def parse_levels(specs):
    out = []
    for s in specs:
        if "-" in s:
            a, b = map(int, s.split("-"))
            step = 1 if b >= a else -1
            out += list(range(a, b + step, step))
        else:
            out.append(int(s))
    return out


def main():
    base, run, levels = sys.argv[1].rstrip("/"), sys.argv[2], parse_levels(sys.argv[3:])
    outdir = Path(__file__).parent / "data"
    outdir.mkdir(exist_ok=True)
    stamp = time.strftime("%Y%m%d-%H%M%S")
    raw_path = outdir / f"knob-{run}-{stamp}.csv"

    api(base, "/control?cmd=clear")
    api(base, "/control?cmd=start")
    say(f"Прохід {run}. Не торкайся телефона.")
    rows, summary = [], []
    try:
        for i, lvl in enumerate(levels):
            say(f"Рівень {lvl}")
            time.sleep(SETTLE_S)
            samples = []
            t_end = time.time() + RECORD_S
            while time.time() < t_end:
                x, y, z = read(base)
                samples.append((x, y, z))
                rows.append((i, lvl, time.time(), x, y, z))
                time.sleep(0.1)
            med = tuple(statistics.median(s[k] for s in samples) for k in range(3))
            sd = tuple(statistics.pstdev(s[k] for s in samples) for k in range(3))
            summary.append((i, lvl, *med, *sd))
            print(f"step {i:2d} level {lvl:2d}  x {med[0]:9.1f} y {med[1]:9.1f} z {med[2]:9.1f} µT"
                  f"  sd {max(sd):5.2f}", flush=True)
        say("Готово, дякую.")
    finally:
        api(base, "/control?cmd=stop")
        with raw_path.open("w", newline="") as f:
            w = csv.writer(f)
            w.writerow(["step", "level", "t", "x_uT", "y_uT", "z_uT"])
            w.writerows(rows)
        with raw_path.with_suffix(".summary.csv").open("w", newline="") as f:
            w = csv.writer(f)
            w.writerow(["step", "level", "x_med", "y_med", "z_med", "x_sd", "y_sd", "z_sd"])
            w.writerows(summary)
        print("saved", raw_path)


if __name__ == "__main__":
    main()
