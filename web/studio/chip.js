// A digital design made into a chip: the flow's run (Yosys and OpenROAD, then the foundry's checks in KLayout, all here), its stages and their figures, the
// slowest path, and its layout.
import { call, look, on } from './core.js';
import { InsideView } from './inside.js';
import { ShipView } from './ship.js';
import { TimingView } from './timing.js';
import { TestView, benchOf, test } from './test.js';
import { dialog, el, menu, si } from './ui.js';
import { WaveView } from './waves.js';

const TITLES = { synth: 'Synthesis', floorplan: 'Floorplan', place: 'Placement', cts: 'Clock tree', route: 'Routing', finish: 'Finishing', drc: 'Design rules', lvs: 'Layout and schematic' };
const PROCESSES = [['ihp-sg13g2', 'IHP SG13G2, 130 nm'], ['sky130hd', 'SkyWater 130 nm']];
const STEP = (s) => ({ '1': 'Synthesizing', '2': 'Floorplanning', '3': 'Placing', '4': 'Building the clock tree', '5': 'Routing', '6': 'Finishing', d: 'Checking the design rules', l: 'Comparing the layout with the schematic' })[s[0]] ?? s;

export function build(design, view) {
  const process = el('select', {}, PROCESSES.map(([v, t]) => el('option', { value: v, selected: v === design.platform }, t)));
  const period = el('input', { value: design.clock_period_ns ?? 10, spellcheck: false }), fill = el('input', { value: design.core_utilization ?? 10, spellcheck: false }), clock = el('input', { value: design.clock_port ?? 'clk', spellcheck: false });
  const field = (label, input, note) => el('div', { class: 'field' }, el('label', {}, label), input, note && el('small', {}, note));
  dialog({ title: `Build ${design.design} as a chip`, ok: 'Build', body: el('div', { class: 'fields' }, field('Process', process), field('Clock period, ns', period), field('Clock port', clock), field('Cells fill, % of the core', fill),
    el('small', {}, 'The first run fetches the tools and the process\'s cells, about 30 MB. A small design takes half a minute.')), act: async () => {
    const t = Number(period.value), u = Number(fill.value);
    if (!(t > 0)) throw new Error('The clock period is a number of ns');
    if (!(u > 0 && u < 100)) throw new Error('The core is filled by more than 0 and less than 100 %');
    run(design, view, { platform: process.value, clock_period_ns: t, core_utilization: u, clock_port: clock.value.trim() });
  } });
}
async function run(design, view, how) {
  const t = performance.now(), off = on('flow', ({ what }) => { view.said.textContent = `${STEP(what)}…`; });
  view.said.textContent = 'Starting…';
  try {
    const r = await call('flow_run', { design: design.design, verilog: design.verilog, top: design.top, ...how });
    view.said.textContent = r.state === 'done' ? `Built in ${((performance.now() - t) / 1000).toFixed(0)} s` : `✗ ${r.error ?? r.state}`;
    view.shell.show(new ChipView(r.run, view.shell), 'rtl', `${design.design} chip`);
  } catch (e) { view.said.textContent = `✗ ${e.message}`; } finally { off(); }
}

// A figure with its name: those a stage has
const FIGURES = [['instances', 'cells', (v) => v], ['area_um2', 'area', (v) => `${si(v, 4)} µm²`], ['utilization', 'of the core', (v) => `${(100 * v).toFixed(0)} %`], ['setup_slack_ns', 'setup slack', (v) => `${v.toFixed(2)} ns`],
  ['hold_slack_ns', 'hold slack', (v) => `${v.toFixed(2)} ns`], ['power_w', 'power', (v) => `${si(v)}W`], ['wirelength_um', 'wire', (v) => `${si(v)} µm`], ['drc_errors', 'routing violations', (v) => v], ['violations', 'violations', (v) => v]];

