"""Unit tests of the mutation tester's pure parts (lexing, operators, sampling, reports).

The build-and-run path needs clang and is exercised by firmware/scripts/mutate.sh in CI."""
import json
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import mutate  # noqa: E402


def muts(src, ops=mutate.OPERATORS):
    return mutate.find_mutants(src, "x.cpp", tuple(ops))


def pairs(src, ops=mutate.OPERATORS):
    return [(m.op, m.original, m.replacement) for m in muts(src, ops)]


# --- masking ------------------------------------------------------------------------------------------


def test_mask_keeps_length_and_newlines():
    src = 'int a = 1; // x < y\n/* a == b\n */ const char* s = "a < b"; char c = \'<\';\n'
    m = mutate.mask_source(src)
    assert len(m) == len(src)
    assert [i for i, c in enumerate(m) if c == "\n"] == [i for i, c in enumerate(src) if c == "\n"]
    assert "x < y" not in m and "a == b" not in m and '"a < b"' not in m and "'<'" not in m
    assert "int a = 1;" in m


def test_mask_preprocessor_lines_with_continuation():
    src = "#define F(a) \\\n  ((a) < 3)\nint x = 1 < 2;\n"
    m = mutate.mask_source(src)
    assert "<" not in m.splitlines()[1]
    assert "1 < 2" in m


def test_mask_raw_string_and_escapes():
    src = 'auto s = R"(a < "b" )"; auto t = "q\\"<"; int y = a < b;\n'
    m = mutate.mask_source(src)
    assert m.count("<") == 1 and "a < b" in m


def test_mask_digit_separator_is_not_a_char_literal():
    src = "int x = 1'000 + y; int z = a < b;\n"
    m = mutate.mask_source(src)
    assert "a < b" in m and "1'000" in m


def test_mask_static_assert():
    src = "static_assert(kA < 3, \"x\");\nbool f() { return a < b; }\n"
    m = mutate.mask_source(src)
    assert "kA" not in m and "a < b" in m


def test_no_mutants_in_comments_and_strings():
    src = '// return a < b; x = 1;\nconst char* s = "x == y && z";\n/* i++ */\n'
    assert [p for p in pairs(src) if p[0] != "CR"] == []


# --- operators ----------------------------------------------------------------------------------------


def test_relational_operators():
    src = "bool f(int a, int b) { return a < b || a <= b || a > b || a >= b || a == b || a != b; }\n"
    got = [(o, r) for op, o, r in pairs(src, ["ROR"])]
    assert got == [("<", "<="), ("<=", "<"), (">", ">="), (">=", ">"), ("==", "!="), ("!=", "==")]


def test_template_brackets_are_not_relational():
    src = "auto x = static_cast<int>(y); std::array<int, 3> a; bool c = p->q < r;\n"
    got = [(o, r) for op, o, r in pairs(src, ["ROR"])]
    assert got == [("<", "<=")]


def test_operator_declarations_are_skipped():
    src = "bool operator==(const A&, const A&); bool operator<(A, A);\n"
    assert pairs(src, ["ROR"]) == []


def test_arithmetic_binary_only():
    src = "int f(int a) { int b = -a; return a + b - 2 + (a) - x[1]; }\n"
    got = [(o, r) for op, o, r in pairs(src, ["AOR"])]
    assert got == [("+", "-"), ("-", "+"), ("+", "-"), ("-", "+")]


def test_compound_assign_and_increment():
    src = "void f() { a += 2; b -= 1; ++c; d--; }\n"
    assert [(o, r) for op, o, r in pairs(src, ["AOR"])] == [("+=", "-="), ("-=", "+=")]
    assert [(o, r) for op, o, r in pairs(src, ["INC"])] == [("++", "--"), ("--", "++")]


def test_logical_and_negation():
    src = "bool f() { return a && !b || c != d; }\n"
    assert [(o, r) for op, o, r in pairs(src, ["LCR"])] == [("&&", "||"), ("||", "&&")]
    assert [(o, r) for op, o, r in pairs(src, ["NEG"])] == [("!", "")]


def test_constants():
    src = "int a = 0; int b = 1; int c = 7u; int d = 0x0F; float e = 1.5F; long f = 1'000; double g = 2e+3;\n"
    got = [(o, r) for op, o, r in pairs(src, ["CR"])]
    assert got == [("0", "1"), ("1", "0"), ("7u", "8u"), ("0x0F", "0x10"), ("1'000", "1001")]


def test_bool_and_minmax():
    src = "bool t = true; auto m = std::min(a, b); auto n = std::max<int>(a, b); auto l = numeric_limits<int>::max();\n"
    assert [(o, r) for op, o, r in pairs(src, ["BOOL"])] == [("true", "false")]
    assert [(o, r) for op, o, r in pairs(src, ["MINMAX"])] == [("min", "max"), ("max", "min")]


