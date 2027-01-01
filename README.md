# Dungeons & Dragons: Shadow over Mystara para Nintendo 64

> 🚧 **WIP (Work in Progress):** projeto em desenvolvimento.

![Versão](https://img.shields.io/badge/vers%C3%A3o-1.0.2-c8102e) ![Plataforma](https://img.shields.io/badge/plataforma-Nintendo%2064-2b2b2b) ![SDK](https://img.shields.io/badge/SDK-libdragon-e03c31) ![Expansion Pak](https://img.shields.io/badge/Expansion%20Pak-necess%C3%A1rio-b8860b) ![Jogadores](https://img.shields.io/badge/jogadores-1%20a%204-1f6feb) ![ROM](https://img.shields.io/badge/ROM-n%C3%A3o%20inclusa-52525b) ![Licença](https://img.shields.io/badge/licen%C3%A7a-GPL--3.0-2e7d32)

[![Listed on PlayPorted](https://playported.com/badge.svg)](https://playported.com/ports/4502-dungeons-dragons-shadow-over-mystara/)

🇧🇷 Português | [🇺🇸 English](#english)

Port nativo do arcade da Capcom (CPS-2) para o Nintendo 64. O programa do 68000 é recompilado para MIPS e os gráficos são desenhados pelo RDP com microcódigo próprio. Até 4 jogadores.

![Entrada dos heróis](docs/media/herois.png)

| | |
|---|---|
| ![Chefe com fogo](docs/media/fogo.png) | ![Escorpião](docs/media/escorpiao.png) |
| ![Harpia](docs/media/harpia.png) | ![Lojinha](docs/media/loja.png) |
| ![Escolha de personagem](docs/media/selecao.png) | ![Vila](docs/media/vila.png) |

## Novidades da v1.0.2

- **Gerador de ROM para Windows:** com um clique, sem instalar nada. O jogo é o mesmo da v1.0.1.

## Novidades da v1.0.1

- **Estável no console:** o jogo não trava mais ao abrir a escolha de personagem nem ao confirmar o herói. Testado em um Nintendo 64 real.
- **Tela do nome corrigida:** os gráficos não aparecem mais embaralhados depois da primeira fase.
- **Abertura com o logo da libdragon** (Start pula).
- **Tela de erro honesta:** se algo parar, ela mostra o motivo em vez de "Out of memory".

![Tela do nome](docs/media/nome.png)

## O que melhorou na v1.0.0

Quadros por segundo, medidos no ares com as mesmas cenas e os mesmos botões:

| Cena | Antes (jogo / imagem) | Agora (jogo / imagem) |
|---|---|---|
| Entrada dos heróis (primeiros 2 s) | 37 / 19 | 58 / 54 |
| Chefe da vila com fogo | 48 / 24 | 59 / 55 |
| Chefe Escorpião | 10 / 5 | 59 / 58 |
| Chefe Harpia | 8 / 4 | 59 / 59 |
| Lojinha | 58 / 34 | 60 / 59 |

- A saída da lojinha, que travava em ROMs antigas, funciona.
- A entrada dos heróis não perde mais velocidade: o jogo percebe quando só está esperando e devolve o tempo.
- Só fica na memória o código que o jogo usa. O resto entra do cartucho quando precisa.
- Os cenários viram imagens na memória e só o que muda é redesenhado.
- Imagem conferida ponto a ponto contra um simulador no PC em mais de 100 cenas.

## O que você precisa

- Nintendo 64 com **Expansion Pak** e flashcart com EEPROM 4K, ou o emulador ares.
- A sua cópia da ROM europeia `ddsom`. Este repositório não traz ROM, gráficos nem sons.

## Controles

| Botão | Ação |
|---|---|
| Direcional / analógico | Mover |
| B | Atacar |
| A | Pular |
| C direita | Escolher item ou magia |
| C baixo | Usar item ou magia |
| Start | Iniciar |
| Z | Colocar ficha |

## Gerar a ROM no Windows, com um clique

1. Baixe `DDSOM-64-ROM-Builder-Windows.zip` na [página de releases](https://github.com/Sunshinin11/DDSOM-N64/releases) e extraia tudo em uma pasta.
2. Coloque nela a sua ROM do arcade, `ddsom.zip` (Europa, 960619), com o `ddsom.key`.
3. Clique em **BUILD ROM.bat**. Em cerca de 10 minutos aparece `DDSOM 64.z64` na mesma pasta.

Windows 10 ou 11 de 64 bits. Não precisa instalar nada. O pacote não contém a ROM nem arquivos do jogo: o programa do arcade é traduzido e compilado no seu PC, a partir da sua ROM.

O gerador fica em `tools/windows`.

## Compilar

Linux ou WSL2, com a libdragon (branch preview) em `/opt/libdragon`, g++ com C++20, python3 e zlib. Coloque os 21 arquivos da ROM em `rom/ddsom/` e rode:

```sh
python3 port_n64/prepare_assets.py --n64-inst /opt/libdragon
make -C port_n64 -j8
```

Sai `port_n64/ddsom.z64`. As medições usaram a libdragon com `RSPQ_DEBUG 0`.

Mais: [histórico técnico](docs/HISTORICO.md) e [simulador do PC](tools/pc/README.md).

## English

> 🚧 **WIP (Work in Progress):** this project is still in development.

![Version](https://img.shields.io/badge/version-1.0.2-c8102e) ![Platform](https://img.shields.io/badge/platform-Nintendo%2064-2b2b2b) ![SDK](https://img.shields.io/badge/SDK-libdragon-e03c31) ![Expansion Pak](https://img.shields.io/badge/Expansion%20Pak-required-b8860b) ![Players](https://img.shields.io/badge/players-1%20to%204-1f6feb) ![ROM](https://img.shields.io/badge/ROM-not%20included-52525b) ![License](https://img.shields.io/badge/license-GPL--3.0-2e7d32)

**Native port of the Capcom arcade game (CPS-2) to the Nintendo 64.** The 68000 program is recompiled to MIPS and the graphics are drawn by the RDP with custom microcode. Up to 4 players.

**What is new in v1.0.2**

- **ROM builder for Windows:** one click, nothing to install. The game is the same as in v1.0.1.

**What is new in v1.0.1**

- **Stable on console:** no more freezes when the character select opens or a hero is confirmed. Tested on a real Nintendo 64.
- **Name entry fixed:** no more scrambled graphics after the first stage.
- **libdragon logo** at power-on (Start skips it).
- **Honest error screen:** if something stops, it shows the reason instead of "Out of memory".

**What you need:** a Nintendo 64 with the **Expansion Pak** and a flashcart with 4K EEPROM, or the ares emulator, plus your own copy of the European `ddsom` ROM. This repository has no ROM, graphics or sounds.

### Build the ROM on Windows with one click

1. Download `DDSOM-64-ROM-Builder-Windows.zip` from the [releases page](https://github.com/Sunshinin11/DDSOM-N64/releases) and extract everything to a folder.
2. Put your own arcade ROM in it, `ddsom.zip` (Europe, 960619), with `ddsom.key`.
3. Run **BUILD ROM.bat**. In about 10 minutes `DDSOM 64.z64` shows up in the same folder.

64-bit Windows 10 or 11. Nothing to install. The package contains neither the ROM nor any game files: the arcade program is translated and compiled on your PC, from your ROM.

Controls, how to build and performance numbers: [full README in English](README.en.md).

## Créditos

Base de recompilação: [cps2recomp](https://github.com/tmcleroy/cps2recomp), de Tommy McLeroy. Biblioteca: [libdragon](https://github.com/DragonMinded/libdragon). Código sob [GPL-3.0](LICENSE), com avisos em [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Dungeons & Dragons e Shadow over Mystara pertencem aos seus donos; projeto de fãs, sem vínculo com eles.
