#!/bin/bash
# faz_pacote.sh PECAS PROGRAMA DESTINO : monta o ZIP do gerador de ROM para Windows (roda no Linux, com o zip)
#   PECAS     tem python/ (CPython 3.12 para Windows) e tools/ (as da libdragon, com o n64sym.patch daqui, e dd-dump, dd-ci4 e dd-sound, do port_n64 com o zlib.h daqui).
#             As ferramentas sao compiladas com o mingw-w64 (-static) e o utf8.rc daqui, para aceitar pastas com acento.
#             PECAS tem ainda gcc/ (o mips64-elf da libdragon para Windows, sem o LTO).
#   PROGRAMA  tem obj/ (os .o do port, de port_n64/build, com o m68k.o sem LTO), libdragon.version e intro/*.sprite.
# O programa do arcade NAO vai no pacote: o builder.py traduz e compila no PC da pessoa, a partir da ROM dela.
#   DESTINO   onde o ZIP fica
set -e; A=$(realpath "$1"); E=$(realpath "$2"); mkdir -p "$3"; Z=$(realpath "$3"); cd "$(dirname "$0")/../.."
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; P="$T/DDSOM 64 - ROM Builder"; mkdir -p "$P/bin/engine/intro" "$P/bin/scripts" "$P/bin/tools" "$P/bin/engine/obj" "$P/bin/src"/{tools,games/ddsom,port_n64,runtime,machine,recomp-common}
cp -rL "$A/python" "$P/bin/"; for t in mkdfs n64tool ed64romconfig audioconv64 n64sym n64elfcompress dd-dump dd-ci4 dd-sound; do cp "$A/tools/$t.exe" "$P/bin/tools/"; done
cp tools/windows/*.py "$P/bin/scripts/"; cp "tools/windows/BUILD ROM.bat" "$P/"; sed 's/$/\r/' tools/windows/README.txt > "$P/README.txt"
cp "$E/libdragon.version" "$P/bin/engine/"; cp "$E"/intro/dragon[1-4].sprite "$P/bin/engine/intro/"
cp -rL "$A/gcc" "$P/bin/"; cp "$E"/obj/*.o "$P/bin/engine/obj/"; S="$P/bin/src"
cp tools/{recomp,guess,m68k,cold_reloc}.py "$S/tools/"; cp games/ddsom/game.cfg "$S/games/ddsom/"; cp port_n64/*.{cpp,h,txt,ld,in} "$S/port_n64/"
cp runtime/*.{cpp,h} "$S/runtime/"; cp machine/*.h "$S/machine/"; cp recomp-common/*.h "$S/recomp-common/"; cp LICENSE "$S/"
cd "$T"; rm -f "$Z/DDSOM-64-ROM-Builder-Windows.zip"; zip -9 -q -r "$Z/DDSOM-64-ROM-Builder-Windows.zip" *; ls -la "$Z/DDSOM-64-ROM-Builder-Windows.zip"
