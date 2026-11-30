#!/usr/bin/env python3
"""Deterministic mutation testing for the firmware's host-tested C++ (core and Zephyr-free app logic).

Design (see docs/mutation-report.md for results):
  * CMake stays the source of truth: each suite (core host tests, app host tests) is configured once with
    compile_commands.json; this tool compiles the same translation units itself, with the sanitizer and
    coverage flags removed and -O1, into one reusable build directory (ccache when available).
  * A mutant never touches the source tree: the mutated file is written to a scratch directory and mapped
    over the original path with clang's -ivfsoverlay, so only the translation units that depend on the
    file (from the depfiles) are recompiled and relinked. A mutant whose objects are byte-identical to
    the original ones is "equivalent (TCE)": the compiler proved it changes nothing.
  * Mutation sites come from a small lexer that blanks comments, string/char literals, preprocessor lines
    and static_assert(...) before any operator looks at the text; sampling is seeded per file, so a run
    is reproducible with the same --seed and --max-per-file.

Outcomes: killed (tests failed, crashed, or hung: a timeout counts as killed and is recorded), survived,
no-compile (excluded from the score), equivalent (TCE, excluded from the score).
Score = killed / (killed + survived).

Usage (inside firmware/scripts/dev.sh --no-ncs):
  python3 tools/fw/mutate.py                          # every candidate file, every mutant
  python3 tools/fw/mutate.py --max-per-file 40 --seed 1 --jobs 4
  python3 tools/fw/mutate.py --files cadence.cpp coast.cpp --list
  python3 tools/fw/mutate.py --max-per-file 12 --min-score 90   # CI gate
"""
from __future__ import annotations

import argparse
import concurrent.futures as cf
import difflib
import hashlib
import json
import os
import random
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import time
from dataclasses import asdict, dataclass, field
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
FW = REPO / "firmware"
DEFAULT_OUT = FW / "core" / "build" / "mutation"

# Suites in priority order: a file compiled into several suites is mutated against the first one.
SUITES = {
    # "targets": the CMake targets whose translation units make up the test binary (a project may have
    # other executables, e.g. the app's perf harness, which must not be linked in).
    "core": {"source": FW / "core", "cmake": ["-DXBIKE_CORE_HOST_TESTS=ON"], "binary": "xbike_core_tests",
             "targets": ("xbike_core", "xbike_core_tests"), "root": FW / "core" / "src"},
    "app": {"source": FW / "app" / "tests" / "host", "cmake": [], "binary": "xbike_app_host_tests",
            "targets": ("xbike_app_host_tests",), "root": FW / "app" / "src"},
}
# Files that may be mutated: the code under test, never the tests or third-party code.
CANDIDATE_ROOTS = (FW / "core" / "src", FW / "app" / "src")

OPERATORS = ("ROR", "AOR", "LCR", "NEG", "CR", "BOOL", "SDL", "MINMAX", "INC")

# ---------------------------------------------------------------------------------------------------
# Lexing


