// A digital design made into a chip: the flow's run (Yosys and OpenROAD, then the foundry's checks in KLayout, all here), its stages and their figures, the
// slowest path, and its layout.
import { call, look, on } from './core.js';
import { dialog, el, si } from './ui.js';

const TITLES = { synth: 'Synthesis', floorplan: 'Floorplan', place: 'Placement', cts: 'Clock tree', route: 'Routing', finish: 'Finishing', drc: 'Design rules', lvs: 'Layout and schematic' };
const PROCESSES = [['ihp-sg13g2', 'IHP SG13G2, 130 nm'], ['sky130hd', 'SkyWater 130 nm']];
const STEP = (s) => ({ '1': 'Synthesizing', '2': 'Floorplanning', '3': 'Placing', '4': 'Building the clock tree', '5': 'Routing', '6': 'Finishing' })[s[0]] ?? s;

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
    this.element = el('div', { class: 'editor' }, el('div', { class: 'toolbar' }, this.verdict, this.open, this.said), this.body);
    this.ready = this.load();
  }
  close() {}
  shown() { this.shell.panel(null); }
  async load() {
    const r = await look('flow_report', { run: this.run });
    this.verdict.textContent = r.state !== 'done' ? 'Did not finish' : r.clean ? 'Clean: it meets its clock and the checks' : `Not clean: ${r.not_clean.join(', ')}`;
    this.verdict.className = r.clean ? 'pass' : 'fail';
    this.open.hidden = !r.stages.some((s) => s.stage === 'finish' && s.state === 'done');
    const rows = r.stages.map((s) => {
      const m = s.metrics ?? {}, figures = FIGURES.filter(([k]) => m[k] !== undefined).map(([k, name, as]) => `${name} ${as(m[k])}`);
      if (m.matched !== undefined) figures.push(m.matched ? `matched: ${m.devices_layout} devices, ${m.nets_layout} nets` : `${m.mismatches} differences`);
      return el('tr', {}, el('td', {}, TITLES[s.stage] ?? s.stage), el('td', { class: s.state === 'done' ? 'pass' : s.state === 'failed' ? 'fail' : 'warn' }, s.state), el('td', {}, figures.join(', ')));
    });
    const status = r.state === 'done' ? null : await look('flow_status', { run: this.run });
    const paths = await look('flow_slacks', { run: this.run, limit: 5 }).then((x) => x.paths ?? [], () => []);
    this.body.replaceChildren(
      el('section', {}, el('h3', {}, this.run), el('table', {}, el('tbody', {}, rows))),
      ...(status ? [el('section', {}, el('h3', {}, 'What it said last'), el('pre', { class: 'log' }, status.log_tail ?? ''))] : []),
      ...(paths.length ? [el('section', {}, el('h3', {}, 'Slowest paths'), el('table', {}, el('thead', {}, el('tr', {}, ['From', 'To', 'Slack'].map((h) => el('th', {}, h)))), el('tbody', {}, paths.slice(0, 5).map((p) => el('tr', {}, el('td', {}, p.startpoint), el('td', {}, p.endpoint), el('td', { class: p.slack_ns >= 0 ? 'pass' : 'fail' }, `${p.slack_ns.toFixed(2)} ns`))))))] : []));
  }
  async layout() {
    this.said.textContent = 'Reading the layout…';
    try { const v = await call('flow_import_layout', { run: this.run }); this.said.textContent = ''; this.shell.open(v, 'layout'); } catch (e) { this.said.textContent = `✗ ${e.message}`; }
  }
}
