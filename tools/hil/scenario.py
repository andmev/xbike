#!/usr/bin/env python3
"""Pulse-train scenarios for the Xbike hardware-in-the-loop bench (Python 3.9, standard library only).

A scenario is a strictly increasing list of pulse times in ticks of 1/32768 s, relative to the start of the run
(one pulse = one crank revolution when pulses_per_rev = 1). The file format is the same as
firmware/core/test/data/coast/*.csv: an optional '#' comment line, then one tick value per line.

Besides the pulse times a scenario knows its *steady segments*: ranges of pulses (0-based, inclusive) whose
intervals all correspond to one constant cadence. Only inside those the bench checks cadence and power.

Usage:  scenario.py <name> [options] --out FILE      (names: steady ramp stopstart jitter long coast)
"""
import argparse
import bisect
import random
import sys
from typing import List, NamedTuple, Optional, Sequence

TICK_HZ = 32768
MIN_GAP_TICKS = 700  # 21 ms: the generator's default 20 ms pulse needs a gap longer than the pulse


class Segment(NamedTuple):
    first: int  # index of the first pulse of the segment
    last: int  # index of the last pulse of the segment (inclusive)
    rpm: float  # constant cadence of every interval inside [first, last]


class Scenario:
    def __init__(self, name: str, ticks: Sequence[int], segments: Optional[Sequence[Segment]] = None,
                 description: str = ""):
        self.name = name
        self.ticks = list(ticks)
        self.segments = list(segments or [])
        self.description = description
        validate_ticks(self.ticks)

    @property
    def n_pulses(self) -> int:
        return len(self.ticks)

    @property
    def duration_s(self) -> float:
        return self.ticks[-1] / TICK_HZ if self.ticks else 0.0

    def write(self, path: str) -> None:
        write_ticks(path, self.ticks, "scenario=%s pulses=%d %s" % (self.name, self.n_pulses, self.description))


# ---------------------------------------------------------------- file format

def validate_ticks(ticks: Sequence[int]) -> None:
    prev = None
    for i, t in enumerate(ticks):
        if not isinstance(t, int) or isinstance(t, bool) or t < 0 or t > 0xFFFFFFFF:
            raise ValueError("pulse %d: %r is not a uint32 tick value" % (i, t))
        if prev is not None and t <= prev:
            raise ValueError("pulse %d: %d is not greater than the previous %d" % (i, t, prev))
        prev = t


def format_ticks(ticks: Sequence[int], comment: str = "") -> str:
    validate_ticks(ticks)
    head = "# %s\n" % comment if comment else ""
    return head + "".join("%d\n" % t for t in ticks)


def parse_ticks(text: str) -> List[int]:
    ticks = []
    for n, line in enumerate(text.splitlines(), 1):
        s = line.strip()
        if not s or s.startswith("#"):
            continue
        try:
            ticks.append(int(s))
        except ValueError:
            raise ValueError("line %d: %r is not an integer" % (n, s))
    validate_ticks(ticks)
    return ticks


def write_ticks(path: str, ticks: Sequence[int], comment: str = "") -> None:
    with open(path, "w") as f:
        f.write(format_ticks(ticks, comment))


def read_ticks(path: str) -> List[int]:
    with open(path) as f:
        return parse_ticks(f.read())


# ---------------------------------------------------------------- builder

def interval_ticks(rpm: float, pulses_per_rev: int = 1) -> float:
    if rpm <= 0:
        raise ValueError("rpm must be positive")
    return 60.0 * TICK_HZ / (rpm * pulses_per_rev)


