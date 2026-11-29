#!/usr/bin/env python3
"""Flash and RAM of a Zephyr image by area and by our own module (docs/perf-ledger.md).

Reads the linker map (zephyr.map) next to the ELF: every input section the linker placed, with the
object file it came from. An output section counts as flash when it lies below 0x20000000 or has a
load address there (initialised data counts in both), as RAM when it lies at or above 0x20000000.
Debug sections, .comment and zero-size sections are ignored. Fill bytes count as "padding".
The largest symbols come from `arm-zephyr-eabi-nm --size-sort -S -C` (found on PATH or in the
Zephyr SDK); without it that part is skipped.

Usage (inside the container):
  python3 firmware/scripts/size_by_module.py <zephyr.elf> [--map zephyr.map] [--top 25] [--json FILE]
Standard library only.
"""
import argparse
import glob
import json
import os
import re
import shutil
import subprocess
import sys

RAM_BASE = 0x20000000

OUT_RE = re.compile(r"^(\S+)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)(?:\s+load address 0x([0-9a-f]+))?")
OUT_NAME_ONLY_RE = re.compile(r"^(\S+)\s*$")
IN_RE = re.compile(r"^ (\S+)?\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S.*)$")
IN_NAME_ONLY_RE = re.compile(r"^ (\S+)\s*$")
FILL_RE = re.compile(r"^ \*fill\*\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)")

# (area, predicate on the "lib.a(obj)" or object path) in order: first match wins.
LIBZEPHYR_AREAS = [
    ("settings/NVS/flash", re.compile(r"\((settings\w*|nvs|flash_map\w*|flash_util)\.c\.obj\)")),
    ("logging/console", re.compile(r"\((log_\w+|mpsc_pbuf|printk|cbprintf_\w+|banner|assert)\.c\.obj\)")),
    ("USB (debug only)", re.compile(r"\((cdc_acm_serial|usbd_\w+)\.c\.obj\)")),
    ("Bluetooth host", re.compile(r"\((bas|gap_svc|uuid|hci_vs_sdc|host_extensions|dec|hex)\.c\.obj\)")),
    ("debug tools", re.compile(r"\(thread_analyzer\.c\.obj\)")),
]
AREAS = [
    ("our core", re.compile(r"libxbike_core\.a\(")),
    ("our app", re.compile(r"libapp\.a\(")),
    ("Bluetooth host", re.compile(r"libsubsys__bluetooth__(host|common)\.a|liblib__net_buf\.a|libsubsys__random\.a")),
    ("SoftDevice Controller/MPSL", re.compile(
        r"libsoftdevice_controller|libmpsl|__nrf__subsys__bluetooth__controller|__nrf__subsys__mpsl|"
        r"__nrf__drivers__mpsl|__nrf__lib__multithreading_lock|libmpsl_fem")),
    ("crypto (CC310 platform)", re.compile(r"libnrf_cc310_platform|__nrf__drivers__hw_cc3xx|libsubsys__crc|libdrivers__entropy")),
    ("kernel", re.compile(r"libkernel\.a")),
    ("arch/SoC/nrfx", re.compile(r"libarch__|libsoc__|libnrfx\.a|libisr_tables|isr_tables\.c|offsets|libdrivers__(clock_control|timer|pinctrl)")),
    ("USB (debug only)", re.compile(r"libdrivers__usb|libsubsys__usb")),
    ("display driver", re.compile(r"libdrivers__display")),
    ("I2C", re.compile(r"libdrivers__i2c")),
    ("settings/NVS/flash", re.compile(r"libdrivers__flash|libsubsys__(settings|fs)")),
    ("logging/console", re.compile(r"libdrivers__(console|serial)|libsubsys__logging")),
    ("other drivers (gpio, adc, wdt, hwinfo)", re.compile(r"libdrivers__")),
    ("libc/libstdc++", re.compile(r"libc\.a|libstdc\+\+|libgcc\.a|libm\.a|liblib__libc|liblib__posix|libc_nano|libsupc")),
    ("zephyr misc (libzephyr)", re.compile(r"libzephyr\.a")),
]

# Our app's objects grouped as the adapters they belong to (src/adapters/<name>*).
APP_MODULES = [
    ("spine", r"(main|app_thread|event_queue)\.cpp"),
    ("ble", r"(ble_\w+|gatt_tables|diagnostics)\.c(pp)?"),
    ("display", r"(display_\w+|zephyr_panel)\.cpp"),
    ("store", r"(store_\w+|diag_snapshot)\.cpp"),
    ("power", r"power_\w+\.cpp"),
    ("reed", r"(reed_\w+|pullup_policy)\.cpp"),
    ("watchdog", r"watchdog_\w+\.cpp"),
    ("buttons", r"buttons_\w+\.cpp"),
    ("led", r"led_\w+\.cpp"),
    ("bootloader/usb touch", r"(bootloader|usb_bootloader_touch)\.cpp"),
    ("bench (fake reed, pulse probe)", r"(reed_fake|pulse_probe)\.cpp"),
    ("perf stats", r"perf_stats\.cpp"),
]

