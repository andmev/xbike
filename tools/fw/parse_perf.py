#!/usr/bin/env python3
"""Turn captured debug-console text with `perf:` blocks into a table and ledger rows.

The debug and bench images (CONFIG_XBIKE_PERF_STATS, firmware/app/src/perf_stats.h) print a block
of lines 10 s after boot and then every 60 s:

    perf: seq=3 v=1 up=130 win_ms=60000 ev=271 cmd=109 tick_p=60 tick_d=5 wdt_wake=0 qhw=3 lost_total=0
    perf: seq=3 h_reed=182/21/40 h_tick=60/95/180 ... exec=271/12/300 hook_ns=270/900/1500
    perf: seq=3 reed_lat=182/35/61 btn_frame=1/120025/120025 render=60/800/950 frames=60 render_mismatch=0
    perf: seq=3 disp_wr=60/23100/23300/24000 disp_wr_cpu=... disp_bytes=62160 ... stk_app=1800/3072 stk_disp=900/2048

Values are integers or integers joined by '/': n/avg/max for timings (microseconds; hook_ns in
nanoseconds), n/min/avg/max for disp_wr and disp_wr_cpu, used/size for stacks. Counters cover the
window win_ms since the previous block, except *_total.

A block is used only when all four lines arrived complete (each ends with its known last key, every
value has the right number of parts) and it says v=1; any other block is dropped with a warning
on stderr (a USB console drops or cuts lines, and log output can interleave with a line).

Usage:
  parse_perf.py console.txt [--skip N] [--json] [--ledger] [--label TEXT]
    --skip N   ignore the first N blocks (default 1: the 10 s block after boot is not a full window)
    --ledger   print rows in the format of docs/perf-ledger.md
Standard library only (Python 3.9).
"""
import argparse
import json
import re
import statistics
import sys

PREFIX = "perf: "
TOKEN_RE = re.compile(r"^([a-z_][a-z0-9_]*)=(-?\d+(?:/-?\d+)*)$")
FORMAT_VERSION = 1
# The last key of each of the four lines: a line cut short lacks it.
LINE_END_KEYS = ("lost_total", "hook_ns", "render_mismatch", "stk_disp")
# Number of '/'-separated parts per key (others: timings 3, plain integers 1).
ARITY = {"disp_wr": 4, "disp_wr_cpu": 4, "stk_app": 2, "stk_disp": 2}
SCALARS = {"seq", "v", "up", "win_ms", "ev", "cmd", "tick_p", "tick_d", "wdt_wake", "qhw", "lost_total", "frames",
           "render_mismatch", "disp_bytes", "disp_err", "panel_on_ms", "panel_off_ms", "cpu_pm"}

# Timings: (key, label). A value is n/avg/max (us); disp_wr is n/min/avg/max.
TIMINGS = [
    ("h_reed", "AppCore::handle, reed edge"),
    ("h_tick", "AppCore::handle, tick"),
    ("h_btn", "AppCore::handle, button edge"),
    ("h_batt", "AppCore::handle, battery sample"),
    ("h_conn", "AppCore::handle, BLE connected"),
    ("h_disc", "AppCore::handle, BLE disconnected"),
    ("h_sub", "AppCore::handle, BLE subscribed"),
    ("h_boot", "AppCore::handle, boot"),
    ("exec", "executing one event's commands"),
    ("hook_ns", "perf hook's own cost"),
    ("reed_lat", "reed edge (ISR stamp) -> handle"),
    ("btn_frame", "button press edge -> DisplayFrame"),
    ("render", "render() of the shown view"),
    ("disp_wr", "display write, tick clock (one full frame)"),
    ("disp_wr_cpu", "display write, DWT clock (cross-check)"),
]
# Counters reported as a rate per minute of window.
RATES = [
    ("ev", "events handled"),
    ("cmd", "commands emitted"),
    ("tick_p", "core 1 Hz timer ticks"),
    ("tick_d", "core one-shot timer ticks"),
    ("wdt_wake", "watchdog-feed wake-ups (no event for 20 s)"),
    ("frames", "frames (DisplayFrame)"),
    ("disp_bytes", "bytes to the display"),
    ("disp_err", "display write errors"),
    ("render_mismatch", "render mismatches (must be 0)"),
]
# Levels: worst value over the blocks.
LEVELS = [
    ("qhw", "event queue high-water mark", max),
    ("lost_total", "events lost since boot", max),
    ("cpu_pm", "CPU busy, permille", None),
]


