# romkit.py: a parte comum dos geradores de ROM para Windows (tela, busca dos arquivos, progresso, erros e montagem final)
import ctypes, hashlib, os, shutil, subprocess, sys, tempfile, threading, time, traceback
from concurrent.futures import ThreadPoolExecutor
AQUI = os.path.dirname(os.path.abspath(__file__)); BIN = os.path.dirname(AQUI); PASTA = os.path.dirname(BIN)
W = 'bin/work'                               # sempre relativos: as ferramentas nao leem nomes com acento no caminho
TESTE = bool(os.environ.get('ROM_BUILDER_TEST')); ARGS = [os.path.abspath(a) for a in sys.argv[1:]]
class Erro(Exception): pass
_t = threading.Lock(); _log = [0]; CPUS = max(1, min(16, os.cpu_count() or 1))

def _sub(*a, **k):                          # tudo o que os scripts do projeto chamam passa por aqui: sem janelas e contando o progresso
    k.setdefault('creationflags', 0x08000000 if os.name == 'nt' else 0); k.setdefault('stdin', subprocess.DEVNULL)
    r = _run(*a, **k); Etapa.passo(); return r
_run = subprocess.run; subprocess.run = _sub
class _Tmp:                                 # pasta temporaria relativa, dentro do pacote
    _n = [0]
    def __init__(s, *a, **k):
        with _t: s._n[0] += 1; s.name = '%s/tmp/t%05d' % (W, s._n[0])
        os.makedirs(s.name, exist_ok=True)
    def __enter__(s): return s.name
    def __exit__(s, *a): s.cleanup()
    def cleanup(s): shutil.rmtree(s.name, ignore_errors=True)
tempfile.TemporaryDirectory = _Tmp; tempfile.mkdtemp = lambda *a, **k: _Tmp().name

def ferramenta(n): return os.path.join(BIN, 'tools', n + ('.exe' if os.name == 'nt' else ''))
def roda(*cmd, **k):
    r = _run([ferramenta(cmd[0]), *map(str, cmd[1:])], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, creationflags=0x08000000 if os.name == 'nt' else 0, **k)
    with _t: open(W + '/log.txt', 'ab').write(('\n> ' + ' '.join(map(str, cmd)) + '\n').encode('utf8', 'replace') + r.stdout[-4000:])
    if r.returncode: raise Erro('%s failed (code %d).\n%s\nIf your antivirus blocked a file of the "bin" folder, allow it and try again.' % (cmd[0], r.returncode, r.stdout[-700:].decode('utf8', 'replace').strip()))
    Etapa.passo(); return r.stdout

