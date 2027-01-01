// node web/studio/check.mjs [address]: OpenVLSI Studio in a real Chrome, by keys and clicks alone, from an empty project to a simulated circuit that a reload
// finds again.
import { at, button, check, click, js, key, on, part, run, send, sleep, troubles, type, until, wire, world } from './browser.mjs';

await run(async () => {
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
  const gone = await js(`window.long`), took = Date.now() - from, whole = (await js(`studio.look('library_views', { library: 'ihp' })`)).big?.length === 1; await until(`document.getElementById('busy').hidden`, 'nothing to be running', 5); check(gone === 'Stopped' && whole, `a check that does not answer goes with the engine, back in ${took} ms with the project whole: ${gone}`);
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

  // Monte Carlo: the same inverter as it might come out of the factory, and how many of them keep a limit
  await js(`studio.shell.open({ library: 'ihp', cell: 'tb', view: 'maestro' }, 'maestro').ready.then(() => studio.shell.active.change((s) => { s.outputs = s.outputs.filter((o) => o.name === 'fall'); Object.assign(s.outputs[0], { max: '64p' }); s.tests.length = 1; }))`);
  await js(`(() => { const m = studio.shell.active.mode; m.value = 'montecarlo'; m.dispatchEvent(new Event('change')); })()`); await on(button('Run')); await until(`document.querySelectorAll('dialog[open] select option').length === 3`, 'what varies');
  await js(`document.querySelector('dialog[open] input').select()`); await type('60'); await on(`document.querySelector('dialog[open] .primary')`); await until(`!document.querySelector('dialog[open]') && studio.shell.active.setup.montecarlo?.models?.length === 1`, 'its settings');
  await on(button('Run')); await until(`studio.shell.active.history?.mode === 'montecarlo' && !studio.shell.active.running`, 'the samples', 90);
  const spread = await js(`(() => { const v = studio.shell.active, s = v.history.statistics.fall; return [s.n, s.mean * 1e12, s.sd * 1e12, s.yield, document.querySelectorAll('.spread .in').length, document.querySelectorAll('.spread .out').length, v.runs.length]; })()`);
  check(spread[0] === 60 && spread[2] > 0.2 && spread[2] < 10 && spread[3] > 0 && spread[3] < 1 && spread[4] > 3 && spread[5] > 0 && spread[6] >= 3, `Monte Carlo: ${spread[0]} inverters fall at ${spread[1]?.toFixed(1)} ps, give or take ${spread[2]?.toFixed(1)}, and ${Math.round(spread[3] * 100)} % by 64 ps`);
  // The same again in the background: the window goes on meanwhile, the jobs say so, and Stop ends it
  await on(button('Run')); await until(`studio.look('jobs_list', { running: true }).then((j) => j.length === 1)`, 'the job', 10);
  const meanwhile = await js(`(async () => { const t = performance.now(); await studio.call('cell_create', { library: 'ihp', cell: 'meanwhile' }); await studio.call('cell_delete', { library: 'ihp', cell: 'meanwhile' }); return performance.now() - t; })()`);
  await js(`document.getElementById('project').click(); true`); await on(`[...document.querySelectorAll('[role=menuitem]')].find((b) => /^Jobs/.test(b.textContent))`); await until(`document.querySelectorAll('dialog[open] .jobs tbody tr').length > 1`, 'the list');
  const listed = await js(`document.querySelector('dialog[open] .jobs tbody tr').innerText.replace(/\\s+/g, ' ')`); await on(`document.querySelector('dialog[open] .jobs tbody button')`);
  await until(`!studio.shell.active.running`, 'its end', 15); const ended = await js(`studio.shell.active.said.textContent`); await on(`document.querySelector('dialog[open] .row.end button')`);
  check(/Stop$/.test(listed) && /Stopped/.test(ended) && meanwhile < 1000, `a simulation in the background: two edits meanwhile in ${Math.round(meanwhile)} ms, listed as "${listed}", then ${ended}`);

  // And at a corner: slow transistors, chosen by name, beside the typical ones
  await js(`studio.shell.active.change((s) => { s.corners.push({ name: 'slow', temperature: '27' }); })`); await js(`(() => { const p = document.querySelector('select[aria-label="Process of slow"]'); p.value = 'ss'; p.dispatchEvent(new Event('change')); const m = studio.shell.active.mode; m.value = 'corners'; })()`);
  await on(button('Run')); await until(`studio.shell.active.history?.points.some((x) => x.corner === 'slow') && !studio.shell.active.running`, 'the corner', 60);
  const corners = await js(`studio.shell.active.history.points.map((x) => x.outputs.fall.value * 1e12)`);
  check(corners.length === 2 && corners[1] > corners[0] + 1, `a corner of slow transistors: ${corners[1]?.toFixed(1)} ps where typical ones take ${corners[0]?.toFixed(1)}`);

  // Drawing by hand: a rectangle, moved by a drag, sized by typing, copied, a wire, all selected, turned, and undone
  await js(`(async () => { await studio.call('cell_create', { library: 'ihp', cell: 'hand' }); await studio.call('view_create', { library: 'ihp', cell: 'hand', type: 'layout' }); studio.shell.open({ library: 'ihp', cell: 'hand', view: 'layout' }, 'layout'); await studio.shell.active.ready; const v = studio.shell.active; v.layer = v.layers.findIndex((l) => l.name === 'Metal1'); v.list(); v.surface.fit([-2000, -2000, 6000, 6000]); v.surface.canvas.focus(); })()`);
  const own = () => js(`studio.look('layout_objects_get', { library: 'ihp', cell: 'hand', view: 'layout' }).then((o) => o.shapes.map((s) => [s.kind, Math.min(...s.points.map((p) => p[0])), Math.min(...s.points.map((p) => p[1])), Math.max(...s.points.map((p) => p[0])), Math.max(...s.points.map((p) => p[1]))]))`);
  const near = (a, b) => Math.abs(a - b) <= 40, drag = async (a, b) => { const [p, q] = [await world(...a), await world(...b)]; for (const [type, x, y, buttons] of [['mousePressed', ...p, 1], ['mouseMoved', (p[0] + q[0]) / 2, (p[1] + q[1]) / 2, 1], ['mouseMoved', ...q, 1], ['mouseReleased', ...q, 0]]) { await send('Input.dispatchMouseEvent', { type, x, y, button: 'left', buttons, clickCount: 1 }); await sleep(120); } await sleep(500); };
  await key('r'); await click(...await world(0, 0)); await click(...await world(1000, 500)); await sleep(500); await key('Escape'); await drag([500, 250], [1500, 1250]); const moved = (await own())[0];
  await until(`!!document.querySelector('#panel input[aria-label="Width, µm"]')`, 'its size'); await js(`(() => { const w = document.querySelector('#panel input[aria-label="Width, µm"]'); w.value = '2'; w.dispatchEvent(new Event('change')); studio.shell.active.surface.canvas.focus(); })()`); await sleep(600); const sized = (await own())[0];
  await key('c'); await click(...await world(1500, 1250)); await click(...await world(1500, 3250)); await sleep(600); const copied = await own();
  await key('p'); await click(...await world(0, 5000)); await click(...await world(3000, 5050)); await click(...await world(3000, 2000)); await key('Enter'); await sleep(500); await key('Escape'); const wired = await own();
  await drag([-1500, -1500], [5500, 5600]); const all = await js(`studio.shell.active.chosen.size`); await js(`studio.shell.active.turn('R90')`); await sleep(500); const turned = await own(); await key('u'); await sleep(500); const back = await own();
  check(near(moved[1], 1000) && near(moved[2], 1000) && near(moved[3], 2000) && near(sized[3] - sized[1], 2000) && copied.length === 2 && near(copied[1][2] - copied[0][2], 2000) && wired.length === 3 && wired[2][0] === 'path' && all === 3 && `${turned}` !== `${wired}` && `${back}` === `${wired}`,
    `a layout by hand: dragged to ${moved.slice(1, 3)}, made ${(sized[3] - sized[1]) / 1000} µm wide, copied, a wire of ${wired[2]?.[0]}, ${all} selected together, turned and undone`);

  // Pasted into another layout; and two simulation runs side by side
  await js(`(async () => { const a = studio.shell.active; await a.choose((await a.own()).keys()); await a.clip(); await studio.call('cell_create', { library: 'ihp', cell: 'hand2' }); await studio.call('view_create', { library: 'ihp', cell: 'hand2', type: 'layout' }); studio.shell.open({ library: 'ihp', cell: 'hand2', view: 'layout' }, 'layout'); await studio.shell.active.ready; studio.shell.active.at = [0, 0]; await studio.shell.active.paste(); })()`);
  const pasted = await js(`studio.look('layout_objects_get', { library: 'ihp', cell: 'hand2', view: 'layout' }).then((o) => o.shapes.length)`);
  await js(`(async () => { studio.shell.open({ library: 'ihp', cell: 'tb', view: 'maestro' }, 'maestro'); const v = studio.shell.active; await v.ready; await v.beside(v.runs[0]); })()`);
  const sides = await js(`[...studio.shell.active.compared.querySelectorAll('tbody tr')].map((r) => r.innerText.replace(/\\s+/g, ' '))`);
  check(pasted === 3 && sides.length > 0 && /^fall/.test(sides[0]), `three shapes pasted into another layout; two runs beside each other: ${sides[0]}`);

  // An edge stretched and a piece cut out, by clicks: one rectangle 2 by 2 µm made 3 wide, then a slot through its middle
  await js(`(async () => { await studio.call('cell_create', { library: 'ihp', cell: 'hand3' }); await studio.call('view_create', { library: 'ihp', cell: 'hand3', type: 'layout' }); await studio.call('layout_shape_add', { library: 'ihp', cell: 'hand3', layer: 'Metal1', kind: 'rect', points: [[0, 0], [2000, 2000]] }); studio.shell.open({ library: 'ihp', cell: 'hand3', view: 'layout' }, 'layout'); const v = studio.shell.active; await v.ready; v.surface.fit([-1000, -1000, 4000, 3000]); await v.choose((await v.own()).keys()); v.surface.canvas.focus(); })()`);
  const made = () => js(`studio.look('layout_objects_get', { library: 'ihp', cell: 'hand3', view: 'layout' }).then((o) => o.shapes.map((s) => [Math.min(...s.points.map((p) => p[0])), Math.min(...s.points.map((p) => p[1])), Math.max(...s.points.map((p) => p[0])), Math.max(...s.points.map((p) => p[1]))].join()).sort())`);
  await key('s'); await click(...await world(2000, 1000)); await click(...await world(3000, 1300)); let wider; for (let k = 0; k < 50 && `${wider = await made()}` === '0,0,2000,2000'; ++k) await sleep(100);
  await js(`studio.shell.active.use('chop'); true`); await click(...await world(1000, -500)); await click(...await world(1500, 2500)); let halves; for (let k = 0; k < 50 && (halves = await made()).length < 2; ++k) await sleep(100);
  check(`${wider}` === '0,0,3000,2000' && halves.length === 2 && halves[0] === '0,0,1000,2000' && halves[1] === '1500,0,3000,2000', `an edge stretched, then a slot cut: ${wider} is ${halves.join(' and ')}`);

  // The inverter as it is built, in 3D: there by a key, turned by a drag, its metal taken off, and flat again
  await js(`(async () => { const v = studio.shell.open({ library: 'ihp', cell: 'inv', view: 'layout' }, 'layout'); await v.ready; v.surface.canvas.focus(); })()`);
  await key('3'); await until(`studio.shell.active.solid?.drawn > 5`, 'the layers in 3D'); const built = await js(`[studio.shell.active.solid.drawn, studio.shell.active.solid.turn, studio.shell.active.chosen.size]`);
  await js(`(() => { const c = studio.shell.active.surface.canvas, r = c.getBoundingClientRect(), at = (type, x) => c.dispatchEvent(new PointerEvent(type, { bubbles: true, pointerId: 1, button: 0, clientX: r.left + x, clientY: r.top + 200 })); c.setPointerCapture = () => {}; at('pointerdown', 300); at('pointermove', 400); at('pointerup', 400); delete c.setPointerCapture; const i = studio.shell.active.element.querySelector('input[aria-label="Up to which layer"]'); i.value = 1; i.dispatchEvent(new Event('input')); })()`);
  await sleep(200); const bare = await js(`[studio.shell.active.solid.drawn, studio.shell.active.solid.turn, studio.shell.active.chosen.size]`); await js(`studio.shell.active.surface.canvas.focus()`); await key('3'); await until(`!studio.shell.active.solid`, 'the drawing again');
  check(bare[0] < built[0] && bare[0] > 0 && Math.abs(bare[1] - built[1] + 0.8) < 0.01 && bare[2] === built[2], `in 3D: ${built[0]} layers raised, ${bare[0]} left with the metal off, and turned by a drag ${JSON.stringify([built, bare])}`);

  // A cell deleted while its drawing is open: the tab says so
  await js(`(async () => { studio.shell.open({ library: 'ihp', cell: 'hand2', view: 'layout' }, 'layout'); await studio.shell.active.ready; await studio.call('cell_delete', { library: 'ihp', cell: 'hand2' }); })()`);
  await until(`/^✗.*hand2/.test(studio.shell.active.status.textContent)`, 'the tab to say its cell is gone', 5);
  check(true, 'a tab whose cell is deleted says so');

  const round = await js(`(async () => { const { zip, unzip } = await import('/studio/zip.js'), out = {}; for (const f of await studio.ask('list')) out[f.path.slice(6)] = await studio.ask('read', { path: f.path });
    const packed = await zip(out).arrayBuffer(); await studio.ask('replace', { entries: {} }); const empty = (await studio.look('workspace_libraries')).length; await studio.ask('replace', { entries: await unzip(packed) }); return [empty, packed.byteLength, Object.keys(await studio.look('library_views', { library: 'mychip' }))]; })()`);
  check(round[0] === 0 && round[2].includes('filter'), `a project goes out as a .zip of ${Math.round(round[1] / 1000)} kB and comes back whole`);
  check(troubles.length === 0, `nothing went wrong unseen ${troubles.slice(0, 3)}`);
});
