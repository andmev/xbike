#!/usr/bin/env python3
"""Analyse a pulse-board console log (Python 3.9, stdlib only).

Input: a console log from the bench probe (firmware/app/src/adapters/pulse_probe.cpp) with lines
  pulse: t=<ms> level=<0|1> dt_prev_same_edge=<ms|na> ticks=<raw 32768 Hz ticks, uint32>   (edge of O)
  epin: t=<ms> level=<0|1> ticks=<...>                                                   (edge of E)
All timing uses the ticks (30.5 us), unwrapped over the uint32 wrap. Optional reference: --ref FILE
(CSV "t_ms,bpm", same clock as t=) or --bpm N.

What it prints (or --json): the holds (the 100 ms train present, a gap > 1 s ends a hold), per hold and per
10 s window the spacing and width statistics, missing pulses and long lows, the H4 serial check, the H1/H2/H3
rhythm (spacing, width, gaps) as a bpm per window, E activity and a radio-interference flag.
"""
import argparse
import cmath
import json
import math
import re
import statistics
import sys
from collections import Counter

TICK_HZ = 32768.0
TICK_US = 1e6 / TICK_HZ
WRAP = 1 << 32
HOLD_GAP_TICKS = TICK_HZ  # a gap > 1 s ends a hold
MIN_HOLD_PULSES = 5
WINDOW_S = 10.0
BAND_BPM = (40.0, 200.0)
HOLD_CLAIM_RATIO = 12.0   # peak power / mean power over the band
WINDOW_CLAIM_RATIO = 8.0
MIN_WINDOW_SAMPLES = 30
DEADBAND_TICKS = 1.5      # quantisation of the 30.5 us tick is not a deviation
MISSING_FACTOR = 1.7
LONG_LOW_FACTOR = 3.0
INTERFERENCE_MS = 1022.5
INTERFERENCE_TOL_MS = 60.0
BAUDS = (9600, 4800, 2400, 1200)
SERIAL_CLAIM_RESIDUAL = 0.15
MAX_BITS = 20

O_RE = re.compile(r"pulse: t=(\d+) level=([01]) .*?ticks=(\d+)")
E_RE = re.compile(r"epin: t=(\d+) level=([01])(?: ticks=(\d+))?")


def ms(ticks):
    return ticks * 1000.0 / TICK_HZ


# ---------- parsing ----------

def parse_log(text):
    """-> (o_edges, e_edges, t0_ms); edges are (unwrapped_ticks, level), in log order."""
    o_edges, e_edges = [], []
    t0 = uw = prev = None
    for line in text.splitlines():
        m, which = O_RE.search(line), o_edges
        if not m:
            m, which = E_RE.search(line), e_edges
        if not m:
            continue
        t = int(m.group(1))
        raw = int(m.group(3)) if m.group(3) else int(round(t * TICK_HZ / 1000.0)) % WRAP
        if uw is None:
            t0, uw = t, raw
        else:
            d = (raw - prev) % WRAP
            uw += d - WRAP if d >= WRAP // 2 else d
        prev = raw
        which.append((uw, int(m.group(2))))
    return o_edges, e_edges, t0


def parse_ref(text):
    rows = []
    for line in text.splitlines():
        parts = line.replace(";", ",").split(",")
        try:
            rows.append((float(parts[0]), float(parts[1])))
        except (ValueError, IndexError):
            continue
    return sorted(rows)


def ref_at(ref, t_ms):
    """Linear interpolation of the reference; None outside its range."""
    if not ref or t_ms < ref[0][0] or t_ms > ref[-1][0]:
        return None
    for (t1, b1), (t2, b2) in zip(ref, ref[1:]):
        if t1 <= t_ms <= t2:
            return b1 if t2 == t1 else b1 + (b2 - b1) * (t_ms - t1) / (t2 - t1)
    return ref[-1][1]


# ---------- pulses and holds ----------

def build_pulses(o_edges):
    """-> list of (fall_ticks, low_ticks); a pulse without its rising edge is dropped."""
    pulses, fall = [], None
    for ticks, level in o_edges:
        if level == 0 and fall is None:
            fall = ticks
        elif level == 1 and fall is not None:
            pulses.append((fall, ticks - fall))
            fall = None
    return pulses


def split_holds(pulses):
    holds, cur = [], []
    for p in pulses:
        if cur and p[0] - cur[-1][0] > HOLD_GAP_TICKS:
            holds.append(cur)
            cur = []
        cur.append(p)
    holds.append(cur)
    return [h for h in holds if len(h) >= MIN_HOLD_PULSES]


