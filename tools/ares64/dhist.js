// SPDX-License-Identifier: GPL-3.0-only
// uso: ares-test dhist.js ROM DE ATE SAIDA
const [rom, from, to, out] = ares.args;
ares.setHomebrew(true); ares.setRenderer("none"); ares.loadRom(rom); ares.resume();
if (!ares.waitLog("frames=" + from + " ", 900)) throw new Error("nao chegou a " + from);
ares.dcacheHistStart();
if (!ares.waitLog("frames=" + to + " ", 900)) throw new Error("nao chegou a " + to);
ares.dcacheHistWrite(out);
