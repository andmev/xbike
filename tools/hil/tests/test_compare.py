import struct

import pytest

import compare as cmp
import scenario as sc

T_RUN = 1000.0


def csc(revs, evt):
    return struct.pack("<BHH", 0x02, revs & 0xFFFF, evt & 0xFFFF).hex()


def cps(power, revs, evt):
    return struct.pack("<HhHH", 0x0020, power, revs & 0xFFFF, evt & 0xFFFF).hex()


def evt_of(tick):
    return round(tick * 1024 / 32768)


def make_log(ticks, start=0, power=0, with_baseline=True, evt_scale=1.0, skip=(), dup=()):
    """Notifications as a perfect bridge sends them: one CSC and one CPS per pulse (plus a baseline one)."""
    log = []
    if with_baseline:
        log.append({"t": T_RUN - 1, "char": "2A5B", "hex": csc(start, 0)})
        log.append({"t": T_RUN - 1, "char": "2A63", "hex": cps(0, start, 0)})
    for k, tick in enumerate(ticks, 1):
        t = T_RUN + 0.1 + tick / 32768
        e = round(evt_of(tick) * evt_scale)
        if k in skip:
            continue
        for _ in range(2 if k in dup else 1):
            log.append({"t": t, "char": "2A5B", "hex": csc(start + k, e)})
            log.append({"t": t, "char": "2A63", "hex": cps(power, start + k, e)})
    return log


def run(log, s, **kw):
    return cmp.compare(log, s.ticks, s.segments, t_run=T_RUN, **kw)


def names(rep, ok):
    return [c.name for c in rep.checks if c.ok == ok]


# ---- decoding

def test_decode_csc_and_cps():
    assert cmp.decode_csc(bytes.fromhex("0205001004")) == cmp.Crank(5, 0x0410, None)
    assert cmp.decode_cps(bytes.fromhex(cps(-3, 7, 9))) == cmp.Crank(7, 9, -3)
    assert cmp.decode_csc(bytes.fromhex("01aabbccddeeff")) is None  # wheel data only
    assert cmp.decode_csc(b"") is None
    assert cmp.decode_cps(b"\x20\x00") is None
    # wheel + crank in CSC: the crank fields come after 6 wheel bytes
    assert cmp.decode_csc(bytes([0x03, 1, 0, 0, 0, 2, 0, 9, 0, 8, 0])) == cmp.Crank(9, 8, None)
    # CPS with pedal balance (1 byte) and accumulated torque (2 bytes) before the crank data
    raw = struct.pack("<HhBHHH", 0x0001 | 0x0004 | 0x0020, 120, 50, 77, 11, 22)
    assert cmp.decode_cps(raw) == cmp.Crank(11, 22, 120)


def test_collector_cadence_wraps():
    assert cmp.collector_cadence(cmp.Crank(10, 0, None), cmp.Crank(11, 1024, None)) == pytest.approx(60.0)
    assert cmp.collector_cadence(cmp.Crank(65535, 65000, None), cmp.Crank(1, 600, None)) == \
        pytest.approx(2 * 1024 * 60 / 1136)
    assert cmp.collector_cadence(cmp.Crank(3, 10, None), cmp.Crank(3, 10, None)) is None


# ---- perfect bridge

def test_perfect_steady_run_passes():
    s = sc.steady(80, 200)
    rep = run(make_log(s.ticks), s)
    assert rep.ok, rep.format()
    assert "CSC revolutions" in names(rep, True) and "CPS cadence" in names(rep, True)
    assert "RESULT: PASS" in rep.format()


@pytest.mark.parametrize("make", [
    lambda: sc.ramp(40, 120, 100, 20),
    lambda: sc.stop_start(60, 25, (8, 20)),
    lambda: sc.jittered(80, 100, 5),
    lambda: sc.long_varying(600),
])
def test_perfect_bridge_passes_every_scenario(make):
    s = make()
    rep = run(make_log(s.ticks), s)
    failed = [c for c in rep.checks if not c.ok]
    # jitter has no steady segment: its cadence cannot be checked and is not asked for
    assert not failed, rep.format()


def test_uint16_wrap_of_revolutions_and_event_time():
    s = sc.steady(60, 150)  # 150 s: the 1/1024 s event time wraps twice
    log = make_log(s.ticks, start=65500)  # revolutions wrap after 36
    rep = run(log, s)
    assert rep.ok, rep.format()
    assert "CSC revolutions" in names(rep, True)


def test_fresh_bridge_without_baseline_notification_needs_start_value():
    s = sc.steady(80, 50)
    log = make_log(s.ticks, with_baseline=False)
    rep = run(log, s)
    assert not rep.ok
    assert "--start-revs" in rep.format()
    rep = run(log, s, start_revs=0)
    assert rep.ok, rep.format()


# ---- faults

def test_dropped_middle_notification_still_passes():
    s = sc.steady(80, 100)
    rep = run(make_log(s.ticks, skip={40}), s)
    assert rep.ok, rep.format()


def test_dropped_last_notification_is_a_lost_revolution():
    s = sc.steady(80, 100)
    rep = run(make_log(s.ticks, skip={100}), s)
    assert not rep.ok
    assert any("LOST 1" in c.detail for c in rep.checks)


def test_duplicated_notification_is_ignored_and_reported():
    s = sc.steady(80, 100)
    rep = run(make_log(s.ticks, dup={10, 99}), s)
    assert rep.ok, rep.format()
    assert any("duplicated" in i for i in rep.info)


