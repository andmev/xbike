#!/usr/bin/env python3
"""Hardware-in-the-loop run: pulse generator (USB) -> bridge (reed input) -> Bluetooth -> this Mac.

Python 3.9, standard library only. Needs the generator flashed with firmware/out/pulsegen.uf2 and tools/hil/build.sh
done. See tools/hil/README.md.

  run.py steady --rpm 80 --revs 200 --start-revs 0
  run.py coast --file firmware/core/test/data/coast/coast_A_L05_T1.csv
  run.py long --level 8 --bounce
  run.py steady --check-log out/log.jsonl --start-revs 0     (no hardware: re-check a saved log)

Exit code 0 = PASS, 1 = FAIL, 2 = bench problem (no generator, no bridge, protocol error).
"""
import argparse
import glob
import json
import os
import select
import subprocess
import sys
import time
from typing import Callable, List, Optional

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "fw"))

import compare  # noqa: E402
import scenario  # noqa: E402

APP = os.path.join(HERE, "build", "XbikeCheck.app")


class BenchError(Exception):
    pass


# ---------------------------------------------------------------- generator serial port

class Generator:
    """Line protocol over a USB CDC ACM device, plain file I/O (the baud rate is irrelevant for CDC ACM)."""

    def __init__(self, path: str):
        self.path = path
        subprocess.run(["stty", "-f", path, "115200", "raw", "-echo", "-hupcl"], check=False,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        self.buf = b""

    def close(self) -> None:
        os.close(self.fd)

    def _read_available(self, timeout: float) -> None:
        r, _, _ = select.select([self.fd], [], [], timeout)
        if r:
            self.buf += os.read(self.fd, 4096)

    def read_line(self, timeout: float = 5.0) -> str:
        end = time.time() + timeout
        while b"\n" not in self.buf:
            left = end - time.time()
            if left <= 0:
                raise BenchError("generator did not answer within %.0f s" % timeout)
            self._read_available(min(left, 0.2))
        line, self.buf = self.buf.split(b"\n", 1)
        return line.decode("ascii", "replace").strip()

    def write_all(self, data: bytes) -> None:
        """Write everything; while the firmware's receive buffer is full the write blocks (USB flow control),
        so keep reading replies in between to see an early ERR."""
        view = memoryview(data)
        while len(view):
            _, w, _ = select.select([], [self.fd], [], 1.0)
            if w:
                try:
                    n = os.write(self.fd, view[:512])
                except BlockingIOError:
                    continue
                view = view[n:]
            self._read_available(0)
            if b"ERR" in self.buf:
                raise BenchError("generator: " + self.buf.decode("ascii", "replace").strip())

    def command(self, line: str, timeout: float = 5.0) -> str:
        self.write_all((line + "\n").encode("ascii"))
        reply = self.read_line(timeout)
        if not reply.startswith("OK"):
            raise BenchError("%s -> %s" % (line, reply))
        return reply

    def load(self, ticks: List[int]) -> None:
        self.command("LOAD %d" % len(ticks))
        self.write_all("".join("%d\n" % t for t in ticks).encode("ascii"))
        reply = self.read_line(30.0)
        if not reply.startswith("OK LOADED"):
            raise BenchError("LOAD: " + reply)

    def status(self) -> dict:
        reply = self.command("STATUS")
        return dict(kv.split("=", 1) for kv in reply.split()[1:] if "=" in kv)


def find_serial() -> str:
    ports = sorted(glob.glob("/dev/cu.usbmodem*"))
    if not ports:
        raise BenchError("no /dev/cu.usbmodem* device: is the pulse generator plugged in and flashed?")
    if len(ports) > 1:
        raise BenchError("several USB serial devices %s: choose one with --serial" % ports)
    return ports[0]


# ---------------------------------------------------------------- xbike_check

def read_jsonl(path: str) -> List[dict]:
    out = []
    try:
        with open(path) as f:
            for line in f:
                line = line.strip()
                if line.startswith("{"):
                    try:
                        out.append(json.loads(line))
                    except ValueError:
                        pass
    except FileNotFoundError:
        pass
    return out


def start_check(out_file: str, duration: float, name: Optional[str]) -> subprocess.Popen:
    if not os.path.isdir(APP):
        raise BenchError("%s is missing: run tools/hil/build.sh first" % APP)
    if os.path.exists(out_file):
        os.remove(out_file)
    log = out_file + ".stdout"
    args = ["open", "-W", "-n", "--stdout", log, "--stderr", log, APP, "--args",
            "--duration", str(duration), "--out", out_file]
    if name:
        args += ["--name", name]
    return subprocess.Popen(args)


def wait_for_event(out_file: str, event: str, timeout: float, proc: subprocess.Popen) -> dict:
    end = time.time() + timeout
    while time.time() < end:
        for rec in read_jsonl(out_file):
            if rec.get("event") == event:
                return rec
            if rec.get("event") == "error":
                raise BenchError("xbike_check: %s" % rec.get("message"))
        if proc.poll() is not None:
            raise BenchError("xbike_check exited before '%s' (see %s.stdout; Bluetooth permission?)" % (
                event, out_file))
        time.sleep(0.3)
    raise BenchError("xbike_check: no '%s' within %.0f s (bridge advertising? right --name?)" % (event, timeout))


# ---------------------------------------------------------------- main

def power_function(args: argparse.Namespace) -> Optional[Callable[[float], float]]:
    if args.power is not None:
        return lambda rpm: args.power
    if args.level is not None:
        import power_model
        levels, model = power_model.load_levels(), power_model.load_model()
        return lambda rpm: power_model.power_w(args.level, rpm, levels, model)
    return None


def main(argv: Optional[List[str]] = None) -> int:
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0],
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("name", choices=["steady", "ramp", "stopstart", "jitter", "long", "coast", "file"])
    scenario.add_scenario_args(p)
    p.add_argument("--serial", help="generator device (default: the only /dev/cu.usbmodem*)")
    p.add_argument("--bridge-name", help="only connect to a bridge with this advertised name")
    p.add_argument("--pulses-per-rev", type=int, default=1)
    p.add_argument("--pulsewidth", type=int, default=20, help="generator low time per pulse, ms (default 20)")
    p.add_argument("--bounce", action="store_true", help="generator adds contact-bounce chatter to every pulse")
    p.add_argument("--start-revs", type=int, default=None,
                   help="bridge revolution counter at the start if it sends nothing before the run "
                        "(0 after a reset of the bridge)")
    p.add_argument("--level", type=int, choices=range(1, 17), help="brake level of the bike: check power too")
    p.add_argument("--power", type=float, help="expected constant power in W: check power too")
    p.add_argument("--cadence-tol", type=float, default=1.0)
    p.add_argument("--power-tol", type=float, default=1.0)
    p.add_argument("--out-dir", default=os.path.join(HERE, "runs"), help="where logs are kept")
    p.add_argument("--check-log", help="skip the hardware: compare this saved notification log")
    p.add_argument("--connect-timeout", type=float, default=90.0)
    args = p.parse_args(argv)
    scenario.apply_default_revs(args.name, args)
    sc = scenario.build_named(args.name, args)
    power_fn = power_function(args)

    print("scenario %s: %d pulses, %.1f s, %d steady segments" % (sc.name, sc.n_pulses, sc.duration_s,
                                                                  len(sc.segments)))
    os.makedirs(args.out_dir, exist_ok=True)
    stamp = time.strftime("%Y%m%d-%H%M%S")
    prefix = os.path.join(args.out_dir, "%s-%s" % (stamp, sc.name))
    t_run: Optional[float] = None

    if args.check_log:
        notifs = read_jsonl(args.check_log)
        runs = [r for r in notifs if r.get("event") == "run_started"]
        t_run = runs[-1]["t"] if runs else None  # without it only --start-revs can give the baseline
    else:
        try:
            notifs, t_run = hardware_run(args, sc, prefix)
        except BenchError as e:
            print("BENCH ERROR: %s" % e)
            return 2

    rep = compare.compare(notifs, sc.ticks, sc.segments, pulses_per_rev=args.pulses_per_rev, t_run=t_run,
                          start_revs=args.start_revs, cadence_tol_rpm=args.cadence_tol, power_fn=power_fn,
                          power_tol_w=args.power_tol)
    print(rep.format())
    return 0 if rep.ok else 1


