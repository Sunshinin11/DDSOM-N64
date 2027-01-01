# Dungeons & Dragons: Shadow over Mystara for Nintendo 64

![Version](https://img.shields.io/badge/version-1.0.2-c8102e) ![Platform](https://img.shields.io/badge/platform-Nintendo%2064-2b2b2b) ![SDK](https://img.shields.io/badge/SDK-libdragon-e03c31) ![Expansion Pak](https://img.shields.io/badge/Expansion%20Pak-required-b8860b) ![Players](https://img.shields.io/badge/players-1%20to%204-1f6feb) ![ROM](https://img.shields.io/badge/ROM-not%20included-52525b) ![License](https://img.shields.io/badge/license-GPL--3.0-2e7d32)

[🇧🇷 Português](README.md) | 🇺🇸 English

Native port of the Capcom arcade game (CPS-2) to the Nintendo 64. The 68000 program is recompiled to MIPS and the graphics are drawn by the RDP with custom microcode. Up to 4 players.

![The heroes' entrance](docs/media/herois.png)

| | |
|---|---|
| ![Boss with fire](docs/media/fogo.png) | ![Scorpion](docs/media/escorpiao.png) |
| ![Harpy](docs/media/harpia.png) | ![Shop](docs/media/loja.png) |
| ![Character select](docs/media/selecao.png) | ![Village](docs/media/vila.png) |

## What is new in v1.0.2

- **ROM builder for Windows:** one click, nothing to install. The game is the same as in v1.0.1.

## What is new in v1.0.1

- **Stable on console:** the game no longer freezes when the character select opens or when a hero is confirmed. Tested on a real Nintendo 64.
- **Name entry fixed:** the graphics are no longer scrambled after the first stage.
- **libdragon logo** at power-on (Start skips it).
- **Honest error screen:** if something stops, it shows the reason instead of "Out of memory".

![Name entry](docs/media/nome.png)

## What got better in v1.0.0

Frames per second, measured in ares on the same scenes with the same inputs:

| Scene | Before (game / picture) | Now (game / picture) |
|---|---|---|
| Heroes' entrance (first 2 s) | 37 / 19 | 58 / 54 |
| Village boss with fire | 48 / 24 | 59 / 55 |
| Scorpion boss | 10 / 5 | 59 / 58 |
| Harpy boss | 8 / 4 | 59 / 59 |
| Shop | 58 / 34 | 60 / 59 |

- Leaving the shop, which froze older ROMs, works.
- The heroes' entrance no longer loses speed: the port notices when the game is only waiting and gives the time back.
- Only the code the game uses stays in memory. The rest comes from the cartridge when needed.
- Backgrounds are kept as images in memory and only what changes is redrawn.
- Picture checked pixel by pixel against a PC simulator on more than 100 scenes.

## What you need

- A Nintendo 64 with the **Expansion Pak** and a flashcart with 4K EEPROM, or the ares emulator.
- Your own copy of the European `ddsom` ROM. This repository has no ROM, graphics or sounds.

## Controls

| Button | Action |
|---|---|
| D-pad / stick | Move |
| B | Attack |
| A | Jump |
| C right | Select item or spell |
| C down | Use item or spell |
| Start | Start |
| Z | Insert coin |

## Build the ROM on Windows with one click

1. Download `DDSOM-64-ROM-Builder-Windows.zip` from the [releases page](https://github.com/Sunshinin11/DDSOM-N64/releases) and extract everything to a folder.
2. Put your own arcade ROM in it, `ddsom.zip` (Europe, 960619), with `ddsom.key`.
3. Run **BUILD ROM.bat**. In about 10 minutes `DDSOM 64.z64` shows up in the same folder.

64-bit Windows 10 or 11. Nothing to install. The package contains neither the ROM nor any game files: the arcade program is translated and compiled on your PC, from your ROM.

The builder lives in `tools/windows`.

## Building

Linux or WSL2, with libdragon (preview branch) in `/opt/libdragon`, g++ with C++20, python3 and zlib. Put the 21 ROM files in `rom/ddsom/` and run:

```sh
python3 port_n64/prepare_assets.py --n64-inst /opt/libdragon
make -C port_n64 -j8
```

The result is `port_n64/ddsom.z64`. The measurements used libdragon with `RSPQ_DEBUG 0`.

More: [technical history](docs/HISTORICO.md) and [PC simulator](tools/pc/README.md) (both in Portuguese).

## Credits

Recompilation base: [cps2recomp](https://github.com/tmcleroy/cps2recomp), by Tommy McLeroy. Library: [libdragon](https://github.com/DragonMinded/libdragon). Code under [GPL-3.0](LICENSE), notices in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Dungeons & Dragons and Shadow over Mystara belong to their owners; a fan project, not affiliated with them.
