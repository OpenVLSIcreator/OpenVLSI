// node web/core/models/check.mjs <build>/web/core [desktop's openvlsi-mcp]: a transistor of each process, biased, in the module; and beside it, where the
// desktop's engine is given (its models from the folders KIT_MODELS, one for each kit by its name, and KIT_OSDI), the same from there.
import { spawn } from 'node:child_process';
import { mkdtempSync, readFileSync, rmSync } from 'node:fs';
import { createRequire } from 'node:module';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { createInterface } from 'node:readline';
import { unzip } from '../../studio/zip.js';

const dir = path.resolve(process.argv[2] ?? 'build-web/web/core'), desk = process.argv[3], packs = path.join(import.meta.dirname, '../../engine/packs');
let bad = 0;
const check = (ok, what) => { console.log(`  [${ok ? 'PASS' : 'FAIL'}] ${what}`); if (!ok) ++bad; };

// The same steps for both: a kit's devices, one of each kind with its terminals on sources, and its currents
const steps = (kit, models, osdi) => {
  const L = kit === 'sky130hd' ? 'sky130' : 'sg13g2', list = [];
  list.push(kit === 'sky130hd' ? ['kit_install', { kit, ...(models && { models: `${models}/${kit}` }), ...(osdi && { osdi }) }] : ['pdk_install', { pdk: kit, root: `${models ?? '/packs'}/${kit}`, osdi: `${osdi ?? '/osdi'}/psp103.osdi` }]);
  if (kit !== 'sky130hd') list.push(['kit_install', { kit, library: 'sg13g2_kit', ...(models && { models: `${models}/${kit}` }), ...(osdi && { osdi }) }]);  // and by the kit alone: all its layout can draw
  list.push(['library_create', { library: `t_${L}` }]);
  for (const [cell, p, from = L] of kit === 'sky130hd' ? [['sky130_fd_pr__nfet_01v8', 1], ['sky130_fd_pr__pfet_01v8', -1], ['sky130_fd_pr__nfet_01v8_lvt', 1], ['sky130_fd_pr__pfet_01v8_hvt', -1]] : [['sg13_lv_nmos', 1], ['sg13_lv_pmos', -1], ['sg13_hv_nmos', 1], ['sg13_hv_pmos', -1], ['sg13_lv_nmos', 1, 'sg13g2_kit'], ['sg13_lv_pmos', -1, 'sg13g2_kit'], ['rppd', 1, 'sg13g2_kit'], ['rsil', 1, 'sg13g2_kit'], ['rhigh', 1, 'sg13g2_kit']]) {
    const at = { library: `t_${L}`, cell: `bias_${from}_${cell}`, view: 'schematic' }, v = (kit === 'sky130hd' ? 1.8 : 1.2) * p;
    list.push(['cell_create', { library: at.library, cell: at.cell }], ['view_create', { library: at.library, cell: at.cell, type: 'schematic' }]);
    list.push(['instance_add', { ...at, master_library: from, master_cell: cell, x: 0, y: 0, name: 'M0' }]);
    list.push(['instance_add', { ...at, master_library: 'analogLib', master_cell: 'vdc', x: 600, y: 0, name: 'V0', params: { vdc: String(v) } }], ['instance_add', { ...at, master_library: 'analogLib', master_cell: 'vdc', x: -600, y: 0, name: 'V1', params: { vdc: String(v * 0.6) } }]);
    list.push(['pins', { ...at, cellOf: [from, cell] }]);
    list.push(['simulate', { ...at, cards: [`.dc V0 0 ${v} ${v / 20}`] }, from === L ? cell : `${cell} by its kit`]);
  }
  return list;
};
const results = {};
async function run(where, call, list) {  // call answers now or later
  const out = (results[where] = {});
  for (const [name, args, keep] of list) {
    if (name === 'pins') {  // names on the terminals in place of wires
      const { cellOf: [lib, cell], ...at } = args, pins = async (l, c) => (await call('view_get', { library: l, cell: c, view: 'symbol' })).pins;
      const put = async (p, dx, dy, net) => call('label_add', { ...at, x: p.at[0] + dx, y: p.at[1] + dy, name: net });
      for (const p of await pins(lib, cell)) await put(p, 0, 0, { D: 'd', G: 'g', S: 'gnd!', B: 'gnd!', PLUS: 'd', MINUS: 'gnd!' }[p.name]);
      for (const p of await pins('analogLib', 'vdc')) { await put(p, 600, 0, /PLUS|^p/i.test(p.name) ? 'd' : 'gnd!'); await put(p, -600, 0, /PLUS|^p/i.test(p.name) ? 'g' : 'gnd!'); }
      continue;
    }
    const r = await call(name, args);
    if (keep) { const w = await call('wave_eval', { run: r.dir ?? r.run, expression: 'IDC(V0)' }); out[keep] = w.y; }
  }
}