def mask_source(text: str) -> str:
    """Return text of the same length with comments, string/char literals, preprocessor lines and the
    arguments of static_assert(...) replaced by spaces (newlines kept), so positions map 1:1."""
    out = list(text)
    n = len(text)
    i = 0
    line_start = True

    def blank(a: int, b: int) -> None:
        for k in range(a, b):
            if out[k] != "\n":
                out[k] = " "

    while i < n:
        c = text[i]
        if c == "\n":
            line_start = True
            i += 1
            continue
        if line_start and c in " \t":
            i += 1
            continue
        if line_start and c == "#":
            j = i
            while j < n:
                if text[j] == "\n" and text[j - 1] != "\\":
                    break
                if text.startswith("//", j):  # a comment ends the directive's logical line
                    while j < n and text[j] != "\n":
                        j += 1
                    break
                j += 1
            blank(i, j)
            i = j
            continue
        line_start = False
        if text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
            blank(i, j)
            i = j
            continue
        if text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            blank(i, j)
            i = j
            continue
        m = re.compile(r'(?:u8|u|U|L)?R"([^ ()\\\t\n]{0,16})\(').match(text, i)
        if m and (i == 0 or not (text[i - 1].isalnum() or text[i - 1] == "_")):
            end = text.find(")" + m.group(1) + '"', m.end())
            end = n if end < 0 else end + len(m.group(1)) + 2
            blank(i, end)
            i = end
            continue
        if c in "\"'":
            j = i + 1
            while j < n and text[j] != c and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            blank(i, min(j + 1, n))
            i = j + 1
            continue
        if c.isdigit() or (c == "." and i + 1 < n and text[i + 1].isdigit()):
            # pp-number: digits, letters, '.', digit separators ('), exponent signs.
            j = i + 1
            while j < n:
                if text[j] in "eEpP" and j + 1 < n and text[j + 1] in "+-":
                    j += 2
                elif text[j].isalnum() or text[j] in "._" or (text[j] == "'" and j + 1 < n and text[j + 1].isalnum()):
                    j += 1
                else:
                    break
            i = j
            continue
        if c.isalpha() or c == "_":
            j = i + 1
            while j < n and (text[j].isalnum() or text[j] == "_"):
                j += 1
            word = text[i:j]
            if word == "static_assert":
                k = j
                while k < n and text[k] in " \t\n":
                    k += 1
                if k < n and text[k] == "(":
                    depth, e = 0, k
                    while e < n:
                        if text[e] == "(":
                            depth += 1
                        elif text[e] == ")":
                            depth -= 1
                            if depth == 0:
                                break
                        e += 1
                    blank(i, min(e + 1, n))
                    i = min(e + 1, n)
                    continue
            i = j
            continue
        i += 1
    return "".join(out)


PUNCT = sorted([
    "<<=", ">>=", "<=>", "->*", "...", "::", "->", "++", "--", "<<", ">>", "<=", ">=", "==", "!=", "&&",
    "||", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", ".*",
], key=len, reverse=True)

KEYWORDS_NOT_OPERANDS = {
    "return", "case", "throw", "co_return", "co_yield", "sizeof", "alignof", "new", "delete", "else", "do",
    "if", "while", "for", "switch", "operator", "template", "typename", "const", "constexpr", "auto",
    "static", "inline", "volatile", "default", "goto", "and", "or", "not",
}


@dataclass
class Token:
    kind: str  # "id", "num", "op"
    text: str
    start: int
    end: int


def tokenize(masked: str) -> list[Token]:
    toks: list[Token] = []
    i, n = 0, len(masked)
    while i < n:
        c = masked[i]
        if c.isspace():
            i += 1
            continue
        if c.isalpha() or c == "_":
            j = i + 1
            while j < n and (masked[j].isalnum() or masked[j] == "_"):
                j += 1
            toks.append(Token("id", masked[i:j], i, j))
            i = j
            continue
        if c.isdigit() or (c == "." and i + 1 < n and masked[i + 1].isdigit()):
            j = i + 1
            while j < n:
                if masked[j] in "eEpP" and j + 1 < n and masked[j + 1] in "+-" and not masked[i:j].lower().startswith("0x"):
                    j += 2
                elif masked[j].isalnum() or masked[j] in "._'":
                    j += 1
                else:
                    break
            toks.append(Token("num", masked[i:j], i, j))
            i = j
            continue
        for p in PUNCT:
            if masked.startswith(p, i):
                toks.append(Token("op", p, i, i + len(p)))
                i += len(p)
                break
        else:
            toks.append(Token("op", c, i, i + 1))
            i += 1
    return toks


# ---------------------------------------------------------------------------------------------------
# Mutation sites


@dataclass
class Mutant:
    file: str          # path relative to the repository
    line: int          # 1-based
    col: int           # 1-based
    op: str            # operator family
    start: int         # offset in the file
    end: int
    original: str
    replacement: str
    id: str = ""

    def apply(self, text: str) -> str:
        assert text[self.start:self.end] == self.original, (self.id, text[self.start:self.end], self.original)
        return text[: self.start] + self.replacement + text[self.end:]


def _is_operand_end(tok: Token | None) -> bool:
    if tok is None:
        return False
    if tok.kind == "num":
        return True
    if tok.kind == "id":
        return tok.text not in KEYWORDS_NOT_OPERANDS
    return tok.text in (")", "]")


_INT_RE = re.compile(r"^(0[xX][0-9a-fA-F']+|[0-9][0-9']*)([uUlL]*)$")


