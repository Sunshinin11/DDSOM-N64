# Gerador de ROM do D&D: Shadow over Mystara 64 para Windows. A ROM do arcade da pessoa entra, a ROM do N64 sai.
# O programa do jogo e traduzido e compilado aqui, no computador da pessoa: o pacote so leva o codigo do port.
import shutil, zipfile, zlib
from romkit import *
SAIDA = 'DDSOM 64.z64'
def precisa():                              # nome -> CRC32, do proprio projeto (games/ddsom/game.cfg)
    r = {}
    for l in open('bin/src/games/ddsom/game.cfg', encoding='utf8'):
        k = l.split('=')[0].strip()
        if k in ('program', 'graphics', 'sound_program', 'samples', 'key'):
            for x in l.split('=', 1)[1].split(): n, c = x.split(':'); r[n] = int(c, 16)
    return r
TAM = {20, 131072, 524288, 2097152, 4194304}
def junta(quero, itens, dst, outra):        # pega de zips e de arquivos soltos o que tiver o CRC certo, com qualquer nome
    por = {c: n for n, c in quero.items()}
    for p in itens:
        falta = [n for n in quero if not os.path.exists(dst + '/' + n)]
        if not falta: return
        try:
            if p.lower().endswith('.zip'):
                with zipfile.ZipFile(p) as z:
                    for i in z.infolist():
                        n = por.get(i.CRC)
                        if n in falta: grava(dst + '/' + n, z.read(i))
                        elif os.path.basename(i.filename).lower().startswith('dd2'): outra.append(p)
            elif os.path.getsize(p) in TAM:
                d = le(p); n = por.get(zlib.crc32(d))
                if n in falta: grava(dst + '/' + n, d)
        except (OSError, zipfile.BadZipFile, RuntimeError, NotImplementedError): pass
def acha(dst):
    quero = precisa(); outra = []; os.makedirs(dst, exist_ok=True); quais = lambda p: p.lower().endswith('.zip') or os.path.splitext(p)[1].lower() in ('.key', '.bin') or os.path.basename(p).lower().startswith('dd2')
    junta(quero, arquivos(quais), dst, outra); falta = [n for n in quero if not os.path.exists(dst + '/' + n)]
    if falta and falta != ['ddsom.key']:
        print('The arcade ROM "ddsom.zip" was not found, or is incomplete. Pick it in the window that opened.')
        p = janela('Shadow over Mystara arcade ROM (ddsom.zip)', 'ddsom*.zip;*.zip')
        if p: junta(quero, [p, *arquivos(quais, os.path.dirname(p), 1)], dst, outra); falta = [n for n in quero if not os.path.exists(dst + '/' + n)]
    if falta == ['ddsom.key']: raise Erro('Your arcade ROM is right, but the file "ddsom.key" is missing.\nRecent ddsom.zip sets have it inside. Put a set that has it, or the ddsom.key file, next to BUILD ROM.bat and try again.')
    if falta: raise Erro('Put YOUR arcade ROM of Shadow over Mystara, "ddsom.zip" (Europe 960619), next to BUILD ROM.bat and try again.\nMissing: ' + ', '.join(falta[:8]) + (' ...' if len(falta) > 8 else '') + ('\nThe set you have seems to be another version (USA, Japan or Asia), or part of it is in another ZIP.' if outra else ''))
