#!/usr/bin/env python3
"""Find where the magnetometer sits inside the iPhone (phyphox remote access).

Usage: locate_sensor.py <phyphox-url>
Phone lies screen up on a table, far from metal. A voice asks to hold one magnet
on the screen at 9 points; the point with the largest field change is the sensor.
"""
import json, math, statistics, subprocess, sys, time, urllib.request

POINTS = [
    ("верхній лівий кут", "top-left"), ("верх по центру", "top-centre"), ("верхній правий кут", "top-right"),
    ("ліво посередині", "mid-left"), ("центр екрана", "centre"), ("право посередині", "mid-right"),
    ("нижній лівий кут", "bottom-left"), ("низ по центру", "bottom-centre"), ("нижній правий кут", "bottom-right"),
]


def say(t):
    subprocess.run(["/usr/bin/say", "-v", "Lesya", t])


def api(base, path):
    with urllib.request.urlopen(base + path, timeout=3) as r:
        return json.load(r)


def sample(base, secs):
    out, end = [], time.time() + secs
    while time.time() < end:
        d = api(base, "/get?magX&magY&magZ")["buffer"]
        out.append(tuple(d[k]["buffer"][0] for k in ("magX", "magY", "magZ")))
        time.sleep(0.1)
    return tuple(statistics.median(s[i] for s in out) for i in range(3))


def main():
    base = sys.argv[1].rstrip("/")
    api(base, "/control?cmd=clear")
    api(base, "/control?cmd=start")
    try:
        say("Прибери магніт подалі від телефона.")
        time.sleep(3)
        ref = sample(base, 3)
        print("baseline", ref)
        res = []
        for uk, en in POINTS:
            say(f"Магніт на {uk}")
            time.sleep(3)
            v = sample(base, 2)
            say("Прибери")
            time.sleep(2)
            d = math.dist(v, ref)
            res.append((d, en))
            print(f"{en:14s} |dB| {d:9.1f} uT", flush=True)
        say("Готово, дякую.")
        print("strongest:", max(res)[1])
    finally:
        api(base, "/control?cmd=stop")


if __name__ == "__main__":
    main()