def arity(key):
    if key in ARITY:
        return ARITY[key]
    if key in SCALARS:
        return 1
    return 3


def parse_line(line, problems=None):
    """The key/values of one `perf:` line, or None. Malformed tokens and values with the wrong
    number of parts are skipped and reported in `problems` (a list), if given."""
    i = line.find(PREFIX)
    if i < 0:
        return None
    out = {}
    for tok in line[i + len(PREFIX):].split():
        m = TOKEN_RE.match(tok)
        if not m:
            if problems is not None:
                problems.append(f"bad token {tok!r}")
            continue
        parts = [int(p) for p in m.group(2).split("/")]
        if len(parts) != arity(m.group(1)):
            if problems is not None:
                problems.append(f"{m.group(1)}: {len(parts)} parts, expected {arity(m.group(1))}")
            continue
        out[m.group(1)] = parts[0] if len(parts) == 1 else parts
    if "seq" not in out:
        return None
    return out


def parse_text(text, warn=None):
    """Complete blocks in order of appearance, each the merged dict of its four lines (other
    console lines may come between). A new seq, or the same seq after another one (a reboot
    restarts at 1), starts a new block. Incomplete, cut or foreign-version blocks are dropped;
    `warn(message)` is called for each (default: print to stderr)."""
    if warn is None:
        def warn(msg):
            print(f"parse_perf: {msg}", file=sys.stderr)
    raw = []  # [seq, merged dict, line count, problems]
    for line in text.splitlines():
        problems = []
        d = parse_line(line, problems)
        if d is None:
            continue
        if not raw or raw[-1][0] != d["seq"]:
            raw.append([d["seq"], {}, 0, []])
        blk = raw[-1]
        blk[1].update(d)
        blk[2] += 1
        last = line[line.find(PREFIX):].split()[-1].split("=")[0]
        if last not in LINE_END_KEYS:
            problems.append(f"line cut short (ends with {last!r})")
        blk[3].extend(problems)
    blocks = []
    for seq, d, lines, problems in raw:
        if d.get("v") != FORMAT_VERSION:
            warn(f"block seq={seq} dropped: format v={d.get('v')}, expected v={FORMAT_VERSION}")
        elif lines != len(LINE_END_KEYS):
            warn(f"block seq={seq} dropped: {lines} of {len(LINE_END_KEYS)} lines")
        elif problems:
            warn(f"block seq={seq} dropped: {'; '.join(problems)}")
        else:
            blocks.append(d)
    return blocks


def timing_summary(blocks, key):
    """Over all blocks: total count, count-weighted average and worst maximum (and best minimum)."""
    n = total = 0
    worst = 0
    best = None
    per_block = []
    for b in blocks:
        v = b.get(key)
        if not isinstance(v, list) or v[0] == 0:
            continue
        if len(v) == 4:
            cnt, lo, avg, hi = v
            best = lo if best is None else min(best, lo)
        elif len(v) == 3:
            cnt, avg, hi = v
        else:
            continue
        n += cnt
        total += cnt * avg
        worst = max(worst, hi)
        per_block.append(avg)
    if n == 0:
        return None
    return {"n": n, "avg": total / n, "max": worst, "min": best,
            "avg_spread": (min(per_block), max(per_block))}


def rate_summary(blocks, key):
    """Per minute of window: median, min and max over the blocks."""
    rates = []
    for b in blocks:
        v = b.get(key)
        w = b.get("win_ms")
        if isinstance(v, int) and isinstance(w, int) and w > 0:
            rates.append(v * 60000.0 / w)
    if not rates:
        return None
    return {"median": statistics.median(rates), "min": min(rates), "max": max(rates), "blocks": len(rates)}


def level_summary(blocks, key, fold):
    vals = [b[key] for b in blocks if isinstance(b.get(key), int) and b[key] >= 0]
    if not vals:
        return None
    if fold is None:
        return {"median": statistics.median(vals), "min": min(vals), "max": max(vals)}
    return {"value": fold(vals)}


def stack_summary(blocks, key):
    best = None
    for b in blocks:
        v = b.get(key)
        if isinstance(v, list) and len(v) == 2 and v[1] > 0:
            if best is None or v[0] > best[0]:
                best = v
    return best


