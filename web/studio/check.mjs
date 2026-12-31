// node web/studio/check.mjs [address]: OpenVLSI Studio in a real Chrome, by keys and clicks alone, from an empty project to a simulated circuit that a reload
// finds again. Without an address it serves this folder itself. CHROME names the browser.
import { spawn } from 'node:child_process';
import { existsSync, mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import path from 'node:path';

const here = path.dirname(new URL(import.meta.url).pathname), at = process.argv[2] ?? 'http://localhost:4179';
const chrome = process.env.CHROME ?? ['/Applications/Google Chrome.app/Contents/MacOS/Google Chrome', '/usr/bin/google-chrome', '/usr/bin/chromium'].find(existsSync);
if (!chrome) { console.log('SKIP: no Chrome (set CHROME)'); process.exit(0); }
const sleep = (ms) => new Promise((f) => setTimeout(f, ms));
const server = process.argv[2] ? null : spawn('node', [path.join(here, '../serve.mjs'), '4179'], { stdio: 'ignore' });
const profile = mkdtempSync(path.join(tmpdir(), 'studio-'));
const browser = spawn(chrome, ['--headless=new', '--remote-debugging-port=9339', `--user-data-dir=${profile}`, '--window-size=1400,900', '--no-first-run', '--enable-unsafe-swiftshader', 'about:blank'], { stdio: 'ignore' });
let bad = 0, n = 0, ws;
const check = (ok, what) => { console.log(`  [${ok ? 'PASS' : 'FAIL'}] ${what}`); if (!ok) ++bad; };
const waiting = new Map(), troubles = [];
const send = (method, params = {}) => new Promise((yes, no) => { waiting.set(++n, [yes, no]); ws.send(JSON.stringify({ id: n, method, params })); });
const js = async (expression) => { const r = await send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true }); if (r.exceptionDetails) throw new Error(r.exceptionDetails.exception?.description ?? r.exceptionDetails.text); return r.result.value; };
const until = async (expression, what, seconds = 20) => { for (let k = 0; k < seconds * 10; ++k) { if (await js(expression).catch(() => false)) return true; await sleep(100); } throw new Error(`waited ${seconds} s for ${what}`); };
const click = async (x, y, count = 1) => { for (let k = 1; k <= count; ++k) for (const type of ['mouseMoved', 'mousePressed', 'mouseReleased']) await send('Input.dispatchMouseEvent', { type, x, y, button: type === 'mouseMoved' ? 'none' : 'left', clickCount: k }); await sleep(120); };
const on = async (find) => { const p = await js(`(() => { const e = ${find}; if (!e) return null; const r = e.getBoundingClientRect(); return [r.left + r.width / 2, r.top + r.height / 2]; })()`); if (!p) throw new Error(`nothing is ${find}`); await click(...p); };
const button = (text) => `[...document.querySelectorAll('button')].find((b) => b.offsetParent && b.textContent.trim().startsWith(${JSON.stringify(text)}))`;
const key = async (k) => { const code = { Enter: 13, Escape: 27, Delete: 46 }[k]; await send('Input.dispatchKeyEvent', { type: 'keyDown', key: k, windowsVirtualKeyCode: code ?? k.toUpperCase().charCodeAt(0), ...(k.length === 1 && { text: k }), ...(k === 'Enter' && { text: '\r' }) }); await send('Input.dispatchKeyEvent', { type: 'keyUp', key: k }); await sleep(80); };
const type = async (text) => { await send('Input.insertText', { text }); await sleep(80); };
const world = async (x, y) => js(`(() => { const s = studio.shell.active.surface, r = s.canvas.getBoundingClientRect(); return [r.left + s.px(${x}), r.top + s.py(${y})]; })()`);
const part = async (name, x, y) => { await key('i'); await until(`!!document.querySelector('dialog[open] input')`, 'the parts'); await type(name); await key('Enter'); await until(`!document.querySelector('dialog[open]') && !!studio.shell.active.ghost`, 'the part'); await click(...await world(x, y)); await sleep(150); await key('Escape'); };
const wire = async (...points) => { await key('w'); for (const p of points) { await click(...await world(...p)); await sleep(150); } await key('Escape'); };

