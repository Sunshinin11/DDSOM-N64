#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""port_n64/hot.ld a partir do perfil por amostragem ([DDSOM_SAMPLE] de uma ROM de medicao) e do ELF dela.

    python3 tools/hot_layout.py LOG ELF > port_n64/hot.ld

O cache de instrucoes do VR4300 tem 16 KB e mapeamento direto: duas funcoes cujo endereco difere de um multiplo de
16 KB disputam as mesmas linhas. As funcoes mais quentes (mais amostras por byte de codigo) vao juntas no comeco do
.text, ate somarem 16 KB: entre elas nao ha conflito (o Tomb Raider 64 mediu 1,6 a 1,9 ms por quadro com isso).
O resultado e um --section-ordering-file (o Makefile.test o passa ao ligador quando existe)."""
import bisect
import re
import subprocess
import sys

BUDGET = 16 * 1024


def main():
    log, elf = sys.argv[1], sys.argv[2]
    nm = subprocess.run(["/opt/libdragon-gta/bin/mips64-elf-nm", "-n", "-S", "--defined-only", elf],
                        capture_output=True, text=True).stdout
    syms = []
    for line in nm.splitlines():
        parts = line.split()
        if len(parts) == 4 and parts[2] in "TtWw":
            syms.append((int(parts[0], 16) & 0xFFFFFFFF, int(parts[1], 16), parts[3]))
    syms.sort()
    addrs = [a for a, _, _ in syms]
    hits = {}
    for line in open(log, "rb").read().decode("latin-1").splitlines():
        m = re.search(r"\[DDSOM_SAMPLE\] addr=([0-9a-f]+) count=(\d+)", line)
        if not m:
            continue
        a, n = int(m.group(1), 16), int(m.group(2))
        i = bisect.bisect_right(addrs, a) - 1
        if i < 0 or a >= syms[i][0] + max(syms[i][1], 64):
            continue
        hits[i] = hits.get(i, 0) + n
    # (o que so existe nas ROMs de medicao: o texto do log e os dumps de imagem)
    skip = re.compile(r"printf|vfprintf|strlen|wctomb|io_write|isviewer|debugf|^main$|Report|Sample")
    ranked = sorted((i for i in hits if not skip.search(syms[i][2])), key=lambda i: -hits[i] / max(syms[i][1], 32))
    total, chosen = 0, []
    for i in ranked:
        size = syms[i][1]
        if size == 0 or size > 4096 or total + size > BUDGET:
            continue
        chosen.append(syms[i][2])
        total += (size + 31) & ~31  # (-falign-functions=32)
    print(".text : {")
    for name in chosen:
        print("  *(.text.%s)" % name)
    print("}")
    print("// %d funcoes, %d bytes" % (len(chosen), total), file=sys.stderr)


if __name__ == "__main__":
    main()
