# Dungeons & Dragons: Shadow over Mystara (Nintendo 64)

Port nativo de Dungeons & Dragons: Shadow over Mystara (arcade CPS-2) para Nintendo 64 via recompilação estática.

## Galeria

![Cena de abertura](docs/media/abertura.png)
*Abertura (captura no emulador Ares v148)*

| | |
|---|---|
| ![Tela de título](docs/media/titulo.png)<br>Tela de título | ![Fase 1](docs/media/fase1.png)<br>Início da Fase 1 |
| ![Combate 1](docs/media/combate1.png)<br>Combate | ![Combate 2](docs/media/combate2.png)<br>Combate |

Capturas no emulador Ares v148.

## Aviso legal

O repositório NÃO contém ROM, chave de descriptografia, gráficos, sons nem código gerado a partir do jogo. Cada usuário deve utilizar sua própria cópia da ROM original.

Arquivos necessários da ROM (versão europeia `ddsom`, 21 arquivos colocados em `rom/ddsom/`):
- Programa 68000 (8 arquivos): `dd2e.03e`, `dd2e.04e`, `dd2e.05e`, `dd2e.06e`, `dd2e.07`, `dd2e.08`, `dd2e.09`, `dd2e.10`
- Gráficos (8 arquivos): `dd2.13m`, `dd2.14m`, `dd2.15m`, `dd2.16m`, `dd2.17m`, `dd2.18m`, `dd2.19m`, `dd2.20m`
- Programa de som Z80 (2 arquivos): `dd2.01`, `dd2.02`
- Amostras de som (2 arquivos): `dd2.11m`, `dd2.12m`
- Chave de descriptografia (1 arquivo): `ddsom.key`

## Como funciona

- CPU 68000 recompilada estaticamente para C++ nativo (`tools/recomp.py --native-time`).
- Vídeo gerado no RDP com tiles CI4.
- Tiles dos cenários e sprites enviados por microcódigo próprio do RSP (`port_n64/rsp_tiles.S`).
- Cenários guardados em superfícies e copiados por um bloco do rspq.
- RDP assíncrono: o desenho de um quadro corre enquanto a CPU calcula o próximo.
- Rotinas quentes de sprites reescritas em C++ (`port_n64/lift_sprites.cpp`) e verificadas quadro a quadro contra o código original.
- Áudio WAV64 processado no mixer do RSP.
- Salvamento de configuração e dados em EEPROM 4K.
- Código do jogo inteiro traduzido: o que as partidas gravadas (`port_n64/native_entries.txt`) alcançam fica na RAM; o resto que a leitura do programa encontra (tabelas de saltos de `bra`, de deslocamentos nos dois sentidos, de ponteiros de qualquer tamanho, constantes com endereços de rotinas e os palpites de `tools/guess.py`) fica na ROM em grupos de até ~65 KB, carregados por DMA em uma de duas vagas fixas de 68 KB no topo da RAM quando o jogo entra neles (`runtime/cold_n64.cpp`). Sempre código nativo, sem interpretador; um endereço que ainda falte mostra a tela de erro com o `pc`.
- Depósitos de tiles sem espera do quadro inteiro: quando um depósito se aproxima do limite, um checkpoint (`rdpq_fence` + syncpoint) vai na fila sem parar a CPU, e ao lotar são reaproveitados os tiles que o RDP já leu.
- Sons em 16 subpastas da ROM (`snd/X/`), para a busca do nome no DragonFS não percorrer 641 arquivos a cada som novo.
- Código quente agrupado nos primeiros 16 KB do programa (`port_n64/hot.ld`, gerado por `tools/hot_layout.py` a partir do perfil por amostragem).
- Posse de pixel dos sprites pelo Z-buffer do RDP: no CPS-2 o objeto de índice maior é dono do pixel mesmo escondido atrás de um cenário, e isso não sai só da ordem de desenho. A tela é feita em 4 faixas de 56 linhas, cada uma com um Z-buffer de 43 KB no lugar das máscaras antigas (nada de RAM nova). Passada 1: os sprites gravam só o Z, com profundidade fixa pela ordem do objeto. Passada 2: as camadas na ordem de sempre, e cada sprite só desenha onde o Z é exatamente o dele (modo decal). A lista de comandos da faixa é escrita uma vez e enviada duas vezes ao RSP. Com sprite de prioridade irregular na tela, a posse pixel a pixel na CPU continua (`-DDDSOM_CPU_OWNERSHIP` força esse caminho sempre).
- Planos 0 e 1 em anel CI8 com a paleta na TLUT (modelo do Mega Man X4 N64) implementados e desligados: com as vagas do código frio a RAM não comporta os dois planos (`-DDDSOM_RING=1` para ligar).

