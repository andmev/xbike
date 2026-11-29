#!/usr/bin/env python3
"""Fail if llvm-cov export -summary-only totals are below the given thresholds."""
import argparse
import json
import sys


def pct(section):
    # A metric with nothing to cover (count 0) counts as fully covered.
    return 100.0 if section["count"] == 0 else section["percent"]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("json_file")
    ap.add_argument("--line", type=float, required=True)
    ap.add_argument("--branch", type=float, required=True)
    args = ap.parse_args()
    with open(args.json_file) as f:
        totals = json.load(f)["data"][0]["totals"]
    line, branch = pct(totals["lines"]), pct(totals["branches"])
    print(f"coverage: lines {line:.1f}% (min {args.line}), branches {branch:.1f}% (min {args.branch})")
    ok = line >= args.line and branch >= args.branch
    if not ok:
        print("FAIL: coverage below gate", file=sys.stderr)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