def hold_series(hold):
    """Per pulse i>=1: fall ticks, spacing (to the previous fall), low width, high width before it."""
    falls = [p[0] for p in hold]
    lows = [p[1] for p in hold]
    spacing = [falls[i] - falls[i - 1] for i in range(1, len(hold))]
    highs = [spacing[i - 1] - lows[i - 1] for i in range(1, len(hold))]
    return {"falls": falls[1:], "spacing": spacing, "low": lows[1:], "high": highs}


def classify(series):
    """Median spacing/low and the indices of missing pulses and long lows."""
    med_sp = statistics.median(series["spacing"])
    med_low = statistics.median(series["low"])
    missing = [i for i, s in enumerate(series["spacing"]) if s > MISSING_FACTOR * med_sp]
    long_lows = [i for i, w in enumerate(series["low"]) if w > LONG_LOW_FACTOR * med_low]
    return {"med_spacing": med_sp, "med_low": med_low, "missing": missing, "long_lows": long_lows}


def missing_count(spacing, med):
    return max(1, int(round(spacing / med)) - 1)


# ---------- histograms ----------

def clusters(values, max_clusters=6):
    """Group tick values (merge neighbours within 1 tick) -> list of (mean_ms, count), biggest first."""
    out = []
    for v, n in sorted(Counter(values).items()):
        if out and v - out[-1][1] <= 1:
            out[-1][1] = v
            out[-1][2] += n
            out[-1][3] += v * n
        else:
            out.append([v, v, n, v * n])
    res = [(ms(c[3] / c[2]), c[2]) for c in out]
    res.sort(key=lambda c: -c[1])
    top = [{"ms": round(a, 3), "n": b} for a, b in res[:max_clusters]]
    rest = sum(b for _, b in res[max_clusters:])
    return {"clusters": top, "other": rest}


def stats_ms(values):
    if not values:
        return None
    return {"min": round(ms(min(values)), 3), "median": round(ms(statistics.median(values)), 3),
            "max": round(ms(max(values)), 3)}


# ---------- rhythm (H1-H3) ----------

def deadband(values, med):
    return [0.0 if abs(v - med) <= DEADBAND_TICKS else float(v - med) for v in values]


def periodogram(times_s, values, step=0.25):
    """Power per bpm over the band for an irregularly sampled series; None if it has no variation."""
    n = len(values)
    if n < 2:
        return None
    mean = sum(values) / n
    xs = [v - mean for v in values]
    if max(abs(x) for x in xs) < 1e-9:
        return None
    out, bpm = [], BAND_BPM[0]
    while bpm <= BAND_BPM[1] + 1e-9:
        w = -2j * math.pi * bpm / 60.0
        acc = sum(x * cmath.exp(w * t) for t, x in zip(times_s, xs))
        out.append((bpm, abs(acc) ** 2 / n))
        bpm += step
    return out


def dominant(times_s, values, claim_ratio, step=0.25):
    """-> {bpm, ratio, claimed} for the strongest rhythm in the band, or None."""
    if len(values) < MIN_WINDOW_SAMPLES:
        return None
    pg = periodogram(times_s, values, step)
    if not pg:
        return None
    mean_p = sum(p for _, p in pg) / len(pg)
    bpm, peak = max(pg, key=lambda x: x[1])
    ratio = peak / mean_p if mean_p > 0 else 0.0
    return {"bpm": round(bpm, 2), "ratio": round(ratio, 1), "claimed": ratio >= claim_ratio}


def hypothesis_series(series, cls, skip_falls):
    """The three per-pulse series (H1 spacing, H2 low width, H3 gap events)."""
    n = len(series["spacing"])
    ev = [0.0] * n
    for i in cls["missing"]:
        ev[i] += missing_count(series["spacing"][i], cls["med_spacing"])
    for i in cls["long_lows"]:
        if series["falls"][i] not in skip_falls:
            ev[i] += 1.0
    return {"H1": deadband(series["spacing"], cls["med_spacing"]),
            "H2": deadband(series["low"], cls["med_low"]),
            "H3": ev}


def rhythm(series, hyp, lo, hi, claim_ratio, step):
    """Dominant rhythm of each hypothesis series over the pulse index range [lo, hi)."""
    times = [t / TICK_HZ for t in series["falls"][lo:hi]]
    return {h: dominant(times, vals[lo:hi], claim_ratio, step) for h, vals in hyp.items()}


