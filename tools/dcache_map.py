#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Mapa das recargas do cache de dados por regiao (simbolos do ELF + enderecos [LAYOUT] das ROMs de medicao) e dos pares
que se expulsam. Uso: tools/dcache_map.py ROM.elf LOG HIST [regioes,separadas] (HIST: tools/ares64/dhist.js com o
ares-test do ares-64 com tools/ares64/ares64-dcache-hist.patch)"""
# uso: dmap.py ELF LOG HIST  -> recargas do cache de dados por regiao e os pares de regioes que mais se expulsam
import sys, subprocess, bisect, collections, re
elf, log, hist = sys.argv[1:4]
regs = []
for l in subprocess.run(['/opt/libdragon-gta/bin/mips64-elf-nm', '-S', '-C', '--defined-only', elf], capture_output=True, text=True).stdout.splitlines():
    p = l.split(maxsplit=3)
    if len(p) == 4 and p[2] in 'bBdDsSrRgG' and int(p[1], 16) >= 1:
        regs.append(((int(p[0], 16) & 0x1FFFFFFF), int(p[1], 16), p[3][:60]))
for l in open(log, 'rb').read().decode('latin-1').splitlines():
    m = re.search(r'\[LAYOUT\] (\S+) ([0-9a-f]+) (\d+)', l)
    if m:
        a = int(m.group(2), 16) & 0x1FFFFFFF; n = int(m.group(3))
        if m.group(1) == 'stack': regs.append((a - 0x10000, 0x10010, 'pilha'))
        else: regs.append((a, n, 'heap:' + m.group(1)))
regs.sort(); starts = [r[0] for r in regs]
def name(a):
    i = bisect.bisect_right(starts, a) - 1
    # a regiao menor que contem o endereco
    best = None
    for j in range(max(0, i - 40), i + 1):
        s, n, nm = regs[j]
        if s <= a < s + n and (best is None or n < best[1]): best = (s, n, nm)
    if best: return best[2]
    return 'heap/outro' if a >= 0x00620000 else 'texto/outro'
F = collections.Counter(); P = collections.Counter()
for l in open(hist):
    p = l.split()
    if p[0] == 'F': F[name(int(p[1], 16))] += int(p[2])
    else: P[(name(int(p[1], 16)), name(int(p[2], 16)))] += int(p[3])
tot = sum(F.values()); print('recargas: %d linhas (%.2f ms/quadro em 120 quadros)' % (tot, tot * 40 / 120 / 93750))
for k, v in F.most_common(22): print('%8d %5.1f%%  %s' % (v, 100 * v / tot, k))
print('pares (quem entrou <- quem saiu):')
for (a, b), v in P.most_common(22): print('%8d  %s  <-  %s' % (v, a, b))
# indices do cache (endereco & 0x1FF0) de cada regiao quente, em faixas de 512 bytes
if len(sys.argv) > 4:
    want = sys.argv[4].split(',')
    idx = {w: collections.Counter() for w in want}
    for l in open(hist):
        p = l.split()
        if p[0] != 'F': continue
        a = int(p[1], 16); n = name(a)
        for w in want:
            if w in n: idx[w][(a & 0x1FF0) // 512] += int(p[2])
    print('faixa do indice:  ' + ' '.join('%5x' % (k * 512) for k in range(16)))
    for w in want:
        print('%-16s ' % w[:16] + ' '.join('%5d' % (idx[w][k] // 100) for k in range(16)))