class Builder:
    """Accumulates pulses block by block. The interval *into* each pulse belongs to the block that adds it."""

    def __init__(self, start_tick: int = 0, pulses_per_rev: int = 1):
        self.ppr = pulses_per_rev
        self.t = float(start_tick)
        self.ticks: List[int] = []
        self.segments: List[Segment] = []
        self._first = True
        self._start = start_tick

    def _emit(self, step: float) -> None:
        if self._first:
            self._first = False  # the very first pulse sits at start_tick
        else:
            self.t += step
        self.ticks.append(int(round(self.t)))

    def steady(self, rpm: float, n: int) -> "Builder":
        first = len(self.ticks)
        step = interval_ticks(rpm, self.ppr)
        for _ in range(n):
            self._emit(step)
        if n >= 2:
            self.segments.append(Segment(first, first + n - 1, rpm))
        return self

    def ramp(self, rpm_from: float, rpm_to: float, n: int) -> "Builder":
        """n pulses whose instantaneous cadence moves linearly from rpm_from to rpm_to (not a steady segment)."""
        for i in range(n):
            frac = (i + 1) / n
            self._emit(interval_ticks(rpm_from + (rpm_to - rpm_from) * frac, self.ppr))
        return self

    def pause(self, seconds: float) -> "Builder":
        """Stop pedalling: the next pulse comes `seconds` after the previous one (a pulse that is in no segment)."""
        self._emit(seconds * TICK_HZ)
        return self

    def jitter(self, rpm: float, n: int, percent: float, rng: random.Random) -> "Builder":
        step = interval_ticks(rpm, self.ppr)
        for _ in range(n):
            self._emit(step * (1.0 + rng.uniform(-percent, percent) / 100.0))
        return self

    def build(self, name: str, description: str = "") -> Scenario:
        return Scenario(name, self.ticks, self.segments, description)


# ---------------------------------------------------------------- the scenarios

def steady(rpm: float = 80.0, revs: int = 200, pulses_per_rev: int = 1) -> Scenario:
    return Builder(pulses_per_rev=pulses_per_rev).steady(rpm, revs).build(
        "steady", "rpm=%g revs=%d" % (rpm, revs))


def ramp(rpm_from: float = 40.0, rpm_to: float = 120.0, revs: int = 200, hold: int = 30) -> Scenario:
    """Hold at rpm_from, ramp to rpm_to, hold there."""
    b = Builder().steady(rpm_from, hold).ramp(rpm_from, rpm_to, revs).steady(rpm_to, hold)
    return b.build("ramp", "from=%g to=%g revs=%d hold=%d" % (rpm_from, rpm_to, revs, hold))


def stop_start(rpm: float = 80.0, revs_each: int = 60, pauses_s: Sequence[float] = (12.0, 40.0, 5.0)) -> Scenario:
    """Pedal, stop for a while, pedal again... one run of `revs_each` revolutions before and after each pause."""
    b = Builder().steady(rpm, revs_each)
    for p in pauses_s:
        b.pause(p)
        b.steady(rpm, revs_each)
    return b.build("stopstart", "rpm=%g revs_each=%d pauses=%s" % (rpm, revs_each, list(pauses_s)))


def jittered(rpm: float = 80.0, revs: int = 300, percent: float = 5.0, seed: int = 1) -> Scenario:
    """Each interval is the nominal one times a random factor within +-percent. No steady segment."""
    b = Builder().jitter(rpm, revs, percent, random.Random(seed))
    return b.build("jitter", "rpm=%g revs=%d percent=%g seed=%d" % (rpm, revs, percent, seed))


def from_coast_file(path: str) -> Scenario:
    ticks = read_ticks(path)
    return Scenario("coast", ticks, [], "replay of %s" % path)


LONG_PLATEAUS = (60, 75, 90, 105, 120, 90, 70, 50, 85, 100)


def long_varying(revs: int = 10000, plateau: int = 80, ramp_len: int = 20, pause_every: int = 1000,
                 pause_s: float = 20.0) -> Scenario:
    """`revs` revolutions: constant-cadence plateaus joined by ramps, a pause every `pause_every` revolutions."""
    b = Builder()
    i = 0
    while len(b.ticks) < revs:
        rpm = LONG_PLATEAUS[i % len(LONG_PLATEAUS)]
        prev = LONG_PLATEAUS[(i - 1) % len(LONG_PLATEAUS)]
        if i > 0:
            if pause_every and len(b.ticks) // pause_every != (len(b.ticks) + plateau) // pause_every:
                b.pause(pause_s)
            b.ramp(prev, rpm, ramp_len)
        b.steady(rpm, plateau)
        i += 1
    cut = revs
    ticks = b.ticks[:cut]
    segs = []
    for s in b.segments:
        if s.first >= cut:
            break
        segs.append(Segment(s.first, min(s.last, cut - 1), s.rpm))
    return Scenario("long", ticks, segs, "revs=%d plateau=%d" % (revs, plateau))


