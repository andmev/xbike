#!/usr/bin/env python3
"""Guided spin-down (coast-down) test: iPhone taped to the crank, phyphox Gyroscope + remote access.

Usage: spindown_phyphox.py <phyphox-url> <run-name> <levels...>   e.g.  ... B 16-1
For each level and try (2 per level) a Ukrainian voice asks to put the phone straight DOWN
(known start angle for the gravity term), then to spin the far pedal and let go.
Recording is adaptive: it watches the live crank speed, waits for the spin, then stops after
the crank has been still for 1 s (max 20 s). A weak spin (peak below min_peak) is repeated.
Levels >= FLICK_FROM are too heavy to spin by hand: spin at level 1, let go, flick the knob to the
level; the analysis finds the moment the brake came on and fits only the coast after it.
Saves one CSV per accepted trial (t, wx, wy, wz in rad/s) and a log of rejected tries.
"""
import csv, json, subprocess, sys, time, urllib.request
from pathlib import Path

RPM = 9.549
MAX_S = 20.0
STILL_RPM, STILL_S = 1.0, 1.0
MAX_RETRY = 2


FLICK_FROM = 12   # levels 12-16 are too heavy to spin by hand: spin at level 1, then flick the knob


def min_peak(level):
    return 45 if level >= FLICK_FROM else 30   # rpm


SETUP_S = 6.0   # time to set the knob and turn the phone straight down before the spin


def prompts(lvl, k, att):
    """(setup instruction, go instruction); a pause of SETUP_S sits between them."""
    head = f"Рівень {lvl}. Спроба {k}." if att == 0 else "Ще раз, сильніше."
    if lvl >= FLICK_FROM:
        return f"{head} Ручку на 1. Телефон вниз.", f"Розкрути, відпусти, і швидко поверни ручку на {lvl}."
    return f"{head} Ручку на {lvl}. Телефон вниз.", "Крути."


def say(t, wait=True):
    p = subprocess.Popen(["/usr/bin/say", "-v", "Lesya", t])
    if wait:
        p.wait()


def api(base, path):
    with urllib.request.urlopen(base + path, timeout=5) as r:
        return json.load(r)


def levels(specs):
    out = []
    for s in specs:
        a, _, b = s.partition("-")
        a, b = int(a), int(b or a)
        st = 1 if b >= a else -1
        out += list(range(a, b + st, st))
    return out


def record(base, t_name, axes):
    """Record one trial; return (columns, peak rpm)."""
    api(base, "/control?cmd=clear")
    api(base, "/control?cmd=start")
    t0, peak, still_since = time.time(), 0.0, None
    z = axes[2]
    while time.time() - t0 < MAX_S:
        time.sleep(0.1)
        w = abs(api(base, f"/get?{z}")["buffer"][z]["buffer"][0] or 0) * RPM
        peak = max(peak, w)
        if peak > 10 and w < STILL_RPM:
            still_since = still_since or time.time()
            if time.time() - still_since >= STILL_S:
                break
        else:
            still_since = None
    api(base, "/control?cmd=stop")
    q = "&".join(f"{n}=full" for n in [t_name] + axes)
    d = api(base, "/get?" + q)["buffer"]
    cols = [d[n]["buffer"] for n in [t_name] + axes]
    peak = max((abs(v) for v in cols[3]), default=0) * RPM
    return cols, peak


def main():
    base, run = sys.argv[1].rstrip("/"), sys.argv[2]
    names = [b["name"] for b in api(base, "/config")["buffers"]]
    t_name = next(n for n in names if n.endswith("_time"))
    axes = sorted(n for n in names if n != t_name and n[-1:] in "XYZ")[:3]
    print("buffers:", t_name, axes, flush=True)
    out = Path(__file__).parent / "data" / f"spindown-{run}-{time.strftime('%Y%m%d-%H%M%S')}"
    out.mkdir(parents=True, exist_ok=True)
    log = (out / "log.csv").open("w", newline="")
    lw = csv.writer(log)
    lw.writerow(["level", "try", "attempt", "peak_rpm", "accepted", "samples", "mode"])
    try:
        for lvl in levels(sys.argv[3:]):
            for k in (1, 2):
                for att in range(MAX_RETRY + 1):
                    setup, go = prompts(lvl, k, att)
                    say(setup)
                    time.sleep(SETUP_S)
                    say(go, wait=False)
                    cols, peak = record(base, t_name, axes)
                    ok = peak >= min_peak(lvl)
                    lw.writerow([lvl, k, att, round(peak, 1), ok, len(cols[0]), "flick" if lvl >= FLICK_FROM else "hand"]); log.flush()
                    print(f"level {lvl:2d} try {k} attempt {att}: {len(cols[0])} samples, peak {peak:5.0f} rpm"
                          f"{'' if ok else '  (weak)'}", flush=True)
                    if ok or att == MAX_RETRY:
                        with (out / f"level{lvl:02d}-try{k}.csv").open("w", newline="") as f:
                            w = csv.writer(f)
                            w.writerow(["t", "wx", "wy", "wz"])
                            w.writerows(zip(*cols))
                        break
        say("Готово, дякую.")
    finally:
        log.close()
        try:
            api(base, "/control?cmd=stop")
        except Exception:
            pass
        print("saved", out)


if __name__ == "__main__":
    main()
