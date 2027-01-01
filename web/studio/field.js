// Wires from above, the field where they are cut, and chips put together. The field and what it is solved for are the engine's (layout/field, layout/blocks).
import { Bench } from './bench.js';
import { look } from './core.js';
import { el, svg } from './ui.js';

const EXAMPLES = ['Crossing wires', 'A spiral inductor', 'A capacitor of fingers', 'A pair over a shield'], KINDS = ['A die on its package', 'Memory beside logic', 'A stack of memory', 'Two dies face to face'];

export class FieldView extends Bench {
  // from: the view it was opened from; a layout is what it shows
  constructor(shell, from) {
    const at = { preset: 0, cutPos: 0.5, excitedBar: 0, epsR: 3.9, way: 0 }, chips = { pkgMode: 1, explode: 0.3, open: 1 };
    super(shell, 'field', [at, chips], ['From above', 'The field', 'Chips put together']);
    const a = from?.up && from.where; if (a?.cell) this.own({ library: a.library, cell: a.cell, view: a.view });
  }
  get at() { return this.of[0]; }
  get chips() { return this.of[1]; }
  own(cell) { this.cell = cell; this.at.preset = EXAMPLES.length; this.at.epsR = 0; this.held = null; this.ready = this.work(); }
  set(a) {
    if (a.cell) { this.own({ library: a.library, cell: a.cell, view: a.view ?? 'layout' }); a = { ...a, preset: undefined }; }
    return super.set(a);
  }
  trial() {
    const m = this.is, k = m?.at_1v, row = m?.cap[k] ?? [];
    return m && { open: true, tab: this.tab, source: this.cell && this.at.preset === EXAMPLES.length ? this.cell.cell : EXAMPLES[this.at.preset], ...this.at, pkgMode: this.chips.pkgMode, explode: this.chips.explode, cutConductors: m.conductors.length, cutCoordUm: m.at_um, maxEMagVPerUm: m.field.most,
      cGndFfPerUm: row[k] ?? 0, cCouplingFfPerUm: row.reduce((s, v, j) => s + (j === k ? 0 : Math.max(0, v)), 0) };
  }
  async solve() {
    const { preset, cutPos, excitedBar, epsR, way } = this.at, own = preset === EXAMPLES.length;
    [this.is, this.parts] = await Promise.all([look('wire_field', { ...(own ? this.cell : { preset }), cut: cutPos, along_x: !way, conductor: excitedBar, ...(epsR ? { permittivity: epsR } : {}) }), look('chip_package', { kind: this.chips.pkgMode })]);
    this.at.epsR = this.is.permittivity;
  }
  controls() {
    if (this.tab === 2) return [this.choice(this.chips, 'pkgMode', KINDS, 'Kind'), ...this.slides(this.chips, [['explode', 'Taken apart', 0, 1, 0.05, '']]), this.choice(this.chips, 'open', ['Whole', 'Cut open'], 'Shown')];
    return [this.choice(this.at, 'preset', this.cell ? [...EXAMPLES, this.cell.cell] : EXAMPLES, 'Wires'), ...this.slides(this.at, [['cutPos', 'Where it is cut', 0, 1, 0.01, '']]), this.choice(this.at, 'way', ['From left to right', 'From bottom to top'], 'The cut runs'),
      ...this.slides(this.at, [['epsR', 'Permittivity of the insulator', 1, 12, 0.1, '']])];
  }
  pages() { return [() => this.above(), () => this.field(), () => this.together()]; }
  above() {
    const { blocks, at_um: cut, along_x: flat } = this.is, [x0, y0, x1, y1] = blocks.reduce((b, { box }) => [Math.min(b[0], box[0]), Math.min(b[1], box[1]), Math.max(b[2], box[2]), Math.max(b[3], box[3])], [Infinity, Infinity, -Infinity, -Infinity]);
    const W = 760, H = 420, k = Math.min((W - 60) / (x1 - x0), (H - 50) / (y1 - y0)), X = (x) => W / 2 + (x - (x0 + x1) / 2) * k, Y = (y) => H / 2 - (y - (y0 + y1) / 2) * k;
    const g = svg('svg', { viewBox: `0 0 ${W} ${H}`, class: 'cut', role: 'img', 'aria-label': 'The wires from above, and the cut' });
    for (const b of [...blocks].sort((a, c) => a.z[0] - c.z[0])) { const r = svg('rect', { x: X(b.box[0]), y: Y(b.box[3]), width: (b.box[2] - b.box[0]) * k, height: (b.box[3] - b.box[1]) * k, fill: b.color, 'fill-opacity': 0.72 }); r.append(svg('title', {})); r.firstChild.textContent = b.name; g.append(r); }
    g.append(svg('path', { class: 'where', d: flat ? `M${X(x0) - 20} ${Y(cut)}H${X(x1) + 20}` : `M${X(cut)} ${Y(y1) - 18}V${Y(y0) + 18}` }));
    return [g, el('p', { class: 'about' }, `${(x1 - x0).toFixed(1)} by ${(y1 - y0).toFixed(1)} µm. Dashed: the cut, at ${cut.toFixed(2)} µm. The next tab looks at it from the side.`)];
  }
  // How strong the field is, as shade; the conductors over it, the one at 1 V outlined; a click puts another there
  field() {
    const { conductors: wires, field: f, cap, at_1v: on, more, why } = this.is;
    if (why) return [el('p', {}, wires.length ? why : 'The cut meets no wire here. Move it.')];
    const W = 760, H = Math.round(Math.min(380, Math.max(220, W * (f.z[1] - f.z[0]) / (f.x[1] - f.x[0])))), X = (x) => (x - f.x[0]) / (f.x[1] - f.x[0]) * W, Y = (z) => H - (z - f.z[0]) / (f.z[1] - f.z[0]) * H;
    const shade = document.createElement('canvas'), c = Object.assign(shade, { width: f.nx, height: f.nz }).getContext('2d'), ink = getComputedStyle(this.element).getPropertyValue('--via').trim();
    c.fillStyle = ink; const inner = (k, n) => Math.min(n - 2, Math.max(1, k));  // (its outermost cells have no neighbours to tell a field from)
    for (let z = 0; z < f.nz; ++z) for (let x = 0; x < f.nx; ++x) { c.globalAlpha = Math.sqrt(Math.min(1, f.v_per_um[inner(z, f.nz) * f.nx + inner(x, f.nx)] / f.most)); c.fillRect(x, f.nz - 1 - z, 1, 1); }
    const g = svg('svg', { viewBox: `0 0 ${W} ${H}`, class: 'cut', role: 'img', 'aria-label': 'The field about the wires, where they are cut' }, svg('image', { href: shade.toDataURL(), x: -W / (f.nx - 1) / 2, y: -H / (f.nz - 1) / 2, width: W * f.nx / (f.nx - 1), height: H * f.nz / (f.nz - 1), preserveAspectRatio: 'none' }));
    const pick = (k) => { this.at.excitedBar = k; this.moved(); };
    wires.forEach((w, k) => {
      const r = svg('rect', { class: `wire${k === on ? ' on' : ''}`, x: X(w.from[0]), y: Y(w.to[1]), width: X(w.to[0]) - X(w.from[0]), height: Y(w.from[1]) - Y(w.to[1]), fill: w.color, onclick: () => pick(k) }); r.append(svg('title', {})); r.firstChild.textContent = `${w.name}: click to put it at 1 V`; g.append(r);
    });
    const ff = (v) => v.toFixed(3), rows = wires.map((w, k) => { const to = cap[k].map((v, j) => [v, j]).filter(([, j]) => j !== k).sort((a, b) => b[0] - a[0])[0], all = cap[k].reduce((s, v, j) => s + (j === k ? 0 : v), 0);
      return el('tr', {}, el('td', {}, el('button', { 'aria-pressed': String(k === on), title: 'Put it at 1 V', onclick: () => pick(k) }, w.name)), el('td', { class: 'num' }, ff(cap[k][k])), el('td', { class: 'num' }, ff(all)), el('td', {}, to && to[0] > 0.0005 ? `${wires[to[1]].name}, ${ff(to[0])}` : ''), el('td', { class: 'num' }, w.ohms_per_um.toFixed(3))); });
    return [g, el('p', { class: 'about' }, `Outlined: the wire at 1 V, all else at 0 V. The darker, the stronger the field, ${f.most.toFixed(1)} V/µm at most, at its corners. ${(f.x[1] - f.x[0]).toFixed(1)} µm wide, ${(f.z[1] - f.z[0]).toFixed(1)} µm high; the silicon is the bottom edge.`),
      el('table', {}, el('thead', {}, el('tr', {}, ...['Wire', 'To the silicon, fF/µm', 'To the others, fF/µm', 'Most of it to', 'Ω/µm'].map((t) => el('th', {}, t)))), el('tbody', {}, rows)),
      el('p', { class: 'about' }, `What a wire must charge, for each µm of its length, each time it switches. What is to another wire also carries a bit of each one's switching to the other.${more ? ` The cut meets ${more} more wires; the field is solved for the first ${wires.length}.` : ''}`)];
  }
  // Seen from the front right, above; what is behind, left or below is drawn first
  together() {
    const { explode, open } = this.chips, W = 760, H = 430, [c, s, up, lean] = [0.83, 0.56, 0.9, 0.44];
    let parts = this.parts.map((p) => ({ ...p, z: p.z.map((z) => (z + explode * 1.5 * (p.level + 1)) * 1.25), box: [...p.box] }));
    if (open) parts = parts.filter((p) => !/TSV/.test(p.name) || Math.abs(p.box[1]) < 0.5).map((p) => (/TSV/.test(p.name) ? p : p.joins ? { ...p, box: [p.box[0], 0.22, p.box[2], 0.22 + p.box[3] - p.box[1]] } : { ...p, box: [p.box[0], 0.2, p.box[2], p.box[3]] }));
    else parts = parts.filter((p) => !/TSV/.test(p.name));
    const at = (x, y, z) => [x * c + y * s, (x * s - y * c) * lean - z * up], all = parts.flatMap(({ box: [a, b, d, e], z: [l, h] }) => [a, d].flatMap((x) => [b, e].flatMap((y) => [l, h].map((z) => at(x, y, z)))));
    const [xs, ys] = [0, 1].map((k) => all.map((p) => p[k])), [l, r, t, b] = [Math.min(...xs), Math.max(...xs), Math.min(...ys), Math.max(...ys)], k = Math.min((W - 30) / (r - l), (H - 20) / (b - t));
    const g = svg('svg', { viewBox: `0 0 ${W} ${H}`, class: 'cut', role: 'img', 'aria-label': KINDS[this.chips.pkgMode] }), behind = (a, d) => a.box[2] <= d.box[0] || a.box[1] >= d.box[3] || a.z[1] <= d.z[0];
    for (const left = [...parts]; left.length;) {
      const n = Math.max(0, left.findIndex((p) => left.every((q) => q === p || behind(p, q)))), [p] = left.splice(n, 1), [x0, y0, x1, y1] = p.box, [z0, z1] = p.z;
      for (const [dark, ...corners] of [[0, [x0, y0, z1], [x1, y0, z1], [x1, y1, z1], [x0, y1, z1]], [0.16, [x0, y0, z0], [x1, y0, z0], [x1, y0, z1], [x0, y0, z1]], [0.32, [x1, y0, z0], [x1, y1, z0], [x1, y1, z1], [x1, y0, z1]]]) {
        const d = `M${corners.map((q) => { const [u, v] = at(...q); return `${((u - (l + r) / 2) * k + W / 2).toFixed(1)} ${((v - (t + b) / 2) * k + H / 2).toFixed(1)}`; }).join('L')}Z`;
        g.append(svg('path', { d, fill: p.color, stroke: '#0006', 'stroke-width': 0.7 }), svg('path', { d, fill: `rgba(0,0,0,${dark})` }));
      }
    }
    const names = [...new Map(parts.map((p) => [p.name, p.color]))];
    return [g, el('p', { class: 'key' }, names.map(([name, color]) => el('span', {}, el('i', { style: `background:${color}` }), ` ${name}`))), el('p', { class: 'about' }, ABOUT[this.chips.pkgMode])];
  }
}
const ABOUT = [
  'The die lies face down on small balls of solder, which join it to the package; the package spreads them out to a board\'s larger ones. A lid takes the heat away.',
  'Logic and stacks of memory lie side by side on a slab of silicon whose wires are as fine as a chip\'s own, so thousands of them join the two over a few millimetres. Copper through the silicon carries signals and power down.',
  'Thin memory dies lie on one another, joined by copper that goes through all of them. Each bit has a short way, and many go at once.',
  'Two dies face each other, pad on pad of copper without solder. The pads are so close that one die is part of the other: a cache over the cores that use it.',
];