export class ChipView {
  constructor(run, shell) {
    this.run = run; this.shell = shell;
    this.said = el('span', { class: 'said', role: 'status' });
    this.verdict = el('b', {});
    this.body = el('div', { class: 'sheet' });
    this.open = el('button', { class: 'primary', onclick: () => this.layout() }, 'Open the layout');
    this.on = el('button', { class: 'primary', hidden: true, onclick: () => this.goOn() }, 'Go on');
    this.inside = el('button', { class: 'plain', onclick: () => this.shell.show(new InsideView(this.run, this.shell), 'layout', `${this.run.split('/')[0]} inside`) }, 'Look inside');
    this.timing = el('button', { class: 'plain', title: 'At every corner of the process, path by path', onclick: () => this.shell.show(new TimingView(this.run, this.shell), 'wave', `${this.run.split('/')[0]} timing`) }, 'Timing and power');
    this.more = el('button', { class: 'plain', title: 'Scan chains, power grid pattern, channel congestion, timing budget, path compare', onclick: (e) => {
      const r = e.currentTarget.getBoundingClientRect();
      menu(r.left, r.bottom + 4, [
        { text: 'Scan chains…', run: () => this.shell.analysis('scan', this.run) },
        { text: 'Power grid pattern…', run: () => this.shell.analysis('pg', this.run) },
        { text: 'Channel congestion…', run: () => this.shell.analysis('congestion', this.run) },
        { text: 'Timing budget…', run: () => this.shell.analysis('budget', this.run) },
        { text: 'Path compare…', run: () => this.shell.analysis('compare', this.run) },
      ]);
    } }, 'Analysis…');
    this.ship = el('button', { class: 'plain', title: 'What a shuttle run, such as Tiny Tapeout, still asks of it, and the folder to hand in', onclick: () => this.shell.show(new ShipView({ run: this.run }, this.shell), 'files', `Ship ${this.run.split('/')[0]}`) }, 'Ship it');
    this.element = el('div', { class: 'editor' }, el('div', { class: 'toolbar' }, this.verdict, this.on, this.open, this.inside, this.timing, this.more, this.ship, this.said), this.body);
    this.ready = this.load();
  }
  close() {}
  shown() { this.shell.panel(null); }
  async load() {
    const r = await look('flow_report', { run: this.run });
    this.verdict.textContent = r.state !== 'done' ? 'Did not finish' : r.clean ? 'Clean: it meets its clock and the checks' : `Not clean: ${r.not_clean.join(', ')}`;
    this.on.hidden = r.state === 'done';
    this.verdict.className = r.clean ? 'pass' : 'fail';
    this.open.hidden = this.inside.hidden = this.timing.hidden = this.more.hidden = this.ship.hidden = !r.stages.some((s) => s.stage === 'finish' && s.state === 'done');
    const rows = r.stages.map((s) => {
      const m = s.metrics ?? {}, figures = FIGURES.filter(([k]) => m[k] !== undefined).map(([k, name, as]) => `${name} ${as(m[k])}`);
      if (m.matched !== undefined) figures.push(m.matched ? `matched: ${m.devices_layout} devices, ${m.nets_layout} nets` : `${m.mismatches} differences`);
      return el('tr', {}, el('td', {}, TITLES[s.stage] ?? s.stage), el('td', { class: s.state === 'done' ? 'pass' : s.state === 'failed' ? 'fail' : 'warn' }, s.state), el('td', {}, figures.join(', ')));
    });
    const now = await look('flow_status', { run: this.run }), status = r.state === 'done' ? null : now;
    this.period = now.clock_period_ns; this.platform = now.platform;
    const paths = await look('flow_slacks', { run: this.run, most: 5 }).then((x) => x.paths ?? [], () => []);
    this.body.replaceChildren(
      el('section', {}, el('h3', {}, this.run), el('table', {}, el('tbody', {}, rows))),
      ...(r.state === 'done' ? [this.tests(), this.platform === 'ihp-sg13g2' && await this.die()].filter(Boolean) : []),
      ...(status ? [el('section', {}, el('h3', {}, 'What it said last'), el('pre', { class: 'log' }, status.log_tail ?? ''))] : []),
      ...(paths.length ? [el('section', {}, el('h3', {}, 'Slowest paths'), el('table', {}, el('thead', {}, el('tr', {}, ['From', 'To', 'Slack'].map((h) => el('th', {}, h)))), el('tbody', {}, paths.slice(0, 5).map((p) => el('tr', {}, el('td', {}, p.startpoint), el('td', {}, p.endpoint), el('td', { class: p.slack_ns >= 0 ? 'pass' : 'fail' }, `${p.slack_ns.toFixed(2)} ns`))))))] : []));
  }
  // A run that was stopped, or failed: what is done stays done
  async goOn() {
    const off = on('flow', ({ what }) => { this.said.textContent = `${STEP(what)}…`; });
    this.on.disabled = true;
    try { await call('flow_continue', { run: this.run }); this.said.textContent = ''; await this.load(); } catch (e) { this.said.textContent = `✗ ${e.message}`; } finally { off(); this.on.disabled = false; }
  }
  // A whole chip of it: with pads, to hand in
  async die() {
    const design = this.run.split('/')[0], made = await look('library_views', { library: design }).then((v) => `${design}_chip` in v, () => false);
    return el('section', {}, el('h3', {}, 'A chip with pads'), el('p', { class: 'about' }, 'The design in a ring of the foundry\'s pads, one for each of its signals and for the supplies, wired, sealed and filled: what a foundry makes and bond wires go to.'),
      el('div', { class: 'acts' }, made ? [el('button', { class: 'plain', onclick: () => this.shell.open({ library: design, cell: `${design}_chip`, view: 'layout' }, 'layout') }, 'Open the chip'), el('button', { class: 'plain', title: 'The design\'s own testbench, run on the whole chip from outside', onclick: () => this.atPads() }, 'Test it at its pads'), el('button', { class: 'plain', title: 'What a shuttle run still asks of it, and the folder to hand in', onclick: () => this.shell.show(new ShipView({ library: design, cell: `${design}_chip`, view: 'layout' }, this.shell), 'files', `Ship ${design}_chip`) }, 'Ship it')] : el('button', { class: 'plain', onclick: () => this.pads() }, 'Put pads around it…')), this.dieSaid ??= el('div', {}));
  }
  pads() {
    const fill = el('input', { type: 'checkbox', checked: true }), check = el('input', { type: 'checkbox', checked: true }), line = (input, label, note) => el('div', { class: 'field' }, el('label', {}, input, ` ${label}`), el('small', {}, note));
    dialog({ title: 'Put pads around it', ok: 'Make the chip', body: el('div', { class: 'fields' }, line(fill, 'Fill it', 'Small pieces of metal in all the gaps, as the foundry asks: a minute or two'), line(check, 'Check it', 'The foundry\'s design rules, and the layout against the schematic: some minutes'), el('small', {}, 'The first time fetches IHP\'s pads from GitHub, 72 MB, which this browser then keeps.')), act: async () => {
      this.trying('Making the chip', async () => {
        const c = await call('flow_make_chip', { run: this.run, fill: fill.checked, check: check.checked }), [w, h] = c.die_um;
        await this.load();
        const said = [`${w} by ${h} µm with ${c.pads} pads`, c.unwired.length ? `${c.unwired.length} nets found no way` : 'every net wired', c.matched === undefined ? 'not checked' : c.matched ? 'it matches its schematic' : 'it does not match its schematic', ...(fill.checked ? [] : ['not filled, so its density is not checked'])];
        this.dieSaid.replaceChildren(el('p', {}, el('b', { class: c.unwired.length || c.matched === false ? 'fail' : 'pass' }, 'Made'), `: ${said.join(', ')}.`),
          ...(c.rules ?? []).map((r) => el('p', { class: r.rule === 'Seal.m' ? 'about' : 'fail' }, `${r.rule}, ${r.count}: ${r.description}${r.rule === 'Seal.m' ? '. IHP\'s own seal ring gets this one too' : ''}`)));
        this.shell.open({ library: c.library, cell: c.cell, view: 'layout' }, 'layout');
      });
    } });
  }
  atPads() {
    return this.trying('Testing the chip at its pads', async () => {
      const r = await call('flow_test_chip', { run: this.run });
      this.tell('at its pads', { ...r, passed: r.passed }, 'the testbench is content with the whole chip, from outside', () => this.shell.show(new TestView({ ...r, log: '' }, this.shell), 'wave', `${this.run.split('/')[0]} at its pads`));
    });
  }
  // The finished chip, tried: its routed gates with the delays its wires give them, then its very transistors, both against the design's own testbench
  tests() {
    const gates = el('button', { class: 'plain', onclick: () => this.gates() }, 'Test its gates'), transistors = el('button', { class: 'plain', onclick: () => this.transistors() }, 'Run its transistors…');
    return el('section', {}, el('h3', {}, 'Test the chip'), el('p', { class: 'about' }, 'With the design\'s own testbench: the routed gates with their wires\' delays, or every transistor of the layout with its wires\' resistance and capacitance, its outputs compared with the test\'s at each clock.'),
      el('div', { class: 'acts' }, this.platform === 'ihp-sg13g2' && gates, transistors), this.tried ??= el('div', {}));
  }
  async bench() {
    const design = await look('rtl_design_get', { design: this.run.split('/')[0] }), file = design.testbenches?.[0];
    if (!file) throw new Error('This design has no testbench yet: Run the testbench, beside its source, writes a first one');
    const text = await look('rtl_read', { file }), top = benchOf(text), at = new RegExp(`\\b${design.top}\\s+(?:#\\s*\\([^;]*?\\)\\s*)?(\\w+)\\s*\\(`).exec(text);
    if (!at) throw new Error(`The testbench places no ${design.top}`);
    return { design, top, testbench: design.testbenches, dut: `${top}.${at[1]}` };
  }
  async trying(what, work) {
    this.said.textContent = `${what}…`;
    try { await work(); this.said.textContent = ''; } catch (e) { this.said.textContent = `✗ ${e.message}`; }
  }
  tell(name, r, more, open) { this.tried.prepend(el('p', {}, el('b', { class: r.passed ? 'pass' : 'fail' }, r.passed ? 'Passed' : 'Failed'), ` ${name}: ${r.passed ? more : r.error ?? 'see what it recorded'} `, el('button', { class: 'quiet', onclick: open }, 'Show'))); }
  gates() {
    return this.trying('Testing the routed gates', async () => {
      const b = await this.bench(), r = await call('test_run', { name: `${b.design.design}_gates`, level: 'gate', flow_run: this.run, testbench: b.testbench, top: b.top, dut: b.dut });
      const log = (await look('test_status', { run: r.run })).log_tail ?? '', open = () => this.shell.show(new TestView({ ...r, log }, this.shell), 'wave', `${b.design.design} gates`);
      this.tell('its gates', r, 'the testbench is content with the routed netlist', open);
    });
  }
  transistors() {
    const ns = el('input', { value: String(Math.round(20 * (this.period ?? 10))), spellcheck: false });
    dialog({ title: 'Run its transistors', ok: 'Run', body: el('div', { class: 'fields' }, el('div', { class: 'field' }, el('label', {}, 'How much of the test, ns'), ns), el('small', {}, 'A few thousand transistors take seconds for twenty clocks. Stop ends it.')), act: () => {
      const stop = Number(ns.value);
      if (!(stop > 0)) throw new Error('A number of ns');
      this.trying('Running its transistors', async () => {
        const b = await this.bench(), rtl = await test(b.design);
        if (!rtl.passed) throw new Error(`The Verilog itself fails its testbench: ${rtl.error ?? ''}`);
        const spice = () => call('test_spice', { name: `${b.design.design}_transistors`, flow_run: this.run, recording: rtl.run, dut: b.dut, stop_ns: stop });
        const r = await spice().catch(async (e) => { if (!/transistors with their models/.test(e.message)) throw e; await call('kit_install', { kit: this.platform }); return spice(); });  // (a project without the process's devices yet)
        const at = r.raw?.replace(/\/[^/]*$/, ''), names = at ? Object.keys((await look('results_get', { run: at, plot: 0 })).vectors).filter((v) => /^v\(/.test(v)).map((v) => `VT(${v.slice(2, -1)})`) : [];
        const open = () => this.shell.show(new WaveView({ run: at, title: `${b.design.design} transistors`, expressions: names.slice(0, 6) }), 'wave', `${b.design.design} transistors`);
        this.tell('its transistors', r, `${r.transistors} of them and ${r.wire_resistors} pieces of wire, ${r.samples} samples of its outputs as the testbench had them, in ${r.seconds.toFixed(1)} s`, open);
      });
    } });
  }
  async layout() {
    this.said.textContent = 'Reading the layout…';
    try { const v = await call('flow_import_layout', { run: this.run }); this.said.textContent = ''; this.shell.open(v, 'layout'); } catch (e) { this.said.textContent = `✗ ${e.message}`; }
  }
}