def _int_value(num: str) -> tuple[int, str, str] | None:
    """(value, digits-format, suffix) for an integer literal; None for floats and others."""
    m = _INT_RE.match(num)
    if not m:
        return None
    digits, suffix = m.group(1).replace("'", ""), m.group(2)
    if digits.lower().startswith("0x"):
        return int(digits, 16), "hex", suffix
    if len(digits) > 1 and digits.startswith("0"):
        return int(digits, 8), "oct", suffix
    return int(digits, 10), "dec", suffix


def _format_int(value: int, fmt: str, suffix: str, like: str) -> str:
    if fmt == "hex":
        width = len(like) - 2 - len(suffix)
        return like[:2] + format(value, "X" if any(ch.isupper() for ch in like[2:]) else "x").zfill(width) + suffix
    if fmt == "oct":
        return "0" + format(value, "o") + suffix
    return str(value) + suffix


_LVALUE = r"(?:this->)?[A-Za-z_]\w*(?:(?:\.|->)[A-Za-z_]\w*|\[[^\]\n;]*\])*"
_SDL_ASSIGN = re.compile(r"^[ \t]*(" + _LVALUE + r"\s*(?:=|\+=|-=|\*=|/=|%=|\|=|&=|\^=|<<=|>>=)(?!=)[^;\n]*;)[ \t]*$")
_SDL_INCDEC = re.compile(r"^[ \t]*((?:\+\+|--)" + _LVALUE + r"\s*;|" + _LVALUE + r"(?:\+\+|--)\s*;)[ \t]*$")
_SDL_RETURN = re.compile(r"^[ \t]*(return\b[^;\n]*;)[ \t]*$")
_SDL_CALL = re.compile(r"^[ \t]*(" + _LVALUE + r"(?:<[\w:, ]*>)?\([^;\n]*\)\s*;)[ \t]*$")
_SDL_PREV_OK = set(";{}:)") | {"else"}
_DECL_WORDS = {"return", "delete", "throw", "case", "goto", "using", "typedef", "break", "continue"}


