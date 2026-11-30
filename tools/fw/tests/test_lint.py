"""firmware/scripts/lint.sh must fail on a finding and when a tool breaks, not only pass on clean code.

Runs lint on a copy of firmware/ (one core file, so it takes seconds). Needs clang-tidy and cppcheck:
skipped where they are missing (the lint CI job and the container have them)."""
import os
import shutil
import stat
import subprocess
from pathlib import Path

import pytest

REPO = Path(__file__).resolve().parents[3]
FW = REPO / "firmware"
TIDY = shutil.which("clang-tidy-18") or shutil.which("clang-tidy")

pytestmark = pytest.mark.skipif(not (TIDY and shutil.which("cppcheck") and shutil.which("cmake")),
                                reason="clang-tidy / cppcheck not installed")


@pytest.fixture()
def fw(tmp_path):
    dst = tmp_path / "firmware"
    ignore = shutil.ignore_patterns("build", "out", "*.profraw")
    for part in ("core", "app", "scripts"):
        shutil.copytree(FW / part, dst / part, ignore=ignore)
    shutil.copy(FW / ".clang-tidy", dst / ".clang-tidy")
    return dst


def lint(fw, env_extra=None):
    env = dict(os.environ, XBIKE_LINT_CORE_FILES="cadence.cpp", **(env_extra or {}))
    return subprocess.run(["sh", str(fw / "scripts" / "lint.sh"), "--inner"], env=env,
                          capture_output=True, text=True, timeout=600)


def test_clean_copy_passes(fw):
    r = lint(fw)
    assert r.returncode == 0, r.stdout + r.stderr
    assert "lint: clean" in r.stdout


def test_planted_finding_fails(fw):
    src = fw / "core" / "src" / "cadence.cpp"
    src.write_text(src.read_text() + "\nnamespace xbike {\nint lint_planted(int a) {\n  int x;\n"
                   "  if (a > 0) x = a;\n  return x;\n}\n}  // namespace xbike\n")
    r = lint(fw)
    assert r.returncode != 0
    assert "cadence.cpp" in r.stdout + r.stderr


def test_crashing_clang_tidy_fails(fw, tmp_path):
    fake = tmp_path / "bin"
    fake.mkdir()
    name = Path(TIDY).name
    script = fake / name
    script.write_text("#!/bin/sh\necho 'Stack dump:' >&2\nexit 134\n")
    script.chmod(script.stat().st_mode | stat.S_IEXEC)
    r = lint(fw, {"PATH": f"{fake}:{os.environ['PATH']}"})
    assert r.returncode != 0
    assert "FAIL" in r.stderr


def test_silent_clang_tidy_that_exits_oddly_fails(fw, tmp_path):
    fake = tmp_path / "bin"
    fake.mkdir()
    script = fake / Path(TIDY).name
    script.write_text("#!/bin/sh\nexit 3\n")  # no output at all: the greps alone would see nothing
    script.chmod(script.stat().st_mode | stat.S_IEXEC)
    r = lint(fw, {"PATH": f"{fake}:{os.environ['PATH']}"})
    assert r.returncode != 0
    assert "exit 3" in r.stderr