const m = await createRequire(import.meta.url)(path.join(dir, 'openvlsi_core.js'))({ locateFile: (f) => path.join(dir, f) });
for (const kit of ['sky130hd', 'ihp-sg13g2']) for (const [f, bytes] of Object.entries(await unzip(new Uint8Array(readFileSync(path.join(packs, `${kit}.zip`))).buffer))) {
  if (f.endsWith('/')) continue;
  const at = `/packs/${kit}/${f}`;
  m.FS.mkdirTree(path.dirname(at)); m.FS.writeFile(at, bytes);
}
m.ccall('ov_open', 'string', ['string'], ['/work/openvlsi.libs']);
const here = (name, args) => { const r = JSON.parse(m.ccall('ov_call', 'string', ['string', 'string'], [name, JSON.stringify(args)])); if (!r.ok) throw new Error(`${name}: ${r.error}`); return r.value; };
for (const kit of ['sky130hd', 'ihp-sg13g2']) {
  const t = performance.now();
  try { await run('page', here, steps(kit)); console.log(`${kit}: ${Math.round(performance.now() - t)} ms`); } catch (e) { check(false, `${kit}: ${(e instanceof WebAssembly.RuntimeError ? e.stack : e.message).slice(0, 900)}`); }
  Object.assign((results.all ??= {}), results.page);
}
for (const [cell, y] of Object.entries(results.all)) console.log('  ', cell, y.at(-1));

if (desk) {  // the same from the desktop's engine, with models its own machine's compiler made
  const work = mkdtempSync(path.join(tmpdir(), 'openvlsi-models-'));
  const { KIT_MODELS: models, KIT_OSDI: osdi } = process.env, p = spawn(desk, ['--workspace', path.join(work, 'w.libs'), '--headless'], { stdio: ['pipe', 'pipe', 'ignore'] });
  const lines = createInterface({ input: p.stdout })[Symbol.asyncIterator]();
  let id = 0;
  const there = async (name, args) => {
    p.stdin.write(JSON.stringify({ jsonrpc: '2.0', id: ++id, method: 'tools/call', params: { name, arguments: args } }) + '\n');
    const r = JSON.parse((await lines.next()).value).result;
    if (r.isError) throw new Error(`${name}: ${r.content[0].text}`);
    try { return JSON.parse(r.content[0].text); } catch { return r.content[0].text; }  // a string comes bare
  };
  for (const kit of ['sky130hd', 'ihp-sg13g2']) {
    await run('desktop', there, steps(kit, models, osdi));
    for (const [cell, y] of Object.entries(results.desktop)) {
      const mine = results.all[cell] ?? [], top = Math.max(...y.map(Math.abs)), off = Math.max(...y.map((v, n) => Math.abs(v - mine[n]))) / top;
      check(top > 1e-9 && off < 1e-6, `${cell}: ${mine.at(-1)} A here, ${y.at(-1)} A on the desktop, ${off.toExponential(1)} apart at most over ${y.length} points`);
    }
  }
  p.kill();
  rmSync(work, { recursive: true });
}
console.log(bad ? `FAILED: ${bad}` : 'PASSED');
process.exit(bad ? 1 : 0);