def summarize(blocks):
    s = {"blocks": len(blocks), "timings": {}, "rates": {}, "levels": {}, "stacks": {}}
    for key, _ in TIMINGS:
        t = timing_summary(blocks, key)
        if t:
            s["timings"][key] = t
    for key, _ in RATES:
        r = rate_summary(blocks, key)
        if r:
            s["rates"][key] = r
    for key, _, fold in LEVELS:
        lv = level_summary(blocks, key, fold)
        if lv:
            s["levels"][key] = lv
    for key in ("stk_app", "stk_disp"):
        st = stack_summary(blocks, key)
        if st:
            s["stacks"][key] = st
    return s


def unit(key):
    return "ns" if key.endswith("_ns") else "us"


def fmt(x):
    return f"{x:.0f}" if abs(x) >= 100 or float(x).is_integer() else f"{x:.1f}"


def table(s):
    lines = [f"perf summary over {s['blocks']} block(s)"]
    labels = dict((k, l) for k, l in TIMINGS)
    for key, t in s["timings"].items():
        u = unit(key)
        lo = "" if t["min"] is None else f" min {fmt(t['min'])}"
        lines.append(f"  {labels[key]:40s} n {t['n']:7d}  avg {fmt(t['avg']):>7s} {u}{lo}  max {fmt(t['max'])} {u}"
                     f"  (block avg {fmt(t['avg_spread'][0])}..{fmt(t['avg_spread'][1])})")
    rl = dict((k, l) for k, l in RATES)
    for key, r in s["rates"].items():
        lines.append(f"  {rl[key]:40s} {fmt(r['median']):>9s} /min  ({fmt(r['min'])}..{fmt(r['max'])})")
    ll = dict((k, l) for k, l, _ in LEVELS)
    for key, lv in s["levels"].items():
        if "value" in lv:
            lines.append(f"  {ll[key]:40s} {lv['value']}")
        else:
            lines.append(f"  {ll[key]:40s} {fmt(lv['median'])}  ({fmt(lv['min'])}..{fmt(lv['max'])})")
    for key, (used, size) in s["stacks"].items():
        lines.append(f"  {('stack high-water ' + key):40s} {used} / {size} B")
    return "\n".join(lines)


def ledger_rows(s, label):
    """Rows `| metric | baseline | spread | source |` for docs/perf-ledger.md."""
    rows = []
    src = f"parse_perf.py ({label}, {s['blocks']} blocks)"
    labels = dict((k, l) for k, l in TIMINGS)
    for key, t in s["timings"].items():
        u = unit(key)
        rows.append(f"| {labels[key]} | avg {fmt(t['avg'])} {u}, max {fmt(t['max'])} {u} (n {t['n']}) | "
                    f"block avg {fmt(t['avg_spread'][0])}..{fmt(t['avg_spread'][1])} {u} | {src} |")
    rl = dict((k, l) for k, l in RATES)
    for key, r in s["rates"].items():
        rows.append(f"| {rl[key]} | {fmt(r['median'])} /min | {fmt(r['min'])}..{fmt(r['max'])} /min | {src} |")
    ll = dict((k, l) for k, l, _ in LEVELS)
    for key, lv in s["levels"].items():
        if "value" in lv:
            rows.append(f"| {ll[key]} | {lv['value']} | - | {src} |")
        else:
            rows.append(f"| {ll[key]} | {fmt(lv['median'])} | {fmt(lv['min'])}..{fmt(lv['max'])} | {src} |")
    for key, (used, size) in s["stacks"].items():
        rows.append(f"| stack high-water {key} | {used} / {size} B | - | {src} |")
    return rows


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("file", help="captured console text ('-' = stdin)")
    ap.add_argument("--skip", type=int, default=1, help="ignore the first N blocks (default 1)")
    ap.add_argument("--json", action="store_true")
    ap.add_argument("--ledger", action="store_true")
    ap.add_argument("--label", default="bench")
    a = ap.parse_args(argv)
    text = sys.stdin.read() if a.file == "-" else open(a.file, errors="replace").read()
    blocks = parse_text(text)[max(0, a.skip):]
    if not blocks:
        print("no perf: blocks found", file=sys.stderr)
        return 1
    s = summarize(blocks)
    if a.json:
        print(json.dumps(s, indent=1))
    elif a.ledger:
        print("\n".join(ledger_rows(s, a.label)))
    else:
        print(table(s))
    return 0


if __name__ == "__main__":
    sys.exit(main())