def test_statement_deletion_forms():
    src = (
        "int f(int a) {\n"
        "  int x = 1;\n"            # declaration: never deleted
        "  x = a + 1;\n"            # assignment
        "  s_.count += 2;\n"        # compound assignment on a member
        "  ++x;\n"                  # increment
        "  if (a) return 3;\n"      # not at line start: not deleted
        "  if (a)\n"
        "    return 4;\n"           # after if (...): deleted
        "  foo(a, b);\n"            # call statement
        "  int y = g(a,\n"
        "            b);\n"         # continuation of a declaration: not a statement
        "  return x;\n"
        "}\n"
    )
    got = [o for op, o, r in pairs(src, ["SDL"])]
    assert got == ["x = a + 1;", "s_.count += 2;", "++x;", "return 4;", "foo(a, b);", "return x;"]
    assert all(m.replacement == ";" for m in muts(src, ["SDL"]))


def test_apply_and_positions():
    src = "int f() {\n  return a < b;\n}\n"
    (m,) = muts(src, ["ROR"])
    assert (m.line, m.col) == (2, 12)
    assert m.apply(src) == "int f() {\n  return a <= b;\n}\n"
    assert m.id == "x.cpp:2:12:ROR:0"
    diff = mutate.unified(m, src)
    assert "-  return a < b;" in diff and "+  return a <= b;" in diff


def test_apply_refuses_stale_text():
    src = "bool f() { return a < b; }\n"
    (m,) = muts(src, ["ROR"])
    with pytest.raises(AssertionError):
        m.apply(src.replace("a < b", "a > b"))


# --- determinism and sampling -------------------------------------------------------------------------


SAMPLE_SRC = "\n".join(f"int f{i}(int a) {{ return a < {i} && a + 1 > 2; }}" for i in range(30)) + "\n"


def test_find_mutants_is_deterministic():
    a = [m.id for m in muts(SAMPLE_SRC)]
    b = [m.id for m in muts(SAMPLE_SRC)]
    assert a == b and len(a) > 100


def test_sampling_is_seeded_sorted_and_bounded():
    all_m = muts(SAMPLE_SRC)
    s1 = mutate.sample(all_m, 20, seed=7)
    s2 = mutate.sample(list(all_m), 20, seed=7)
    s3 = mutate.sample(all_m, 20, seed=8)
    assert [m.id for m in s1] == [m.id for m in s2]
    assert [m.id for m in s1] != [m.id for m in s3]
    assert len(s1) == 20 and [m.start for m in s1] == sorted(m.start for m in s1)
    assert mutate.sample(all_m, 0, seed=1) == all_m
    assert mutate.sample(all_m[:5], 20, seed=1) == all_m[:5]


# --- build helpers and reports ------------------------------------------------------------------------


def test_clean_args_strips_instrumentation_and_output():
    args = ["/usr/bin/clang++", "-I/x", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
            "-fprofile-instr-generate", "-fcoverage-mapping", "-O0", "-g", "-Werror", "-Wall", "-std=gnu++17",
            "-o", "obj/a.o", "-c", "/src/a.cpp"]
    got = mutate.clean_args(args, "-O1", "/src/a.cpp")
    assert got[:3] == ["-I/x", "-Wall", "-std=gnu++17"]
    assert "-O1" in got and "-Werror=return-type" in got
    for bad in ("-O0", "-g", "-Werror", "-o", "obj/a.o", "-c", "/src/a.cpp"):
        assert bad not in got
    assert not any(a.startswith("-fsanitize") or a.startswith("-fprofile") for a in got)


def test_parse_depfile(tmp_path):
    text = "obj/a.o: ../src/a.cpp \\\n  /usr/include/x.h ../inc/my\\ file.h\n"
    deps = mutate.parse_depfile(text, tmp_path / "b")
    assert str((tmp_path / "src/a.cpp").resolve()) in deps
    assert "/usr/include/x.h" in deps
    assert str((tmp_path / "inc/my file.h").resolve()) in deps


def _r(status, file="a.cpp", detail=""):
    return mutate.Result("a.cpp:1:1:ROR:0", file, 1, 1, "ROR", "<", "<=", status, detail)


def test_summary_and_reports(tmp_path):
    results = [_r("killed"), _r("killed", detail="timeout"), _r("survived"), _r("no-compile"),
               _r("equivalent"), _r("killed", file="b.cpp")]
    meta = {"seed": 1, "max_per_file": 0, "opt": "-O1", "seconds": 1.0}
    s = mutate.write_reports(tmp_path, results, meta)
    assert s["files"]["a.cpp"]["score"] == pytest.approx(66.7)
    assert s["files"]["a.cpp"]["timeouts"] == 1
    assert s["total"]["score"] == pytest.approx(75.0)
    data = json.loads((tmp_path / "report.json").read_text())
    assert data["summary"]["total"]["survived"] == 1
    md = (tmp_path / "report.md").read_text()
    assert "## Survivors (1)" in md and "| **total** | 6 |" in md


def test_list_mode_runs_without_a_compiler(capsys):
    assert mutate.main(["--list", "--files", "core/src/cadence.cpp", "--max-per-file", "5", "--seed", "3"]) == 0
    out = capsys.readouterr().out.strip().splitlines()
    assert len(out) == 5 and all(line.startswith("firmware/core/src/cadence.cpp:") for line in out)