SURPRISES = [
    ("iostream / locale", re.compile(r"ios_base|std::basic_ostream|std::locale|__gnu_cxx::stdio")),
    ("C++ exception support", re.compile(r"__cxa_(throw|begin_catch|allocate_exception)|_Unwind_|__gxx_personality")),
    ("printf with floating point", re.compile(r"__d_vfprintf|__f_vfprintf|_dtoa|__dtoa|dtoa_|vfprintf")),
    ("soft-float / double helpers", re.compile(r"^__aeabi_d|^__(add|sub|mul|div)df3|^__aeabi_(l|ul)div")),
    ("heap / malloc", re.compile(r"^(malloc|free|_malloc_r|sys_heap_alloc|k_malloc)$")),
    ("assert strings / verbose asserts", re.compile(r"assert_post_action|__assert_func")),
]


def area_of(path):
    if "libzephyr.a(" in path:
        for name, rx in LIBZEPHYR_AREAS:
            if rx.search(path):
                return name
    for name, rx in AREAS:
        if rx.search(path):
            return name
    return "rest"


def module_of(path):
    m = re.search(r"libxbike_core\.a\((\w+)\.cpp\.obj\)", path)
    if m:
        return "core:" + m.group(1)
    m = re.search(r"libapp\.a\(([\w.]+)\.obj\)", path)
    if m:
        obj = m.group(1)
        for name, rx in APP_MODULES:
            if re.fullmatch(rx, obj):
                return "app:" + name
        return "app:" + obj
    return None


def parse_map(path, out_sizes=None):
    """Yields (output_section, in_flash, in_ram, size, object_path) for every placed input section.
    `out_sizes`, if given, receives {output_section: (size, in_flash, in_ram)}."""
    with open(path, errors="replace") as f:
        lines = f.read().splitlines()
    try:
        start = lines.index("Linker script and memory map")
    except ValueError:
        sys.exit(f"{path}: no 'Linker script and memory map' section")
    out = None  # (name, flash, ram)
    pending_out = None
    pending_in = False
    for line in lines[start + 1:]:
        if not line:
            continue
        if line[0] not in " \t":
            if line.startswith(("LOAD ", "OUTPUT(", "START GROUP", "END GROUP")):
                continue
            m = OUT_RE.match(line)
            if m:
                pending_out = None
                out = classify_out(m.group(1), int(m.group(2), 16), int(m.group(3), 16), m.group(4))
                if out_sizes is not None:
                    out_sizes[out[0]] = (int(m.group(3), 16), out[1], out[2])
                continue
            m = OUT_NAME_ONLY_RE.match(line)
            if m:
                pending_out = m.group(1)
                continue
            continue
        if pending_out is not None:
            m = re.match(r"^\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)(?:\s+load address 0x([0-9a-f]+))?", line)
            if m:
                out = classify_out(pending_out, int(m.group(1), 16), int(m.group(2), 16), m.group(3))
                if out_sizes is not None:
                    out_sizes[out[0]] = (int(m.group(2), 16), out[1], out[2])
                pending_out = None
                continue
        if out is None or not (out[1] or out[2]):
            continue
        m = FILL_RE.match(line)
        if m:
            size = int(m.group(2), 16)
            if size:
                yield out[0], out[1], out[2], size, "*fill*"
            continue
        m = IN_RE.match(line)
        if m and (m.group(1) is not None or pending_in):
            pending_in = False
            size = int(m.group(3), 16)
            obj = m.group(4).strip()
            if size and not obj.startswith("0x") and "=" not in obj:
                yield out[0], out[1], out[2], size, obj
            continue
        if IN_NAME_ONLY_RE.match(line) and not line.startswith("  "):
            pending_in = True
            continue
        if pending_in:
            m = re.match(r"^\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S.*)$", line)
            pending_in = False
            if m:
                size = int(m.group(2), 16)
                obj = m.group(3).strip()
                if size and "=" not in obj:
                    yield out[0], out[1], out[2], size, obj


def classify_out(name, vma, size, lma):
    if size == 0 or name.startswith((".debug", ".comment", ".ARM.attributes")) or name in (".symtab", ".strtab", ".shstrtab"):
        return (name, False, False)
    if vma >= RAM_BASE:
        return (name, lma is not None and int(lma, 16) < RAM_BASE, True)
    if vma == 0 and lma is None:
        return (name, False, False)
    return (name, True, False)


def find_nm():
    for cand in ("arm-zephyr-eabi-nm",):
        p = shutil.which(cand)
        if p:
            return p
    hits = sorted(glob.glob("/opt/zephyr-sdk-*/gnu/arm-zephyr-eabi/bin/arm-zephyr-eabi-nm")) + \
        sorted(glob.glob("/opt/zephyr-sdk-*/arm-zephyr-eabi/bin/arm-zephyr-eabi-nm"))
    return hits[-1] if hits else None


def symbols(elf, nm):
    res = subprocess.run([nm, "--size-sort", "-S", "-C", elf], capture_output=True, text=True, check=True)
    out = []
    for line in res.stdout.splitlines():
        parts = line.split(None, 3)
        if len(parts) == 4:
            out.append((int(parts[1], 16), parts[2], parts[3]))
    return out


