#!/usr/bin/env python3
"""Safety check for UF2 files before they are copied to the board.

A UF2 with blocks inside the bootloader region would brick the board (no debug
probe for recovery), so every block is validated. Stdlib only, Python 3.9+.
"""
import argparse
import struct
import sys

# Flash map: must match docs/firmware-architecture.md section 6.
CODE_START = 0x27000        # below: MBR + SoftDevice area
FACTORY_START = 0xEB000     # code ends here (784 kB code partition)
STORAGE_START = 0xEC000     # settings storage, 32 kB
BOOTLOADER_START = 0xF4000  # UF2 bootloader + settings, never write
DEFAULT_MAX_CODE_KB = 768   # 784 kB minus 16 kB margin

BLOCK = 512
MAGIC0, MAGIC1, MAGIC2 = 0x0A324655, 0x9E5D5157, 0x0AB16F30
FLAG_NOT_MAIN_FLASH = 0x00000001
FLAG_FAMILY = 0x00002000
FAMILY_NRF52840 = 0xADA52840
MAX_PAYLOAD = 476


class Uf2Error(Exception):
    pass


def _region(addr):
    if addr < CODE_START:
        return "below 0x%X (MBR/SoftDevice area)" % CODE_START
    if addr >= BOOTLOADER_START:
        return "bootloader region 0x%X+" % BOOTLOADER_START
    if addr >= STORAGE_START:
        return "storage region 0x%X-0x%X" % (STORAGE_START, BOOTLOADER_START - 1)
    if addr >= FACTORY_START:
        return "factory data region 0x%X-0x%X" % (FACTORY_START, STORAGE_START - 1)
    return None


def check_bytes(data, max_code_kb=DEFAULT_MAX_CODE_KB):
    if not data:
        raise Uf2Error("file is empty")
    if len(data) % BLOCK:
        raise Uf2Error("file size %d is not a multiple of 512" % len(data))
    n = len(data) // BLOCK
    ranges = []
    payload = 0
    for i in range(n):
        m0, m1, flags, addr, size, num, total, family = struct.unpack_from("<8I", data, i * BLOCK)
        (m2,) = struct.unpack_from("<I", data, i * BLOCK + BLOCK - 4)
        where = "block %d" % i
        if (m0, m1, m2) != (MAGIC0, MAGIC1, MAGIC2):
            raise Uf2Error("%s: bad magic" % where)
        if flags & FLAG_NOT_MAIN_FLASH:
            raise Uf2Error("%s: 'not main flash' flag set" % where)
        if not flags & FLAG_FAMILY or family != FAMILY_NRF52840:
            raise Uf2Error("%s: family ID missing or not 0x%X" % (where, FAMILY_NRF52840))
        if size == 0 or size > MAX_PAYLOAD:
            raise Uf2Error("%s: payload size %d out of range 1..%d" % (where, size, MAX_PAYLOAD))
        if total != n:
            raise Uf2Error("%s: total block count %d, file has %d" % (where, total, n))
        if num != i:
            raise Uf2Error("%s: inconsistent numbering (block number %d)" % (where, num))
        end = addr + size
        for a in (addr, end - 1):
            r = _region(a)
            if r:
                raise Uf2Error("%s: payload 0x%X-0x%X touches %s" % (where, addr, end, r))
        ranges.append((addr, end))
        payload += size
    ranges.sort()
    for (_a0, e0), (a1, _e1) in zip(ranges, ranges[1:]):
        if a1 < e0:
            raise Uf2Error("duplicate or overlapping blocks at 0x%X" % a1)
    lo, hi = ranges[0][0], ranges[-1][1]
    span = hi - CODE_START
    if span > max_code_kb * 1024:
        raise Uf2Error("code span %d bytes exceeds limit %d kB" % (span, max_code_kb))
    return "OK: 0x%X-0x%X, %d payload bytes, %d blocks" % (lo, hi, payload, n)


def check_file(path, max_code_kb=DEFAULT_MAX_CODE_KB):
    with open(path, "rb") as f:
        return check_bytes(f.read(), max_code_kb)


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("file")
    p.add_argument("--max-code-kb", type=int, default=DEFAULT_MAX_CODE_KB)
    a = p.parse_args(argv)
    try:
        print(check_file(a.file, a.max_code_kb))
    except (Uf2Error, OSError) as e:
        print("REFUSED: %s" % e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
