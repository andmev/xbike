"""Pure comparison of what the bridge reported over Bluetooth with the pulses the generator sent.

Python 3.9, standard library only. No I/O here: feed it the parsed notification log (the JSON lines that
xbike_check prints) and the scenario; get a Report back. Tested with synthetic logs in tests/.

Notification record (one dict per line of xbike_check output; only these keys are used):
    {"t": <host epoch seconds>, "char": "2A5B" | "2A63" | "2A19", "hex": "<raw bytes, hex>"}
Everything else (decoded fields, cadence) in the log is informational; the raw bytes are decoded again here.

What is checked
  * revolutions: the bridge's cumulative crank revolutions (CSC and CPS separately, uint16 wrap handled)
    must have grown by exactly pulses_sent / pulses_per_rev since the baseline. Not one more, not one less.
  * cadence: between two consecutive notifications inside a steady segment of the scenario, the cadence a
    collector computes (delta revs * 1024 * 60 / delta event time, wrap-safe) is within +-1 rpm of the sent one.
  * power (only when a function level->watts is given): the power in notifications inside steady segments
    is within +-1 W of the expected one.
A duplicated notification (identical bytes twice in a row) is ignored and counted. A dropped notification is
fine for cadence (the deltas still add up) and only fails the revolution check if it was the last one.
"""
import bisect
from typing import Callable, List, NamedTuple, Optional, Sequence

from scenario import Segment, expected_interval_cadence, segment_of

CSC_MEASUREMENT = "2A5B"
CPS_MEASUREMENT = "2A63"
BATTERY_LEVEL = "2A19"


# ---------------------------------------------------------------- packet decoding

def le16(b: bytes, i: int) -> int:
    return b[i] | (b[i + 1] << 8)


def le32(b: bytes, i: int) -> int:
    return b[i] | (b[i + 1] << 8) | (b[i + 2] << 16) | (b[i + 3] << 24)


class Crank(NamedTuple):
    revs: int  # cumulative crank revolutions, uint16
    evt: int  # last crank event time, 1/1024 s, uint16
    power: Optional[int]  # watts (CPS only)


def decode_csc(raw: bytes) -> Optional[Crank]:
    """CSC Measurement: flags u8 (bit0 wheel data, bit1 crank data), then the data. None if no crank data."""
    if len(raw) < 1:
        return None
    flags = raw[0]
    i = 1
    if flags & 0x01:
        i += 6  # u32 wheel revolutions + u16 wheel event time
    if flags & 0x02 and len(raw) >= i + 4:
        return Crank(le16(raw, i), le16(raw, i + 2), None)
    return None


def decode_cps(raw: bytes) -> Optional[Crank]:
    """Cycling Power Measurement: flags u16, power s16, optional fields in flag order. None if no crank data."""
    if len(raw) < 4:
        return None
    flags = le16(raw, 0)
    power = le16(raw, 2)
    if power >= 0x8000:
        power -= 0x10000
    i = 4
    if flags & 0x0001:
        i += 1  # pedal power balance
    if flags & 0x0004:
        i += 2  # accumulated torque
    if flags & 0x0010:
        i += 6  # wheel revolution data
    if flags & 0x0020 and len(raw) >= i + 4:
        return Crank(le16(raw, i), le16(raw, i + 2), power)
    return None


def collector_cadence(prev: Crank, now: Crank) -> Optional[float]:
    """Cadence like a collector: uint16 wrap-safe deltas; None if no time passed or no revolution happened."""
    d_revs = (now.revs - prev.revs) & 0xFFFF
    d_time = (now.evt - prev.evt) & 0xFFFF
    if d_time == 0:
        return None
    return d_revs * 1024.0 * 60.0 / d_time


# ---------------------------------------------------------------- report

class Check(NamedTuple):
    name: str
    ok: bool
    detail: str


class Report:
    def __init__(self) -> None:
        self.checks: List[Check] = []
        self.info: List[str] = []

    @property
    def ok(self) -> bool:
        return all(c.ok for c in self.checks)

    def add(self, name: str, ok: bool, detail: str) -> None:
        self.checks.append(Check(name, ok, detail))

    def format(self) -> str:
        lines = []
        for c in self.checks:
            lines.append("%s  %s: %s" % ("PASS" if c.ok else "FAIL", c.name, c.detail))
        lines.extend("info  " + i for i in self.info)
        lines.append("RESULT: " + ("PASS" if self.ok else "FAIL"))
        return "\n".join(lines)