def test_extra_revolution_fails():
    s = sc.steady(80, 100)
    log = make_log(s.ticks)
    extra_t = T_RUN + 5000
    log.append({"t": extra_t, "char": "2A5B", "hex": csc(101, evt_of(s.ticks[-1]) + 700)})
    log.append({"t": extra_t, "char": "2A63", "hex": cps(0, 101, evt_of(s.ticks[-1]) + 700)})
    rep = run(log, s)
    assert not rep.ok
    assert any("EXTRA 1" in c.detail for c in rep.checks)


def test_counter_going_backwards_fails():
    s = sc.steady(80, 50)
    log = make_log(s.ticks)
    log.append({"t": T_RUN + 9999, "char": "2A5B", "hex": csc(40, 5)})
    rep = run(log, s)
    assert not rep.ok
    assert any("backwards" in c.detail or "LOST" in c.detail for c in rep.checks)


def test_cadence_error_beyond_one_rpm_fails():
    s = sc.steady(80, 100)
    rep = run(make_log(s.ticks, evt_scale=1.02), s)  # 2 % slow ticks = about 1.6 rpm
    assert not rep.ok
    assert "CSC cadence" in names(rep, False)
    rep = run(make_log(s.ticks, evt_scale=1.005), s)  # 0.4 rpm
    assert rep.ok, rep.format()


def test_cadence_is_not_checked_outside_steady_segments():
    s = sc.ramp(40, 120, 100, 20)
    rep = run(make_log(s.ticks, evt_scale=1.05), s)
    # revolutions are exact; cadence only inside the two holds, where 5 % error is caught
    assert "CSC revolutions" in names(rep, True)
    assert "CSC cadence" in names(rep, False)
    j = sc.jittered(80, 100, 5)
    rep = run(make_log(j.ticks, evt_scale=1.05), j)
    assert rep.ok  # no steady segment: nothing to check besides the count


def test_missing_cps_notifications_fail():
    s = sc.steady(80, 20)
    log = [n for n in make_log(s.ticks) if n["char"] == "2A5B"]
    rep = run(log, s)
    assert not rep.ok
    assert "CPS revolutions" in names(rep, False)


def test_empty_log_fails():
    s = sc.steady(80, 20)
    rep = run([], s)
    assert not rep.ok and len(rep.checks) == 2


# ---- power

def test_power_within_one_watt_passes_and_outside_fails():
    s = sc.steady(80, 100)
    fn = lambda rpm: 100.0 + (rpm - 80) * 0.5  # noqa: E731
    assert run(make_log(s.ticks, power=100), s, power_fn=fn).ok
    assert run(make_log(s.ticks, power=101), s, power_fn=fn).ok
    rep = run(make_log(s.ticks, power=103), s, power_fn=fn)
    assert not rep.ok and "power" in names(rep, False)


def test_power_not_checked_without_a_function():
    s = sc.steady(80, 100)
    assert run(make_log(s.ticks, power=999), s).ok


# ---- other

def test_pulses_per_rev_two():
    s = sc.steady(60, 40, pulses_per_rev=2)  # 40 pulses = 20 revolutions
    log = []
    log.append({"t": T_RUN - 1, "char": "2A5B", "hex": csc(0, 0)})
    log.append({"t": T_RUN - 1, "char": "2A63", "hex": cps(0, 0, 0)})
    for k in range(2, 41, 2):
        t = T_RUN + 1 + k
        e = evt_of(s.ticks[k - 1])
        log.append({"t": t, "char": "2A5B", "hex": csc(k // 2, e)})
        log.append({"t": t, "char": "2A63", "hex": cps(0, k // 2, e)})
    rep = cmp.compare(log, s.ticks, s.segments, pulses_per_rev=2, t_run=T_RUN)
    assert rep.ok, rep.format()


def test_battery_level_reported():
    s = sc.steady(80, 20)
    log = make_log(s.ticks) + [{"t": T_RUN, "char": "2A19", "hex": "5a"}]
    rep = run(log, s)
    assert rep.ok
    assert any(c.name == "battery" and "90" in c.detail for c in rep.checks)
    bad = make_log(s.ticks) + [{"t": T_RUN, "char": "2A19", "hex": "ff"}]
    assert not run(bad, s).ok


def test_garbage_lines_are_ignored():
    s = sc.steady(80, 20)
    log = make_log(s.ticks) + [{"event": "connected"}, {"char": "2A5B", "hex": "zz"}, {"char": "2A5B"}]
    assert run(log, s).ok


def test_battery_levels_come_from_records_not_from_the_subscribed_flag():
    events = [
        {"event": "connected", "t": 1.0},
        {"char": "2A19", "hex": "5a", "battery": 90, "t": 1.1},        # the value read at connect time
        {"event": "subscribed", "battery": False, "t": 1.2},           # the old tool wrote false here
        {"char": "2A5B", "hex": "02", "t": 2.0},
        {"char": "2a19", "hex": "59", "battery": 89, "t": 3.0},         # a notification
        {"char": "2A19", "hex": "", "t": 4.0},                          # empty value: ignored
        {"char": "2A19", "hex": "zz", "t": 5.0},                        # garbage: ignored
    ]
    assert cmp.battery_levels(events) == [90, 89]
    assert cmp.battery_levels([{"event": "subscribed", "battery": True}]) == []