def find_mutants(text: str, relpath: str, operators=OPERATORS) -> list[Mutant]:
    masked = mask_source(text)
    toks = tokenize(masked)
    line_starts = [0] + [i + 1 for i, ch in enumerate(text) if ch == "\n"]

    def pos(off: int) -> tuple[int, int]:
        lo, hi = 0, len(line_starts) - 1
        while lo < hi:
            mid = (lo + hi + 1) // 2
            if line_starts[mid] <= off:
                lo = mid
            else:
                hi = mid - 1
        return lo + 1, off - line_starts[lo] + 1

    out: list[Mutant] = []

    def add(op: str, start: int, end: int, repl: str) -> None:
        if op not in operators:
            return
        line, col = pos(start)
        out.append(Mutant(relpath, line, col, op, start, end, text[start:end], repl))

    ror = {"<": "<=", "<=": "<", ">": ">=", ">=": ">", "==": "!=", "!=": "=="}
    for k, t in enumerate(toks):
        prev = toks[k - 1] if k > 0 else None
        nxt = toks[k + 1] if k + 1 < len(toks) else None
        if t.kind == "op":
            if t.text in ror:
                if prev is not None and prev.text in ("operator", "template"):
                    continue
                if t.text in ("<", ">"):
                    # Comparisons are written with spaces on both sides; template brackets are not.
                    if not (masked[t.start - 1:t.start].isspace() and masked[t.end:t.end + 1].isspace()):
                        continue
                if not _is_operand_end(prev):
                    continue
                add("ROR", t.start, t.end, ror[t.text])
            elif t.text in ("+", "-") and _is_operand_end(prev):
                add("AOR", t.start, t.end, "-" if t.text == "+" else "+")
            elif t.text in ("+=", "-="):
                add("AOR", t.start, t.end, "-=" if t.text == "+=" else "+=")
            elif t.text in ("&&", "||") and _is_operand_end(prev):
                add("LCR", t.start, t.end, "||" if t.text == "&&" else "&&")
            elif t.text == "!" and not (prev is not None and prev.text == "operator"):
                add("NEG", t.start, t.end, "")
            elif t.text in ("++", "--"):
                add("INC", t.start, t.end, "--" if t.text == "++" else "++")
        elif t.kind == "num":
            parsed = _int_value(t.text)
            if parsed is None:
                continue
            value, fmt, suffix = parsed
            if value == 0:
                new = 1
            elif value == 1:
                new = 0
            elif value < (1 << 31):
                new = value + 1
            else:
                continue
            add("CR", t.start, t.end, _format_int(new, fmt, suffix, t.text))
        elif t.kind == "id":
            if t.text in ("true", "false"):
                add("BOOL", t.start, t.end, "false" if t.text == "true" else "true")
            elif t.text in ("min", "max") and nxt is not None and nxt.text in ("(", "<"):
                if prev is not None and prev.text in (".", "->"):
                    continue  # a member function named min/max, e.g. numeric_limits<T>::max is fine (::)
                if k >= 2 and toks[k - 2].text == "numeric_limits" or (k >= 3 and toks[k - 3].text == "numeric_limits"):
                    continue
                if prev is not None and prev.text == "::" and k >= 2 and toks[k - 2].text not in ("std",):
                    continue
                add("MINMAX", t.start, t.end, "max" if t.text == "min" else "min")

    if "SDL" in operators:
        for ln, start in enumerate(line_starts):
            end = text.find("\n", start)
            end = len(text) if end < 0 else end
            mline = masked[start:end]
            if not mline.strip():
                continue
            m = (_SDL_ASSIGN.match(mline) or _SDL_INCDEC.match(mline) or _SDL_RETURN.match(mline)
                 or _SDL_CALL.match(mline))
            if not m:
                continue
            stmt = m.group(1)
            first_word = re.match(r"\w+", stmt.strip())
            if m.re is _SDL_CALL and first_word and first_word.group(0) in _DECL_WORDS | KEYWORDS_NOT_OPERANDS:
                continue
            if m.re is _SDL_ASSIGN and first_word and first_word.group(0) in _DECL_WORDS:
                continue
            # The statement must start a statement: the previous significant character ends one.
            before = masked[:start].rstrip()
            if before:
                prev_word = re.search(r"(\w+)$", before)
                if not (before[-1] in _SDL_PREV_OK or (prev_word and prev_word.group(1) == "else")):
                    continue
                if before[-1] == ")":
                    # Only after if/for/while(...): find the matching '(' and look at the word before it.
                    depth, q = 0, len(before) - 1
                    while q >= 0:
                        if before[q] == ")":
                            depth += 1
                        elif before[q] == "(":
                            depth -= 1
                            if depth == 0:
                                break
                        q -= 1
                    kw = re.search(r"(\w+)\s*$", before[:max(q, 0)])
                    if not (kw and kw.group(1) in ("if", "for", "while")):
                        continue
            s = start + m.start(1)
            add("SDL", s, s + len(stmt), ";")

    out.sort(key=lambda mu: (mu.start, mu.op, mu.replacement))
    for idx, mu in enumerate(out):
        mu.id = f"{mu.file}:{mu.line}:{mu.col}:{mu.op}:{idx}"
    return out


def sample(mutants: list[Mutant], max_per_file: int | None, seed: int) -> list[Mutant]:
    """Deterministic per-file sample (independent of the order files are processed in)."""
    if not max_per_file or len(mutants) <= max_per_file:
        return list(mutants)
    rng = random.Random(f"{seed}:{mutants[0].file}")
    chosen = rng.sample(range(len(mutants)), max_per_file)
    return [mutants[i] for i in sorted(chosen)]


def unified(mu: Mutant, text: str) -> str:
    new = mu.apply(text)
    a, b = text.splitlines(keepends=True), new.splitlines(keepends=True)
    return "".join(difflib.unified_diff(a, b, f"a/{mu.file}", f"b/{mu.file}", n=0))


# ---------------------------------------------------------------------------------------------------
# Building


STRIP_PREFIXES = ("-fsanitize", "-fno-sanitize-recover", "-fprofile-instr-generate", "-fcoverage-mapping",
                  "-fno-omit-frame-pointer", "-O", "-g", "-Werror", "-MD", "-MT", "-MF", "-MQ")


SANITIZE = ["-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-D_GLIBCXX_ASSERTIONS"]


