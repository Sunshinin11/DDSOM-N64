#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""port_n64/hot.ld from profiles of the running ROM: the functions that run most, side by side in memory.

    python3 tools/hot_layout.py ROM.elf PROFILE [PROFILE ...] > port_n64/hot.ld

A profile is a text file of lines "address cycles count" (one per instruction address, hexadecimal; the ares-64 test runner writes
them). Every profile weighs the same.

The VR4300 has a 16 KB direct-mapped instruction cache: two functions whose addresses differ by a multiple of 16 KB push
each other out. A frame has two phases that do not interleave (the game's logic, then the drawing), so the hot code goes
in two contiguous groups of up to 16 KB: inside a group nothing collides. What is left follows, hottest first.
"""
import bisect
import collections
import os
import re
import subprocess
import sys

BUDGET = 16 * 1024
TAIL = 96 * 1024
PREFIX = os.path.join(os.environ.get("N64_INST", "/opt/libdragon"), "bin", "mips64-elf-")
# (idle waiting, or only in measuring ROMs)
SKIP = re.compile(r"printf|strlen|wctomb|isviewer|debugf|^main$|Report|display_try_get|get_ticks|^_start|__ss")
RENDER = re.compile(r"rdp_video\.cpp|/rdpq/|rspq|surface\.c|display\.c")


def main():
    elf, profiles = sys.argv[1], sys.argv[2:]
    funcs = []
    for line in subprocess.run([PREFIX + "nm", "-S", "--defined-only", elf], capture_output=True, text=True).stdout.splitlines():
        p = line.split()
        if len(p) == 4 and p[2] in "TtWw":
            funcs.append((int(p[0], 16) & 0xFFFFFFFF, int(p[1], 16), p[3]))
    funcs.sort()
    starts = [f[0] for f in funcs]
    weight = collections.Counter()
    for path in profiles:
        mine, total = collections.Counter(), 0
        for line in open(path):
            p = line.split()
            if len(p) < 2:
                continue
            at, n = int(p[0], 16) & 0xFFFFFFFF, int(p[1])
            i = bisect.bisect_right(starts, at) - 1
            if i >= 0 and at < funcs[i][0] + funcs[i][1]:
                mine[i] += n
                total += n
        for i, n in mine.items():
            weight[i] += n / total
    cand = [i for i in weight if funcs[i][1] and not SKIP.search(funcs[i][2])]
    files = subprocess.run([PREFIX + "addr2line", "-e", elf] + ["%x" % funcs[i][0] for i in cand], capture_output=True,
                           text=True).stdout.splitlines()
    group = {i: "render" if RENDER.search(f) else "logic" for i, f in zip(cand, files)}
    out, used = {"render": [], "logic": [], "rest": []}, collections.Counter()
    for i in sorted(cand, key=lambda i: -weight[i] / max(funcs[i][1], 64)):
        size = (funcs[i][1] + 31) & ~31  # (-falign-functions=32)
        g = group[i]
        if size > BUDGET // 2 or used[g] + size > BUDGET:
            g = "rest"
            if used[g] + size > TAIL:
                continue
        out[g].append(i)
        used[g] += size
    print(".text : {")
    for g in ("render", "logic", "rest"):
        print("  /* %s: %d funcoes, %d bytes */" % (g, len(out[g]), used[g]))
        for i in out[g]:
            print("  *(.text.%s)" % funcs[i][2])
    print("}")
    whole = sum(weight.values())
    print({g: "%d bytes, %.0f%% do tempo" % (used[g], 100 * sum(weight[i] for i in out[g]) / whole) for g in out}, file=sys.stderr)


main()
