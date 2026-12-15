// SPDX-License-Identifier: GPL-3.0-only
// Retrato da placa (NativeBoard) a partir de um savestate do ares-64 gravado na MESMA ROM (savestate so abre na build exata).
// Carrega o estado, anda SEGUNDOS e espera a CPU estar dentro de N64Video::Draw (o estado do 68000 todo na memoria, fora
// do codigo traduzido) e grava ENDERECO..ENDERECO+TAMANHO da RDRAM em SAIDA.
//   1) ares-test snap.js ROM SAVESTATE SEGUNDOS ptr.bin MAIN_BOARD 4 DRAW_INICIO DRAW_FIM
//      (MAIN_BOARD: endereco de main::board no ELF; ptr.bin recebe o ponteiro para a placa, big-endian)
//   2) ares-test snap.js ROM SAVESTATE SEGUNDOS board_snap.bin PONTEIRO TAMANHO DRAW_INICIO DRAW_FIM
//      (TAMANHO: sizeof(NativeBoard); DRAW_*: faixa de cps2recomp::N64Video::Draw no ELF; enderecos em hexa)
// O arquivo vai para work/ddsom/n64fs_native/board_snap.bin (nunca para o repositorio: e memoria do jogo) e uma ROM de
// medicao com -DDDSOM_BOARD_SNAP comeca dali (main.cpp). O ares-64 precisa do tools/ares64/ares64-ddsom.patch
// (loadState, cpuPc, readMem e a leitura de savestates v152).
const [rom, st, secs, out, addrHex, sizeHex, d0Hex, d1Hex] = ares.args;
ares.setHomebrew(true); ares.setRenderer("none"); ares.loadRom(rom); ares.resume();
ares.wait(1); ares.loadState(st); ares.wait(Number(secs));
const D0 = parseInt(d0Hex, 16), D1 = parseInt(d1Hex, 16);
for (let n = 0; ; n++) {
  const pc = ares.cpuPc();
  if (pc >= D0 && pc < D1) break;
  if (n > 2000) throw new Error("a CPU nao passou pelo Draw");
  ares.waitVI(1);
}
ares.readMem(parseInt(addrHex, 16) & 0x1FFFFFFF, parseInt(sizeHex, 16), out);
console.log("gravado: " + out);