class Etapa:                                # with Etapa(1, 5, 'Sounds', quantos): barra; sem quantidade, mostra os segundos
    atual = None
    def __init__(s, i, n, nome, total=0): s.i, s.n, s.nome, s.total, s.feitos = i, n, nome, total, 0
    def __enter__(s): s.t0 = time.time(); s.fim = False; Etapa.atual = s; s.mostra(); s.th = threading.Thread(target=s.anda, daemon=True); s.th.start(); return s
    def anda(s):
        while not s.fim: time.sleep(.5); s.fim or s.mostra()
    def mostra(s, ok=False):
        p = '%3d%%' % min(99, s.feitos * 100 // s.total) if s.total and not ok else '100%' if ok else '    '; seg = int(time.time() - s.t0)
        with _t: sys.__stdout__.write('\r[%d/%d] %-34s %s  %d:%02d ' % (s.i, s.n, s.nome, p, seg // 60, seg % 60)); sys.__stdout__.flush()
    @staticmethod
    def passo():
        e = Etapa.atual
        if e:
            with _t: e.feitos += 1
    def __exit__(s, tipo, *a):
        s.fim = True; s.th.join(); Etapa.atual = None
        if not tipo: s.mostra(True)
        sys.__stdout__.write('\n')
        if TESTE: sys.__stdout__.write('   (%d chamadas)\n' % s.feitos)

def todos(f, itens):
    with ThreadPoolExecutor(CPUS) as ex: return list(ex.map(f, itens))
def le(p):
    with open(p, 'rb') as f: return f.read()
def grava(p, d):
    os.makedirs(os.path.dirname(p) or '.', exist_ok=True)
    with open(p, 'wb') as f: f.write(d)
def sha1(p, pos=0, n=None):
    h = hashlib.sha1()
    with open(p, 'rb') as f:
        f.seek(pos)
        while n is None or n > 0:
            b = f.read(1 << 20 if n is None else min(n, 1 << 20))
            if not b: break
            h.update(b); n = None if n is None else n - len(b)
    return h.hexdigest()

def arquivos(quais, raiz=None, fundo=3):    # candidatos: o que foi arrastado para o BAT, depois a pasta do BAT e as de dentro
    fila = [(a, 0) for a in ARGS] if raiz is None else []; fila.append((raiz or PASTA, 0)); vistos = set()
    while fila:
        p, n = fila.pop(0)
        if os.path.normcase(p) in vistos: continue
        vistos.add(os.path.normcase(p))
        if os.path.isdir(p):
            if n > fundo or os.path.normcase(p) == os.path.normcase(BIN): continue
            try: fila += [(os.path.join(p, x), n + 1) for x in sorted(os.listdir(p))]
            except OSError: pass
        elif quais(p): yield p

def janela(titulo, filtro):                 # janela do Windows para escolher um arquivo
    if TESTE or os.name != 'nt': return ''
    from ctypes import wintypes as w
    class OFN(ctypes.Structure): _fields_ = [('a', w.DWORD), ('b', w.HWND), ('c', w.HINSTANCE), ('filtro', w.LPCWSTR), ('d', w.LPWSTR), ('e', w.DWORD), ('f', w.DWORD), ('arq', ctypes.c_void_p), ('tam', w.DWORD), ('g', w.LPWSTR), ('h', w.DWORD),
        ('ini', w.LPCWSTR), ('tit', w.LPCWSTR), ('fl', w.DWORD), ('i', w.WORD), ('j', w.WORD), ('k', w.LPCWSTR), ('l', ctypes.c_void_p), ('m', ctypes.c_void_p), ('n', w.LPCWSTR), ('o', ctypes.c_void_p), ('p', w.DWORD), ('q', w.DWORD)]
    b = ctypes.create_unicode_buffer(4096); o = OFN(); o.a = ctypes.sizeof(o); o.filtro = '%s\0%s\0All files\0*.*\0\0' % (titulo, filtro); o.arq = ctypes.addressof(b); o.tam = 4096; o.tit = titulo; o.fl = 0x1000 | 0x800 | 0x4 | 0x8
    ok = ctypes.windll.comdlg32.GetOpenFileNameW(ctypes.byref(o)); os.chdir(PASTA); return b.value if ok else ''

def monta(jogo, saida, titulo, cfg, categoria='N', prog='bin/engine/'):   # sistema de arquivos + programa = ROM
    fs, e = W + '/fs', 'bin/engine/'; os.makedirs(fs + '/intro', exist_ok=True)
    for i in range(1, 5): shutil.copyfile(e + 'intro/dragon%d.sprite' % i, fs + '/intro/dragon%d.sprite' % i)
    roda('mkdfs', W + '/' + jogo + '.dfs', fs); r = W + '/rom.z64'
    roda('n64tool', '--toc', '--title', titulo, '--category', categoria, '--output', r, '--align', '256', prog + jogo + '.elf.stripped', prog + jogo + '.elf.sym', W + '/' + jogo + '.dfs', e + 'libdragon.version')
    roda('ed64romconfig', *cfg, '--regionfree', r); t = os.path.getsize(r)
    if not 1 << 20 < t <= 1 << 26: raise Erro('The ROM came out with a wrong size (%d bytes).' % t)
    try: os.replace(r, saida)
    except OSError: raise Erro('Could not write "%s". If it is open in an emulator, close it and try again.' % saida)

def principal(nome, saida, espaco_gb, faz, final):
    os.chdir(PASTA); cod = 1; t0 = time.time()
    try:
        if os.name == 'nt': ctypes.windll.kernel32.SetConsoleOutputCP(65001)
        sys.stdout.reconfigure(encoding='utf8', errors='replace'); print('%s for Nintendo 64 - ROM builder\n' % nome)
        if shutil.disk_usage('.').free < espaco_gb * 2**30: raise Erro('%d GB of free space are needed on this drive during the build.' % espaco_gb)
        shutil.rmtree(W, ignore_errors=True); os.makedirs(W + '/tmp', exist_ok=True); os.makedirs(W + '/fs', exist_ok=True)
        try: grava(W + '/log.txt', b'')
        except OSError: raise Erro('This folder does not allow writing. Extract the ZIP somewhere else, like the Desktop.')
        faz(); s = int(time.time() - t0); cod = 0
        print('\nDONE! The ROM is in this folder: %s  (%d min %02d s)\n%s' % (saida, s // 60, s % 60, final)); shutil.rmtree(W, ignore_errors=True)
        if os.name == 'nt' and not TESTE: subprocess.Popen('explorer.exe /select,"%s"' % os.path.join(PASTA, saida))
    except Erro as e: print('\n\nIT DID NOT WORK\n%s' % e)
    except KeyboardInterrupt: print('\n\nStopped.')
    except OSError as e: print('\n\nIT DID NOT WORK\n%s' % ('Out of disk space.' if e.errno == 28 else e)); _guarda()
    except (Exception, SystemExit) as e: print('\n\nIT DID NOT WORK\n%s: %s' % (type(e).__name__, e)); _guarda()
    if not TESTE: input('\nPress Enter to close.')
    sys.exit(cod)
def _guarda():
    try: open(W + '/log.txt', 'a', encoding='utf8').write('\n' + traceback.format_exc()); print('Details: bin\\work\\log.txt')
    except OSError: pass
