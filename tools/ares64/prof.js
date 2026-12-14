// SPDX-License-Identifier: GPL-3.0-only
// uso: ares-test prof.js ROM DE ATE   (quadros do jogo, pelas linhas [DD_SOM_PERF] frames=N)
const [rom, from, to, dump] = ares.args;
ares.setHomebrew(true);
ares.setRenderer("none");
ares.loadRom(rom);
ares.resume();
if (!ares.waitLog("frames=" + from + " ", 900)) throw new Error("nao chegou ao quadro " + from);
ares.cpuProfileStart();
const t0 = ares.cpuCacheStats().cpuCycles;
if (!ares.waitLog("frames=" + to + " ", 300)) throw new Error("nao chegou ao quadro " + to);
const cyc = ares.cpuCacheStats().cpuCycles - t0;
const rows = ares.cpuProfile();
const total = rows.reduce((s, r) => s + r.exclTicks, 0);
console.log("JANELA ciclos_cpu=" + cyc + " ms=" + (cyc / 93750).toFixed(1) + " exclTicks_total=" + total);
const show = (key, n) => {
  rows.sort((a, b) => b[key] - a[key]);
  console.log("== TOP por " + key);
  for (const r of rows.slice(0, n))
    console.log([r.name, (100 * r[key] / total).toFixed(2) + "%", "ms=" + (r[key] / 2 / 93750).toFixed(1),
      "calls=" + r.calls, "excl%=" + (100 * r.exclTicks / total).toFixed(2), "wait%=" + (100 * r.waitTicks / total).toFixed(2),
      "iKB=" + (r.iFillBytesOwn / 1024).toFixed(0), "dKB=" + (r.dFillBytesOwn / 1024).toFixed(0)].join("\t"));
};
show("exclTicks", 45);
show("inclTicks", 30);
// categorias (exclusivo)
const cat = {};
for (const r of rows) {
  const n = r.name; let k = "outros";
  if (/^fn_/.test(n)) k = "codigo traduzido (fn_*)";
  else if (/native::(Fast|Slow|Set|Get)|M68K::(Read|Write)|RomPtr|RomCacheLookup|PointerLoad/.test(n)) k = "acesso a memoria/registradores";
  else if (/M68K::Run|TakeInterrupt|Call\(|Dispatch|Tables|cold::/.test(n)) k = "despacho/interrupcoes 68k";
  else if (/RunHook|PassStarts|TaskRuns|Draw|Blit|Fetch|Sprite|Plane|rdpq|rspq|N64Video/.test(n)) k = "video";
  else if (/[Aa]udio|mixer|wav|vadpcm|ulc|samplebuffer|huffv/.test(n)) k = "audio";
  else if (/dma|pi_|__MI|IRQ|interrupt|timer|ticks/.test(n)) k = "dma/irq/timer";
  cat[k] = (cat[k] || 0) + r.exclTicks;
}
for (const [k, v] of Object.entries(cat).sort((a, b) => b[1] - a[1])) console.log("CAT\t" + k + "\t" + (100 * v / total).toFixed(1) + "%\tms=" + (v / 2 / 93750).toFixed(0));
for (const nm of ["NativeBoard::RunFrame", "M68K::Run(", "N64Video::Draw(cps2recomp::NativeBoard&, cps2recomp::Stats&)", "ddsom::AudioPoll()"]) {
  const r = rows.find(r => r.name.includes(nm)); if (r) console.log("INCL\t" + nm + "\tcalls=" + r.calls + "\tms=" + (r.inclTicks / 2 / 93750).toFixed(0) + "\tms_por_chamada=" + (r.inclTicks / 2 / 93750 / r.calls).toFixed(2));
}
const fns = rows.filter(r => /^fn_/.test(r.name)).sort((a, b) => b.exclTicks - a.exclTicks);
console.log("FN_COUNT " + fns.length);
for (const r of rows.filter(r => !/^fn_/.test(r.name)).sort((a, b) => b.calls - a.calls).slice(0, 40))
  console.log("CALLS\t" + r.calls + "\t" + (r.exclTicks / 2 / 93750).toFixed(1) + "ms\t" + (r.size||0) + "B\t" + r.name.slice(0, 90));

if (dump) ares.writeFile(dump, JSON.stringify(rows.map(r => ({name: r.name, addr: r.addr, size: r.size || 0, calls: r.calls, excl: r.exclTicks, incl: r.inclTicks, ifill: r.iFillBytesOwn, dfill: r.dFillBytesOwn, dwrite: r.dWriteBytesOwn}))));