# ---------------------------------------------------------------- the comparison

class Series(NamedTuple):
    t: List[float]
    crank: List[Crank]
    duplicates: int


def _series(notifs: Sequence[dict], char: str) -> Series:
    ts: List[float] = []
    cr: List[Crank] = []
    dups = 0
    last_raw = None
    for n in notifs:
        if str(n.get("char", "")).upper() != char:
            continue
        try:
            raw = bytes.fromhex(str(n["hex"]).replace(" ", ""))
        except (KeyError, ValueError):
            continue
        c = decode_csc(raw) if char == CSC_MEASUREMENT else decode_cps(raw)
        if c is None:
            continue
        if raw == last_raw:
            dups += 1
            continue
        last_raw = raw
        ts.append(float(n.get("t", 0.0)))
        cr.append(c)
    return Series(ts, cr, dups)


def _unwrap(revs: Sequence[int], base: int) -> List[int]:
    """Cumulative revolutions relative to `base`, following uint16 wrap-around. A step of 32768 or more in
    one notification is treated as a step backwards (the counter must never go back)."""
    out = []
    prev = base & 0xFFFF
    acc = 0
    for r in revs:
        d = (r - prev) & 0xFFFF
        if d >= 0x8000:
            d -= 0x10000
        acc += d
        out.append(acc)
        prev = r
    return out


def compare(notifs: Sequence[dict], ticks: Sequence[int], segments: Sequence[Segment] = (), *,
            pulses_per_rev: int = 1, t_run: Optional[float] = None, start_revs: Optional[int] = None,
            cadence_tol_rpm: float = 1.0, power_fn: Optional[Callable[[float], float]] = None,
            power_tol_w: float = 1.0, settle_pulses: int = 3) -> Report:
    """Compare the notification log with the scenario.

    t_run: host time (same clock as the log's "t") at which the generator was started. The last notification
        before it gives the revolution counter's starting value.
    start_revs: starting counter value to use when the log has no notification before t_run (a freshly reset
        bridge starts at 0).
    """
    rep = Report()
    n_pulses = len(ticks)
    expected_revs = n_pulses // pulses_per_rev
    rep.info.append("pulses sent: %d, pulses per revolution: %d, expected revolutions: %d" % (
        n_pulses, pulses_per_rev, expected_revs))

    for char, label in ((CSC_MEASUREMENT, "CSC"), (CPS_MEASUREMENT, "CPS")):
        s = _series(notifs, char)
        if s.duplicates:
            rep.info.append("%s: %d duplicated notification(s) ignored" % (label, s.duplicates))
        if not s.crank:
            rep.add("%s revolutions" % label, False, "no %s notifications with crank data received" % label)
            continue

        # baseline: counter value before the run
        base: Optional[int] = None
        first_run_idx = 0
        if t_run is not None:
            before = bisect.bisect_left(s.t, t_run)
            if before > 0:
                base = s.crank[before - 1].revs
                first_run_idx = before
        if base is None:
            if start_revs is None:
                rep.add("%s revolutions" % label, False,
                        "no notification before the run and no start value given: cannot tell how many "
                        "revolutions were counted (reset the bridge and use --start-revs 0)")
                continue
            base = start_revs & 0xFFFF
        run_crank = s.crank[first_run_idx:]
        run_t = s.t[first_run_idx:]
        if not run_crank:
            rep.add("%s revolutions" % label, False, "no %s notification after the run started" % label)
            continue

        cum = _unwrap([c.revs for c in run_crank], base)
        went_back = [i for i in range(1, len(cum)) if cum[i] < cum[i - 1]]
        if cum and cum[0] < 0:
            went_back.append(0)
        final = cum[-1]
        diff = final - expected_revs
        if diff == 0 and not went_back:
            rep.add("%s revolutions" % label, True, "%d counted, %d sent (exact)" % (final, expected_revs))
        elif went_back:
            rep.add("%s revolutions" % label, False,
                    "counter went backwards at notification(s) %s" % went_back[:5])
        else:
            rep.add("%s revolutions" % label, False, "%d counted, %d sent: %s %d" % (
                final, expected_revs, "EXTRA" if diff > 0 else "LOST", abs(diff)))
        over = max(cum) - expected_revs
        if over > 0 and diff <= 0:
            rep.add("%s no extra revolutions" % label, False, "counter peaked %d above the number sent" % over)

        # cadence (and power) inside steady segments
        if segments:
            _check_cadence(rep, label, run_crank, cum, ticks, segments, pulses_per_rev, cadence_tol_rpm,
                           power_fn if char == CPS_MEASUREMENT else None, power_tol_w, settle_pulses)

    bat = _battery(notifs)
    if bat:
        rep.add("battery", all(0 <= b <= 100 for b in bat),
                "%d notification(s), last %d %%" % (len(bat), bat[-1]))
    return rep


