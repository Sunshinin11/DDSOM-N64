// SPDX-License-Identifier: GPL-3.0-only
// uso: ares-test audio.js ROM DE ATE SAIDA.wav
const [rom, from, to, out] = ares.args;
ares.setHomebrew(true); ares.setRenderer("none"); ares.loadRom(rom); ares.resume();
if (!ares.waitLog("frames=" + from + " ", 900)) throw new Error("nao chegou a " + from);
ares.startAudio(48000);
if (!ares.waitLog("frames=" + to + " ", 900)) throw new Error("nao chegou a " + to);
const rec = ares.stopAudio(); rec.save(out);
const d = new Int16Array(rec.data); let peak = 0, sum = 0;
for (let i = 0; i < d.length; i++) { const v = Math.abs(d[i]); if (v > peak) peak = v; sum += v; }
console.log("AUDIO samples=" + rec.samples + " pico=" + peak + " media=" + (sum / d.length).toFixed(1));
