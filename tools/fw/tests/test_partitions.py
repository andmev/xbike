"""The built devicetree must carry exactly the flash layout of docs/firmware-architecture.md section 6.

Needs a firmware build: pass its zephyr.dts via XBIKE_ZEPHYR_DTS (build.sh copies it to
firmware/out/<config>.dts). Skipped when no build output is present.
"""
import os
import re
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
EXPECTED = {  # label -> (address, size, read_only)
    "SoftDevice": (0x00000, 0x27000, True),
    "Application": (0x27000, 0xC4000, False),
    "factory-data": (0xEB000, 0x1000, False),
    "Storage": (0xEC000, 0x8000, False),
    "UF2": (0xF4000, 0xC000, True),
}


def dts_files():
    env = os.environ.get("XBIKE_ZEPHYR_DTS")
    return [Path(env)] if env else sorted((ROOT / "firmware" / "out").glob("*.dts"))


def parse(text):
    block = text[text.index('compatible = "fixed-partitions"'):]
    out = {}
    for m in re.finditer(r"partition@[0-9a-f]+ \{(.*?)\};", block, re.S):
        body = m.group(1)
        label = re.search(r'label = "([^"]+)"', body).group(1)
        addr, size = (int(x, 16) for x in re.search(r"reg = < (0x[0-9a-f]+) (0x[0-9a-f]+) >", body).groups())
        out[label] = (addr, size, "read-only;" in body)
    return out


@pytest.mark.parametrize("dts", dts_files() or [None], ids=lambda p: p.name if p else "no-build")
def test_layout_matches_architecture(dts):
    if dts is None:
        pytest.skip("no firmware build output (run firmware/scripts/build.sh first)")
    assert parse(dts.read_text()) == EXPECTED


def test_layout_is_contiguous_and_matches_checker():
    import sys
    sys.path.insert(0, str(ROOT / "tools" / "fw"))
    import check_uf2
    spans = sorted((a, a + s) for a, s, _ in EXPECTED.values())
    assert spans[0][0] == 0 and spans[-1][1] == 0x100000
    assert all(a[1] == b[0] for a, b in zip(spans, spans[1:]))
    assert check_uf2.CODE_START == EXPECTED["Application"][0]
    assert check_uf2.FACTORY_START == EXPECTED["factory-data"][0]
    assert check_uf2.STORAGE_START == EXPECTED["Storage"][0]
    assert check_uf2.BOOTLOADER_START == EXPECTED["UF2"][0]
