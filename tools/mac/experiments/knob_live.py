#!/usr/bin/env python3
"""Live knob level recognition, the way the bridge firmware will do it.

Usage: knob_live.py <phyphox-url> <calibration.summary.csv> [seconds]
Uses every row of a guided run (both directions) as fingerprints. Reads the field
10x per second; when it has been stable for 0.3 s, picks the nearest fingerprint and
says the level aloud if it changed. Prints every decision with its margin.
"""
import csv, json, math, subprocess, sys, time, urllib.request

STABLE_UT = 3.0     # max spread over the window to call the knob "stopped"
WINDOW = 3          # samples (0.3 s)


def api(base, path):
    with urllib.request.urlopen(base + path, timeout=3) as r:
        return json.load(r)


def read(base):
    d = api(base, "/get?magX&magY&magZ")["buffer"]
    return tuple(d[k]["buffer"][0] for k in ("magX", "magY", "magZ"))


def main():
    base, cal = sys.argv[1].rstrip("/"), sys.argv[2]
    secs = float(sys.argv[3]) if len(sys.argv) > 3 else 180
    fps = [(int(r["level"]), (float(r["x_med"]), float(r["y_med"]), float(r["z_med"])))
           for r in csv.DictReader(open(cal))]
    api(base, "/control?cmd=start")
    subprocess.run(["/usr/bin/say", "-v", "Lesya", "Крути як хочеш"])
    win, current, end = [], None, time.time() + secs
    try:
        while time.time() < end:
            win = (win + [read(base)])[-WINDOW:]
            time.sleep(0.1)
            if len(win) < WINDOW:
                continue
            spread = max(math.dist(a, b) for a in win for b in win)
            if spread > STABLE_UT:
                continue
            v = tuple(sum(s[i] for s in win) / WINDOW for i in range(3))
            ranked = sorted((math.dist(v, f), l) for l, f in fps)
            best_d, level = ranked[0]
            wrong_d = next(d for d, l in ranked if l != level)
            if level != current:
                current = level
                print(f"{time.strftime('%H:%M:%S')} level {level:2d}  dist {best_d:6.1f}  next-wrong {wrong_d:6.1f}"
                      f"  ratio {wrong_d / max(best_d, 0.1):5.1f}", flush=True)
                subprocess.Popen(["/usr/bin/say", "-v", "Lesya", str(level)])
    finally:
        api(base, "/control?cmd=stop")


if __name__ == "__main__":
    main()
