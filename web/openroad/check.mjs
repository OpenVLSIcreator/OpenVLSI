// node web/openroad/check.mjs <a desktop run's folder> <OpenROAD-flow-scripts>/flow: a design the desktop took to a layout (implementation/<design>/run.N), taken
// there again from its Verilog by the browser's programs. Up to the floorplan the netlist and the databases have to be the same; from the first placement on each finds its own way (its
// solver is of another version, build.sh), so there the layout has to be whole, routed and to meet its clock.
import { existsSync, readFileSync, readdirSync, statSync } from 'node:fs';
import { gunzipSync } from 'node:zlib';
import { createRequire } from 'node:module';
import path from 'node:path';

const need = createRequire(import.meta.url), here = path.dirname(new URL(import.meta.url).pathname), engine = path.join(here, '../engine'), [run, flow] = process.argv.slice(2).map((p) => path.resolve(p));
const { toolOn, makeOn } = need(path.join(here, 'flow.js')), program = async (f) => ({ create: need(path.join(engine, `${f}.js`)), module: await WebAssembly.compile(existsSync(path.join(engine, `${f}.wasm`)) ? readFileSync(path.join(engine, `${f}.wasm`)) : gunzipSync(readFileSync(path.join(engine, `${f}.wasm.gz`)))) });
let bad = 0;
const check = (ok, what) => { console.log(`  [${ok ? 'PASS' : 'FAIL'}] ${what}`); if (!ok) ++bad; };
const only = (d) => readdirSync(d).find((f) => !f.startsWith('.')), platform = only(path.join(run, 'results')), design = only(path.join(run, 'results', platform)), tail = `${platform}/${design}/base`;
const work = run;  // the desktop's own path, which the netlist's source notes and so the databases carry

const host = {}, icarus = await program('icarus/ivlpp'); await icarus.create(Object.assign(host, { noInitialRun: true })); const fs = host.FS;
const load = (from, to, but = () => false) => { fs.mkdirTree(to); for (const e of readdirSync(from)) { const p = path.join(from, e); if (but(p)) continue; if (statSync(p).isDirectory()) load(p, `${to}/${e}`, but); else fs.writeFile(`${to}/${e}`, readFileSync(p)); } };
load(path.join(flow, 'scripts'), '/flow/scripts'); load(path.join(flow, 'platforms/common'), '/flow/platforms/common'); load(path.join(flow, 'platforms', platform), `/flow/platforms/${platform}`, (p) => /\/(drc|lvs)$/.test(p) || (/\/gds\//.test(p) && !/stdcell|sky130_fd_sc/.test(p)));
load(path.join(run, 'src'), `${work}/src`); fs.mkdirTree('/tools'); fs.writeFile('/tools/merge.rb', readFileSync(path.join(here, 'merge.rb')));fs.writeFile('/tools/macros.tcl', readFileSync(path.join(here, 'macros.tcl')));
const mk = `${work}/src/${design}/config.mk`; fs.writeFile(mk, fs.readFile(mk, { encoding: 'utf8' }).replaceAll(flow, '/flow').replaceAll(new RegExp(`\\S*/${path.basename(run)}(?=/)`, 'g'), () => work));

const kl = await program('klayout'), klayout = (args, dir) => {
  const words = ['/run.rb'], k = {}; let script = '', said = '';
  for (let n = 0; n < args.length; ++n) if (args[n] === '-rd') words.push('-v', args[++n]); else if (args[n] === '-r') script = args[++n];
  k.print = k.printErr = (l) => { said += `${l}\n`; }; k.instantiateWasm = (imports, done) => { const i = new WebAssembly.Instance(kl.module, imports); done(i, kl.module); return i.exports; };
  kl.create(k); for (const at of [`/${work.split('/')[1]}`, '/flow', '/tools']) { k.FS.mkdirTree(at); k.FS.mount(k.PROXYFS, { root: at, fs }, at); } k.FS.chdir(dir);
  try { return { code: k.callMain([...words, '-v', `deck=${script}`]) ?? 0, said }; } catch (e) { return { code: 1, said: `${said}${e?.stack ?? e}\n` }; }
};
const times = [], make = makeOn(fs, { openroad: toolOn(fs, 'openroad', { ...await program('openroad/openroad'), hands: { size: () => Number(process.env.THREADS ?? 8) - 1 } }), yosys: toolOn(fs, 'yosys', await program('openroad/yosys')), klayout }, (s) => times.push([s, performance.now()]));
const said = make(['-C', '/flow', `DESIGN_CONFIG=${mk}`, `WORK_HOME=${work}`, 'YOSYS_EXE=/tools/yosys', 'OPENROAD_EXE=/tools/openroad', 'KLAYOUT_CMD=/tools/klayout', 'NUM_CORES=1', 'finish']);
times.push(['', performance.now()]);
check(said.code === 0, `${design} on ${platform}, from Verilog to a layout: ${((times.at(-1)[1] - times[0][1]) / 1000).toFixed(1)} s, the longest ${times.slice(0, -1).map(([s, t], k) => [s, (times[k + 1][1] - t) / 1000]).sort((a, b) => b[1] - a[1]).slice(0, 3).map(([s, t]) => `${s} ${t.toFixed(1)}`).join(', ')}`);
if (said.code) console.log(said.said.slice(-1500));
else {
  const mine = (f) => Buffer.from(fs.readFile(`${work}/${f}`)), theirs = (f) => readFileSync(path.join(run, f)), text = (f) => mine(f).toString();
  const netlist = (b) => b.toString().replace(/\/\*.*?\*\//g, '').replace(/\/\/+/g, '/');
  check(netlist(mine(`results/${tail}/1_2_yosys.v`)) === netlist(theirs(`results/${tail}/1_2_yosys.v`)), 'Yosys makes the netlist the desktop\'s makes');
  for (const f of ['1_synth.odb', '2_floorplan.odb']) check(mine(`results/${tail}/${f}`).equals(theirs(`results/${tail}/${f}`)), `${f} is the desktop's, byte for byte`);
  const finish = text(`reports/${tail}/6_finish.rpt`), slack = /\nwns max ([-\d.]+)/.exec(finish)?.[1], cells = (t) => (t.match(/^\s*- \S+ (sg13g2|sky130)_/gm) ?? []).length;
  check(Number(slack) >= 0, `it meets its clock: worst negative slack ${slack}`);
  check(text(`reports/${tail}/5_route_drc.rpt`).trim() === '' && /Found 0 net violations/.test(text(`logs/${tail}/5_2_route.log`)), 'routed with no violation, of spacing or of antennas');
  const gds = mine(`results/${tail}/6_final.gds`); check(gds.length > 1000 && gds.readUInt16BE(2) === 0x0002, `and written as GDS: ${gds.length} bytes (the desktop's ${theirs(`results/${tail}/6_final.gds`).length}), ${cells(text(`results/${tail}/6_final.def`))} cells`);
}
console.log(bad ? `FAILED: ${bad}` : 'PASSED');
if (process.env.KEEP) { const { writeFileSync, mkdirSync } = need("node:fs"); mkdirSync(process.env.KEEP, { recursive: true }); for (const d of ["results", "logs"]) for (const f of fs.readdir(`${work}/${d}/${tail}`)) if (f !== "." && f !== "..") writeFileSync(path.join(process.env.KEEP, f), fs.readFile(`${work}/${d}/${tail}/${f}`)); }
process.exit(bad ? 1 : 0);