def report(elf, map_path, top, json_path):
    totals = {"flash": 0, "ram": 0}
    by_area = {}
    by_module = {}
    by_obj = {}
    exidx = 0
    out_sizes = {}
    placed = {}
    for sec, flash, ram, size, obj in parse_map(map_path, out_sizes):
        placed[sec] = placed.get(sec, 0) + size
        area = "padding" if obj == "*fill*" else area_of(obj)
        mod = None if obj == "*fill*" else module_of(obj)
        if sec in (".ARM.exidx", ".ARM.extab"):
            exidx += size
        for kind, on in (("flash", flash), ("ram", ram)):
            if not on:
                continue
            totals[kind] += size
            by_area.setdefault(area, {"flash": 0, "ram": 0})[kind] += size
            if mod:
                by_module.setdefault(mod, {"flash": 0, "ram": 0})[kind] += size
            by_obj.setdefault(obj, {"flash": 0, "ram": 0})[kind] += size
    # Mergeable strings (.rodata.str1.*) are listed with their size before the linker merged
    # duplicates, so an output section can hold less than its inputs add up to. The difference is
    # shown as its own negative row, which makes the totals match the ELF.
    merged = {"flash": 0, "ram": 0}
    for sec, total in placed.items():
        size, flash, ram = out_sizes.get(sec, (total, False, False))
        excess = total - size
        if excess > 0:
            for kind, on in (("flash", flash), ("ram", ram)):
                if on:
                    merged[kind] -= excess
                    totals[kind] -= excess
    if merged["flash"] or merged["ram"]:
        by_area["(merged duplicate strings)"] = merged
    result = {"elf": elf, "map": map_path, "totals": totals, "areas": by_area, "modules": by_module,
              "exception_tables_bytes": exidx}
    nm = find_nm()
    if nm:
        syms = symbols(elf, nm)
        flash_syms = [s for s in syms if s[1] in "tTrRwWvV"]
        ram_syms = [s for s in syms if s[1] in "bBdD"]
        result["largest_flash_symbols"] = [{"size": s, "type": t, "name": n} for s, t, n in flash_syms[::-1][:top]]
        result["largest_ram_symbols"] = [{"size": s, "type": t, "name": n} for s, t, n in ram_syms[::-1][:top]]
        found = {}
        for label, rx in SURPRISES:
            hits = [(s, n) for s, t, n in syms if rx.search(n)]
            if hits:
                found[label] = {"bytes": sum(s for s, _ in hits), "symbols": [n for _, n in sorted(hits, reverse=True)[:8]]}
        result["surprises"] = found
    else:
        result["largest_flash_symbols"] = result["largest_ram_symbols"] = []
        result["surprises"] = {"(nm not found)": {}}

    print(f"SIZE BY AREA  {elf}")
    print(f"  total (from the map): flash {totals['flash']} B, RAM {totals['ram']} B")
    print(f"  {'area':40s} {'flash B':>9s} {'%':>6s} {'RAM B':>9s} {'%':>6s}")
    for area, v in sorted(by_area.items(), key=lambda kv: -kv[1]["flash"] - kv[1]["ram"]):
        print(f"  {area:40s} {v['flash']:9d} {100 * v['flash'] / max(1, totals['flash']):6.1f} "
              f"{v['ram']:9d} {100 * v['ram'] / max(1, totals['ram']):6.1f}")
    print("  our modules:")
    for mod, v in sorted(by_module.items(), key=lambda kv: -kv[1]["flash"] - kv[1]["ram"]):
        print(f"    {mod:38s} {v['flash']:9d}        {v['ram']:9d}")
    print(f"  exception tables (.ARM.exidx/.ARM.extab): {exidx} B")
    print(f"  largest objects (flash + RAM):")
    for obj, v in sorted(by_obj.items(), key=lambda kv: -kv[1]["flash"] - kv[1]["ram"])[:15]:
        print(f"    {v['flash']:7d} {v['ram']:7d}  {obj}")
    for kind in ("flash", "ram"):
        lst = result[f"largest_{kind}_symbols"]
        if lst:
            print(f"  largest {kind} symbols:")
            for s in lst:
                print(f"    {s['size']:7d} {s['type']}  {s['name'][:110]}")
    print("  surprises:")
    for label, v in result["surprises"].items():
        print(f"    {label}: {v.get('bytes', '?')} B  {', '.join(v.get('symbols', [])[:6])}")
    if json_path:
        with open(json_path, "w") as f:
            json.dump(result, f, indent=1)
    return result


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("elf")
    ap.add_argument("--map", help="linker map (default: zephyr.map next to the ELF)")
    ap.add_argument("--top", type=int, default=25)
    ap.add_argument("--json")
    a = ap.parse_args()
    map_path = a.map or os.path.join(os.path.dirname(a.elf), "zephyr.map")
    report(a.elf, map_path, a.top, a.json)


if __name__ == "__main__":
    main()
