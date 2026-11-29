#!/usr/bin/env python3
"""Analyse spin-down runs made by spindown_phyphox.py and turn them into watts.

Usage: spindown_analyse.py [--mass-kg 0.281] [--r-mm R] <run-dir> [<run-dir> ...]

Model of the free coast (crank speed w, crank angle th, th = 0 when the phone hangs straight down):
    dw/dt = -(a + b*g(w)) - K*sin(th),      g(w) = w / (1 + (w/wc)^2)
a  = constant friction; b*g(w) = eddy-current brake, linear at low speed and bending over towards
     its critical speed wc (Wouterse 1991); wc depends on disc material and geometry, not on the
     magnet strength, so one wc is fitted for the whole bike (wc = inf means purely linear);
K  = m*g*r/I, the phone's own weight swinging on the crank -> inertia I.
Fitted in INTEGRAL form (no numerical derivative):
    w(t) = w0 - a*(t-t0) - b*Int(g(w)) - K*Int(sin th)         (linear least squares)
Pass 1: wc from all fast coasts (grid search). Pass 2: K from coasts >= 1 revolution -> I.
Pass 3: every trial with wc and K fixed. Power absorbed at the crank: P = I*(a + b*g(w))*w.
Runs without log.csv (run A) were not started from "phone down": there the gravity phase is free.
"flick" trials (levels 12-16: spun at level 1, knob flicked during the coast) are fitted only
after the brake reached its new level (decel reaches 90% of its maximum).
"""
import argparse, csv, math, statistics
from pathlib import Path

RPM = 60 / (2 * math.pi)
G = 9.81
INF = float("inf")


def lstsq(X, y):
    n = len(X[0])
    A = [[sum(r[i] * r[j] for r in X) for j in range(n)] for i in range(n)]
    v = [sum(r[i] * yy for r, yy in zip(X, y)) for i in range(n)]
    for i in range(n):
        p = max(range(i, n), key=lambda k: abs(A[k][i]))
        A[i], A[p], v[i], v[p] = A[p], A[i], v[p], v[i]
        for k in range(n):
            if k != i:
                f = A[k][i] / A[i][i]
                A[k] = [x - f * z for x, z in zip(A[k], A[i])]
                v[k] -= f * v[i]
    beta = [v[i] / A[i][i] for i in range(n)]
    sse = sum((yy - sum(b * x for b, x in zip(beta, r))) ** 2 for r, yy in zip(X, y))
    return beta, sse


def g(w, wc):
    return w if wc == INF else w / (1 + (w / wc) ** 2)


def cumint(t, f):
    out = [0.0]
    for k in range(1, len(t)):
        out.append(out[-1] + 0.5 * (f[k] + f[k - 1]) * (t[k] - t[k - 1]))
    return out


def local_decel(t, w, i, h=5):
    lo, hi = max(0, i - h), min(len(t), i + h + 1)
    ts, ws = t[lo:hi], w[lo:hi]
    mt, mw = statistics.fmean(ts), statistics.fmean(ws)
    sxx = sum((x - mt) ** 2 for x in ts)
    return -sum((x - mt) * (y - mw) for x, y in zip(ts, ws)) / sxx if sxx else 0.0


