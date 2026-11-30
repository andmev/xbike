"""Tests for tools/fw/parse_perf.py: the console `perf:` blocks of CONFIG_XBIKE_PERF_STATS."""
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import parse_perf as pp  # noqa: E402


def block(seq, win_ms, ev, tick_p, qhw, lost, reed, render, wr, cpu, stk_app, extra0=""):
    return (
        f"perf: seq={seq} v=1 up={seq * 60} win_ms={win_ms} ev={ev} cmd=7 tick_p={tick_p} tick_d=1 "
        f"wdt_wake=0 qhw={qhw} lost_total={lost}{extra0}\r\n"
        f"perf: seq={seq} h_reed={reed} h_tick=60/100/300 exec=180/15/400 hook_ns=180/900/1500\r\n"
        f"perf: seq={seq} reed_lat=100/35/91 btn_frame=1/120000/120000 render={render} frames=50 "
        f"render_mismatch=0\r\n"
        f"perf: seq={seq} disp_wr={wr} disp_wr_cpu=50/1/2/3 disp_bytes=51800 disp_err=0 panel_on_ms=50000 "
        f"panel_off_ms=10000 cpu_pm={cpu} stk_app={stk_app} stk_disp=900/2048\r\n"
    )


B1 = block(1, 10000, 5, 0, 1, 0, "1/900/900", "0/0/0", "0/0/0/0", 3, "1000/3072")
B2 = block(2, 60000, 180, 60, 3, 0, "100/20/40", "50/800/1000", "50/23000/23300/24000", 12, "1800/3072")
B3 = block(3, 30000, 90, 30, 5, 2, "300/40/80", "30/900/1200", "30/22000/23000/25000", 20, "1900/3072")
CONSOLE = "*** Booting nRF Connect SDK ***\r\n" + B1 + "[00:00:20.000,000] <inf> xbike_app: reed fake\r\n" + B2 + B3


def quiet(text):
    warnings = []
    return pp.parse_text(text, warnings.append), warnings


def test_parse_line_values_and_prefix_anywhere():
    problems = []
    d = pp.parse_line("[00:01] <inf> x: perf: seq=4 ev=12 h_tick=3/40/90 bad=1/x junk cpu_pm=-1", problems)
    assert d == {"seq": 4, "ev": 12, "h_tick": [3, 40, 90], "cpu_pm": -1}
    assert len(problems) == 2
    assert pp.parse_line("nothing here") is None
    assert pp.parse_line("perf: ev=1") is None  # no seq: not a block line


def test_values_with_the_wrong_number_of_parts_are_rejected():
    problems = []
    d = pp.parse_line("perf: seq=1 h_reed=100/2 disp_wr=1/2/3 ev=4/5 stk_app=1/2", problems)
    assert d == {"seq": 1, "stk_app": [1, 2]}
    assert len(problems) == 3


def test_complete_blocks_merge_their_four_lines():
    blocks, warnings = quiet(CONSOLE)
    assert warnings == []
    assert [b["seq"] for b in blocks] == [1, 2, 3]
    assert blocks[1]["h_reed"] == [100, 20, 40]
    assert blocks[1]["disp_wr"] == [50, 23000, 23300, 24000]
    assert blocks[1]["stk_disp"] == [900, 2048]


def test_a_block_with_a_missing_line_is_dropped_with_a_warning():
    lines = B2.splitlines(keepends=True)
    blocks, warnings = quiet(B1 + "".join(lines[:2] + lines[3:]) + B3)
    assert [b["seq"] for b in blocks] == [1, 3]
    assert len(warnings) == 1 and "seq=2" in warnings[0] and "3 of 4" in warnings[0]


def test_a_cut_line_is_dropped():
    cut = B2.replace(" panel_off_ms=10000 cpu_pm=12 stk_app=1800/3072 stk_disp=900/2048", " panel_off_ms=10")
    blocks, warnings = quiet(B1 + cut + B3)
    assert [b["seq"] for b in blocks] == [1, 3]
    assert "cut short" in warnings[0]


def test_a_log_line_interleaved_into_a_perf_line_is_rejected():
    # The USB console printed a log message in the middle of the line: the token is cut.
    broken = B2.replace("h_reed=100/20/40", "h_reed=100/2[00:01:10.000,000] <inf> xbike_app: x 0/40")
    blocks, warnings = quiet(B1 + broken + B3)
    assert [b["seq"] for b in blocks] == [1, 3]
    assert "seq=2" in warnings[0]


def test_another_format_version_is_dropped():
    blocks, warnings = quiet(B1.replace(" v=1 ", " v=3 ") + B2)
    assert [b["seq"] for b in blocks] == [2]
    assert "v=3" in warnings[0]


def test_a_repeated_seq_after_a_reboot_starts_a_new_block():
    blocks, _ = quiet(CONSOLE + B1)
    assert [b["seq"] for b in blocks] == [1, 2, 3, 1]


def test_timing_summary_weights_by_count():
    blocks, _ = quiet(CONSOLE)
    s = pp.summarize(blocks[1:])
    reed = s["timings"]["h_reed"]
    assert reed["n"] == 400
    assert reed["avg"] == pytest.approx((100 * 20 + 300 * 40) / 400)
    assert reed["max"] == 80
    assert reed["avg_spread"] == (20, 40)
    wr = s["timings"]["disp_wr"]
    assert wr["min"] == 22000 and wr["max"] == 25000
    assert wr["avg"] == pytest.approx((50 * 23300 + 30 * 23000) / 80)


