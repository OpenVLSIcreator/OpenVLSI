// Inside a chip the flow made: its die with a map of it tile by tile (cells, pins, power, wires), the clock's tree, and its slowest paths from cell to cell. A
// click says all there is about the cell, net or pin under it.
import { look } from './core.js';
import { Surface, color } from './canvas.js';
import { el, si, titled } from './ui.js';

const MAPS = { '': 'The die alone', density: 'Where its cells are', pins: 'Where its pins are', power: 'Where power goes', rudy: 'Wires expected, before routing', congestion: 'Routing tracks used, as planned', wires: 'Routing tracks used, as routed' };
const RAMP = [[68, 1, 84], [59, 82, 139], [33, 145, 140], [94, 201, 98], [253, 231, 37]];  // the desktop's (app/map_overlay.cpp): dark to light, the same in gray
const shade = (t) => { const x = Math.min(1, Math.max(0, t)) * 4, k = Math.min(3, Math.floor(x)); return `rgb(${RAMP[k].map((a, c) => Math.round(a + (RAMP[k + 1][c] - a) * (x - k)))})`; };

export class InsideView {
  constructor(run, shell) {
    this.run = run; this.shell = shell; this.map = null; this.paths = []; this.path = null; this.clocks = null;
    this.surface = new Surface({ draw: (s, r) => this.draw(s, r) });
    this.surface.canvas.setAttribute('aria-label', 'The chip from above');
    this.kind = el('select', { 'aria-label': 'Map', onchange: () => this.pick(this.kind.value) }, Object.entries(MAPS).map(([v, t]) => el('option', { value: v, selected: v === 'density' }, t)));
    this.clock = el('input', { type: 'checkbox', onchange: () => this.tree() });
    this.said = el('span', { class: 'said', role: 'status' }); this.at = el('span', { class: 'at' });
    this.legend = el('div', { class: 'heat', hidden: true });
    this.list = el('div', { class: 'layers', 'aria-label': 'Slowest paths' });
    this.element = el('div', { class: 'editor' }, el('div', { class: 'toolbar' }, this.kind, el('label', { class: 'tick' }, this.clock, ' Clock tree'), el('button', { onclick: () => this.surface.fit(this.die) }, 'Fit'), this.legend, this.said),
      el('div', { class: 'split' }, this.surface.box, this.list), el('div', { class: 'foot' }, this.at));
    const c = this.surface.canvas;
    c.addEventListener('pointermove', (e) => this.hover(this.surface.world(e)));
    c.addEventListener('click', (e) => this.ask(this.surface.world(e)));
    c.addEventListener('keydown', (e) => { if (e.key === 'f') this.surface.fit(this.die); });
    this.ready = this.load();
  }
  close() {}
  shown() { this.surface.redraw(); this.shell.panel(null); }
  async doing(what, work) { this.said.textContent = what; try { const r = await work(); this.said.textContent = ''; return r; } catch (e) { this.said.textContent = `✗ ${e.message}`; return null; } }
  async load() {
    await this.doing('Reading the chip…', async () => {
      this.plan = await look('flow_floorplan', { run: this.run });
      this.die = this.plan.die_um;
      this.surface.fit(this.die);
      await this.pick('density');
      const s = await look('flow_slacks', { run: this.run, most: 12 });
      this.paths = s.paths;
      this.list.replaceChildren(el('h3', {}, 'Slowest paths'), ...s.paths.map((p, k) => el('button', { class: 'path', 'aria-pressed': 'false', onclick: () => this.follow(k) }, el('b', { class: p.slack_ns < 0 ? 'fail' : '' }, `${p.slack_ns.toFixed(3)} ns`), ` ${p.endpoint}`)), el('p', { class: 'about' }, `${s.endpoints} places where a signal is caught by the clock; the slack is how much sooner than needed it is there.`));
    });
  }
  async pick(kind) {
    this.map = kind ? await this.doing('Drawing the map…', () => look('flow_heat_map', { run: this.run, kind })) : null;
    const m = this.map;
    this.legend.hidden = !m;
    if (m) this.legend.replaceChildren(el('span', {}, si(m.min, 3)), el('i', { style: `background: linear-gradient(to right, ${[0, 0.25, 0.5, 0.75, 1].map(shade)})` }), el('span', {}, `${si(m.max, 3)} ${m.unit.replace('um2', 'µm²')}`));
    this.surface.redraw();
  }
  async tree() {
    if (this.clock.checked && !this.clocks) this.clocks = (await this.doing('Reading the clock tree…', () => look('flow_clock_tree', { run: this.run })))?.clocks ?? [];
    const k = this.clock.checked && this.clocks?.[0];
    if (k) this.said.textContent = `${k.clock}: ${k.sinks} registers through ${k.buffers} buffers, the clock there ${(1000 * k.latency_min_ns).toFixed(0)} to ${(1000 * k.latency_max_ns).toFixed(0)} ps after the pin, ${(1000 * k.skew_ns).toFixed(1)} ps apart`; else if (!this.clock.checked) this.said.textContent = '';
    this.surface.redraw();
  }
  follow(k) {
    this.path = this.path === k ? null : k;
    [...this.list.querySelectorAll('.path')].forEach((b, n) => b.setAttribute('aria-pressed', String(n === this.path)));
    const p = this.paths[this.path];
    this.shell.panel(p ? 'A path' : null, p && el('div', {}, el('p', { class: 'about' }, `From ${p.startpoint} to ${p.endpoint}: there at ${p.arrival_ns.toFixed(3)} ns, needed by ${p.required_ns.toFixed(3)} ns.`),
      el('table', { class: 'keys hops' }, el('thead', {}, el('tr', {}, ['', 'Pin', 'ns'].map((h) => el('th', {}, h)))), el('tbody', {}, p.steps.map((s, n) => el('tr', {}, el('td', {}, String(n + 1)), el('td', { title: `${s.pin}, ${s.cell}` }, s.pin), el('td', {}, s.arrival_ns.toFixed(3))))))));
    this.surface.redraw();
  }
  tile([x, y]) {
    const m = this.map, find = (e, v) => { let k = 0; while (k < e.length - 2 && v >= e[k + 1]) ++k; return v < e[0] || v > e.at(-1) ? -1 : k; };
    if (!m) return null;
    const i = find(m.x_um, x), j = find(m.y_um, y);
    return i < 0 || j < 0 ? null : m.values[j * (m.x_um.length - 1) + i];
  }
  hover(at) { const v = this.tile(at); this.at.textContent = `${at[0].toFixed(2)}, ${at[1].toFixed(2)} µm${v === null ? '' : `   ${si(v, 3)} ${this.map.unit.replace('um2', 'µm²')}`}`; }
  async ask(at) {
    const r = await this.doing('Looking…', () => look('flow_inspect', { run: this.run, at_um: at.map((v) => Math.round(1000 * v) / 1000), within_um: Math.max(0.2, 3 / this.surface.scale) }));
    const o = r?.object ?? (r?.matches?.[0] && await look('flow_inspect', { run: this.run, name: r.matches[0].name, kind: r.matches[0].kind }).then((x) => x.object, () => null));
    if (this.shell.active !== this) return;
    this.found = o?.box_um ?? null;
    const UNITS = { um2: [' µm²'], um: [' µm'], ns: ['s', 1e-9], w: ['W', 1], mw: ['W', 1e-3], ff: ['F', 1e-15], pf: ['F', 1e-12], ohm: ['Ω', 1] }, end = new RegExp(`_(${Object.keys(UNITS).join('|')})$`);
    const said = (k, v) => { const [unit = '', by] = UNITS[end.exec(k)?.[1]] ?? []; return by && typeof v === 'number' ? `${si(v * by, 4)}${unit}` : `${plain(v)}${unit}`; };
    const plain = (v) => (typeof v === 'number' ? si(v, 4) : Array.isArray(v) ? (v.every((x) => typeof x !== 'object') ? v.slice(0, 8).join(', ') : `${v.length}`) : v && typeof v === 'object' ? Object.entries(v).slice(0, 4).map(([k, x]) => `${k} ${plain(x)}`).join(', ') : String(v));
    this.shell.panel(o ? o.name ?? 'Here' : null, o && el('dl', {}, ...Object.entries(o).filter(([k, v]) => k !== 'name' && v !== '' && v !== null).slice(0, 16).flatMap(([k, v]) => [el('dt', {}, titled(k.replace(end, ''))), el('dd', {}, said(k, v))])));
    this.surface.redraw();
  }
  draw(s, r) {
    const g = s.canvas.getContext('2d'), rect = ([x0, y0, x1, y1]) => [s.px(x0), s.py(y1), (x1 - x0) * s.scale, (y1 - y0) * s.scale];
    g.setTransform(r, 0, 0, r, 0, 0); g.clearRect(0, 0, s.w, s.h);
    if (!this.plan) return;
    const m = this.map, nx = m ? m.x_um.length - 1 : 0, span = m ? m.max - m.min || 1 : 1;
    for (let k = 0; m && k < m.values.length; ++k) {
      const i = k % nx, j = Math.floor(k / nx), x = s.px(m.x_um[i]), y = s.py(m.y_um[j + 1]);
      g.fillStyle = shade((m.values[k] - m.min) / span);
      g.fillRect(x, y, s.px(m.x_um[i + 1]) - x + 0.5, s.py(m.y_um[j]) - y + 0.5);
    }
    g.lineWidth = 1.5; g.strokeStyle = color('muted'); g.strokeRect(...rect(this.die));
    g.setLineDash([5, 4]); g.strokeRect(...rect(this.plan.core_um)); g.setLineDash([]);
    g.font = '12px system-ui'; g.fillStyle = color('ink');
    for (const x of this.plan.macros) { const b = rect([x.x_um, x.y_um, x.x_um + x.width_um, x.y_um + x.height_um]); g.strokeStyle = color('ink'); g.strokeRect(...b); if (b[2] > 60) g.fillText(x.instance, b[0] + 5, b[1] + 15, b[2] - 10); }
    const halo = (paint, name = 'ink') => { g.strokeStyle = color('window'); g.lineWidth = 5; paint(); g.strokeStyle = g.fillStyle = color(name); g.lineWidth = 2; paint(); };  // (readable on any shade)
    if (this.clock.checked) for (const c of this.clocks ?? []) {
      const at = new Map(c.nodes.map((n) => [n.id, n]));
      halo(() => { g.beginPath(); for (const n of c.nodes) { const p = at.get(n.parent); if (p) { g.moveTo(s.px(p.x_um), s.py(p.y_um)); g.lineTo(s.px(n.x_um), s.py(n.y_um)); } } g.stroke(); }, 'via');
      for (const n of c.nodes) { g.beginPath(); g.arc(s.px(n.x_um), s.py(n.y_um), n.parent === undefined || n.depth === 0 ? 6 : 3.5, 0, 7); g.fillStyle = color('via'); g.fill(); g.lineWidth = 1; g.strokeStyle = color('window'); g.stroke(); }
    }
    const p = this.paths[this.path];
    if (p) {
      const points = p.steps.filter((x) => x.x_um !== undefined).map((x) => [s.px(x.x_um), s.py(x.y_um)]);
      halo(() => { g.beginPath(); points.forEach((q, k) => (k ? g.lineTo(...q) : g.moveTo(...q))); g.stroke(); });
      points.forEach((q, k) => { const end = k === 0 || k === points.length - 1; g.beginPath(); g.arc(...q, end ? 6 : 3.5, 0, 7); g.fillStyle = color(end ? 'warn' : 'ink'); g.fill(); g.lineWidth = 1; g.strokeStyle = color('window'); g.stroke(); });
    }
    if (this.found?.length === 4) { g.lineWidth = 2; g.strokeStyle = color('warn'); g.strokeRect(...rect(this.found)); }
  }
}