def hardware_run(args: argparse.Namespace, sc: scenario.Scenario, prefix: str):
    gen = Generator(args.serial or find_serial())
    out_file = prefix + ".jsonl"
    check = None
    try:
        print("generator:", gen.command("PING"))
        gen.command("STOP")
        gen.command("PULSEWIDTH %d" % args.pulsewidth)
        gen.command("BOUNCE %s" % ("on" if args.bounce else "off"))
        print("loading %d pulses..." % sc.n_pulses)
        gen.load(sc.ticks)

        run_s = sc.duration_s + 0.2
        check = start_check(out_file, run_s + 30.0, args.bridge_name)
        print("waiting for the bridge (scan, connect, subscribe)...")
        wait_for_event(out_file, "subscribed", args.connect_timeout, check)
        time.sleep(2.0)  # let a possible start-up notification arrive: it is the baseline

        t_run = time.time()
        reply = gen.command("RUN")
        print("generator:", reply, "- the run takes %.0f s" % run_s)
        end = t_run + run_s + 0.5
        last_print = 0.0
        while time.time() < end:
            time.sleep(0.5)
            if time.time() - last_print > 30:
                last_print = time.time()
                print("  %s" % gen.command("STATUS"))
        for _ in range(40):  # wait until the generator says it is done
            st = gen.status()
            if st.get("state") == "idle":
                break
            time.sleep(0.5)
        st = gen.status()
        print("generator finished: %d of %d pulses emitted" % (int(st["pulses"]), sc.n_pulses))
        if int(st["pulses"]) != sc.n_pulses:
            raise BenchError("the generator emitted %s of %d pulses: bench fault, not a bridge result" % (
                st["pulses"], sc.n_pulses))
        time.sleep(3.0)  # the last notifications
    finally:
        try:
            gen.command("STOP")
        except Exception:
            pass
        gen.close()
        if check is not None:
            try:
                check.wait(timeout=60)
            except subprocess.TimeoutExpired:
                check.terminate()
    notifs = read_jsonl(out_file)
    # remember when the run started inside the log, so --check-log can find the baseline later
    with open(out_file, "a") as f:
        f.write(json.dumps({"event": "run_started", "t": t_run}) + "\n")
    print("log: %s" % out_file)
    return notifs, t_run


if __name__ == "__main__":
    sys.exit(main())
