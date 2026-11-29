import math

import pulse_analyze as pa

WRAP = 1 << 32


def make_log(o_events, e_events=(), start_ticks=1000):
    """o_events/e_events: (time_ms, level). Returns console-log text with prefixes."""
    rows = [(t, lv, "pulse") for t, lv in o_events] + [(t, lv, "epin") for t, lv in e_events]
    rows.sort(key=lambda r: r[0])
    out = []
    for t, lv, kind in rows:
        ticks = (start_ticks + int(round(t * 32.768))) % WRAP
        tms = int(ticks * 1000 / 32768)
        if kind == "pulse":
            out.append("[00:00:01.000,000] <inf> pulse_probe: pulse: t=%d level=%d dt_prev_same_edge=na ticks=%d"
                       % (tms, lv, ticks))
        else:
            out.append("<inf> pulse_probe: epin: t=%d level=%d ticks=%d" % (tms, lv, ticks))
    return "\n".join(out)


def train(seconds=60.0, low_ms=2.3, spacing_fn=None, skip_near=None, low_fn=None, t_start=1000.0):
    """Pulse train: list of (fall_ms, low_ms). spacing_fn(i, t) -> spacing; low_fn(t) -> low width."""
    pulses, t, i = [], t_start, 0
    while t < t_start + seconds * 1000:
        pulses.append((t, low_fn(t) if low_fn else low_ms))
        t += spacing_fn(i, t) if spacing_fn else 100.0
        i += 1
    if skip_near:
        drop = set()
        for b in skip_near:
            drop.add(min(range(len(pulses)), key=lambda k: abs(pulses[k][0] - b)))
        pulses = [p for k, p in enumerate(pulses) if k not in drop]
    return pulses


def to_events(pulses):
    ev = []
    for t, low in pulses:
        ev += [(t, 0), (t + low, 1)]
    return ev


def run(pulses, **kw):
    return pa.analyze(make_log(to_events(pulses)), **kw)


def beats(period_ms, seconds=60.0, t_start=1000.0):
    return [t_start + k * period_ms for k in range(int(seconds * 1000 / period_ms) + 1)]


def test_clean_train_claims_no_rhythm():
    res = run(train())
    assert len(res["holds"]) == 1
    h = res["holds"][0]
    assert abs(h["length_s"] - 59.9) < 0.2
    assert abs(h["spacing_ms"]["median"] - 100.0) < 0.05
    assert abs(h["low"]["clusters"][0]["ms"] - 2.3) < 0.05
    assert h["missing"] == 0 and h["long_lows"] == 0
    for name in ("H1", "H2", "H3"):
        r = h["rhythm"][name]
        assert r is None or not r["claimed"]
    assert not res["interference"]["flagged"]
    assert not res["serial"]["serial_like"]
    assert "Holds: 1" in pa.format_text(res)


def test_h1_spacing_beat_70bpm():
    period = 60000 / 70
    state = {"next": 1000.0 + period}

    def spacing(i, t):
        if t + 100 > state["next"]:  # a beat falls inside this gap: one longer spacing
            state["next"] += period
            return 120.0
        return 100.0

    res = run(train(spacing_fn=spacing))
    r = res["holds"][0]["rhythm"]["H1"]
    assert r["claimed"] and abs(r["bpm"] - 70) < 1.5


def test_h2_width_modulation_70bpm():
    res = run(train(low_fn=lambda t: 2.3 + 0.6 * math.sin(2 * math.pi * (t / 1000.0) * 70 / 60)))
    r = res["holds"][0]["rhythm"]["H2"]
    assert r["claimed"] and abs(r["bpm"] - 70) < 1.5


def test_h3_missing_pulse_per_beat_70bpm():
    res = run(train(skip_near=beats(60000 / 70)))
    h = res["holds"][0]
    assert h["missing"] > 50
    r = h["rhythm"]["H3"]
    assert r["claimed"] and abs(r["bpm"] - 70) < 1.5


def test_reference_comparison_and_windows():
    res = run(train(skip_near=beats(60000 / 70)), bpm=70.0)
    h = res["holds"][0]
    assert len(h["windows"]) >= 5
    assert h["vs_reference"]["H3"]["mean_abs_diff"] < 3.0
    ref = pa.parse_ref("t_ms,bpm\n0,70\n100000,70\n")
    res2 = pa.analyze(make_log(to_events(train(skip_near=beats(60000 / 70)))), ref=ref)
    assert res2["holds"][0]["vs_reference"]["H3"]["windows"] >= 5


def test_h4_uart_9600():
    bit = 1000.0 / 9600.0
    ev, t = [], 1000.0
    level = 1
    for k in range(120):
        byte = (k * 37 + 11) & 0xFF
        bits = [0] + [(byte >> i) & 1 for i in range(8)] + [1]
        for j, b in enumerate(bits):
            if b != level:
                ev.append((t + j * bit, b))
                level = b
        t += 10 * bit + 100.0  # 100 ms between bytes
    s = pa.analyze(make_log(ev))["serial"]
    assert s["serial_like"]
    assert s["best_baud"]["baud"] == 9600 and s["best_baud"]["residual"] < 0.15
    assert abs(s["free_fit"]["bit_us"] - 104) <= 4


def test_tick_wrap():
    start = WRAP - 5 * 32768  # wraps 5 s in
    res = pa.analyze(make_log(to_events(train(seconds=30)), start_ticks=start))
    h = res["holds"][0]
    assert len(res["holds"]) == 1 and h["pulses"] > 290
    assert abs(h["spacing_ms"]["max"] - 100.0) < 0.1
    assert abs(h["length_s"] - 29.9) < 0.2


def test_interference_flagged_and_excluded_from_h3():
    longs = beats(1022.5, seconds=60)

    def low(t):
        return 12.0 if any(abs(t - b) < 50 for b in longs) else 2.3

    res = run(train(low_fn=low))
    assert res["interference"]["flagged"]
    assert res["holds"][0]["long_lows"] > 30
    r = res["holds"][0]["rhythm"]["H3"]
    assert r is None or not r["claimed"]
    assert "LIKELY" in pa.format_text(res)


def test_holds_split_and_e_summary():
    p = train(seconds=10) + train(seconds=10, t_start=20000.0)
    e = [(500 + k * 20, k % 2) for k in range(24)]  # burst of 12 pulses at 50 Hz (rise at even k... level k%2)
    e = [(t, 1 if i % 2 == 0 else 0) for i, (t, _) in enumerate(e)] + [(5000, 1)]
    res = pa.analyze(make_log(to_events(p), e))
    assert len(res["holds"]) == 2
    assert res["holds"][1]["start_s"] > 15
    assert res["e"]["bursts"] == 1 and res["e"]["ends_high"]
    assert len(res["e"]["held_high"]) == 1


def test_cli_json(tmp_path, capsys):
    f = tmp_path / "log.txt"
    f.write_text(make_log(to_events(train(seconds=20))))
    pa.main([str(f), "--json"])
    assert '"holds"' in capsys.readouterr().out