# ---------------------------------------------------------------- expectations

def expected_revs_at(ticks: Sequence[int], t_tick: float) -> int:
    """Cumulative revolutions (pulses) that have happened by time t_tick."""
    return bisect.bisect_right(ticks, t_tick)


def expected_cadence_at(ticks: Sequence[int], t_tick: float, pulses_per_rev: int = 1) -> float:
    """Cadence a receiver would report at t_tick: from the last two pulses before it; 0 before two pulses."""
    k = bisect.bisect_right(ticks, t_tick)
    if k < 2:
        return 0.0
    return 60.0 * TICK_HZ / ((ticks[k - 1] - ticks[k - 2]) * pulses_per_rev)


def expected_interval_cadence(ticks: Sequence[int], i0: int, i1: int, pulses_per_rev: int = 1) -> float:
    """Average cadence between pulse i0 and pulse i1 (0-based, i1 > i0), in rpm."""
    return (i1 - i0) * 60.0 * TICK_HZ / ((ticks[i1] - ticks[i0]) * pulses_per_rev)


def segment_of(segments: Sequence[Segment], i0: int, i1: int) -> Optional[Segment]:
    """The steady segment that contains both pulses i0 and i1, if any."""
    for s in segments:
        if s.first <= i0 and i1 <= s.last:
            return s
    return None


# ---------------------------------------------------------------- command line

def build_named(name: str, args: argparse.Namespace) -> Scenario:
    if name == "steady":
        return steady(args.rpm, args.revs)
    if name == "ramp":
        return ramp(args.rpm_from, args.rpm_to, args.revs)
    if name == "stopstart":
        return stop_start(args.rpm, args.revs)
    if name == "jitter":
        return jittered(args.rpm, args.revs, args.percent, args.seed)
    if name == "long":
        return long_varying(args.revs)
    if name == "coast":
        if not args.file:
            raise SystemExit("coast needs --file <coast_*.csv>")
        return from_coast_file(args.file)
    if name == "file":
        if not args.file:
            raise SystemExit("file needs --file <ticks file>")
        return Scenario("file", read_ticks(args.file), [], "replay of %s" % args.file)
    raise SystemExit("unknown scenario %r" % name)


def add_scenario_args(p: argparse.ArgumentParser) -> None:
    p.add_argument("--rpm", type=float, default=80.0, help="cadence (steady, stopstart, jitter)")
    p.add_argument("--rpm-from", type=float, default=40.0, help="ramp start cadence")
    p.add_argument("--rpm-to", type=float, default=120.0, help="ramp end cadence")
    p.add_argument("--revs", type=int, default=None,
                   help="revolutions (steady 200, ramp 200, stopstart 60 per block, jitter 300, long 10000)")
    p.add_argument("--percent", type=float, default=5.0, help="jitter, +- percent of each interval")
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--file", help="ticks file for the coast / file scenarios")


def apply_default_revs(name: str, args: argparse.Namespace) -> None:
    if args.revs is None:
        args.revs = {"steady": 200, "ramp": 200, "stopstart": 60, "jitter": 300, "long": 10000}.get(name, 0)


def main(argv: Optional[Sequence[str]] = None) -> int:
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    p.add_argument("name", choices=["steady", "ramp", "stopstart", "jitter", "long", "coast", "file"])
    add_scenario_args(p)
    p.add_argument("--out", help="write the tick list here (default: print a summary only)")
    args = p.parse_args(argv)
    apply_default_revs(args.name, args)
    sc = build_named(args.name, args)
    if args.out:
        sc.write(args.out)
    print("%s: %d pulses, %.1f s, %d steady segments%s" % (
        sc.name, sc.n_pulses, sc.duration_s, len(sc.segments), ", written to " + args.out if args.out else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