def clean_args(args: list[str], opt: str, source: str = "", sanitize: bool = False) -> list[str]:
    """Compile arguments without sanitizers, coverage, debug info, -Werror, output and source.
    With `sanitize`, ASan and UBSan are put back (the survivor re-check)."""
    res: list[str] = []
    skip = False
    for a in args[1:]:
        if a == source or (source and not a.startswith("-") and Path(a).name == Path(source).name):
            continue
        if skip:
            skip = False
            continue
        if a in ("-o", "-MF", "-MT", "-MQ"):
            skip = True
            continue
        if a == "-c":
            continue
        if a.startswith(STRIP_PREFIXES):
            continue
        res.append(a)
    # Mutants run without -Werror, except that falling off a non-void function stays an error.
    return res + [opt, "-Wno-everything", "-Werror=return-type"] + (SANITIZE if sanitize else [])


@dataclass
class Unit:
    source: str
    args: list[str]
    obj: Path
    deps: set[str] = field(default_factory=set)


class Suite:
    def __init__(self, name: str, out: Path, opt: str, log, sanitize: bool = False):
        self.name = name
        self.cfg = SUITES[name]
        self.sanitize = sanitize
        self.dir = out / (name + ("-asan" if sanitize else "") + ("" if opt == "-O1" else opt))
        self.opt = opt
        self.log = log
        self.units: list[Unit] = []
        self.binary = self.dir / self.cfg["binary"]
        self.base_time = 0.0
        self.compiler = shutil.which("clang++") or "clang++"
        self.ccache = shutil.which("ccache")

    def configure(self) -> None:
        cm = self.dir / "cmake"
        cm.mkdir(parents=True, exist_ok=True)
        env = dict(os.environ, CC="clang", CXX="clang++")
        subprocess.run(["cmake", "-S", str(self.cfg["source"]), "-B", str(cm), "-G", "Ninja",
                        "-DCMAKE_BUILD_TYPE=Debug", "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON", *self.cfg["cmake"]],
                       check=True, env=env, stdout=subprocess.DEVNULL)
        cc = json.loads((cm / "compile_commands.json").read_text())
        objdir = self.dir / "obj"
        objdir.mkdir(parents=True, exist_ok=True)
        for e in cc:
            if not any(f"CMakeFiles/{t}.dir/" in e.get("output", "") for t in self.cfg["targets"]):
                continue
            args = e["arguments"] if "arguments" in e else shlex.split(e["command"])
            src = str(Path(e["directory"], e["file"]).resolve())
            h = hashlib.sha1(src.encode()).hexdigest()[:8]
            self.units.append(Unit(src, clean_args(args, self.opt, e["file"], self.sanitize), objdir / f"{Path(src).stem}-{h}.o"))
        self.units.sort(key=lambda u: u.source)

    def compile(self, unit: Unit, obj: Path, overlay: Path | None = None, depfile: Path | None = None,
                use_ccache: bool = False) -> subprocess.CompletedProcess:
        cmd = [self.compiler, *unit.args, "-c", unit.source, "-o", str(obj)]
        if overlay is not None:
            cmd[1:1] = ["-ivfsoverlay", str(overlay)]
        if depfile is not None:
            cmd += ["-MD", "-MF", str(depfile)]
        if use_ccache and self.ccache:
            cmd.insert(0, self.ccache)
        env = dict(os.environ, CCACHE_DIR=str(self.dir.parent / "ccache"))
        return subprocess.run(cmd, cwd=str(self.dir), env=env, capture_output=True, text=True)

    def link(self, objs: list[Path], binary: Path) -> subprocess.CompletedProcess:
        extra = SANITIZE[:1] if self.sanitize else []
        return subprocess.run([self.compiler, *map(str, objs), *extra, "-o", str(binary)], capture_output=True,
                              text=True)

    def build_baseline(self, jobs: int) -> None:
        t0 = time.monotonic()
        with cf.ThreadPoolExecutor(jobs) as ex:
            res = list(ex.map(lambda u: (u, self.compile(u, u.obj, depfile=u.obj.with_suffix(".d"),
                                                          use_ccache=True)), self.units))
        for u, r in res:
            if r.returncode != 0:
                raise SystemExit(f"baseline compile failed: {u.source}\n{r.stderr}")
            u.deps = parse_depfile(u.obj.with_suffix(".d").read_text(), self.dir)
        r = self.link([u.obj for u in self.units], self.binary)
        if r.returncode != 0:
            raise SystemExit(f"baseline link failed:\n{r.stderr}")
        self.log(f"[{self.name}] baseline built in {time.monotonic() - t0:.1f}s ({len(self.units)} units)")
        t0 = time.monotonic()
        r = subprocess.run([str(self.binary)], cwd=str(self.dir), capture_output=True, text=True)
        self.base_time = time.monotonic() - t0
        if r.returncode != 0:
            raise SystemExit(f"[{self.name}] tests fail without mutation:\n{r.stdout[-4000:]}")
        self.log(f"[{self.name}] baseline tests pass in {self.base_time:.2f}s")

    def files(self) -> set[str]:
        return set().union(*(u.deps for u in self.units)) if self.units else set()