try {
  for (let k = 0; ; ++k) { try { ws = new WebSocket((await (await fetch('http://127.0.0.1:9339/json')).json()).find((t) => t.type === 'page').webSocketDebuggerUrl); break; } catch (e) { if (k > 80) throw e; await sleep(100); } }
  await new Promise((f) => { ws.onopen = f; });
  ws.onmessage = ({ data }) => {
    const m = JSON.parse(data);
    if (m.id) { const [yes, no] = waiting.get(m.id); waiting.delete(m.id); m.error ? no(new Error(m.error.message)) : yes(m.result); }
    if (m.method === 'Runtime.exceptionThrown') troubles.push(m.params.exceptionDetails.exception?.description ?? m.params.exceptionDetails.text);
    if (m.method === 'Runtime.consoleAPICalled' && m.params.type === 'error') troubles.push(m.params.args.map((a) => a.value ?? a.description).join(' '));
  };
  await send('Runtime.enable'); await send('Page.enable');
  const t = Date.now();
  await send('Page.navigate', { url: `${at}/studio` });
  await until(`!!document.querySelector('.welcome')`, 'the engine', 60);
  check(true, `the engine starts in ${Date.now() - t} ms, with ${await js(`document.getElementById('count').textContent`)}`);

  await on(button('New library')); await until(`!!document.querySelector('dialog[open]')`, 'the form'); await key('Enter');
  await until(`/New cell/.test(document.querySelector('dialog[open] h2')?.textContent)`, 'the next form'); await type('filter'); await key('Enter');
  await until(`studio.shell.active?.scene?.type === 'schematic'`, 'the schematic');
  await part('vpulse', -400, 0); await part('res', 0, 200); await part('cap', 0, 0);
  await wire([-400, 100], [0, 300]); await wire([-400, -100], [0, -100]);
  await key('l'); await type('gnd!'); await key('Enter'); await sleep(150); await click(...await world(-200, -100)); await sleep(200);
  const drawn = await js(`studio.look('view_get', studio.shell.active.where)`), nets = await js(`studio.look('schematic_check', studio.shell.active.where)`);
  check(drawn.instances.length === 3 && drawn.wires.length === 2 && drawn.labels.length === 1, `three parts, two wires and a name by keys and clicks: ${drawn.instances.map((i) => i.name)}`);
  check(nets.errors.length === 0 && nets.nets.length === 3, `the first wire bends around the resistor, not over it: ${nets.nets.length} nets`);

  await key('s'); await until(`studio.shell.active?.setup?.tests?.length === 1`, 'the simulation');
  await js(`studio.shell.active.change((s) => { s.tests[0].analyses = [{ type: 'tran', step: '20p', stop: '20n' }]; s.outputs = [{ name: 'top', test: s.tests[0].name, expression: 'ymax(VT(${nets.nets.find((x) => x.terminals.length === 2 && !x.global && x.terminals.some((y) => y.instance.startsWith('C'))).name}))', min: '0.9' }]; })`);
  await on(button('Run')); await until(`/point/.test(studio.shell.active.said.textContent)`, 'the run', 30);
  const top = await js(`studio.shell.active.history.points[0].outputs.top`);
  check(top.pass === true && Math.abs(top.value - (1 - Math.exp(-5.6))) < 0.01, `simulated here: 1 kOhm charges 1 pF to ${top.value?.toFixed(4)} V in a 5 ns pulse with 1 ns edges`);
  await on(`document.querySelector('.value')`); await until(`!!studio.shell.active?.traces?.length`, 'the curve behind the number');
  check(true, 'and the number opens the curve it was read from');

  await until(`/Saved/.test(document.getElementById('kept').textContent)`, 'the save');
  await js(`window.before = true`); await send('Page.reload'); await until(`!window.before && !!document.querySelector('.welcome') && [...document.querySelectorAll('.cell')].some((c) => /filter/.test(c.textContent))`, 'the project after a reload', 60);
  check((await js(`studio.look('ade_history_list', { library: 'mychip', cell: 'filter', view: 'maestro' })`)).length === 1, 'a reload finds the project again, and what it simulated');

  await js(`studio.shell.starter('analog_pex_crossprobe')`); await until(`studio.shell.active?.scene?.items?.length > 20`, 'the op-amp');
  await js(`studio.shell.open({ library: 'starter_pex', cell: 'miller_amp', view: 'layout' }, 'layout'); true`); await until(`studio.shell.active?.data?.shapes > 10`, 'its layout'); await sleep(400);
  const px = await js(`(() => { const v = studio.shell.active; v.draw(v.surface, devicePixelRatio); const g = v.gl, p = new Uint8Array(4 * v.surface.canvas.width * v.surface.canvas.height); g.readPixels(0, 0, v.surface.canvas.width, v.surface.canvas.height, g.RGBA, g.UNSIGNED_BYTE, p); const s = new Set(); for (let k = 0; k < p.length; k += 4) s.add(p[k] << 16 | p[k + 1] << 8 | p[k + 2]); return s.size; })()`);
  check(px > 12, `its layout is drawn: ${px} colours`);
  // A foundry's transistor: its process chosen in the form, its models fetched, a diode of it on 1.8 V
  await on(`document.querySelector('.make')`); await until(`!!document.querySelector('dialog[open] select option:nth-child(2)')`, 'the processes');
  await js(`document.querySelector('dialog[open] input').select()`); await type('sky'); await js(`document.querySelector('dialog[open] select').focus()`); await type(''); await key('S'); await until(`document.querySelector('dialog[open] select').value === 'sky130hd'`, 'the process'); await on(`document.querySelector('dialog[open] button.primary, dialog[open] [type=submit]')`);
  await until(`/New cell in sky/.test(document.querySelector('dialog[open] h2')?.textContent)`, 'the process set up', 40); await type('diode'); await key('Enter'); await until(`studio.shell.active?.where?.cell === 'diode'`, 'its schematic');
  await part('nfet_01v8', 0, 0); await part('vdc', 400, 0); await wire([0, 100], [400, 100]); await wire([-100, 0], [0, 100]);
  for (const p of [[0, -100], [100, 0], [400, -100]]) { await key('l'); await type('gnd!'); await key('Enter'); await sleep(150); await click(...await world(...p)); await sleep(150); await key('Escape'); }
  const sky = await js(`(async () => { const at = studio.shell.active.where, v = await studio.look('view_get', at); await studio.call('instance_set_params', { ...at, instance: v.instances.find((i) => /vdc/.test(i.master)).name, params: { vdc: '1.8' } }); const r = await studio.call('simulate', { ...at, cards: ['.op'] }); return [v.instances.map((i) => i.master), await studio.look('wave_eval', { run: r.dir ?? r.run, expression: 'IOP(V0)' })]; })()`);
  check(/nfet_01v8/.test(sky[0].join()) && sky[1] < -1e-5 && sky[1] > -1e-2, `a SkyWater transistor, by its foundry's models, as a diode on 1.8 V: ${(-1e6 * sky[1]).toFixed(1)} uA`);
  // The foundry's own rule decks, by the layout's keys: a routed inverter passes both; a sliver of metal is found; and its parasitics are read back
  await js(`(async () => {
    const c = studio.call, at = { library: 'ihp', cell: 'inv', view: 'schematic' };
    await c('kit_install', { kit: 'ihp-sg13g2' }); await c('library_create', { library: 'ihp', process: 'sg13g2' }); await c('cell_create', { library: 'ihp', cell: 'inv' }); await c('view_create', { library: 'ihp', cell: 'inv', type: 'schematic' });
    for (const [name, cell, y, s] of [['MN', 'sg13_lv_nmos', 0, 'VSS'], ['MP', 'sg13_lv_pmos', 400, 'VDD']]) {
      await c('instance_add', { ...at, master_library: 'sg13g2', master_cell: cell, x: 0, y, name });
      for (const p of (await c('view_get', { library: 'sg13g2', cell, view: 'symbol' })).pins) await c('label_add', { ...at, x: p.at[0], y: p.at[1] + y, name: { D: 'Y', G: 'A', S: s, B: s }[p.name] });
    }
    for (const [n, name] of ['A', 'Y', 'VDD', 'VSS'].entries()) await c('pin_add', { ...at, name, direction: 'inputOutput', x: -600, y: 200 * n });
    await c('layout_generate', { library: 'ihp', cell: 'inv' }); await c('layout_route', { library: 'ihp', cell: 'inv' });
    studio.shell.open({ library: 'ihp', cell: 'inv', view: 'layout' }, 'layout');
  })()`);
  const said = `studio.shell.active?.status?.textContent ?? ''`;
  await until(`studio.shell.active?.where?.cell === 'inv' && studio.shell.active?.data?.shapes > 20`, 'the inverter', 60); await sleep(300);
  let from = Date.now(); await key('d'); await until(`/No design rule|places break|✗/.test(${said})`, 'the design rules', 90);
  check(/No design rule/.test(await js(said)), `IHP's own DRC deck, by KLayout in the page: ${await js(said)} (${Date.now() - from} ms with its download)`);
  if (/✗/.test(await js(said))) console.log((await js(`studio.look('verify_status', { run: 'ihp_inv/drc.1' })`)).log_tail);
  await key('v'); await until(`/match:|differ|✗/.test(${said})`, 'the comparison', 60); check(/match: 2 devices, 4 nets/.test(await js(said)), `and its LVS deck: ${await js(said)}`);
  const wires = await js(`studio.call('verify_extract', { run: 'ihp_inv/lvs.1', resistance: true, coupling: true }).then((e) => [e.nets.length, e.total_ff ?? e.capacitance_ff ?? e.coupling_ff, e.devices])`);
  check(wires[0] === 4 && wires[1] > 0.1 && wires[2] === 2, `its wires' resistance and capacitance are extracted: ${wires}`);
  await js(`(async () => { const b = studio.shell.active.data.box; await studio.call('layout_shape_add', { library: 'ihp', cell: 'inv', view: 'layout', layer: 'Metal1', kind: 'rect', points: [[b[2] + 2000, b[1]], [b[2] + 2050, b[1] + 3000]] }); })()`); await sleep(400);
  from = Date.now(); await key('d'); await until(`/places break|No design/.test(${said})`, 'the broken rule', 60);
  const finds = await js(`[...document.querySelectorAll('.finds button b')].map((b) => b.textContent)`);
  check(finds.some((f) => /^M1/.test(f)), `a 50 nm sliver of metal breaks ${finds} (${Date.now() - from} ms)`);
  await on(`document.querySelector('.finds button')`); check(await js(`studio.shell.active.lines.length >= 4 && studio.shell.active.surface.scale > 0`), 'and a click shows where');
  // One net in every view: clicked in the schematic it lights in the layout beside it, and the other way round; and a simulation's curves join in
  await js(`(async () => {
    const c = studio.call, at = { library: 'ihp', cell: 'inv', view: 'schematic' };
    await c('edit_undo', { library: 'ihp' }); await c('wire_add', { ...at, points: [[0, 100], [300, 100], [300, 500], [0, 500]] });
    await c('cell_create', { library: 'ihp', cell: 'tb' }); await c('view_create', { library: 'ihp', cell: 'tb', type: 'schematic' });
    studio.shell.open(at, 'schematic');
  })()`);
  await until(`studio.shell.active?.scene?.type === 'schematic' && Object.values(studio.shell.active.nets?.wires ?? {}).includes('Y')`, 'the wire');
  await on(button('Side by side')); await until(`studio.shell.panes.every(Boolean) && studio.shell.panes.every((t) => t.view.element.offsetWidth > 100)`, 'two views'); await sleep(400);
  const lay = `studio.shell.panes.find((t) => t.type === 'layout').view`, sch = `studio.shell.panes.find((t) => t.type === 'schematic').view`;
  const spot = async (view, x, y) => js(`(() => { const s = ${view}.surface, r = s.canvas.getBoundingClientRect(); return [r.left + s.px(${x}), r.top + s.py(${y})]; })()`);
  await click(...await spot(sch, 300, 200)); await until(`${lay}.lit.length > 2 && ${lay}.what?.net === 'Y'`, 'the net in the layout');
  check(true, `a click on wire Y lights its ${await js(`${lay}.lit.length`)} pieces of metal in the layout beside it`);
  const gate = await js(`studio.look('layout_net', { library: 'ihp', cell: 'inv', net: 'A' }).then((n) => { const r = n.shapes.find((s) => s[0] === 'Metal1'); return [(r[1] + r[3]) / 2, (r[2] + r[4]) / 2]; })`);
  await click(...await spot(lay, ...gate)); await until(`${sch}.lit?.net === 'A'`, 'the net in the schematic');
  check(await js(`${sch}.scene.items.filter((i) => ${sch}.isLit(i)).length >= 2`), 'and a click on the gate\'s metal lights its names in the schematic');
  await js(`studio.shell.beside(); studio.shell.tabs.find((t) => /filter schematic/.test(t.title)) && studio.shell.pick(studio.shell.tabs.find((t) => /filter schematic/.test(t.title))); studio.shell.open({ library: 'mychip', cell: 'filter', view: 'schematic' }, 'schematic'); true`);
  await until(`studio.shell.active?.where?.cell === 'filter' && studio.shell.active.nets`, 'the filter'); await js(`studio.shell.active.fit(); true`); await sleep(300);
  await js(`studio.shell.simulate({ library: 'mychip', cell: 'filter' }); true`); await until(`studio.shell.active?.setup?.tests?.length === 1 && studio.shell.active?.history?.points?.length`, 'its simulation');
  await js(`studio.shell.active.plot(studio.shell.active.history.points[0]); true`); await until(`studio.shell.active?.traces?.length === 1`, 'its waves'); await on(button('Clear'));
  await js(`studio.shell.pick(studio.shell.tabs.find((t) => t.view.where?.cell === 'filter' && t.type === 'schematic')); true`); await sleep(200);
  await click(...await world(-400, 200)); await key('v'); await until(`studio.shell.active?.traces?.length === 1`, 'the plot');
  check(await js(`studio.shell.active.traces.filter((t) => studio.shell.active.isLit(t)).length === 1`), `V on a wire plots it, in front: ${await js(`studio.shell.active.traces.map((t) => t.expression).join()`)}`);

  // Stop: a simulation of a thousand million steps ends at once and the engine goes on; a rule deck that does not answer goes with the engine, and the project is there
  await js(`window.long = studio.call('simulate', { library: 'mychip', cell: 'filter', view: 'schematic', cards: ['.tran 1p 1m'] }).then(() => 'ended', (e) => e.message); true`);
  await until(`!document.getElementById('busy').hidden`, 'word of what runs'); from = Date.now(); await on(`document.getElementById('halt')`);
  const how = await js(`window.long`); check(/stopped/.test(how) && Date.now() - from < 2500 && (await js(`studio.look('workspace_libraries')`)).includes('mychip'), `Stop ends a long simulation in ${Date.now() - from} ms: ${how.slice(0, 40)}`);
  await js(`(async () => { const shapes = []; for (let k = 0; k < 60000; ++k) shapes.push({ layer: [8, 10, 30, 5, 1][k % 5], datatype: 0, kind: 'polygon', points: [[0, 0], [400, 0], [400, 300], [0, 300]].map(([x, y]) => [x + 700 * (k % 250) + (k % 5) * 90, y + 600 * Math.floor(k / 250) + (k % 7) * 40]) });
    await studio.call('cell_create', { library: 'ihp', cell: 'big' }); await studio.call('view_create', { library: 'ihp', cell: 'big', type: 'layout' }); await studio.call('layout_objects_add', { library: 'ihp', cell: 'big', view: 'layout', content: { shapes, instances: [], library: 'ihp', metersPerDbu: 1e-9, tech: 'sg13g2' } });
    await studio.call('cell_create', { library: 'ihp', cell: 'huge' }); await studio.call('view_create', { library: 'ihp', cell: 'huge', type: 'layout' }); await studio.call('layout_instance_add', { library: 'ihp', cell: 'huge', view: 'layout', master: 'big', at: [0, 0], cols: 6, rows: 6, colStep: [170010, 0], rowStep: [0, 140010] }); })()`);
  await js(`window.long = studio.call('verify_drc', { library: 'ihp', cell: 'huge', view: 'layout' }).then((v) => 'ended ' + v.violations, (e) => e.message); true`);
  await until(`/Verify drc/.test(document.getElementById('doing').textContent) && !document.getElementById('busy').hidden`, 'word of the check'); from = Date.now(); await on(`document.getElementById('halt')`);
  const gone = await js(`window.long`); check(gone === 'Stopped' && (await js(`studio.look('library_views', { library: 'ihp' })`)).big?.length === 1 && await js(`document.getElementById('busy').hidden`), `a check that does not answer goes with the engine, back in ${Date.now() - from} ms with the project whole: ${gone}`);
  // The inverter as laid out beside its schematic, on a bench: its wires slow it
  await js(`(async () => {
    const c = studio.call, tb = { library: 'ihp', cell: 'tb', view: 'schematic' };
    await c('symbol_generate', { library: 'ihp', cell: 'inv' });
    const pins = async (lib, cell) => (await c('view_get', { library: lib, cell, view: 'symbol' })).pins, put = async (name, lib, cell, x, y, nets, params) => { await c('instance_add', { ...tb, master_library: lib, master_cell: cell, x, y, name, ...(params && { params }) }); for (const p of await pins(lib, cell)) if (nets[p.name]) await c('label_add', { ...tb, x: x + p.at[0], y: y + p.at[1], name: nets[p.name] }); };
    await put('X0', 'ihp', 'inv', 0, 0, { A: 'in', Y: 'out', VDD: 'vdd', VSS: 'gnd!' });
    await put('V0', 'analogLib', 'vdc', 1200, 0, { PLUS: 'vdd', MINUS: 'gnd!' }, { vdc: '1.2' });
    await put('V1', 'analogLib', 'vpulse', 1800, 0, { PLUS: 'in', MINUS: 'gnd!' }, { v1: '0', v2: '1.2', td: '50p', tr: '10p', tf: '10p', pw: '200p', per: '1n' });
    await c('view_create', { library: 'ihp', cell: 'tb', type: 'maestro' });
    await c('ade_setup_set', { library: 'ihp', cell: 'tb', view: 'maestro', setup: { tests: [{ name: 'speed', design: 'ihp/tb/schematic', analyses: [{ type: 'tran', step: '0.2p', stop: '400p' }] }], outputs: [{ name: 'fall', test: 'speed', expression: 'cross(VT(out), 0.6, 1, "falling")' }], variables: {}, corners: [], nominal: true } });
    await c('ade_run', { library: 'ihp', cell: 'tb', view: 'maestro' });
    studio.shell.open({ library: 'ihp', cell: 'inv', view: 'layout' }, 'layout');
  })()`);
  await until(`studio.shell.active?.where?.cell === 'inv' && studio.shell.active?.data?.shapes > 20`, 'the inverter again'); await sleep(300);
  await js(`studio.shell.active.surface.canvas.focus(); true`); await key('v'); await until(`!!${button('Simulate it as laid out')}`, 'the match', 60); await on(button('Simulate it as laid out'));
  await until(`studio.shell.active?.traces?.length === 2 || /✗/.test(studio.shell.active?.status?.textContent)`, 'both', 60);
  const two = await js(`(() => { const v = studio.shell.active, at = (t) => { const k = t.y.findIndex((y, i) => i && t.x[i] > 40e-12 && y < 0.6); return t.x[k] * 1e12; }; return v.traces?.length === 2 ? [v.traces.map((t) => t.name).join(), ...v.traces.map(at), [...document.querySelectorAll('#panel tbody td')].map((x) => x.textContent).join(' ')] : [v.status.textContent]; })()`);
  check(two[0] === 'schematic,layout' && two[2] > two[1] + 0.05 && two[2] < two[1] + 20 && /^fall \S+ \S+ \+\d/.test(two[3]), `the inverter falls at ${two[1]?.toFixed?.(2)} ps by its schematic and ${two[2]?.toFixed?.(2)} ps with its own wires: ${two.at(-1)}`);

  // Verilog to an FPGA's bitstream: the starter counter on a board, by the dialog (needs the network: Yosys and nextpnr come from it)
  if (!process.env.OFFLINE) {
    await js(`(async () => { const d = await studio.call('rtl_design_new', { design: 'blinky' }); studio.shell.source(d.verilog[0], d.top); await studio.shell.active.ready; })()`);
    await on(button('Build for an FPGA')); await until(`document.querySelectorAll('dialog[open] .pins input').length === 11`, 'its pins'); from = Date.now();
    await on(`document.querySelector('dialog[open] .primary')`); await until(`/^Slowest path/.test([...document.querySelectorAll('.fpga h3')].at(-1)?.textContent) || /✗/.test(studio.shell.active.said?.textContent)`, 'the bitstream', 90);
    const chip = await js(`(() => { const v = studio.shell.active; return v.r ? [Object.values(v.r.report.fmax)[0].achieved, v.r.cells.length, v.r.bits.length, v.r.bits[0], [...document.querySelectorAll('.fpga td')][0].textContent] : [v.said.textContent]; })()`);
    check(chip[0] > 12 && chip[1] > 8 && chip[2] > 1e5 && chip[4] === 'clk', `the starter counter on an iCEBreaker: reaches ${Math.round(chip[0])} MHz, ${chip[1]} cells placed, a bitstream of ${chip[2]} bytes (${Math.round((Date.now() - from) / 1000)} s with the tools' download)`);
  }
  const round = await js(`(async () => { const { zip, unzip } = await import('/studio/zip.js'), out = {}; for (const f of await studio.ask('list')) out[f.path.slice(6)] = await studio.ask('read', { path: f.path });
    const packed = await zip(out).arrayBuffer(); await studio.ask('replace', { entries: {} }); const empty = (await studio.look('workspace_libraries')).length; await studio.ask('replace', { entries: await unzip(packed) }); return [empty, packed.byteLength, Object.keys(await studio.look('library_views', { library: 'mychip' }))]; })()`);
  check(round[0] === 0 && round[2].includes('filter'), `a project goes out as a .zip of ${Math.round(round[1] / 1000)} kB and comes back whole`);
  check(troubles.length === 0, `nothing went wrong unseen ${troubles.slice(0, 3)}`);
} catch (e) { check(false, e.message); console.log(await js(`document.body.innerText.slice(0, 600)`).catch(() => ''), troubles.slice(0, 5)); } finally {
  ws?.close(); browser.kill(); server?.kill(); await sleep(400);
  rmSync(profile, { recursive: true, force: true, maxRetries: 5 });
}
console.log(bad ? `FAILED: ${bad}` : 'PASSED');
process.exit(bad ? 1 : 0);