def window_bounds(falls):
    """Index ranges of the 10 s windows of a hold (falls are the pulse times in ticks)."""
    if not falls:
        return []
    start, bounds, lo = falls[0], [], 0
    k = 1
    for i, f in enumerate(falls):
        if f - start >= k * WINDOW_S * TICK_HZ:
            bounds.append((lo, i))
            lo = i
            k = int((f - start) // (WINDOW_S * TICK_HZ)) + 1
    bounds.append((lo, len(falls)))
    return [(a, b) for a, b in bounds if b - a >= 10]


# ---------- H4 serial ----------

def residual(counter, t_us, max_bits=MAX_BITS):
    """Weighted mean distance (in bit times) of the durations to the nearest integer multiple of t_us."""
    tot = n = 0
    for d, w in counter.items():
        x = d * TICK_US / t_us
        if x < 0.5 or x > max_bits:
            continue
        tot += abs(x - round(x)) * w
        n += w
    return (tot / n, n) if n else (None, 0)


def distinct_used(counter, t_us):
    used = sorted(d for d in counter if 0.5 <= d * TICK_US / t_us <= MAX_BITS)
    return len(clusters_of(used))


def clusters_of(sorted_vals):
    out = []
    for v in sorted_vals:
        if out and v - out[-1] <= 1:
            out[-1] = v
        else:
            out.append(v)
    return out


def serial_check(o_edges):
    counter = Counter(b[0] - a[0] for a, b in zip(o_edges, o_edges[1:]))
    best = {"baud": None, "residual": None}
    fits = {}
    for baud in BAUDS:
        t_us = 1e6 / baud
        res, n = residual(counter, t_us)
        fits[baud] = {"residual": None if res is None else round(res, 3), "n": n,
                      "distinct": distinct_used(counter, t_us)}
        if res is not None and fits[baud]["distinct"] >= 3 and (best["residual"] is None or res < best["residual"]):
            best = {"baud": baud, "residual": round(res, 3)}
    free = free_fit(counter)
    claimed = any(f["residual"] is not None and f["distinct"] >= 3 and f["residual"] <= SERIAL_CLAIM_RESIDUAL
                  for f in fits.values()) or (free is not None and free["residual"] <= SERIAL_CLAIM_RESIDUAL)
    return {"fits": {str(k): v for k, v in fits.items()}, "best_baud": best, "free_fit": free,
            "serial_like": claimed, "random_residual": 0.25}


def free_fit(counter):
    scan = []
    for t_us in range(3000, 79, -1):
        res, n = residual(counter, float(t_us))
        if res is not None and n >= 20 and distinct_used(counter, float(t_us)) >= 3:
            scan.append((t_us, res, n))
    if not scan:
        return None
    floor = min(r for _, r, _ in scan)
    t_us, res, n = next(s for s in scan if s[1] <= floor + 0.01)  # the largest bit time that fits
    return {"bit_us": t_us, "baud": round(1e6 / t_us), "residual": round(res, 3), "n": n}


# ---------- interference and E ----------

def interference(long_fall_ticks):
    """Long lows in runs ~1022.5 ms apart -> (flagged, set of those fall ticks, pairs).

    The pulse train sits on a ~100 ms grid, so single gaps are only good to +-60 ms; the mean period
    of a run must then match 1022.5 ms within 5 ms plus the grid jitter spread over the run."""
    falls = sorted(long_fall_ticks)
    hit, pairs, run = set(), 0, [falls[0]] if falls else []
    for f in falls[1:] + [None]:
        if f is not None and abs(ms(f - run[-1]) - INTERFERENCE_MS) <= INTERFERENCE_TOL_MS:
            run.append(f)
            continue
        n = len(run) - 1
        if n >= 3 and abs(ms(run[-1] - run[0]) / n - INTERFERENCE_MS) <= 5.0 + 100.0 / n:
            hit.update(run)
            pairs += n
        run = [f] if f is not None else []
    return pairs >= 3, hit, pairs


def e_summary(e_edges, end_ticks):
    if not e_edges:
        return {"edges": 0}
    high_since = None
    intervals = []
    for ticks, level in e_edges:
        if level == 1 and high_since is None:
            high_since = ticks
        elif level == 0 and high_since is not None:
            intervals.append((high_since, ticks))
            high_since = None
    if high_since is not None:
        intervals.append((high_since, max(end_ticks, high_since)))
    held = [iv for iv in intervals if ms(iv[1] - iv[0]) >= 1000.0]
    bursts, cur = [], []
    for ticks, _ in e_edges:
        if cur and ms(ticks - cur[-1]) > 500.0:
            bursts.append(cur)
            cur = []
        cur.append(ticks)
    bursts.append(cur)
    bursts = [b for b in bursts if len(b) >= 4]
    t0 = e_edges[0][0]
    return {"edges": len(e_edges), "bursts": len(bursts),
            "burst_pulses": [sum(1 for t, lv in e_edges if b[0] <= t <= b[-1] and lv == 1) for b in bursts[:5]],
            "first_burst_s": round(ms(bursts[0][0] - t0) / 1000.0, 2) if bursts else None,
            "held_high": [{"from_s": round(ms(a - t0) / 1000.0, 2), "length_s": round(ms(b - a) / 1000.0, 2)}
                          for a, b in held],
            "ends_high": e_edges[-1][1] == 1}


# ---------- top level ----------

def abs_ms(ticks, t0_ms, tick0):
    return t0_ms + ms(ticks - tick0)


def window_report(series, cls, hyp, lo, hi, claim_ratio, base):
    sl = slice(lo, hi)
    sp, low, high = series["spacing"][sl], series["low"][sl], series["high"][sl]
    med = cls["med_spacing"]
    missing = sum(missing_count(series["spacing"][i], med) for i in cls["missing"] if lo <= i < hi)
    longs = sum(1 for i in cls["long_lows"] if lo <= i < hi)
    r = rhythm(series, hyp, lo, hi, claim_ratio, 0.5)
    t_start = series["falls"][lo]
    return {"start_s": round(ms(t_start - base["tick0"]) / 1000.0, 2),
            "t_mid_ms": round(abs_ms((t_start + series["falls"][hi - 1]) / 2.0, base["t0"], base["tick0"]), 1),
            "pulses": hi - lo, "spacing_ms": stats_ms(sp), "low": clusters(low), "high": clusters(high),
            "missing": missing, "long_lows": longs, "rhythm": r}


def compare_ref(windows, ref_fn):
    """Mean absolute difference of each hypothesis' window bpm to the reference."""
    out = {}
    for h in ("H1", "H2", "H3"):
        diffs = []
        for w in windows:
            r, ref = w["rhythm"][h], ref_fn(w["t_mid_ms"])
            if r is not None and ref is not None:
                diffs.append(abs(r["bpm"] - ref))
        out[h] = {"mean_abs_diff": round(sum(diffs) / len(diffs), 1) if diffs else None, "windows": len(diffs)}
    return out


def analyze(text, ref=None, bpm=None):
    o_edges, e_edges, t0 = parse_log(text)
    if not o_edges:
        return {"error": "no pulse lines found"}
    tick0 = o_edges[0][0] if not e_edges else min(o_edges[0][0], e_edges[0][0])
    base = {"t0": t0, "tick0": tick0}
    if bpm is not None:
        def ref_fn(_t):
            return bpm
    else:
        def ref_fn(t):
            return ref_at(ref, t)
    holds = split_holds(build_pulses(o_edges))
    prepared = []
    for h in holds:
        s = hold_series(h)
        prepared.append((h, s, classify(s)))
    long_falls = [s["falls"][i] for _, s, c in prepared for i in c["long_lows"]]
    flagged, skip, pairs = interference(long_falls)
    out_holds = []
    for h, s, c in prepared:
        hyp = hypothesis_series(s, c, skip)
        windows = [window_report(s, c, hyp, lo, hi, WINDOW_CLAIM_RATIO, base) for lo, hi in window_bounds(s["falls"])]
        entry = {"start_ms": round(abs_ms(h[0][0], t0, tick0), 1), "start_s": round(ms(h[0][0] - tick0) / 1000.0, 2),
                 "length_s": round(ms(h[-1][0] - h[0][0]) / 1000.0, 2), "pulses": len(h),
                 "spacing_ms": stats_ms(s["spacing"]), "low": clusters(s["low"]), "high": clusters(s["high"]),
                 "missing": sum(missing_count(s["spacing"][i], c["med_spacing"]) for i in c["missing"]),
                 "long_lows": len(c["long_lows"]),
                 "rhythm": rhythm(s, hyp, 0, len(s["falls"]), HOLD_CLAIM_RATIO, 0.25), "windows": windows}
        if bpm is not None or ref:
            entry["vs_reference"] = compare_ref(windows, ref_fn)
        out_holds.append(entry)
    end = max(o_edges[-1][0], e_edges[-1][0] if e_edges else 0)
    return {"holds": out_holds, "serial": serial_check(o_edges),
            "interference": {"flagged": flagged, "pairs": pairs, "period_ms": INTERFERENCE_MS},
            "e": e_summary(e_edges, end)}


# ---------- text output ----------

def fmt_clusters(c):
    s = ", ".join("%.2fms x%d" % (x["ms"], x["n"]) for x in c["clusters"])
    return s + (" (+%d in other clusters)" % c["other"] if c["other"] else "")


def fmt_rhythm(r):
    if r is None:
        return "no data / no variation"
    return "%.1f bpm (peak %.1fx mean%s)" % (r["bpm"], r["ratio"], ", RHYTHM" if r["claimed"] else ", weak")


def hold_lines(i, h):
    sp = h["spacing_ms"]
    lines = ["Hold %d: starts %.2f s (t=%.0f ms), length %.2f s, %d pulses" % (i, h["start_s"], h["start_ms"],
                                                                         h["length_s"], h["pulses"]),
             "  spacing ms min/median/max: %.3f / %.3f / %.3f" % (sp["min"], sp["median"], sp["max"]),
             "  low widths:  " + fmt_clusters(h["low"]), "  high widths: " + fmt_clusters(h["high"]),
             "  missing pulses: %d, long lows: %d" % (h["missing"], h["long_lows"])]
    for name, label in (("H1", "spacing"), ("H2", "width"), ("H3", "gaps")):
        lines.append("  %s %-7s %s" % (name, label, fmt_rhythm(h["rhythm"][name])))
        if "vs_reference" in h:
            v = h["vs_reference"][name]
            lines.append("      vs reference: mean abs diff %s bpm over %d windows" % (v["mean_abs_diff"], v["windows"]))
    for w in h["windows"]:
        lines.append("  window @%.0f s: %d pulses, spacing %.3f/%.3f/%.3f ms, missing %d, long lows %d" % (
            w["start_s"], w["pulses"], w["spacing_ms"]["min"], w["spacing_ms"]["median"], w["spacing_ms"]["max"],
            w["missing"], w["long_lows"]))
        lines.append("      low:  " + fmt_clusters(w["low"]))
        lines.append("      high: " + fmt_clusters(w["high"]))
        lines.append("      bpm  H1 %s | H2 %s | H3 %s" % tuple(
            "-" if w["rhythm"][k] is None else "%.1f%s" % (w["rhythm"][k]["bpm"], "" if w["rhythm"][k]["claimed"] else "?")
            for k in ("H1", "H2", "H3")))
    return lines


def format_text(res):
    if "error" in res:
        return res["error"]
    lines = ["Holds: %d" % len(res["holds"])]
    for i, h in enumerate(res["holds"], 1):
        lines += hold_lines(i, h)
    s = res["serial"]
    lines.append("H4 serial check (random data would give residual ~%.2f bit times):" % s["random_residual"])
    for baud, f in s["fits"].items():
        lines.append("  %s baud: residual %s (n=%d, %d distinct)" % (baud, f["residual"], f["n"], f["distinct"]))
    f = s["free_fit"]
    lines.append("  free fit: " + ("none" if f is None else "bit time %d us (~%d baud), residual %.3f" % (
        f["bit_us"], f["baud"], f["residual"])))
    lines.append("  verdict: " + ("serial-like" if s["serial_like"] else "no serial structure"))
    i = res["interference"]
    lines.append("Radio interference: " + ("LIKELY (%d long-low pairs ~%.1f ms apart; excluded from H3)" % (
        i["pairs"], i["period_ms"]) if i["flagged"] else "not seen"))
    e = res["e"]
    lines.append("E: %d edges" % e["edges"] + ("" if not e["edges"] else
                 ", %d bursts (rising edges: %s), held high: %s, ends %s" % (
                     e["bursts"], e["burst_pulses"], e["held_high"] or "never", "high" if e["ends_high"] else "low")))
    return "\n".join(lines)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("log")
    ap.add_argument("--ref", help="CSV t_ms,bpm on the same clock as t=")
    ap.add_argument("--bpm", type=float, help="a single reference bpm")
    ap.add_argument("--json", action="store_true")
    a = ap.parse_args(argv)
    with open(a.log, encoding="utf-8", errors="replace") as f:
        text = f.read()
    ref = None
    if a.ref:
        with open(a.ref, encoding="utf-8") as f:
            ref = parse_ref(f.read())
    res = analyze(text, ref, a.bpm)
    print(json.dumps(res, indent=1) if a.json else format_text(res))


if __name__ == "__main__":
    sys.exit(main())
