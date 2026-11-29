#!/usr/bin/env python3
"""Live view of the grip pulse board while the bench probe firmware runs (Python 3.9, stdlib only).

Reads the console log that is being recorded (default: the newest pulse-console*.log in the given folder,
or the file given as the first argument) and prints, once per second, what the pulse board's output did:
  - a row of marks for the last second: '|' a short low pulse, '_' a long low (line low for >= 50 ms)
  - how many short pulses and long lows arrived
  - for every long low: the time since the previous long low and the beats per minute that would mean
The pulse output idles HIGH and is pulled LOW by the board (open collector, pull-up in the firmware).
"""
import glob, os, re, sys, time

EDGE = re.compile(r"pulse: t=(\d+) level=([01]) .*?ticks=(\d+)")
EPIN = re.compile(r"epin: t=(\d+) level=([01])")
LONG_LOW_MS = 50.0


def newest(folder):
    files = sorted(glob.glob(os.path.join(folder, "pulse-console*.log")), key=os.path.getmtime)
    return files[-1] if files else None


def follow(path):
    with open(path, "rb") as f:
        f.seek(0, os.SEEK_END)
        buf = b""
        while True:
            chunk = f.read()
            if chunk:
                buf += chunk
                *lines, buf = buf.split(b"\n")
                for line in lines:
                    yield line.decode("utf-8", "replace")
            else:
                yield None
                time.sleep(0.2)


def main():
    arg = sys.argv[1] if len(sys.argv) > 1 else "."
    path = arg if os.path.isfile(arg) else newest(arg)
    if not path:
        print("No log file found.")
        return
    print("Reading", path)
    print("Hold the grips: the marks below should appear. '|' short pulse, '_' long low.")
    fall_ms = None
    last_long = None
    marks, shorts, longs, notes = "", 0, 0, []
    e_marks = ""
    last_print = time.time()
    for line in follow(path):
        if line is not None:
            em = EPIN.search(line)
            if em:
                e_marks += "^" if em.group(2) == "1" else "v"
            m = EDGE.search(line)
            if m:
                ticks, level = int(m.group(3)), m.group(2)
                ms = ticks * 1000.0 / 32768.0
                if level == "0":
                    fall_ms = ms
                elif fall_ms is not None:
                    width = ms - fall_ms
                    if width >= LONG_LOW_MS:
                        marks += "_"
                        longs += 1
                        if last_long is not None:
                            gap = (fall_ms - last_long) / 1000.0
                            notes.append("long low after %.2f s = %d bpm" % (gap, round(60.0 / gap)) if gap > 0 else "")
                        last_long = fall_ms
                    else:
                        marks += "|"
                        shorts += 1
                    fall_ms = None
        now = time.time()
        if now - last_print >= 1.0:
            stamp = time.strftime("%H:%M:%S")
            e_txt = ("  E:" + e_marks[-12:]) if e_marks else ""
            if shorts or longs:
                print("%s  %-14s short=%2d long=%d  %s%s" % (stamp, marks[-14:], shorts, longs, "; ".join(n for n in notes if n), e_txt))
            else:
                print("%s  (nothing on O)%s" % (stamp, e_txt))
            marks, shorts, longs, notes, e_marks = "", 0, 0, [], ""
            last_print = now


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
