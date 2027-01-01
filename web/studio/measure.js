// A standard cell measured on its own transistors: how long it takes for each slope of its input and each load, beside what the foundry's library says.
import { ask, background, look } from './core.js';
import { el, save, si, svg } from './ui.js';

export const measurable = (library) => /stdcell|_fd_sc_/.test(library);
const ps = (v) => (Math.abs(v) < 1 ? `${(1000 * v).toFixed(Math.abs(v) < 0.1 ? 1 : 0)} ps` : `${v.toFixed(2)} ns`), percent = (v) => `${(100 * v).toFixed(1)} %`;
const CORNERS = { typ: 'typical transistors', slow: 'slow transistors, hot, low supply', fast: 'fast transistors, cold, high supply' };
const KINDS = { setup: 'Data still before the clock', hold: 'Data held after the clock', recovery: 'Released before the clock', removal: 'Held after the clock', min: 'Shortest pulse' };

export class MeasureView {
  constructor({ library, cell }, shell) {
    this.library = library; this.cell = cell; this.shell = shell; this.result = null; this.arc = 0;
    this.corner = el('select', { 'aria-label': 'Corner' }, Object.entries(CORNERS).map(([k, t]) => el('option', { value: k }, t)));
    this.go = el('button', { class: 'primary', onclick: () => this.measure() }, 'Measure');
    this.keep = el('button', { hidden: true, title: 'The results as a Liberty file, which synthesis and timing tools read', onclick: () => this.file() }, 'Save .lib');
    this.said = el('span', { class: 'said', role: 'status' }); this.body = el('div', { class: 'sheet' });
    this.element = el('div', { class: 'editor' }, el('div', { class: 'toolbar' }, this.corner, this.go, this.keep, this.said), this.body);
    this.ready = this.last();
  }
  close() {}
  shown() { this.shell.panel(null); }
  async last() {  // what was measured before, if it was
    const at = `/characterization/${this.library}_${this.cell}/run.`;
    const runs = (await ask('list')).filter((f) => f.path.includes(at)).map((f) => parseInt(f.path.split(at)[1], 10));
    if (runs.length) this.result = await look('lib_characterize_result', { run: `${this.library}_${this.cell}/run.${Math.max(...runs)}` }).catch(() => null);
    if (this.result) this.corner.value = this.result.corner;
    this.draw();
  }
  async measure() {
    if (this.job) return this.job.end();
    this.job = { end() {} }; this.go.textContent = 'Stop'; this.said.textContent = 'Simulating every slope and load…';
    try {
      this.job = await background('lib_characterize', { library: this.library, cell: this.cell, corner: this.corner.value }); await this.job.done;
      this.result = await look('lib_characterize_result', { run: this.job.started.run });
      this.arc = 0; this.said.textContent = `${this.result.simulations} simulations in ${Math.round(this.result.seconds)} s`; this.draw();
    } catch (e) { this.said.textContent = `✗ ${e.message}`; } finally { this.job = null; this.go.textContent = 'Measure'; }
  }
  async file() { save(`${this.cell}_${this.result.corner}.lib`, new Blob([await ask('read', { path: this.result.liberty })])); }
  draw() {
    const r = this.result; this.keep.hidden = !r;
    if (!r) return this.body.replaceChildren(el('p', { class: 'about' }, `How fast is ${this.cell}? That depends on how steep its input is and on how much it has to drive. Measure simulates its transistors at every mix of the two that the foundry's library lists, and sets the results beside the foundry's. A simple gate takes some seconds, a flip-flop some minutes.`));
    const a = r.arcs[this.arc], mid = (t) => t[t.length >> 1][t[0].length >> 1], head = (...names) => el('thead', {}, el('tr', {}, names.map((h) => el('th', {}, h))));
    const mean = (x) => { const o = Object.values(x.compare ?? {}).filter((c) => typeof c === 'object'); return o.length ? percent(o.reduce((s, c) => s + c.mean_relative, 0) / o.length) : ''; };
    const state = (x) => Object.entries(x.side ?? {}).map(([k, v]) => `${k}=${+v}`).join(' ');
    this.body.replaceChildren(...[
      el('section', {}, el('h3', {}, `From ${a.input} to ${a.output}`), el('div', { class: 'pair' }, this.picture(a.tables.cell_rise, 'Output rises'), this.picture(a.tables.cell_fall, 'Output falls')),
        el('p', { class: 'about' }, 'The time from the input at half the supply to the output at half the supply. The more it drives, the longer it takes; a lazier input makes it longer still.')),
      el('section', {}, el('h3', {}, 'Each way through'), el('table', {}, head('From', 'To', 'Others at', 'Rises after', 'Falls after', 'Off the foundry\'s'), el('tbody', {}, r.arcs.map((x, k) => el('tr', { class: k === this.arc ? 'on' : '' },
        el('td', {}, el('button', { class: 'quiet', 'aria-pressed': String(k === this.arc), onclick: () => { this.arc = k; this.draw(); } }, x.input)), el('td', {}, x.output), el('td', {}, state(x)),
        el('td', {}, x.tables.cell_rise ? ps(mid(x.tables.cell_rise)) : ''), el('td', {}, x.tables.cell_fall ? ps(mid(x.tables.cell_fall)) : ''), el('td', {}, mean(x)))))),
        el('p', { class: 'about' }, `At the middle slope (${ps(r.slews[r.slews.length >> 1])}) and load (${si(r.loads[r.loads.length >> 1] * 1e-12, 3)}F); the difference is the mean over all ${r.points} mixes.`)),
      r.constraints?.length && el('section', {}, el('h3', {}, 'What it needs to store safely'), el('table', {}, el('tbody', {}, r.constraints.map((c) => el('tr', {}, el('td', {}, c.pin), el('td', {}, KINDS[c.type.split('_')[0]] ?? c.type),
        el('td', {}, Object.entries(c.tables).map(([k, t]) => `${/rise/.test(k) ? 'high' : 'low'} ${ps(mid(t))}`).join(', ')))))), el('p', { class: 'about' }, 'Below zero, the pin may change that long past the other side of the clock edge.')),
      el('section', {}, el('h3', {}, 'Each input'), el('table', {}, head('Input', 'Loads its driver with', 'The foundry says'), el('tbody', {}, Object.entries(r.pins).map(([k, p]) => el('tr', {}, el('td', {}, k), el('td', {}, `${si(p.capacitance_pf * 1e-12, 3)}F`), el('td', {}, p.reference_pf ? `${si(p.reference_pf * 1e-12, 3)}F` : ''))))),
        el('p', { class: 'about' }, `At rest it leaks ${si(r.leakage_pw * 1e-12, 3)}W${r.reference_leakage_pw ? `; the foundry says ${si(r.reference_leakage_pw * 1e-12, 3)}W` : ''}. ${Object.entries(r.function ?? {}).map(([k, f]) => `${k} = ${f}`).join(', ')}, at ${r.supply_v} V and ${r.temperature_c} °C.`)),
    ].filter(Boolean));
  }
  picture(table, title) {  // the delay over the load, for the steepest, the middle and the laziest input
    if (!table) return null;
    const { slews, loads } = this.result, W = 340, H = 210, [l, r, b, t] = [46, 66, 30, 22], rows = [...new Set([0, slews.length >> 1, slews.length - 1])];
    const top = Math.max(...table.flat()), low = Math.min(0, ...table.flat()), most = loads.at(-1);
    const x = (v) => l + v / most * (W - l - r), y = (v) => H - b - (v - low) / (top - low) * (H - b - t);
    const text = (px, py, s, a = 'start', c = '') => { const e = svg('text', { x: px, y: py, 'text-anchor': a, class: c }); e.textContent = s; return e; };
    const g = svg('svg', { viewBox: `0 0 ${W} ${H}`, width: W, height: H, class: 'ways delays', role: 'img', 'aria-label': `${title}: delay over load` }, svg('path', { d: `M${l} ${t}V${y(0)}H${W - r}` }), text(l, 12, title, 'start', 'title'),
      text(l - 5, y(0) + 3, '0', 'end'), text(l - 5, y(top) + 4, ps(top), 'end'), text(W - r, H - 12, `driving ${si(most * 1e-12, 3)}F`, 'end'));
    let last = -Infinity;
    for (const k of rows.toReversed()) {  // (the laziest is the highest)
      g.append(svg('path', { class: 'line', 'stroke-opacity': 0.45 + 0.55 * rows.indexOf(k) / Math.max(1, rows.length - 1), d: table[k].map((v, i) => `${i ? 'L' : 'M'}${x(loads[i]).toFixed(1)} ${y(v).toFixed(1)}`).join('') }));
      table[k].forEach((v, i) => { const c = svg('circle', { cx: x(loads[i]), cy: y(v), r: 2.5 }), h = svg('title', {}); h.textContent = `${ps(v)}, driving ${si(loads[i] * 1e-12, 3)}F, input in ${ps(slews[k])}`; c.append(h); g.append(c); });
      last = Math.max(y(table[k].at(-1)) + 4, last + 12); g.append(text(W - r + 6, last, `in ${ps(slews[k])}`));
    }
    return g;
  }
}
