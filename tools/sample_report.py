#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Perfil por amostragem do N64 ([DDSOM_SAMPLE] do log de uma ROM de medicao) -> funcoes, pelo ELF da mesma ROM.

    python3 tools/sample_report.py LOG ELF [--top N]

Cada amostra e o PC (EPC) que a CPU estava executando quando o timer a interrompeu, numa faixa de 64 bytes. Aqui a
faixa vira a funcao que a contem (simbolos do ELF), e as funcoes sao somadas: e o custo exclusivo de cada uma (sem as
que ela chama), ao contrario do perfil por rotina do despachante, que inclui tudo o que a rotina chama.
fn_XXXXXX e a rotina do 68000 que comeca em XXXXXX."""
import bisect
import re
import subprocess
import sys


def main():
    log, elf = sys.argv[1], sys.argv[2]
    top = int(sys.argv[sys.argv.index("--top") + 1]) if "--top" in sys.argv else 40
    nm = subprocess.run(["/opt/libdragon-gta/bin/mips64-elf-nm", "-n", "-C", "--defined-only", elf],
                        capture_output=True, text=True).stdout
    syms = []
    for line in nm.splitlines():
        parts = line.split(" ", 2)
        if len(parts) == 3 and parts[1] in "TtWw":
            syms.append((int(parts[0], 16) & 0xFFFFFFFF, parts[2]))
    syms.sort()
    addrs = [a for a, _ in syms]
    total = 0
    per = {}
    for line in open(log, "rb").read().decode("latin-1").splitlines():
        m = re.search(r"\[DDSOM_SAMPLES\] total=(\d+)", line)
        if m:
            total = int(m.group(1))
        m = re.search(r"\[DDSOM_SAMPLE\] addr=([0-9a-f]+) count=(\d+)", line)
        if not m:
            continue
        a, n = int(m.group(1), 16), int(m.group(2))
        if a >= 0x807CE000:
            name = "(codigo frio, vaga %d)" % ((a - 0x807CE000) // 0x11000)
        else:
            i = bisect.bisect_right(addrs, a) - 1
            name = syms[i][1] if i >= 0 else "?"
        per[name] = per.get(name, 0) + n
    shown = sum(per.values())
    print("amostras: %d (%d nas faixas listadas)" % (total, shown))
    for name, n in sorted(per.items(), key=lambda x: -x[1])[:top]:
        short = re.sub(r"\((?!anonymous)[^()]*\)( const)?$", "", name)
        print("%6.2f%%  %6d  %s" % (100.0 * n / max(total, 1), n, short[:110]))


if __name__ == "__main__":
    main()