## Desempenho atual

- **No Nintendo 64 real (console com Expansion Pak) o jogo roda mais rápido que no emulador Ares; os números abaixo, medidos no Ares v148, são portanto o piso, e no console o desempenho é superior.**
- O jogo original foi projetado para 60 FPS e esse é o alvo do port.
- Combate (Ares v148): lógica em cerca de 59 a 60 quadros por segundo (~9 ms por quadro), tela entre ~51 e 58 FPS; média da rota de medição em torno de 50 FPS de tela.
- Ponto ainda lento (Ares v148): a entrada dos 5 heróis no início da fase 1 (cai para ~16 a 35 FPS por alguns segundos). Ali o custo é a lógica do jogo (~45 ms por quadro no Ares); as esperas do RDP no meio do quadro (antes ~36 ms nessa janela) foram eliminadas.
- Medição no [ares-64](https://github.com/AXDOOMER/ares-64) (`ares-test` sem janela, perfil exato por função com o ELF, dezembro de 2026, percurso 13 inteiro, com pulo de quadro como no jogo normal): média de 52,9 → **57,9 FPS**; entrada dos heróis 37,1 → **40,6 FPS** (pior janela 24,1 → 29,7); combate continua em ~59,6 FPS. Imagens comparadas pixel a pixel nos quadros 2950, 3300, 3600 e 4000: idênticas.
- O que mudou nessa etapa: o perfil por amostragem das ROMs de medição (timer de 10 kHz) custava ~25% da CPU e falseava os números, agora só liga com `SAMPLE_FROM=N`; o painel (plano 0, tiles 8×8) é guardado em 6 faixas de 384×8 reaproveitadas entre linhas e só redesenhadas quando mudam (o cache de tela inteira do plano 0, 172 KB, nunca coube na RAM, então o painel era desenhado tile a tile todo quadro, ~3,3 ms); o depósito de tiles 16×16 de sprite passou de 512 para 640 (na entrada dos heróis eles não cabiam e eram relidos do cartucho todo quadro); os efeitos sonoros usam VADPCM sem Huffman (o Huffman era descompactado na CPU; o som decodificado é idêntico bit a bit, a ROM cresce ~0,5 MB); `Set8`/`Set16` sempre embutidos no código traduzido; `hot.ld` gerado do perfil exato em dois grupos de 16 KB (desenho e lógica, que não se intercalam no quadro).
- Registradores do 68000 em registradores do MIPS (`tools/recomp.py --promote-regs`, lista em `port_n64/promote_regs.txt`): nas 441 rotinas executadas na entrada dos heróis e no combate, os 6 registradores mais usados de cada rotina ficam em variáveis locais; a cópia na memória só é escrita onde outro código pode lê-la (chamadas, ganchos, traps, mudanças de SR) e só para os registradores que a rotina escreve, e todas as saídas passam por uma saída única. Com todos os 16 registradores a lógica ficou 45% mais lenta (pilha e cópias de entrada); com 6, a lógica da entrada dos heróis caiu de 19,5 para 17,4 ms por quadro e o código ficou menor. Entrada dos heróis 40,6 → **42,9 FPS**, pior janela 29,7 → **32,0**, média 57,9 → **58,3**, RAM livre mínima 69 → 104 KB (ares-64). Validação: hash de todo o estado do jogo (RAM, VRAM, objetos, registradores) em cada um dos 4.200 quadros do percurso idêntico ao do build anterior (`-DDDSOM_STATE_HASH`), e imagens idênticas em 11 quadros.
- Contador de blocos em registrador (`tools/recomp.py --cache-counter`): nas mesmas rotinas, `cycles` e `budget` do 68000 ficam em registradores do MIPS e são sincronizados nos mesmos pontos dos registradores; a conta e a comparação são as mesmas (hash de estado idêntico). O tempo das rotinas traduzidas cai ~0,4–0,7 ms por quadro na entrada dos heróis.
- Posição fixa dos dados quentes no cache de dados (8 KB, mapeamento direto): o layout parte da área de dados pequenos (`_gp`) e põe em faixas sem sobreposição os registradores do 68000 (a placa é alocada na posição certa), um bloco com as tabelas dos caches de ROM, os depósitos de tiles, as variáveis do desenho lidas por tile e os endereços dos ganchos, e a parte quente da pilha (deslocada no início do `main`) — `runtime/cart_n64.h`. Antes a posição vinha da ordem do ligador e mudava de um build para outro (pilha ↔ depósito de 16×16, pilha ↔ cache da ROM, registradores ↔ cache da ROM e ↔ tabela de ganchos se expulsavam dezenas de milhares de vezes em 120 quadros). Recargas do cache de dados na entrada dos heróis: 4,32 → ~3,9 ms por quadro. Mapa: `tools/dcache_map.py` com o histograma de recargas do ares-64 (`tools/ares64/ares64-ddsom.patch`, `dhist.js`).
- Resultado dos dois juntos (ares-64, percurso completo): entrada dos heróis 42,9 → **43,4 FPS**, pior janela 32,0 → **33,0**, lógica na cena 17,4 → 16,8 ms; hash de estado idêntico nos 4.200 quadros e imagens idênticas em 11 quadros. O fps de cada build ainda varia ~±0,5 com a posição do código fora do `hot.ld` no cache de instruções.
- Por que a entrada dos heróis ainda não chega a 60: nela as duas fases de lógica de todo quadro rodam até o limite de blocos (o jogo não fica ocioso, como o 68000 do fliperama), e o código traduzido leva ~14 ms para um quadro cheio de 68000, só ~20% mais rápido que o original. Mais da metade desse tempo é o cache de instruções sendo recarregado (o jogo executa ~0,5 MB de código traduzido por quadro). O próximo limite está medido: um quadro dessa cena custa ~28 ms (desenho ~9, código traduzido ~6,3 dos quais ~3,8 esperando instrução, acessos à memória do 68000 ~4,5, despacho e ganchos ~1,8, áudio ~1,6); ~7,6 ms do quadro são recarga do cache de instruções.
- Cena do fogo da cidade (fase da máquina de guerra), medida a partir de um savestate do ares-64 (dezembro de 2026): a posse de pixel na CPU custava ~25–30 ms por quadro desenhado, com ~500 pedaços de sprite sobrepostos. Com o Z-buffer em faixas e a lista reaproveitada, o pior trecho foi de 26,7 → **45,6 FPS**, os trechos com fogo de 27/29/30 → **46/50/49**, a média dos 25 trechos de 48,6 → **56,1**, o desenho de 12,9 → 7,4 ms por quadro; os trechos calmos ficam em 60. Entrada dos heróis sem mudança (~33 FPS no pior trecho: ali o limite é a lógica). O que só o console confirma: o custo da passada extra no RDP (o ares-64 não mede o tempo do RDP).
- Correção de imagem: sprites espelhados liam a textura um texel fora do tile (o retângulo começava em `s0 + w` em vez de `s0 + w - 1`), então a coluna (ou linha) da ponta saía repetida e a da outra ponta sumia, e a posse pixel a pixel da CPU ficava 1 pixel fora do que o RDP desenhava. Corrigido (`-DDDSOM_OLD_FLIP` volta ao antigo); com a correção, a posse na CPU e a do Z-buffer dão a mesma imagem.
- Validação: hash de estado idêntico em 720 quadros da cena do fogo e em 3.060 quadros do percurso 13, e imagens idênticas pixel a pixel (12 da cena do fogo, 8 do percurso) entre a posse na CPU e a do Z-buffer, as duas com o espelhamento corrigido.
- Bancada a partir de um savestate: savestate só abre na build exata que o gravou, então `tools/ares64/snap.js` tira dele o estado da placa (RAM, VRAM, objetos, registradores do 68000) e uma ROM de medição com `-DDDSOM_BOARD_SNAP` começa desse ponto em qualquer build (`work/ddsom/n64fs_native/board_snap.bin`, fora do repositório: é memória do jogo). O `tools/ares64/ares64-ddsom.patch` acrescenta ao `ares-test` `loadState`, `cpuPc`, `readMem` e a leitura de savestates v152 do ares-64.
- Ferramentas de medição: `tools/hot_layout_a64.py` (gera `hot.ld` do perfil do ares-64), `tools/sample_report.py` e `tools/hot_layout.py` (perfil por amostragem antigo), `tools/fb2png.py` (imagens de `-DDDSOM_FB_DUMP=quadro,...` e comparação entre dois builds). Para comparar duas versões com o mesmo trabalho: `DRAW_ALL=1` (todo quadro desenhado).

## Requisitos

- Execução: Nintendo 64 com Expansion Pak (8 MB) obrigatório e flashcart compatível com EEPROM 4K, ou emulador Ares v148 com Expansion Pak habilitado.
- Compilação: Linux ou WSL2, libdragon (branch preview) instalada em `/opt/libdragon` (`N64_INST`), g++ com suporte a C++20, make, python3 e zlib1g-dev.

## Compilar

Coloque os 21 arquivos da ROM em `rom/ddsom/` e execute:

```sh
python3 port_n64/prepare_assets.py --n64-inst /opt/libdragon
make -C port_n64 -j8
```

Saída gerada: `port_n64/ddsom_native_playtest.z64`.

Opção com HUD de métricas:
```sh
make -C port_n64 HUD=1 -j8
```
Saída gerada: `port_n64/ddsom_native_hud.z64` (exibe painel de tempos na tela; R esconde sprites, C-cima esconde cenários, C-esquerda alterna envio de tiles pelo RSP).

## Controles

Mapeamento do controle definido em `port_n64/main.cpp` (suporte para até 4 jogadores):

- D-Pad ou Alavanca Analógica: Movimento (Cima, Baixo, Esquerda, Direita)
- Botão B: Ataque (Attack)
- Botão A: Pulo (Jump)
- C-Direita: Selecionar item ou magia (Select)
- C-Baixo: Usar item ou magia (Use)
- Start: Iniciar / Pausar (Start)
- Gatilho Z: Inserir ficha / crédito (Coin)
- Gatilho L: Alterna salto de desenho de quadros (skip draw)

No build com HUD (`HUD=1`):
- Gatilho R: Oculta ou exibe sprites
- C-Cima: Oculta ou exibe cenários
- C-Esquerda: Alterna processamento de tiles pelo microcódigo RSP

## Créditos e licenças

- Base de recompilação: cps2recomp ([tmcleroy/cps2recomp](https://github.com/tmcleroy/cps2recomp))
- Biblioteca N64: libdragon
- Código-fonte sob licença GPL-3.0 ([LICENSE](LICENSE)); detalhes de componentes de terceiros em [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)
- Dungeons & Dragons é uma marca registrada da TSR, Inc. / Wizards of the Coast. Shadow over Mystara e Capcom são marcas registradas da Capcom Co., Ltd. Marcas pertencem aos seus respectivos proprietários.

---

# Dungeons & Dragons: Shadow over Mystara (Nintendo 64) - English

Native port of Dungeons & Dragons: Shadow over Mystara (CPS-2 arcade) to the Nintendo 64 via static recompilation.

## Gallery

![Opening scene](docs/media/abertura.png)
*Opening scene (Ares v148 emulator capture)*

| | |
|---|---|
| ![Title screen](docs/media/titulo.png)<br>Title screen | ![Stage 1](docs/media/fase1.png)<br>Stage 1 start |
| ![Combat 1](docs/media/combate1.png)<br>Combat | ![Combat 2](docs/media/combate2.png)<br>Combat |

Captures from Ares v148 emulator.

## Legal notice

This repository does NOT contain any ROM, decryption key, graphics, sounds, or code generated from the game. Each user must provide their own copy of the original ROM.

Required ROM files (European release `ddsom`, 21 files placed in `rom/ddsom/`):
- 68000 program (8 files): `dd2e.03e`, `dd2e.04e`, `dd2e.05e`, `dd2e.06e`, `dd2e.07`, `dd2e.08`, `dd2e.09`, `dd2e.10`
- Graphics (8 files): `dd2.13m`, `dd2.14m`, `dd2.15m`, `dd2.16m`, `dd2.17m`, `dd2.18m`, `dd2.19m`, `dd2.20m`
- Sound program Z80 (2 files): `dd2.01`, `dd2.02`
- Sound samples (2 files): `dd2.11m`, `dd2.12m`
- Decryption key (1 file): `ddsom.key`

## How it works

- 68000 CPU statically recompiled to native C++ (`tools/recomp.py --native-time`).
- Video rendered on the RDP using CI4 tiles.
- Background and sprite tiles dispatched through custom RSP microcode (`port_n64/rsp_tiles.S`).
- Backgrounds cached in surfaces and blitted via rspq blocks.
- Asynchronous RDP: rendering runs concurrently while the CPU calculates the next frame.
- Hot sprite routines rewritten in C++ (`port_n64/lift_sprites.cpp`) and verified frame by frame against original code.
- WAV64 audio playback processed on the RSP mixer.
- Game saves stored in 4K EEPROM.
- The whole game program is translated: what the recorded play sessions reach (`port_n64/native_entries.txt`) stays in RAM; everything else that reading the program finds (`bra` jump tables, offset tables in both directions, pointer tables of any length, routine addresses written as constants, and `tools/guess.py`'s guesses) lives in the ROM in groups of up to ~65 KB, DMA-loaded into one of two fixed 68 KB slots at the top of RAM when the game first enters them (`runtime/cold_n64.cpp`). Always native code, no interpreter; an address still missing shows the error screen with its `pc`.
- Tile pools no longer wait for the whole frame: when a pool nears its limit a checkpoint (`rdpq_fence` + syncpoint) is queued without stalling the CPU, and once it fills, tiles the RDP has already read are reused.
- Sounds in 16 ROM subfolders (`snd/X/`), so the DragonFS name lookup no longer scans 641 files for every new sound.
- Hot code grouped in the program's first 16 KB (`port_n64/hot.ld`, generated by `tools/hot_layout.py` from the sampling profile).
- Sprite pixel ownership on the RDP Z-buffer: on the CPS-2 the higher-index object owns a pixel even when it is hidden behind a background, which draw order alone cannot reproduce. The screen is done in 4 bands of 56 lines, each with a 43 KB Z-buffer in the space of the old masks (no new RAM). Pass 1: sprites write only Z, with a fixed depth from the object order. Pass 2: the layers in the usual order, and each sprite only draws where Z is exactly its own (decal mode). The band's command list is written once and sent twice to the RSP. With an irregular-priority sprite on screen, the per-pixel ownership on the CPU is still used (`-DDDSOM_CPU_OWNERSHIP` forces that path always).
- Planes 0 and 1 as CI8 rings with the palette in the TLUT (the Mega Man X4 N64 model) are implemented but off: with the cold-code slots, RAM cannot hold both planes (`-DDDSOM_RING=1` turns it on).

## Current performance

- **On a real Nintendo 64 (console with Expansion Pak), the game runs faster than on the Ares emulator; the numbers below, measured on Ares v148, are therefore the floor, and on console performance is superior.**
- The original game was built for 60 FPS, which is the target of this port.
- Combat (Ares v148): logic runs at ~59 to 60 FPS (~9 ms per frame); screen presentation runs between ~51 and 58 FPS; average across benchmark route is ~50 FPS.
- Known bottleneck (Ares v148): the 5 heroes entry sequence at the start of stage 1 drops to ~20 to 35 FPS for a few seconds.
- Measured on [ares-64](https://github.com/AXDOOMER/ares-64) (headless `ares-test`, exact per-function profile from the ELF, December 2026, whole route 13, with frame skipping as in normal play): average 52.9 → **57.9 FPS**; heroes' entrance 37.1 → **40.6 FPS** (worst window 24.1 → 29.7); combat stays at ~59.6 FPS. Images compared pixel by pixel at frames 2950, 3300, 3600 and 4000: identical.
- What changed in this step: the sampling profiler of the benchmark ROMs (10 kHz timer) cost ~25% of the CPU and skewed the numbers, it is now only on with `SAMPLE_FROM=N`; the HUD (plane 0, 8×8 tiles) is kept in 6 reusable 384×8 strips redrawn only when they change (plane 0's full-screen cache, 172 KB, never fitted in RAM, so the HUD was drawn tile by tile every frame, ~3.3 ms); the 16×16 sprite tile cache went from 512 to 640 entries (in the heroes' entrance they did not fit and were re-read from the cartridge every frame); sound effects use VADPCM without Huffman (Huffman was decompressed on the CPU; decoded audio is bit-identical, the ROM grows ~0.5 MB); `Set8`/`Set16` always inlined in translated code; `hot.ld` generated from the exact profile as two 16 KB groups (drawing and logic, which do not interleave within a frame).
- 68000 registers in MIPS registers (`tools/recomp.py --promote-regs`, list in `port_n64/promote_regs.txt`): in the 441 routines run in the heroes' entrance and in combat, each routine's 6 most used registers live in locals; the machine's copy is written only where other code can read it (calls, hooks, traps, SR changes) and only for registers the routine writes, and every way out goes through a single exit. With all 16 registers the logic got 45% slower (stack and entry copies); with 6, the heroes' entrance logic went from 19.5 to 17.4 ms per frame and the code got smaller. Heroes' entrance 40.6 → **42.9 FPS**, worst window 29.7 → **32.0**, average 57.9 → **58.3**, minimum free RAM 69 → 104 KB (ares-64). Validation: a hash of the whole game state (RAM, VRAM, objects, registers) on each of the route's 4,200 frames identical to the previous build (`-DDDSOM_STATE_HASH`), and identical images at 11 frames.
- Block counter in registers (`tools/recomp.py --cache-counter`): in the same routines the 68000's `cycles` and `budget` live in MIPS registers, synchronised at the same points as the registers; the count and comparison are unchanged (identical state hash). Translated routine time drops ~0.4–0.7 ms per frame in the heroes' entrance.
- Fixed positions for hot data in the data cache (8 KB, direct-mapped): the layout starts at the small-data area (`_gp`) and puts, in non-overlapping bands, the 68000 registers (the board is allocated at the right spot), a block with the ROM-cache tables, the tile pools, the per-tile drawing variables and the hook addresses, and the hot part of the stack (shifted at the start of `main`) — `runtime/cart_n64.h`. Before, positions came from link order and changed between builds (stack ↔ 16×16 pool, stack ↔ ROM cache, registers ↔ ROM cache and ↔ hook table evicted each other tens of thousands of times in 120 frames). Data-cache refills in the heroes' entrance: 4.32 → ~3.9 ms per frame. Map: `tools/dcache_map.py` with the ares-64 refill histogram (`tools/ares64/ares64-ddsom.patch`, `dhist.js`).
- Both together (ares-64, whole route): heroes' entrance 42.9 → **43.4 FPS**, worst window 32.0 → **33.0**, scene logic 17.4 → 16.8 ms; identical state hash on all 4,200 frames and identical images at 11 frames. Each build's fps still varies ~±0.5 with where code outside `hot.ld` lands in the instruction cache.
- Why the heroes' entrance is not at 60 yet: there both logic phases of every frame run up to the block limit (the game never goes idle, like the arcade's 68000), and the translated code takes ~14 ms for a full 68000 frame, only ~20% faster than the original. More than half of that is instruction cache refills (the game runs ~0.5 MB of translated code per frame). The next limit is measured: a frame of this scene costs ~28 ms (drawing ~9, translated code ~6.3 of which ~3.8 waiting for instructions, 68000 memory accesses ~4.5, dispatch and hooks ~1.8, audio ~1.6); ~7.6 ms of the frame are instruction-cache refills.
- The town-fire scene (war machine stage), measured from an ares-64 savestate (December 2026): per-pixel ownership on the CPU cost ~25–30 ms per drawn frame, with ~500 overlapping sprite tiles. With the banded Z-buffer and the reused list, the worst window went 26.7 → **45.6 FPS**, the fire windows 27/29/30 → **46/50/49**, the 25-window average 48.6 → **56.1**, drawing 12.9 → 7.4 ms per frame; calm windows stay at 60. Heroes' entrance unchanged (~33 FPS worst window: logic is the limit there). Only the console can confirm the cost of the extra RDP pass (ares-64 does not time the RDP).
- Image fix: mirrored sprites read the texture one texel outside the tile (the rectangle started at `s0 + w` instead of `s0 + w - 1`), so the edge column (or row) was repeated and the opposite one was lost, and the CPU's per-pixel ownership was 1 pixel off from what the RDP drew. Fixed (`-DDDSOM_OLD_FLIP` restores the old behaviour); with the fix, CPU ownership and Z-buffer ownership give the same image.
- Validation: identical state hash on 720 frames of the fire scene and 3,060 frames of route 13, and pixel-identical images (12 from the fire scene, 8 from the route) between CPU ownership and Z-buffer ownership, both with the mirroring fix.
- Benchmark from a savestate: a savestate only opens in the exact build that saved it, so `tools/ares64/snap.js` pulls the board state out of it (RAM, VRAM, objects, 68000 registers) and a measurement ROM built with `-DDDSOM_BOARD_SNAP` starts from that point in any build (`work/ddsom/n64fs_native/board_snap.bin`, outside the repository: it is game memory). `tools/ares64/ares64-ddsom.patch` adds `loadState`, `cpuPc`, `readMem` and reading ares-64 v152 savestates to `ares-test`.
- Measurement tools: `tools/hot_layout_a64.py` (generates `hot.ld` from the ares-64 profile), `tools/sample_report.py` and `tools/hot_layout.py` (older sampling profile), `tools/fb2png.py` (images from `-DDDSOM_FB_DUMP=frame,...` and comparison between two builds). To compare two versions doing the same work: `DRAW_ALL=1` (every frame drawn).

## Requirements

- Target: Nintendo 64 with Expansion Pak (8 MB) required, flashcart with 4K EEPROM support, or Ares v148 emulator configured with Expansion Pak.
- Building: Linux or WSL2, libdragon (preview branch) installed at `/opt/libdragon` (`N64_INST`), g++ with C++20 support, make, python3, and zlib1g-dev.

## Building

Place the 21 ROM files in `rom/ddsom/` and run:

```sh
python3 port_n64/prepare_assets.py --n64-inst /opt/libdragon
make -C port_n64 -j8
```

Output binary: `port_n64/ddsom_native_playtest.z64`.

HUD build option:
```sh
make -C port_n64 HUD=1 -j8
```
Output binary: `port_n64/ddsom_native_hud.z64` (displays on-screen timing overlay; R hides sprites, C-Up hides backgrounds, C-Left toggles RSP tile dispatch).

## Controls

Controller mapping from `port_n64/main.cpp` (up to 4 players supported):

- D-Pad or Analog Stick: Directional movement (Up, Down, Left, Right)
- B button: Attack
- A button: Jump
- C-Right: Select item or spell
- C-Down: Use item or spell
- Start: Start
- Z trigger: Insert coin
- L trigger: Toggle frame skip (skip draw)

In HUD builds (`HUD=1`):
- R trigger: Toggle sprites display
- C-Up: Toggle background planes display
- C-Left: Toggle RSP tiles path

## Credits and licenses

- Recompilation base: cps2recomp ([tmcleroy/cps2recomp](https://github.com/tmcleroy/cps2recomp))
- Target SDK: libdragon
- License: GPL-3.0 ([LICENSE](LICENSE)); third-party notices detailed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)
- Dungeons & Dragons is a trademark of TSR, Inc. / Wizards of the Coast. Shadow over Mystara and Capcom are trademarks of Capcom Co., Ltd. All trademarks belong to their respective owners.