def parse_depfile(text: str, base: Path = Path(".")) -> set[str]:
    """Dependencies listed in a make-style depfile, as absolute paths (relative ones are from base)."""
    body = text.replace("\\\n", " ")
    body = body.split(":", 1)[1] if ":" in body else ""
    deps = set()
    for tok in re.split(r"(?<!\\)\s+", body.strip()):
        if tok:
            deps.add(str((base / tok.replace("\\ ", " ")).resolve()))
    return deps


def candidate_files(suites: list[Suite]) -> dict[str, Suite]:
    """Every file under the candidate roots that some suite compiles, mapped to the suite that owns its
    directory (the app tests also compile the core; core files are mutated against the core tests only)."""
    owner: dict[str, Suite] = {}
    for s in suites:
        for f in sorted(s.files()):
            p = Path(f)
            if p.suffix not in (".cpp", ".h"):
                continue
            if not p.is_relative_to(s.cfg["root"]):
                continue
            owner.setdefault(f, s)
    return owner


# ---------------------------------------------------------------------------------------------------
# Running mutants


@dataclass
class Result:
    id: str
    file: str
    line: int
    col: int
    op: str
    original: str
    replacement: str
    status: str            # killed | survived | no-compile | equivalent
    detail: str = ""       # "timeout", "crash", "tests failed", compiler message
    seconds: float = 0.0
    diff: str = ""


