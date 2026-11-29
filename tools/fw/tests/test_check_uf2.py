import struct
import subprocess
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import check_uf2  # noqa: E402

SCRIPT = Path(__file__).resolve().parent.parent / "check_uf2.py"
FAMILY = 0xADA52840


def block(addr, num, total, size=256, family=FAMILY, flags=0x2000,
          m0=0x0A324655, m1=0x9E5D5157, m2=0x0AB16F30):
    data = bytes(476)
    head = struct.pack("<8I", m0, m1, flags, addr, size, num, total, family)
    return head + data + struct.pack("<I", m2)


def uf2(addrs, **kw):
    n = len(addrs)
    return b"".join(block(a, i, n, **kw) for i, a in enumerate(addrs))


def run(data, tmp_path, *args):
    f = tmp_path / "x.uf2"
    f.write_bytes(data)
    return check_uf2.check_file(str(f), *args)


GOOD = [0x27000, 0x27100, 0x27200]


def test_valid(tmp_path):
    s = run(uf2(GOOD), tmp_path)
    assert "3 blocks" in s and "0x27000" in s


@pytest.mark.parametrize("addr,word", [
    (0xF4000, "bootloader"), (0x26F00, "below"), (0xEC000, "storage"),
    (0xEB000, "factory"), (0xEAF80, "factory"), (0x0, "below"), (0xFFF00, "bootloader"),
])
def test_bad_region(tmp_path, addr, word):
    with pytest.raises(check_uf2.Uf2Error, match=word):
        run(uf2([0x27000, addr]), tmp_path)


def test_wrong_family(tmp_path):
    with pytest.raises(check_uf2.Uf2Error, match="family"):
        run(uf2(GOOD, family=0x1234), tmp_path)


def test_no_family_flag(tmp_path):
    with pytest.raises(check_uf2.Uf2Error, match="family"):
        run(uf2(GOOD, flags=0), tmp_path)


def test_not_main_flash(tmp_path):
    with pytest.raises(check_uf2.Uf2Error, match="main flash"):
        run(uf2(GOOD, flags=0x2001), tmp_path)


@pytest.mark.parametrize("kw", [{"m0": 1}, {"m1": 1}, {"m2": 1}])
def test_bad_magic(tmp_path, kw):
    with pytest.raises(check_uf2.Uf2Error, match="magic"):
        run(uf2(GOOD, **kw), tmp_path)


def test_truncated_and_empty(tmp_path):
    with pytest.raises(check_uf2.Uf2Error, match="512"):
        run(uf2(GOOD)[:-1], tmp_path)
    with pytest.raises(check_uf2.Uf2Error, match="empty"):
        run(b"", tmp_path)


def test_too_big(tmp_path):
    addrs = [0x27000, 0x27000 + 0x300 * 256]
    with pytest.raises(check_uf2.Uf2Error, match="exceeds"):
        run(uf2(addrs), tmp_path, 192)
    run(uf2(addrs), tmp_path, 768)


def test_duplicate_and_overlap(tmp_path):
    with pytest.raises(check_uf2.Uf2Error, match="overlap|duplicate"):
        run(uf2([0x27000, 0x27000]), tmp_path)
    with pytest.raises(check_uf2.Uf2Error, match="overlap|duplicate"):
        run(uf2([0x27000, 0x27080]), tmp_path)


def test_wrong_total(tmp_path):
    data = b"".join(block(a, i, 5) for i, a in enumerate(GOOD))
    with pytest.raises(check_uf2.Uf2Error, match="total"):
        run(data, tmp_path)


def test_wrong_number(tmp_path):
    data = block(0x27000, 0, 2) + block(0x27100, 0, 2)
    with pytest.raises(check_uf2.Uf2Error, match="numbering"):
        run(data, tmp_path)


@pytest.mark.parametrize("size", [0, 477])
def test_payload_size(tmp_path, size):
    b = bytearray(block(0x27000, 0, 1))
    struct.pack_into("<I", b, 16, size)
    with pytest.raises(check_uf2.Uf2Error, match="payload size"):
        run(bytes(b), tmp_path)


def test_cli(tmp_path):
    good = tmp_path / "g.uf2"
    good.write_bytes(uf2(GOOD))
    bad = tmp_path / "b.uf2"
    bad.write_bytes(uf2([0xF4000]))
    r = subprocess.run([sys.executable, str(SCRIPT), str(good)], capture_output=True, text=True)
    assert r.returncode == 0 and "3 blocks" in r.stdout
    r = subprocess.run([sys.executable, str(SCRIPT), str(bad)], capture_output=True, text=True)
    assert r.returncode != 0 and "bootloader" in r.stderr
    r = subprocess.run([sys.executable, str(SCRIPT), str(tmp_path / "none.uf2")],
                       capture_output=True, text=True)
    assert r.returncode != 0
