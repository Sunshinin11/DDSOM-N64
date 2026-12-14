#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Imagens [fbN] do log de uma ROM de medicao (-DDDSOM_FB_DUMP=...) -> PNG; e compara dois logs pixel a pixel.

    python3 tools/fb2png.py LOG PREFIXO            (PREFIXO_shotN.png)
    python3 tools/fb2png.py --compare LOG_A LOG_B  (pixels diferentes em cada quadro)"""
import collections
import re
import sys


def shots(log):
    rows = collections.defaultdict(dict)
    for line in open(log, "rb").read().decode("latin-1").splitlines():
        m = re.match(r"\[fb(\d+)\] (\d{3}) ([0-9a-f]+)$", line)
        if m:
            rows[int(m.group(1))][int(m.group(2))] = m.group(3)
    return rows


def main():
    if sys.argv[1] == "--compare":
        a, b = shots(sys.argv[2]), shots(sys.argv[3])
        for shot in sorted(set(a) | set(b)):
            ra, rb = a.get(shot, {}), b.get(shot, {})
            diff = 0
            for y in set(ra) | set(rb):
                la, lb = ra.get(y, ""), rb.get(y, "")
                diff += sum(1 for i in range(0, max(len(la), len(lb)), 4) if la[i:i + 4] != lb[i:i + 4])
            print("quadro %d: %d pixels diferentes (%d/%d linhas)" % (shot, diff, len(ra), len(rb)))
        return
    from PIL import Image
    for shot, r in sorted(shots(sys.argv[1]).items()):
        w = len(r[min(r)]) // 4
        im = Image.new("RGB", (w, len(r)))
        p = im.load()
        for y in range(len(r)):
            h = r.get(y, "")
            for x in range(min(w, len(h) // 4)):
                v = int(h[4 * x:4 * x + 4], 16)
                p[x, y] = (((v >> 11) & 31) * 255 // 31, ((v >> 6) & 31) * 255 // 31, ((v >> 1) & 31) * 255 // 31)
        im.save("%s_shot%d.png" % (sys.argv[2], shot))
        print("ok", shot)


if __name__ == "__main__":
    main()
