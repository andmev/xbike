#!/usr/bin/env python3
"""Print flash and RAM use of a Zephyr ELF against the XIAO limits (architecture 2, 6).

Flash = allocated sections with contents (code, rodata, initialised data images).
RAM   = allocated writable sections (data, bss, noinit, stacks).
Usage: size_report.py <zephyr.elf> [name]
"""
import sys

from elftools.elf.constants import SH_FLAGS
from elftools.elf.elffile import ELFFile

FLASH_LIMIT = 0xC4000  # application partition 0x27000-0xEAFFF (784 kB)
RAM_LIMIT = 256 * 1024


def sizes(path):
    flash = ram = 0
    with open(path, "rb") as f:
        for s in ELFFile(f).iter_sections():
            flags = s["sh_flags"]
            if not flags & SH_FLAGS.SHF_ALLOC or s["sh_size"] == 0:
                continue
            if s["sh_type"] != "SHT_NOBITS":
                flash += s["sh_size"]
            if flags & SH_FLAGS.SHF_WRITE:
                ram += s["sh_size"]
    return flash, ram


def main():
    path = sys.argv[1]
    name = sys.argv[2] if len(sys.argv) > 2 else path
    flash, ram = sizes(path)
    print(f"size {name}: flash {flash} B ({flash / 1024:.1f} kB, {100 * flash / FLASH_LIMIT:.1f} % of 784 kB), "
          f"RAM {ram} B ({ram / 1024:.1f} kB, {100 * ram / RAM_LIMIT:.1f} % of 256 kB)")


if __name__ == "__main__":
    main()
