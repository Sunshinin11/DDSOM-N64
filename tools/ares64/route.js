// SPDX-License-Identifier: GPL-3.0-only
// uso: ares-test route.js ROM  -> o log do jogo (linhas DD_SOM_PERF) ate o fim do percurso
const [rom] = ares.args;
ares.setHomebrew(true); ares.setRenderer("none"); ares.loadRom(rom); ares.resume();
if (!ares.waitLog("BENCH_DONE", 1200)) throw new Error("percurso nao terminou");
