"""Tests for tools/fw/parse_perf.py: the console `perf:` blocks of CONFIG_XBIKE_PERF_STATS."""
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import parse_perf as pp  # noqa: E402

# Two full windows as the bench prints them (printk lines, CRLF from the USB console, noise between).
CONSOLE = (
    "*** Booting nRF Connect SDK ***\r\n"
    "perf: seq=1 v=1 up=10 win_ms=10000 ev=5 cmd=7 tick_p=0 tick_d=1 qhw=1 lost_total=0\r\n"
    "perf: seq=1 h_boot=1/900/900 exec=5/10/40\r\n"
    "[00:00:20.000,000] <inf> xbike_app: reed fake: phase pedalling 60 rpm for 60 s\r\n"
    "perf: seq=2 v=1 up=70 win_ms=60000 ev=180 cmd=120 tick_p=60 tick_d=2 qhw=3 lost_total=0\r\n"
    "perf: seq=2 h_reed=100/20/40 h_tick=60/100/300 exec=180/15/400\r\n"
    "perf: seq=2 reed_lat=100/35/91 btn_frame=1/120000/120000 render=50/800/1000 frames=50 render_mismatch=0\r\n"
    "perf: seq=2 disp_wr=50/23000/23300/24000 disp_bytes=51800 disp_err=0 panel_on_ms=50000 "
    "panel_off_ms=10000 cpu_pm=12 stk_app=1800/3072 stk_disp=900/2048\r\n"
    "perf: seq=3 v=1 up=130 win_ms=30000 ev=90 cmd=60 tick_p=30 tick_d=1 qhw=5 lost_total=2\r\n"
    "perf: seq=3 h_reed=300/40/80 h_tick=30/100/200\r\n"
    "perf: seq=3 reed_lat=300/30/61 render=30/900/1200 frames=30 render_mismatch=0\r\n"
    "perf: seq=3 disp_wr=30/22000/23000/25000 disp_bytes=31080 cpu_pm=20 stk_app=1900/3072\r\n"
)


def test_parse_line_values_and_prefix_anywhere():
    d = pp.parse_line("[00:01] <inf> x: perf: seq=4 ev=12 h_tick=3/40/90 bad=1/x junk cpu_pm=-1")
    assert d == {"seq": 4, "ev": 12, "h_tick": [3, 40, 90], "cpu_pm": -1}
    assert pp.parse_line("nothing here") is None
    assert pp.parse_line("perf: ev=1") is None  # no seq: not a block line


def test_parse_text_merges_lines_by_seq():
    blocks = pp.parse_text(CONSOLE)
    assert [b["seq"] for b in blocks] == [1, 2, 3]
    assert blocks[1]["h_reed"] == [100, 20, 40]
    assert blocks[1]["disp_wr"] == [50, 23000, 23300, 24000]
    assert blocks[1]["stk_disp"] == [900, 2048]


def test_a_repeated_seq_after_a_reboot_starts_a_new_block():
    text = CONSOLE + "perf: seq=1 v=1 up=10 win_ms=10000 ev=4\n"
    blocks = pp.parse_text(text)
    assert [b["seq"] for b in blocks] == [1, 2, 3, 1]
    assert blocks[0]["ev"] == 5 and blocks[3]["ev"] == 4


def test_timing_summary_weights_by_count():
    s = pp.summarize(pp.parse_text(CONSOLE)[1:])
    reed = s["timings"]["h_reed"]
    assert reed["n"] == 400
    assert reed["avg"] == pytest.approx((100 * 20 + 300 * 40) / 400)
    assert reed["max"] == 80
    assert reed["avg_spread"] == (20, 40)
    wr = s["timings"]["disp_wr"]
    assert wr["min"] == 22000 and wr["max"] == 25000
    assert wr["avg"] == pytest.approx((50 * 23300 + 30 * 23000) / 80)


def test_rates_are_per_minute_of_window():
    s = pp.summarize(pp.parse_text(CONSOLE)[1:])
    ev = s["rates"]["ev"]
    assert ev["min"] == pytest.approx(180) and ev["max"] == pytest.approx(180)  # 90 in 30 s = 180/min
    assert s["rates"]["tick_p"]["median"] == pytest.approx(60)
    assert s["levels"]["qhw"]["value"] == 5
    assert s["levels"]["lost_total"]["value"] == 2
    assert s["levels"]["cpu_pm"]["median"] == pytest.approx(16)
    assert s["stacks"]["stk_app"] == [1900, 3072]


def test_ledger_rows_have_four_columns():
    rows = pp.ledger_rows(pp.summarize(pp.parse_text(CONSOLE)[1:]), "bench 2 min")
    assert rows
    for r in rows:
        assert r.startswith("| ") and r.endswith(" |")
        assert r.count(" | ") == 3
    assert any("AppCore::handle, reed edge" in r for r in rows)


def test_main_skips_the_first_block_and_prints(tmp_path, capsys):
    p = tmp_path / "console.txt"
    p.write_text(CONSOLE, encoding="utf-8")
    assert pp.main([str(p)]) == 0
    out = capsys.readouterr().out
    assert "2 block(s)" in out
    assert pp.main([str(p), "--ledger", "--skip", "0"]) == 0
    assert "boot" in capsys.readouterr().out
    assert pp.main([str(p), "--json"]) == 0
    assert '"blocks": 2' in capsys.readouterr().out


def test_main_without_blocks_fails(tmp_path):
    p = tmp_path / "empty.txt"
    p.write_text("no blocks\n", encoding="utf-8")
    assert pp.main([str(p)]) == 1