I = 'bin/gcc/mips64-elf/include'
BASE = ('-march=vr4300 -mtune=vr4300 -mabi=o64 -I%s/newlib_overrides -I%s -include ktls.h -falign-functions=32 -ffunction-sections -fdata-sections -g -ffast-math -ftrapping-math -fno-associative-math -DN64 -O2 -w -ftrivial-auto-var-init=pattern -DLIBDRAGON_PREVIEW=2' % (I, I)).split()
CXX = BASE + '-std=gnu++20 -Os -DCPS2RECOMP_N64 -DDDSOM_SOUND_115=1 -DDDSOM_NATIVE_BOARD=1 -DDDSOM_NATIVE_TIME=1 -fno-exceptions -fno-strict-aliasing -Ibin/src/runtime -Ibin/src/machine'.split()
def gcc(nome, *args):
    r = subprocess.run([os.path.join(BIN, 'gcc', 'bin', 'mips64-elf-' + nome + ('.exe' if os.name == 'nt' else '')), *args], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if r.returncode: raise Erro('%s failed (code %d): %s\n%s\nIf your antivirus blocked a file of the "bin" folder, allow it and try again.' % (nome, r.returncode, args[-1], r.stderr[-900:].decode('utf8', 'replace')))
    return r.stdout.decode('utf8', 'replace')
def simbolos(objs, *op):                    # nomes do nm, em partes: a linha de comando do Windows tem limite
    s = []
    for i in range(0, len(objs), 60): s += gcc('nm', *op, *objs[i:i + 60]).splitlines()
    return s
def faz():
    X = W + '/dd'; rom, nt, frio, ob, fs = X + '/rom', X + '/nt', X + '/cold', X + '/obj', W + '/fs'; acha(rom)
    print('Right arcade ROM. You can leave it working: it takes several minutes.\n'); [os.makedirs(d, exist_ok=True) for d in (nt, frio, ob, X + '/a', fs + '/snd', fs + '/cold')]
    with Etapa(1, 5, 'Reading the arcade board', 2):
        roda('dd-dump', rom, X + '/a'); roda('dd-ci4', X + '/a/gfx.bin', fs + '/gfx.bin', fs + '/empty.bin')
        for n in ('program', 'opcodes'): shutil.copyfile(X + '/a/%s.bin' % n, fs + '/%s.bin' % n)
        grava(X + '/z80.bin', le(X + '/a/z80.bin')[:0x8000])
    with Etapa(2, 5, 'Music and sounds', 12):
        roda('dd-sound', X + '/a/z80.bin', X + '/z80.bin', X + '/a/samples.bin', X + '/wav', fs + '/snd/table.bin'); lotes = []
        for sub, comp in (('sfx', 'vadpcm,huffman=false'), ('music', '2')):
            w = sorted(x for x in os.listdir(X + '/wav/' + sub) if x.endswith('.wav')); m = 40 if sub == 'sfx' else 4
            lotes += [(comp, [X + '/wav/%s/%s' % (sub, x) for x in w[i:i + m]]) for i in range(0, len(w), m)]
        Etapa.atual.total = len(lotes) + 1; os.makedirs(X + '/w64')
        todos(lambda l: roda('audioconv64', '--wav-mono', '--wav-resample', '12019', '--wav-compress', l[0], '-o', X + '/w64', *l[1]), lotes); shutil.rmtree(X + '/wav')
        for x in os.listdir(X + '/w64'): d = fs + '/snd/%X' % (int(x[1:5], 16) & 15); os.makedirs(d, exist_ok=True); os.replace(X + '/w64/' + x, d + '/' + x)
    with Etapa(3, 5, 'Translating the arcade program'):
        a = '--limit 400000 --hook-sources port_n64 --native-time --cold-group 420 --promote-regs --promote-max 6 --cache-counter --base-register a5=FF8000'.split()
        p = lambda q: os.path.abspath(q)
        r = subprocess.run([sys.executable, '-B', p('bin/src/tools/recomp.py'), '--program', p(X + '/a/opcodes.bin'), '--entries', p('bin/src/port_n64/native_entries.txt'), '--out', p(nt), '--data', p(X + '/a/program.bin'), '--guess', p(X + '/guesses.txt'),
            '--cold-out', p(frio), '--resident', p('bin/src/port_n64/resident.txt'), '--promote-only', p('bin/src/port_n64/promote_regs.txt'), *a], cwd='bin/src', stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        grava(W + '/recomp.txt', r.stdout)
        if r.returncode: raise Erro('The translation failed (code %d).\n%s' % (r.returncode, r.stdout[-600:].decode('utf8', 'replace')))
    grupos = sorted(g for g in os.listdir(frio) if g[0] == 'g' and g[1:].isdigit()); jobs = []; frios = {}
    quentes = {'native_00%d.cpp' % i for i in range(6)}; res = sorted(n for n in os.listdir(nt) if n.endswith('.cpp'))
    for n in res: jobs.append((CXX + ['-I' + nt] + (['-DDDSOM_FAST_RAM', '-O2'] if n in quentes else []), nt + '/' + n, ob + '/' + n[:-4] + '.o'))
    jobs.append((CXX + ['-I' + nt, '-O2'], 'bin/src/runtime/recomp.cpp', ob + '/recomp.o'))
    for g in grupos:
        frios[g] = []; os.makedirs(ob + '/' + g)
        for n in sorted(os.listdir(frio + '/' + g)):
            if n.endswith('.cpp'): o = ob + '/%s/%s.o' % (g, n[:-4]); frios[g].append(o); jobs.append((CXX + ['-I' + nt, '-G', '0', '-DCPS2RECOMP_COLD_MODULE'], frio + '/%s/%s' % (g, n), o))
    jobs.sort(key=lambda j: (j[1] != 'bin/src/runtime/recomp.cpp', -os.path.getsize(j[1])))
    with Etapa(4, 5, 'Compiling (the longest step)', len(jobs)): todos(lambda j: gcc('g++', '-c', *j[0], '-o', j[2], j[1]), jobs)
    with Etapa(5, 5, 'Building the ROM', 2 * len(grupos) + 25):
        tudo = [o for g in grupos for o in frios[g]]; usa = {l.split()[1] for l in simbolos(tudo, '-u') if len(l.split()) == 2 and l.split()[0] == 'U'}; tem = {l.split()[2] for l in simbolos(tudo, '--defined-only') if len(l.split()) == 3}
        grava(X + '/externs.ld', ('EXTERN( ' + ' '.join(sorted(usa - tem)) + ' )\n').encode()); e = 'bin/engine/'; elf = X + '/ddsom.elf'
        antes = [e + 'obj/%s.o' % n for n in 'hotpad audio profile save board lift_sprites rom_cache m68k eeprom'.split()] + [ob + '/recomp.o'] + [e + 'obj/%s.o' % n for n in 'cold_n64 game no_game'.split()]
        objs = antes + [ob + '/' + n[:-4] + '.o' for n in res] + [e + 'obj/%s.o' % n for n in 'main_p0_b0_h0 audio_select_n0 rdp_video_O2 rsp_tiles logo_n64'.split()]
        gcc('g++', *BASE, '-o', elf, *objs, '-fno-lto', '-fno-use-linker-plugin', '-lc', '-mabi=o64', *('-Wl,-g -Wl,-Lbin/gcc/mips64-elf/lib -Wl,-ldragon -Wl,-lm -Wl,-ldragonsys -Wl,-Tn64.ld -Wl,--gc-sections -Wl,--wrap -Wl,__do_global_ctors -Wl,--wrap=audio_write_end -Wl,--wrap=__rsp_crash -Wl,--section-ordering-file=bin/src/port_n64/hot.ld -Wl,-T%s/externs.ld' % X).split())
        grava(X + '/cold.ld', le('bin/src/port_n64/cold.ld.in').replace(b'@ADDR@', b'0xFFFFFFFF80700000').replace(b'@SLOT@', b'0x9000'))
        def liga(g):
            gcc('ld', '-G', '0', '--gc-sections', '--no-undefined', '--emit-relocs', '-T', X + '/cold.ld', '-R', elf, '-o', ob + '/%s.elf' % g, *frios[g])
            r = subprocess.run([sys.executable, '-B', 'bin/src/tools/cold_reloc.py', ob + '/%s.elf' % g, fs + '/cold/%s.bin' % g], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            if r.returncode: raise Erro('cold_reloc %s: %s' % (g, r.stdout[-300:].decode('utf8', 'replace')))
        todos(liga, grupos); shutil.copyfile(frio + '/cold_index.bin', fs + '/cold/index.bin')
        os.makedirs(X + '/eng/z', exist_ok=True); os.environ['N64_INST'] = os.path.join(BIN, 'gcc'); roda('n64sym', '--all', elf, X + '/eng/ddsom.elf.sym'); s = X + '/eng/ddsom.elf.stripped'; shutil.copyfile(elf, s); gcc('strip', '-s', s); roda('n64elfcompress', '-o', X + '/eng/z', '-c', '1', s); shutil.copyfile(X + '/eng/ddsom.elf.sym', X + '/eng/z/ddsom.elf.sym')
        monta('ddsom', SAIDA, 'DD Shadow Mystara', ['--savetype', 'eeprom4k'], prog=X + '/eng/z/')
if __name__ == '__main__': principal('D&D: Shadow over Mystara', SAIDA, 1, faz, 'It needs the Expansion Pak.')
