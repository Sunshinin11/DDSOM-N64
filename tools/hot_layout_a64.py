#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""port_n64/hot.ld a partir do perfil exato do ares-64 (ares-test, cpuProfile) e do ELF da mesma ROM.

    python3 tools/hot_layout_a64.py ELF PERFIL.json [PERFIL2.json ...] > port_n64/hot.ld

O cache de instrucoes do VR4300 tem 16 KB e mapeamento direto: duas funcoes cujo endereco difere de um multiplo de
16 KB disputam as mesmas linhas. O quadro tem duas fases que nao se intercalam (a logica do jogo, depois o desenho),
entao o codigo quente vira dois grupos contiguos de ate 16 KB cada: o do desenho (rdp_video.cpp, rdpq/rspq) e o da
logica (todo o resto). Dentro de cada grupo nenhuma funcao tira a outra do cache; entre os grupos a troca e uma vez
por fase. Em cada grupo entram as funcoes com mais tempo proprio por byte (perfil exato, nao amostragem), inclusive as
grandes (ate 10 KB), que o hot_layout.py antigo deixava de fora."""
import json
import re
import subprocess
import sys

BUDGET = 16 * 1024
NM = "/opt/libdragon-gta/bin/mips64-elf-nm"
A2L = "/opt/libdragon-gta/bin/mips64-elf-addr2line"
# (so existe nas ROMs de medicao, ou e espera ociosa: nao ocupa o cache do jogo de verdade)
SKIP = re.compile(r"printf|vfprintf|strlen|wctomb|io_write|isviewer|debugf|^main$|Report|Sample|ProfileNative|"
                  r"display_try_get|get_ticks|^\[|_GLOBAL__sub_I|__ssprint|__ssputs|__sigtramp|__rsp_check_assert")
RENDER = re.compile(r"rdp_video\.cpp|/rdpq/|rspq|surface\.c|display\.c")


def main():
    elf, profiles = sys.argv[1], sys.argv[2:]
    # (pelo nome legivel, que o perfil traz: os enderecos mudam de uma ROM de medicao para outra)
    plain = subprocess.run([NM, "-S", "--defined-only", elf], capture_output=True, text=True).stdout.splitlines()
    nice = subprocess.run([NM, "-S", "-C", "--defined-only", elf], capture_output=True, text=True).stdout.splitlines()
    mangled, byname = {}, {}
    for line, pretty in zip(plain, nice):
        p, q = line.split(), pretty.split(maxsplit=3)
        if len(p) == 4 and p[2] in "TtWw" and len(q) == 4:
            a = int(p[0], 16) & 0xFFFFFFFF
            mangled[a] = (p[3], int(p[1], 16))
            byname.setdefault(q[3], a)
    excl = {}
    for path in profiles:
        for r in json.load(open(path)):
            a = byname.get(r["name"])
            if a is not None and not SKIP.search(r["name"]):
                excl[a] = excl.get(a, 0) + r["excl"] / 2  # (ticks -> ciclos)
    cand = [a for a in excl if 0 < mangled[a][1] <= 10240 and excl[a] > 0]
    files = subprocess.run([A2L, "-e", elf] + ["%x" % a for a in cand], capture_output=True, text=True).stdout.splitlines()
    group = {a: ("render" if RENDER.search(f) else "logic") for a, f in zip(cand, files)}
    out = {"render": [], "logic": []}
    used = {"render": 0, "logic": 0}
    # O desenho primeiro pelas funcoes de mais tempo proprio (as grandes do laco de desenho precisam caber juntas: Draw,
    # BlitList, DrawPlane, Fetch), o resto de cada grupo por tempo por byte
    order = sorted(cand, key=lambda a: -excl[a] / max(mangled[a][1], 64))
    big = [a for a in sorted(cand, key=lambda a: -excl[a]) if group[a] == "render"][:4]
    for a in big + [a for a in order if a not in big]:
        g, size = group[a], (mangled[a][1] + 31) & ~31  # (-falign-functions=32)
        if used[g] + size > BUDGET:
            continue
        out[g].append(mangled[a][0])
        used[g] += size
    print(".text : {")
    for g in ("render", "logic"):
        print("  /* %s: %d funcoes, %d bytes */" % (g, len(out[g]), used[g]))
        for name in out[g]:
            print("  *(.text.%s)" % name)
    print("}")
    print("// desenho %d bytes, logica %d bytes" % (used["render"], used["logic"]), file=sys.stderr)


if __name__ == "__main__":
    main()
