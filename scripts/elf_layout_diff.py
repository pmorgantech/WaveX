#!/usr/bin/env python3
"""Report how code and data moved between two Daisy ELFs.

Use with every A/B: a stage delta between images whose cached code layout
moved can come from I-cache conflicts rather than the change under test.
The Cortex-M7 caches QSPI (0x90...) and cacheable D2 (0x30008000 and up)
fetches through a 16 KiB I-cache with 32-byte lines; ITCM and DTCM are
uncached, so shifts there change no cache behaviour. ITCM is fetched 64 bits
at a time, so ITCM code moved by other than a multiple of 8 bytes changes
branch-target alignment; that is reported too.

For each allocated output section this prints the size change and a
histogram of per-symbol address shifts. --callees lists QSPI and D2
functions reached through veneers (the callback's cross-region calls) whose
address changed. Run from the repo root:
    python3 scripts/elf_layout_diff.py A.elf B.elf --callees
"""

import argparse
import collections
import subprocess

LINE = 32  # Cortex-M7 cache line, bytes
FETCH = 8  # ITCM fetch width, bytes
ITCM = (0x0, 0x10000)
CACHED_CODE = ((0x30008000, 0x30048000), (0x90000000, 0x98000000))


def run(tool, *args):
    out = subprocess.run([tool, *args], capture_output=True, text=True)
    out.check_returncode()
    return out.stdout


def sections(objdump, elf):
    """Allocated sections: name -> (vma, size)."""
    found = {}
    lines = run(objdump, "-h", elf).splitlines()
    for i, line in enumerate(lines):
        parts = line.split()
        if len(parts) < 7 or not parts[0].isdigit():
            continue
        flags = lines[i + 1] if i + 1 < len(lines) else ""
        if "ALLOC" in flags:
            found[parts[1]] = (int(parts[3], 16), int(parts[2], 16))
    return found


def symbols(nm, elf):
    """(name, type) -> (address, size); veneers and duplicates skipped."""
    found, dupes = {}, set()
    for line in run(nm, "-S", "--defined-only", elf).splitlines():
        parts = line.split()
        if len(parts) != 4 or parts[3].endswith("_veneer"):
            continue
        key = (parts[3], parts[2].lower())
        if key in found:
            dupes.add(key)
        found[key] = (int(parts[0], 16), int(parts[1], 16))
    for key in dupes:
        del found[key]
    return found


def owner(table, address):
    for name, (start, size) in table.items():
        if start <= address < start + size:
            return name
    return "?"


def cached(address):
    return any(lo <= address < hi for lo, hi in CACHED_CODE)


def veneer_targets(objdump, elf):
    """Addresses (Thumb bit cleared) that veneers branch to."""
    targets, in_veneer = set(), False
    for line in run(objdump, "-d", "--no-show-raw-insn", elf).splitlines():
        if line.endswith("_veneer>:"):
            in_veneer = True
        elif in_veneer and ".word" in line:
            targets.add(int(line.split()[-1], 16) & ~1)
            in_veneer = False
    return targets


def fmt_shift(shift, count):
    lines = f" ({shift // LINE:+d} lines)" if shift % LINE == 0 else ""
    return f"{shift:+d} B{lines} x{count}"


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("a")
    parser.add_argument("b")
    parser.add_argument("--callees", action="store_true")
    parser.add_argument("--nm", default="arm-none-eabi-nm")
    parser.add_argument("--objdump", default="arm-none-eabi-objdump")
    args = parser.parse_args()

    sec_a = sections(args.objdump, args.a)
    sec_b = sections(args.objdump, args.b)
    sym_a, sym_b = symbols(args.nm, args.a), symbols(args.nm, args.b)

    shifts = collections.defaultdict(collections.Counter)
    moved_cached = collections.Counter()
    realigned_itcm = 0
    for key in sym_a.keys() & sym_b.keys():
        addr_a, addr_b = sym_a[key][0], sym_b[key][0]
        where_a, where_b = owner(sec_a, addr_a), owner(sec_b, addr_b)
        where = where_a if where_a == where_b else f"{where_a}->{where_b}"
        shifts[where][addr_b - addr_a] += 1
        code = key[1] in "tw"
        if code and addr_a != addr_b and cached(addr_a) and cached(addr_b):
            moved_cached[where] += 1
        in_itcm = ITCM[0] <= addr_a < ITCM[1] and ITCM[0] <= addr_b < ITCM[1]
        if code and in_itcm and (addr_b - addr_a) % FETCH:
            realigned_itcm += 1

    print(
        f"{'section':24} {'vma A':>10} {'vma B':>10} {'size B':>8} "
        f"{'delta':>7}  symbol shifts"
    )

    def start(name):
        return (sec_b.get(name) or sec_a.get(name))[0]

    for name in sorted(sec_a.keys() | sec_b.keys(), key=start):
        va, sa = sec_a.get(name, (0, 0))
        vb, sb = sec_b.get(name, (0, 0))
        top = shifts[name].most_common(4)
        hist = ", ".join(fmt_shift(s, c) for s, c in top)
        print(f"{name:24} {va:10x} {vb:10x} {sb:8d} {sb - sa:+7d}  {hist}")
    for where, hist in sorted(shifts.items()):
        if "->" in where:
            print(f"moved between sections: {where} x{sum(hist.values())}")

    if moved_cached:
        detail = ", ".join(f"{n} {c}" for n, c in moved_cached.items())
        print(f"cached code layout: MOVED ({detail} functions)")
    else:
        print("cached code layout: identical")
    if realigned_itcm:
        print(f"ITCM fetch alignment: CHANGED ({realigned_itcm} functions)")
    else:
        print("ITCM fetch alignment: kept")

    if args.callees:
        targets_b = veneer_targets(args.objdump, args.b)
        by_addr = {addr: key for key, (addr, _) in sym_b.items()}
        print("cross-region callees in cached memory (B), moved:")
        for addr in sorted(targets_b):
            key = by_addr.get(addr)
            if key is None or not cached(addr) or key not in sym_a:
                continue
            shift = addr - sym_a[key][0]
            if shift:
                print(f"  {shift:+6d} B  {addr:08x}  {key[0][:90]}")


if __name__ == "__main__":
    main()