def battery_levels(events: Sequence[dict]) -> List[int]:
    """Every battery percentage in an xbike_check log: the value read at connect time and the notifications.

    A log can say {"event":"subscribed","battery":false} (the subscription was not active yet when the
    event was written) and still hold battery values; the values are what counts.
    """
    return _battery(events)


def _battery(notifs: Sequence[dict]) -> List[int]:
    out = []
    for n in notifs:
        if str(n.get("char", "")).upper() == BATTERY_LEVEL:
            try:
                raw = bytes.fromhex(str(n["hex"]).replace(" ", ""))
            except (KeyError, ValueError):
                continue
            if raw:
                out.append(raw[0])
    return out


def _check_cadence(rep: Report, label: str, crank: Sequence[Crank], cum: Sequence[int], ticks: Sequence[int],
                   segments: Sequence[Segment], ppr: int, tol: float,
                   power_fn: Optional[Callable[[float], float]], power_tol: float, settle: int) -> None:
    n = len(ticks)
    checked = 0
    worst = 0.0
    bad: List[str] = []
    p_checked = 0
    p_worst = 0.0
    p_bad: List[str] = []
    for k in range(1, len(crank)):
        a, b = cum[k - 1], cum[k]  # revolutions counted after notification k-1 and k
        if b <= a or a < 1 or b > n // ppr:
            continue
        i0, i1 = a * ppr - 1, b * ppr - 1  # pulses that completed revolution a and b
        seg = segment_of(segments, i0, i1)
        if seg is None:
            continue
        measured = collector_cadence(crank[k - 1], crank[k])
        if measured is None:
            continue
        expected = expected_interval_cadence(ticks, i0, i1, ppr)
        err = abs(measured - expected)
        checked += 1
        worst = max(worst, err)
        if err > tol:
            bad.append("rev %d->%d: %.2f rpm, expected %.2f" % (a, b, measured, expected))
        if power_fn is not None and i0 >= seg.first + settle:
            p = crank[k].power
            exp_w = power_fn(seg.rpm)
            p_checked += 1
            perr = abs(p - exp_w)
            p_worst = max(p_worst, perr)
            if perr > power_tol:
                p_bad.append("rev %d: %d W, expected %.1f W at %g rpm" % (b, p, exp_w, seg.rpm))
    if checked == 0:
        rep.add("%s cadence" % label, False, "no notification pair inside a steady segment to check")
    elif bad:
        rep.add("%s cadence" % label, False, "%d of %d intervals off by more than %.1f rpm (worst %.2f); e.g. %s" % (
            len(bad), checked, tol, worst, bad[0]))
    else:
        rep.add("%s cadence" % label, True, "%d intervals checked, worst error %.2f rpm (limit %.1f)" % (
            checked, worst, tol))
    if power_fn is not None:
        if p_checked == 0:
            rep.add("power", False, "no notification inside a steady segment to check")
        elif p_bad:
            rep.add("power", False, "%d of %d off by more than %.1f W (worst %.2f); e.g. %s" % (
                len(p_bad), p_checked, power_tol, p_worst, p_bad[0]))
        else:
            rep.add("power", True, "%d notifications checked, worst error %.2f W (limit %.1f)" % (
                p_checked, p_worst, power_tol))