def load(p, known_phase, mode):
    rows = list(csv.DictReader(open(p)))
    t = [float(r["t"]) for r in rows]
    w = [float(r["wz"]) for r in rows]
    if len(t) < 50:
        return None
    s = 1 if max(w) > -min(w) else -1
    w = [s * x for x in w]
    sm = [statistics.fmean(w[max(0, i - 2):i + 3]) for i in range(len(w))]
    ip = max(range(len(sm)), key=sm.__getitem__)
    if sm[ip] * RPM < 15:
        return None
    i_rest = 0  # last still moment before the spin = phone down = th 0
    for k in range(ip, -1, -1):
        if abs(w[k]) < 0.03:
            i_rest = k
            break
    th = [0.0] * len(t)
    for k in range(i_rest + 1, len(t)):
        th[k] = th[k - 1] + 0.5 * (w[k] + w[k - 1]) * (t[k] - t[k - 1])
    i0 = next((k for k in range(ip, len(t)) if t[k] >= t[ip] + 0.3), None)
    if i0 is None:
        return None
    j = i0
    while j < len(w) and sm[j] > 5 / RPM:
        j += 1
    t_flick = None
    if mode == "flick":
        dec = [local_decel(t, w, k) for k in range(i0, j)]
        if not dec:
            return None
        top = max(dec)
        k = next(n for n, d in enumerate(dec) if d >= 0.9 * top)
        t_flick = t[i0 + k] - t[ip]
        i0 = i0 + k + 3
    if j - i0 < 15:
        return None
    seg = list(range(i0, j))
    tt = [t[k] - t[i0] for k in seg]
    ww = [w[k] for k in seg]
    return dict(tt=tt, ww=ww, Is=cumint(tt, [math.sin(th[k]) for k in seg]),
                Ic=cumint(tt, [math.cos(th[k]) for k in seg]), known_phase=known_phase, mode=mode,
                peak=sm[ip] * RPM, revs=(th[j - 1] - th[i0]) / (2 * math.pi), t_flick=t_flick,
                coast_s=tt[-1], wmax=ww[0], wmin=ww[-1])