def test_rates_are_per_minute_of_window():
    blocks, _ = quiet(CONSOLE)
    s = pp.summarize(blocks[1:])
    ev = s["rates"]["ev"]
    assert ev["min"] == pytest.approx(180) and ev["max"] == pytest.approx(180)  # 90 in 30 s = 180/min
    assert s["rates"]["tick_p"]["median"] == pytest.approx(60)
    assert s["levels"]["qhw"]["value"] == 5
    assert s["levels"]["lost_total"]["value"] == 2
    assert s["levels"]["cpu_pm"]["median"] == pytest.approx(16)
    assert s["stacks"]["stk_app"] == [1900, 3072]


def test_ledger_rows_have_four_columns_and_units():
    blocks, _ = quiet(CONSOLE)
    rows = pp.ledger_rows(pp.summarize(blocks[1:]), "bench 2 min")
    assert rows
    for r in rows:
        assert r.startswith("| ") and r.endswith(" |")
        assert r.count(" | ") == 3
    assert any("AppCore::handle, reed edge" in r for r in rows)
    assert any("hook" in r and " ns" in r for r in rows)


def test_main_skips_the_first_block_and_prints(tmp_path, capsys):
    p = tmp_path / "console.txt"
    p.write_text(CONSOLE, encoding="utf-8")
    assert pp.main([str(p)]) == 0
    out = capsys.readouterr().out
    assert "2 block(s)" in out
    assert pp.main([str(p), "--ledger", "--skip", "0"]) == 0
    assert "boot" not in capsys.readouterr().err
    assert pp.main([str(p), "--json"]) == 0
    assert '"blocks": 2' in capsys.readouterr().out


def test_main_warns_on_stderr(tmp_path, capsys):
    p = tmp_path / "console.txt"
    p.write_text(B1 + B2.splitlines(keepends=True)[0] + B3, encoding="utf-8")
    assert pp.main([str(p), "--skip", "0"]) == 0
    assert "seq=2 dropped" in capsys.readouterr().err


def test_main_without_blocks_fails(tmp_path):
    p = tmp_path / "empty.txt"
    p.write_text("no blocks\n", encoding="utf-8")
    assert pp.main([str(p)]) == 1


# ---- v=2 (R4: partial display updates) -----------------------------------------------------------

def block2(seq, win_ms, wr, full, part, skip, tx, nbytes):
    return block(seq, win_ms, 180, 60, 3, 0, "100/20/40", "50/800/1000", wr, 12, "1800/3072").replace(
        " v=1 ", " v=2 ").replace(
        " disp_bytes=51800 ",
        f" disp_full={full} disp_part={part} disp_skip={skip} disp_tx={tx} disp_bytes={nbytes} ")


# One minute riding: 2 whole-panel frames (4 writes of 2 pages each: 1072 B, 8 transactions) and
# 50 rectangles of 67 B (2 transactions), with 150 us of driver time per transaction.
WHOLE_US = (1072 * 9 + 8 * 2) / 0.4 + 8 * 150
RECT_US = (67 * 9 + 2 * 2) / 0.4 + 2 * 150
AVG_US = round((2 * WHOLE_US + 50 * RECT_US) / 52)
V2 = block2(2, 60000, f"52/{round(RECT_US)}/{AVG_US}/{round(WHOLE_US)}",
            f"2/{round(WHOLE_US)}/{round(WHOLE_US)}/{round(WHOLE_US)}", 50, 1, 2 * 8 + 50 * 2, 2 * 1072 + 50 * 67)


def test_v2_blocks_parse_with_their_new_keys():
    blocks, warnings = quiet(B1 + V2)
    assert warnings == []
    b = blocks[1]
    assert b["v"] == 2
    assert b["disp_full"][0] == 2 and len(b["disp_full"]) == 4
    assert (b["disp_part"], b["disp_skip"], b["disp_tx"]) == (50, 1, 116)


def test_disp_full_needs_four_parts():
    blocks, warnings = quiet(V2.replace("disp_full=2/", "disp_full="))
    assert blocks == [] and "disp_full" in warnings[0]


def test_display_summary_derives_bus_time_and_the_time_per_transaction():
    blocks, _ = quiet(V2)
    d = pp.summarize(blocks)["display"]
    assert (d["frames_sent"], d["full"], d["partial"], d["skipped"]) == (52, 2, 50, 1)
    assert d["bytes_per_frame"] == pytest.approx((2 * 1072 + 50 * 67) / 52)
    # The average is rounded to whole microseconds in the block: within 52 us over the window.
    assert d["per_transaction_us"] == pytest.approx(150, abs=1)
    assert d["bus_active_s_per_hour"] == pytest.approx((2 * WHOLE_US + 50 * RECT_US) / 1e6 * 60, rel=1e-3)
    assert d["wire_s_per_hour"] < d["bus_active_s_per_hour"]


def test_v1_blocks_have_no_display_summary_and_still_parse():
    blocks, _ = quiet(CONSOLE)
    assert "display" not in pp.summarize(blocks[1:])


def test_table_and_ledger_show_the_display_summary(tmp_path, capsys):
    p = tmp_path / "console.txt"
    p.write_text(B1 + V2 + V2.replace("seq=2", "seq=3"), encoding="utf-8")
    assert pp.main([str(p)]) == 0
    out = capsys.readouterr().out
    assert "driver time per I2C transaction" in out and "s/hour" in out
    assert pp.main([str(p), "--ledger"]) == 0
    rows = capsys.readouterr().out.splitlines()
    assert any(r.startswith("| driver time per I2C transaction | 150 us") for r in rows)
    assert all(r.count(" | ") == 3 for r in rows)
