#!/usr/bin/env python3
"""Bank-crossing lint and memory guardrails for SDCC 8051 banked builds.

Usage:
    python3 tools/bank_lint.py <builddir> [--stack-min N]

<builddir> holds rtlplayground.map (linker map), rtlplayground.mem (memory
report, needed only by --stack-min) and the per-module SDCC assembly files
(*.asm, searched recursively).

Checks:
  1. A direct lcall/ljmp/acall/ajmp whose target is a function in a BANKn area
     other than the caller's area is a FAIL. The caller may be in another bank
     or in common code (HOME, GSINIT*, CSEG, CONST, XINIT, ...); both crash at
     runtime. Calls into common code are fine. Banked calls go through the
     trampoline (`mov r0/r1/r2,#_sym` then `lcall __sdcc_banked_call`); they
     never name the bank symbol in an lcall and are not flagged.
  2. --stack-min N: "with N bytes available" in rtlplayground.mem must be >= N.
  3. One summary line: common code bytes (code areas below 0x10000, bank areas
     excluded) against the 16384-byte common window; over the limit is a FAIL.

Symbol areas come from the map (global symbols). Labels seen in the .asm files
fill the gaps for static functions, which the map does not list.

Exit codes: 0 PASS; 1 FAIL (violations, stack or common overflow);
2 NOT_RUN (map or .asm files missing, no call sites parsed, or stack figure
absent). NOT_RUN is never a pass.
"""
import argparse
import re
import sys
from pathlib import Path

COMMON_LIMIT = 0x4000
ADDR_LIMIT = 0x10000

AREA_RE = re.compile(
    r"^([A-Z][A-Z0-9_]*)\s+([0-9A-F]{8})\s+([0-9A-F]{8})\s+=\s+\d+\.\s+bytes\s+\(([^)]*)\)")
SYM_RE = re.compile(r"^C:\s+[0-9A-F]{8}\s+(\S+)")
AREA_DIR_RE = re.compile(r"^\s*\.area\s+(\S+)\s*\(([^)]*)\)", re.IGNORECASE)
LABEL_RE = re.compile(r"^([A-Za-z_][A-Za-z0-9_$]*)::?")
CALL_RE = re.compile(r"^\s*(?:lcall|ljmp|acall|ajmp)\s+([A-Za-z_][A-Za-z0-9_$]*)", re.IGNORECASE)
MEM_RE = re.compile(r"with (\d+) bytes available")
BANK_RE = re.compile(r"^BANK[1-4]$")


def read_map(path):
    """Return ({area: (addr, is_code, size)}, {global code symbol: area})."""
    areas, symbols, current = {}, {}, None
    for line in path.read_text(errors="replace").splitlines():
        m = AREA_RE.match(line)
        if m:
            name, addr, size, attrs = m.groups()
            current = name
            areas.setdefault(name, (int(addr, 16), "CODE" in attrs.split(","), int(size, 16)))
            continue
        m = SYM_RE.match(line)
        if m and current:
            symbols.setdefault(m.group(1), current)
    return areas, symbols


def scan_asm(path, label_areas):
    """Return (function, caller_area, target) for each direct jump/call in code.

    Code labels seen in the file are recorded in label_areas (name -> area).
    """
    sites, area, func = [], None, "<top>"
    for line in path.read_text(errors="replace").splitlines():
        code = line.split(";", 1)[0]
        m = AREA_DIR_RE.match(code)
        if m:
            area = m.group(1) if "CODE" in m.group(2).upper() else None
            continue
        m = LABEL_RE.match(code)
        if m:
            func = m.group(1)
            if area:
                label_areas.setdefault(func, area)
            continue
        m = CALL_RE.match(code)
        if m and area:
            sites.append((func, area, m.group(1)))
    return sites


def stack_available(path):
    """Return the free stack bytes reported in the .mem file, or None."""
    if not path.is_file():
        return None
    m = MEM_RE.search(path.read_text(errors="replace"))
    return int(m.group(1)) if m else None


def common_usage(areas):
    """Return (used_bytes, one-line description) for common code areas."""
    common = {n: (a, s) for n, (a, is_code, s) in areas.items()
              if is_code and a < ADDR_LIMIT and not BANK_RE.match(n) and s}
    used = sum(s for _, s in common.values())
    ordered = sorted(common.items(), key=lambda kv: kv[1][0])
    parts = ", ".join(f"{n} {s}" for n, (_, s) in ordered)
    line = f"common code: {used} / {COMMON_LIMIT} bytes ({parts}); free {COMMON_LIMIT - used}"
    return used, line


def main(argv=None):
    ap = argparse.ArgumentParser(description="Bank-crossing lint for SDCC banked builds.")
    ap.add_argument("builddir", type=Path)
    ap.add_argument("--stack-min", type=int, metavar="N",
                    help="fail if stack bytes available in rtlplayground.mem is below N")
    args = ap.parse_args(argv)
    build = args.builddir
    mapf = build / "rtlplayground.map"
    asms = sorted(build.rglob("*.asm"))
    if not mapf.is_file() or not asms:
        print(f"NOT_RUN: need {mapf} and *.asm under {build} (found {len(asms)} .asm files)")
        return 2

    areas, map_syms = read_map(mapf)
    label_areas, sites = {}, []
    for f in asms:
        sites += [(f.stem, func, caller, target)
                  for func, caller, target in scan_asm(f, label_areas)]
    if not sites:
        print(f"NOT_RUN: no lcall/ljmp/acall/ajmp parsed from {len(asms)} .asm files")
        return 2

    failures, unresolved, notrun = [], 0, None
    for module, func, caller, target in sites:
        callee = map_syms.get(target) or label_areas.get(target)
        if callee is None:
            unresolved += 1
        elif BANK_RE.match(callee) and callee != caller:
            failures.append(f"{module}: {func} -> {target} ({caller} -> {callee})")

    # If most targets cannot be placed, the map or label parsing has drifted
    # and a PASS would guard nothing.
    if unresolved * 2 > len(sites):
        notrun = f"{unresolved} of {len(sites)} call targets unresolved"

    if args.stack_min is not None:
        avail = stack_available(build / "rtlplayground.mem")
        if avail is None:
            notrun = notrun or "stack figure not found in rtlplayground.mem"
        elif avail < args.stack_min:
            failures.append(f"stack: {avail} bytes available, need >= {args.stack_min}")

    used, usage_line = common_usage(areas)
    if used > COMMON_LIMIT:
        failures.append(f"common code overflow: {used} > {COMMON_LIMIT} bytes")

    for line in failures:
        print(line)
    print(usage_line)
    print(f"checked {len(sites)} call sites in {len(asms)} .asm files; "
          f"{unresolved} targets not in map or labels (skipped)")
    if failures:
        print(f"bank_lint: FAIL ({len(failures)} problem(s))")
        return 1
    if notrun:
        print(f"NOT_RUN: {notrun}")
        return 2
    print("bank_lint: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