def fit(d, wc, K=None, free_phase=False):
    """Return (a, b, K, phase_deg, sse, n)."""
    Ig = cumint(d["tt"], [g(w, wc) for w in d["ww"]])
    base = [[1.0, -t, -ig] for t, ig in zip(d["tt"], Ig)]
    if free_phase or not d["known_phase"]:
        X = [r + [-s, -c] for r, s, c in zip(base, d["Is"], d["Ic"])]
        (w0, a, b, ks, kc), sse = lstsq(X, d["ww"])
        return a, b, math.hypot(ks, kc), math.degrees(math.atan2(kc, ks)), sse, len(X)
    if K is None:
        X = [r + [-s] for r, s in zip(base, d["Is"])]
        (w0, a, b, k), sse = lstsq(X, d["ww"])
        return a, b, k, 0.0, sse, len(X)
    y = [w + K * s for w, s in zip(d["ww"], d["Is"])]
    (w0, a, b), sse = lstsq(base, y)
    return a, b, K, 0.0, sse, len(base)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("runs", nargs="+")
    ap.add_argument("--mass-kg", type=float, default=0.281)   # 249 g phone + ~32 g silicone case
    ap.add_argument("--r-mm", type=float, default=None)       # axle centre -> phone centre
    o = ap.parse_args()

    trials = []
    for rd in map(Path, o.runs):
        modes = {}
        if (rd / "log.csv").exists():
            for r in csv.DictReader(open(rd / "log.csv")):
                modes[int(r["level"])] = r.get("mode") or "hand"
        for p in sorted(rd.glob("level*-try*.csv")):
            lvl = int(p.stem[5:7])
            d = load(p, bool(modes), modes.get(lvl, "hand"))
            if d:
                d.update(run=rd.name.split("-")[1], level=lvl, tr=int(p.stem[-1]))
                trials.append(d)
    print(f"{len(trials)} usable trials")

    # pass 1: critical speed wc of the eddy brake, from coasts that started fast
    fast = [d for d in trials if d["wmax"] * RPM >= 55]
    grid = [INF] + [x / RPM for x in (1000, 600, 400, 300, 250, 200, 170, 150, 130, 110, 90)]
    prof = [(sum(fit(d, wc, free_phase=True)[4] for d in fast), wc) for wc in grid]
    sse_lin = prof[0][0]
    sse_best, wc = min(prof)
    print(f"pass 1: {len(fast)} fast coasts; SSE linear {sse_lin:.3f}, best {sse_best:.3f} at "
          f"wc = {'inf' if wc == INF else f'{wc * RPM:.0f} crank rpm'}")
    for s, w_ in prof:
        print(f"   wc {'inf' if w_ == INF else f'{w_ * RPM:5.0f}'}  SSE {s:.3f}")

    # pass 2: gravity amplitude K from long coasts (>= 3 revolutions). The phase is left free:
    # run B showed a steady ~35 deg offset from "phone down" (hand nudge before the spin), and
    # with many revolutions a free phase costs nothing.
    Ks, phs = [], []
    print("pass 2 (coasts >= 3 rev): run lvl try revs  K(rad/s2)  phase(deg)")
    for d in trials:
        if d["revs"] < 3.0:
            continue
        a, b, Kf, ph, _, _ = fit(d, wc, free_phase=True)
        Ks.append(Kf)
        phs.append(ph)
        print(f"   {d['run']:>3} {d['level']:3d} {d['tr']:3d} {d['revs']:4.1f} {Kf:8.3f} {ph:6.0f}")
    if phs:
        print(f"median phase {statistics.median(phs):.0f} deg")
    K = statistics.median(Ks)
    K_se = statistics.stdev(Ks) / math.sqrt(len(Ks)) if len(Ks) > 1 else float("nan")
    print(f"K = {K:.4f} ± {K_se:.4f} rad/s2 (median of {len(Ks)})")
    I = None
    if o.r_mm:
        I = o.mass_kg * G * o.r_mm / 1000 / K
        rel = math.sqrt((K_se / K) ** 2 + 0.025 ** 2 + (3 / o.r_mm) ** 2)
        print(f"I = m*g*r/K = {I:.3f} kg*m2  (±{rel * 100:.0f}%: K, mass ±2.5%, ruler ±3 mm)")

    # pass 3: every trial with wc and K fixed
    by, rows = {}, []
    for d in trials:
        a, b, *_ = fit(d, wc, K, free_phase=d["revs"] >= 1.0)  # free phase: see pass 2
        by.setdefault(d["level"], []).append((a, b, d))
        rows.append([d["run"], d["level"], d["tr"], d["mode"], round(d["peak"]), round(d["wmax"] * RPM),
                     round(d["revs"], 2), d["t_flick"] and round(d["t_flick"], 2), round(a, 4), round(b, 4)])

    def dec(a, b, rpm):
        return a + b * g(rpm / RPM, wc)

    print("\nlevel  n  fit_rpm  dec@30 rpm/s (±spread)   P@60  P@80  P@90 W   (* = faster than measured)")
    summary = []
    for lvl in sorted(by):
        fs = by[lvl]
        d30 = [dec(a, b, 30) * RPM for a, b, _ in fs]
        wmax = max(d["wmax"] for _, _, d in fs) * RPM
        a = statistics.median(f[0] for f in fs)
        b = statistics.median(f[1] for f in fs)
        sd = statistics.stdev(d30) / statistics.fmean(d30) * 100 if len(d30) > 1 else float("nan")
        P = {c: (I * dec(a, b, c) * c / RPM if I else float("nan")) for c in (60, 80, 90)}
        star = {c: "*" if c > wmax + 5 else " " for c in P}
        print(f"{lvl:5d} {len(fs):2d} {wmax:7.0f} {statistics.fmean(d30):8.1f} (±{sd:3.0f}%)        "
              + "  ".join(f"{P[c]:4.0f}{star[c]}" for c in (60, 80, 90)))
        summary.append([lvl, len(fs), round(wmax), round(a, 4), round(b, 4), round(statistics.fmean(d30), 2),
                        round(sd, 1)] + [round(P[c], 1) for c in (60, 80, 90)])

    out = Path(o.runs[-1])
    with (out / "trials.csv").open("w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["run", "level", "try", "mode", "peak_rpm", "fit_from_rpm", "revs", "t_flick_s", "a", "b"])
        w.writerows(rows)
    with (out / "levels.csv").open("w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["level", "n", "max_rpm", "a_rad_s2", "b_per_s", "dec30_rpm_s", "sd_pct", "P60_W", "P80_W", "P90_W"])
        w.writerows(summary)
    print(f"\nwc = {'inf' if wc == INF else round(wc * RPM)} rpm, K = {K:.4f}; wrote trials.csv, levels.csv in {out}")


if __name__ == "__main__":
    main()