def run_mutant(suite: Suite, mu: Mutant, text: str, work: Path, timeout: float) -> Result:
    t0 = time.monotonic()
    work.mkdir(parents=True, exist_ok=True)
    src = str((REPO / mu.file).resolve())
    mfile = work / Path(mu.file).name
    mfile.write_text(mu.apply(text))
    overlay = work / "overlay.json"
    overlay.write_text(json.dumps({"version": 0, "case-sensitive": "true", "roots": [
        {"type": "file", "name": src, "external-contents": str(mfile)}]}))
    res = Result(mu.id, mu.file, mu.line, mu.col, mu.op, mu.original, mu.replacement, "", diff=unified(mu, text))
    objs: list[Path] = []
    identical = True
    for u in suite.units:
        if src not in u.deps:
            objs.append(u.obj)
            continue
        obj = work / u.obj.name
        r = suite.compile(u, obj, overlay=overlay)
        if r.returncode != 0:
            res.status = "no-compile"
            msg = [ln for ln in r.stderr.splitlines() if "error" in ln]
            res.detail = (msg[0] if msg else r.stderr.strip()[:200])[:300]
            res.seconds = time.monotonic() - t0
            return res
        if obj.read_bytes() != u.obj.read_bytes():
            identical = False
        objs.append(obj)
    if identical:
        res.status, res.detail = "equivalent", "TCE: object code identical"
        res.seconds = time.monotonic() - t0
        return res
    binary = work / suite.binary.name
    r = suite.link(objs, binary)
    if r.returncode != 0:
        res.status, res.detail = "no-compile", ("link: " + r.stderr.strip())[:300]
        res.seconds = time.monotonic() - t0
        return res
    try:
        p = subprocess.run([str(binary), "--abort-after=1", "--no-version"], cwd=str(suite.dir),
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
        if p.returncode == 0:
            res.status = "survived"
        else:
            res.status = "killed"
            res.detail = "crash" if p.returncode < 0 else "tests failed"
            failing = re.findall(rb"TEST CASE:\s+(.*)", p.stdout)
            if failing:
                res.detail += ": " + failing[0].decode(errors="replace").strip()[:120]
    except subprocess.TimeoutExpired:
        res.status, res.detail = "killed", "timeout"
    res.seconds = time.monotonic() - t0
    return res


# ---------------------------------------------------------------------------------------------------
# Reports


def summarize(results: list[Result]) -> dict:
    per: dict[str, dict] = {}
    for r in results:
        d = per.setdefault(r.file, {"mutants": 0, "killed": 0, "survived": 0, "no-compile": 0, "equivalent": 0,
                                    "timeouts": 0})
        d["mutants"] += 1
        d[r.status] += 1
        if r.detail == "timeout":
            d["timeouts"] += 1
    for d in per.values():
        scored = d["killed"] + d["survived"]
        d["score"] = round(100.0 * d["killed"] / scored, 1) if scored else 100.0
    tot = {k: sum(d[k] for d in per.values()) for k in ("mutants", "killed", "survived", "no-compile",
                                                        "equivalent", "timeouts")}
    scored = tot["killed"] + tot["survived"]
    tot["score"] = round(100.0 * tot["killed"] / scored, 2) if scored else 100.0
    return {"files": dict(sorted(per.items())), "total": tot}


def write_reports(out: Path, results: list[Result], meta: dict) -> dict:
    out.mkdir(parents=True, exist_ok=True)
    summary = summarize(results)
    data = {"meta": meta, "summary": summary, "results": [asdict(r) for r in results]}
    (out / "report.json").write_text(json.dumps(data, indent=1) + "\n")
    lines = ["# Mutation report", "", f"Seed {meta['seed']}, max per file {meta['max_per_file'] or 'all'}, "
             f"optimisation {meta['opt']}, {meta['seconds']:.0f} s.", "",
             "| File | Mutants | Killed | Survived | No compile | Equivalent (TCE) | Timeouts | Score |",
             "|---|---|---|---|---|---|---|---|"]
    for f, d in summary["files"].items():
        lines.append(f"| `{f}` | {d['mutants']} | {d['killed']} | {d['survived']} | {d['no-compile']} | "
                     f"{d['equivalent']} | {d['timeouts']} | {d['score']} % |")
    t = summary["total"]
    lines.append(f"| **total** | {t['mutants']} | {t['killed']} | {t['survived']} | {t['no-compile']} | "
                 f"{t['equivalent']} | {t['timeouts']} | **{t['score']} %** |")
    surv = [r for r in results if r.status == "survived"]
    lines += ["", f"## Survivors ({len(surv)})", ""]
    for r in surv:
        lines += [f"### {r.file}:{r.line}:{r.col} {r.op} `{r.original}` -> `{r.replacement or '(deleted)'}`", "",
                  "```diff", r.diff.rstrip(), "```", ""]
    (out / "report.md").write_text("\n".join(lines) + "\n")
    return summary


# ---------------------------------------------------------------------------------------------------


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--suite", choices=[*SUITES, "all"], default="all")
    ap.add_argument("--files", nargs="*", default=None,
                    help="restrict to files whose repository path ends with one of these")
    ap.add_argument("--max-per-file", type=int, default=0, help="sample at most N mutants per file (0 = all)")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 2)
    ap.add_argument("--opt", default="-O1", help="optimisation level for mutant builds")
    ap.add_argument("--operators", nargs="*", default=list(OPERATORS), choices=OPERATORS)
    ap.add_argument("--timeout-factor", type=float, default=10.0,
                    help="per-mutant test timeout = max(5 s, factor x baseline test time)")
    ap.add_argument("--out", type=Path, default=DEFAULT_OUT)
    ap.add_argument("--list", action="store_true", help="list the sampled mutants and exit (no build)")
    ap.add_argument("--min-score", type=float, default=None, help="exit 1 if the total score is below this")
    ap.add_argument("--no-sanitizer-recheck", action="store_true",
                    help="do not run the survivors again with ASan + UBSan (they catch mutants that only "
                         "corrupt memory or hit undefined behaviour)")
    ap.add_argument("--recheck-opt", default="-O0",
                    help="optimisation level of the re-check: -O0 keeps what -O1 may delete as undefined "
                         "(a side-effect-free endless loop) and tests the byte-identical equivalents again")
    args = ap.parse_args(argv)
    args.out = args.out.resolve()
    log = lambda s: print(s, file=sys.stderr, flush=True)  # noqa: E731

    names = list(SUITES) if args.suite == "all" else [args.suite]
    t_start = time.monotonic()
    suites = [Suite(n, args.out, args.opt, log) for n in names]
    if args.list:
        files = sorted(set(str(p) for root in CANDIDATE_ROOTS for p in root.rglob("*")
                           if p.suffix in (".cpp", ".h")))
        owner = {f: None for f in files}
    else:
        for s in suites:
            s.configure()
            s.build_baseline(args.jobs)
        owner = candidate_files(suites)
    # The sanitizer builds are made now too, from the same sources, so the re-check sees the same tree.
    asan: dict[str, Suite] = {}
    if not args.list and not args.no_sanitizer_recheck:
        for s in suites:
            asan[s.name] = Suite(s.name, args.out, args.recheck_opt, log, sanitize=True)
            asan[s.name].configure()
            asan[s.name].build_baseline(args.jobs)
    if args.files:
        owner = {f: s for f, s in owner.items() if any(f.endswith(x) for x in args.files)}
        if not owner:
            log("no matching files")
            return 2

    plan: list[tuple[Suite | None, Mutant, str]] = []
    for f in sorted(owner):
        text = Path(f).read_text()
        rel = str(Path(f).relative_to(REPO))
        muts = sample(find_mutants(text, rel, tuple(args.operators)), args.max_per_file, args.seed)
        plan += [(owner[f], m, text) for m in muts]
    if args.list:
        for _, m, _ in plan:
            print(f"{m.id}\t{m.original!r} -> {m.replacement!r}")
        return 0

    log(f"{len(plan)} mutants in {len(owner)} files, {args.jobs} jobs")
    results: list[Result] = []
    tmp = Path(tempfile.mkdtemp(prefix="mut-", dir=str(args.out)))
    try:
        with cf.ThreadPoolExecutor(args.jobs) as ex:
            futs = {}
            for k, (s, m, text) in enumerate(plan):
                timeout = max(5.0, args.timeout_factor * s.base_time)
                futs[ex.submit(run_mutant, s, m, text, tmp / f"w{k}", timeout)] = k
            done = 0
            for fut in cf.as_completed(futs):
                r = fut.result()
                results.append(r)
                shutil.rmtree(tmp / f"w{futs[fut]}", ignore_errors=True)
                done += 1
                if r.status == "survived" or done % 25 == 0:
                    log(f"[{done}/{len(plan)}] {r.status:10s} {r.id} {r.original!r}->{r.replacement!r}")
        # Second pass: the survivors, and the mutants -O1 proved equivalent, again with the sanitizers the
        # real test build uses and without optimisation (nothing undefined is optimised away).
        survivors = [k for k, r in enumerate(results) if r.status in ("survived", "equivalent")]
        if survivors and not args.no_sanitizer_recheck:
            by_id = {m.id: (s, m, text) for s, m, text in plan}
            log(f"re-checking {len(survivors)} survivors and equivalents with ASan + UBSan at {args.recheck_opt}")
            with cf.ThreadPoolExecutor(args.jobs) as ex:
                futs = {}
                for k in survivors:
                    s0, m, text = by_id[results[k].id]
                    s = asan[s0.name]
                    timeout = max(5.0, args.timeout_factor * s.base_time)
                    futs[ex.submit(run_mutant, s, m, text, tmp / f"a{k}", timeout)] = k
                for fut in cf.as_completed(futs):
                    k = futs[fut]
                    r = fut.result()
                    shutil.rmtree(tmp / f"a{k}", ignore_errors=True)
                    if r.status == "killed":
                        r.detail = f"sanitizer {args.recheck_opt}: " + r.detail
                        results[k] = r
                        log(f"killed by sanitizers: {r.id}")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    results.sort(key=lambda r: (r.file, int(r.id.rsplit(":", 1)[1])))
    meta = {"seed": args.seed, "max_per_file": args.max_per_file, "opt": args.opt, "jobs": args.jobs,
            "recheck": "off" if args.no_sanitizer_recheck else f"ASan+UBSan {args.recheck_opt}",
            "operators": args.operators, "seconds": time.monotonic() - t_start,
            "baseline_test_seconds": {s.name: round(s.base_time, 3) for s in suites}}
    summary = write_reports(args.out, results, meta)
    t = summary["total"]
    log(f"score {t['score']} % (killed {t['killed']}, survived {t['survived']}, no-compile {t['no-compile']}, "
        f"equivalent {t['equivalent']}, timeouts {t['timeouts']}) in {meta['seconds']:.0f}s; "
        f"report: {args.out / 'report.md'}")
    if args.min_score is not None and t["score"] < args.min_score:
        log(f"FAIL: mutation score {t['score']} % is below {args.min_score} %")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
