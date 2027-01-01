// A chip put together by hand: blocks dragged on the die, wires drawn between them, and what is not joined or lies wrong told at once (layout/hand_soc).
import { Bench } from './bench.js';
import { call, look, tell } from './core.js';
import { dialog, el, svg } from './ui.js';

const WRONG = { 'FP.CORE.BOUND': 'reaches over the edge of the die\'s core', 'AMS.GUARD.RING': 'is analog and has no guard ring, which keeps the digital blocks\' noise out', 'FP.MACRO.OVERLAP': 'lie over each other', 'FP.HALO.SPACE': 'lie too near for the wires between them', 'MET.SHORT.SPACE': 'touch, or nearly, on one layer' };
// What is made, and what is only ever checked: [id, name, what it is, checked only]
const STAGES = [['arch', 'Size and parts', 'How large the die is, what is on it, and its pins'], ['schematic', 'Schematics', 'Each block\'s transistors, drawn'], ['sim_pre', 'Simulation', 'Does each block do its work: the circuit check and TreeSPICE', true], ['floorplan', 'Floorplan', 'Where each block lies, and the guard rings: this view'], ['layout', 'Layout', 'The shapes of each block, and the wires between them'],
  ['drc_lvs', 'Rules and schematic', 'Can it be made, and is it the circuit that was drawn', true], ['pex_em_si', 'The wires\' own effects', 'What their resistance and capacitance do to it', true], ['tapeout', 'Shipping', 'The file a foundry takes, checked once more', true]];

export class SocView extends Bench {
  constructor(shell) { super(shell, 'soc', [], ['The die', 'By hand or by a tool', 'Written']); }
  get picked() { return this.plan?.blocks.find((b) => b.name === this.name); }
  trial() {
    const p = this.plan; return p && { open: true, tab: this.tab, policy: this.policy ?? 'manual_only', library: this.library ?? '', topCell: 'soc_top', blockCount: p.blocks.length, wireCount: p.wires.length, pinCount: p.pins.length, routedNets: p.links.filter((l) => l.joined).length, totalNets: p.links.length, liveDrcCount: p.wrong.length,
      drcRules: p.wrong.map((w) => w.rule), hpwlMm: p.links_mm, macroUtilPct: p.filled_percent, autoPlaceAllowed: this.tool('floorplan'), autoRouteAllowed: this.tool('layout') };
  }
  tool(stage) { return this.policy === 'hybrid' && !STAGES.find((s) => s[0] === stage)[3] && !!this.byTool?.has(stage); }
  async set(a) {
    this.policy = a.policy ?? this.policy; this.library = a.library ?? this.library;
    await super.set(a);
    if (a.moveBlock) { const b = this.plan.blocks.find((x) => x.name === a.moveBlock.name); if (b) { b.at = [a.moveBlock.x, a.moveBlock.y]; b.turned = a.moveBlock.rotDeg ?? b.turned; await this.moved(); } }
    if (a.scaffold || a.commit) await this.write(this.library ?? 'my_chip');
  }
  async solve() {
    const was = JSON.stringify(this.plan?.blocks), got = await look('hand_soc', this.plan ? { plan: this.given() } : {});
    if (JSON.stringify(this.plan?.blocks) === was) this.plan = got; else Object.assign(this.plan, { links: got.links, wrong: got.wrong, links_mm: got.links_mm, filled_percent: got.filled_percent });  // (moved on meanwhile)
  }
  given() { const { die, margin_um, blocks, wires, pins } = this.plan; return { die, margin_um, blocks, wires, pins }; }
  controls() { return [this.side = el('div', { class: 'knobs' })]; }
  pages() { return [() => this.die(), () => this.stages(), () => this.written()]; }
  draw() { super.draw(); if (this.plan) this.aside(); }
  aside() {
    const b = this.picked, button = (text, act, more = {}) => el('button', { type: 'button', onclick: act, ...more }, text), layers = this.plan.layers.filter((l) => /^M\d/.test(l.name));
    this.side.replaceChildren(...[
      b ? [el('h3', {}, b.name), el('p', {}, `${b.role}. ${b.size[0]} by ${b.size[1]} µm, at ${b.at.join(', ')}.`), el('div', { class: 'go' }, button('Turn', () => this.turn()), button(b.guard_ring ? 'No guard ring' : 'Guard ring', () => { b.guard_ring = !b.guard_ring; this.moved(); }, { 'aria-pressed': String(b.guard_ring) }))]
        : el('p', { class: 'about' }, 'Drag a block, or choose one and move it with the arrow keys; R turns it.'),
      this.wire ? [el('p', { role: 'status' }, `Drawing ${this.wire.net}: click its start, its corners, and its end inside the other block. Escape leaves it.`), el('div', { class: 'go' }, button('Done', () => this.end(true), { disabled: this.wire.points.length < 2 }), button('Leave it', () => this.end(false)))]
        : [el('h3', {}, 'To be joined'), ...this.plan.links.filter((l) => !l.joined).map((l) => el('div', { class: 'go' }, el('span', {}, `${l.from} to ${l.to}`), button('Draw', () => { this.wire = { net: l.net, points: [] }; this.draw(); }))), this.plan.links.every((l) => l.joined) ? el('p', {}, 'Everything is joined.') : '',
          el('label', { class: 'slide' }, el('span', {}, 'On layer'), el('select', { 'aria-label': 'On layer', onchange: (e) => { this.layer = e.target.value; } }, layers.map((l) => el('option', { selected: l.name === (this.layer ?? 'M3') }, l.name))), el('span', {}))],
      el('div', { class: 'go' }, button('Write it as a layout…', () => this.ask()), button('Start again', () => { this.plan = null; this.wire = null; this.moved(); })),
    ].flat());
  }
  end(keep) { if (keep && this.wire.points.length > 1) this.plan.wires.push({ net: this.wire.net, layer: this.layer ?? 'M3', width_um: 5, bits: 1, shielded: false, points: this.wire.points, vias: [] }); this.wire = null; return keep ? this.moved() : this.draw(); }
  turn() { const b = this.picked; if (b) { b.turned = (b.turned + 90) % 360; this.moved(); } }
  die() {
    if (!this.plan) return [];
    const { die: [W, H], margin_um: m, blocks, wires, pins, links, wrong, layers } = this.plan, hue = Object.fromEntries(layers.map((l) => [l.name, l.color])), Y = (y) => H - y, line = (ps) => `M${ps.map(([x, y]) => `${x} ${Y(y)}`).join('L')}`, size = (b) => (b.turned % 180 ? [b.size[1], b.size[0]] : b.size);
    const g = svg('svg', { viewBox: `-10 -10 ${W + 20} ${H + 20}`, class: 'cut die', role: 'group', 'aria-label': 'The die', tabindex: 0 }, svg('rect', { class: 'edge', width: W, height: H }), svg('rect', { class: 'core', x: m, y: m, width: W - 2 * m, height: H - 2 * m }));
    const at = (e) => { const p = new DOMPoint(e.clientX, e.clientY).matrixTransform(g.getScreenCTM().inverse()), snap = (v) => Math.round(v / 10) * 10; return [snap(p.x), snap(H - p.y)]; };
    const text = (x, y, t, c) => { const e = svg('text', { x, y, 'text-anchor': 'middle', class: c }); e.textContent = t; return e; };
    for (const b of blocks) {
      const [w, h] = size(b), [x, y] = b.at, one = svg('g', { class: `block${b.name === this.name ? ' on' : ''}`, tabindex: 0, role: 'button', 'aria-label': `${b.name}, ${b.role}` });
      if (b.guard_ring) { const o = b.halo_um * 0.5 + 4; one.append(svg('rect', { class: 'ring', x: x - o, y: Y(y + h) - o, width: w + 2 * o, height: h + 2 * o })); }
      one.append(svg('rect', { x, y: Y(y + h), width: w, height: h, fill: b.color }), text(x + w / 2, Y(y + h / 2), b.name, 'name'), text(x + w / 2, Y(y + h / 2) + 34, `${w} × ${h} µm`, ''));
      one.addEventListener('pointerdown', (e) => { if (this.wire) return; e.preventDefault(); this.name = b.name; const from = at(e), was = [...b.at], to = (v) => { const n = at(v); this.picked.at = [was[0] + n[0] - from[0], was[1] + n[1] - from[1]]; this.moved(); }, up = () => { removeEventListener('pointermove', to); removeEventListener('pointerup', up); }; addEventListener('pointermove', to); addEventListener('pointerup', up); this.draw(); this.focus(); });
      one.addEventListener('focus', () => { if (this.name !== b.name) { this.name = b.name; this.draw(); this.focus(); } });
      g.append(one);
    }
    for (const w of wires) { const p = svg('path', { class: 'run', d: line(w.points), stroke: hue[w.layer], 'stroke-width': Math.max(5, w.width_um * w.bits * 1.5) }); p.append(svg('title', {})); p.firstChild.textContent = `${w.net}, on ${w.layer}`; g.append(p); }
    for (const l of links) if (!l.joined) g.append(svg('path', { class: 'fly', d: line(l.points) }));
    for (const p of pins) g.append(svg('rect', { class: 'pad', x: p.at[0] - 12, y: Y(p.at[1]) - 12, width: 24, height: 24, fill: hue[p.layer] }), text(Math.min(W - 60, Math.max(60, p.at[0])), Y(p.at[1]) + (p.at[1] > H / 2 ? 42 : -20), p.name, ''));
    for (const { box: [x0, y0, x1, y1], error } of wrong) g.append(svg('rect', { class: `wrong${error ? '' : ' mild'}`, x: x0, y: Y(y1), width: Math.max(6, x1 - x0), height: Math.max(6, y1 - y0) }));
    if (this.wire?.points.length) g.append(svg('path', { class: 'run', d: line(this.wire.points), stroke: hue[this.layer ?? 'M3'], 'stroke-width': 7 }), svg('circle', { class: 'here', cx: this.wire.points.at(-1)[0], cy: Y(this.wire.points.at(-1)[1]), r: 9 }));
    g.addEventListener('click', (e) => {  // a wire runs straight: along the longer way
      if (!this.wire) return;
      const p = at(e), last = this.wire.points.at(-1); if (last) { if (Math.abs(p[0] - last[0]) > Math.abs(p[1] - last[1])) p[1] = last[1]; else p[0] = last[0]; }
      if (!last || p[0] !== last[0] || p[1] !== last[1]) this.wire.points.push(p); this.draw();
    });
    g.addEventListener('keydown', (e) => {
      if (this.wire) { if (e.key === 'Escape') this.end(false); if (e.key === 'Enter') this.end(true); return; }
      const d = { ArrowLeft: [-10, 0], ArrowRight: [10, 0], ArrowUp: [0, 10], ArrowDown: [0, -10] }[e.key], b = this.picked; if (!b) return;
      if (d) { e.preventDefault(); b.at = [b.at[0] + d[0], b.at[1] + d[1]]; this.moved().then(() => this.focus()); } else if (e.key === 'r') { e.stopPropagation(); this.turn(); }
    });
    const joined = links.filter((l) => l.joined).length;
    return [g, el('p', {}, `${joined} of ${links.length} links joined; dashed lines are those still to draw. All of them are ${this.plan.links_mm.toFixed(1)} mm together: the nearer two blocks that talk, the less. ${this.plan.filled_percent.toFixed(0)} % of the core is filled.`),
      wrong.length ? el('ul', {}, wrong.map((w) => el('li', { class: w.error ? 'fail' : 'warn' }, `${w.of.replace(' / ', ' and ')} ${WRONG[w.rule] ?? w.message}`))) : el('p', { class: 'pass' }, 'Nothing lies wrong.')];
  }
  focus() { this.view.querySelector('.block.on')?.focus({ preventScroll: true }); }
  stages() {
    const mixed = this.policy === 'hybrid'; this.byTool ??= new Set();
    return [el('label', {}, el('input', { type: 'checkbox', checked: mixed, onchange: (e) => { this.policy = e.target.checked ? 'hybrid' : 'manual_only'; this.draw(); tell('plots'); } }), ' Let a tool do some of the steps'),
      el('table', { class: 'pins' }, el('tbody', {}, STAGES.map(([id, name, what, only]) => el('tr', {}, el('th', {}, name), el('td', { class: 'about' }, what), el('td', {}, only ? el('b', { class: 'pass' }, 'A check, always on') : mixed ? el('select', { 'aria-label': name, onchange: (e) => { if (e.target.value === 'tool') this.byTool.add(id); else this.byTool.delete(id); tell('plots'); } }, el('option', { value: 'hand', selected: !this.byTool.has(id) }, 'By hand'), el('option', { value: 'tool', selected: this.byTool.has(id) }, 'By a tool')) : 'By hand'))))),
      el('p', { class: 'about' }, 'Real chips are made both ways: memories, clocks and analog blocks by hand, control logic by tools. Who drew it makes no difference to the checks: each block passes the same ones. What a tool does, it does from the Digital panel: it builds a block from Verilog.')];
  }
  written() {
    const w = this.done; if (!w) return [el('p', {}, 'Not written as a layout yet.'), el('button', { type: 'button', onclick: () => this.ask() }, 'Write it as a layout…')];
    const open = (cell, view) => el('button', { type: 'button', onclick: () => this.shell.open({ library: w.library, cell, view }, view) }, view);
    return [el('p', {}, `In the library ${w.library}: ${w.top} with ${w.blocks} blocks in place and ${w.shapes} shapes. Each block is a cell of its own, an outline until you draw it.`), el('table', { class: 'pins' }, el('tbody', {}, [w.top, ...this.plan.blocks.map((b) => b.name)].map((c) => el('tr', {}, el('th', {}, c), el('td', {}, el('span', { class: 'go' }, open(c, 'schematic'), open(c, 'layout')))))))];
  }
  ask() {
    const name = el('input', { value: this.library ?? 'my_chip', spellcheck: false });
    dialog({ title: 'Write it as a layout', ok: 'Write', body: el('div', { class: 'fields' }, el('div', { class: 'field' }, el('label', {}, 'Library'), name, el('small', {}, 'Made where there is none. Its soc_top layout is replaced; what you drew in a block stays.'))), act: async () => { await this.write(name.value.trim()); this.tab = 2; this.held = null; this.draw(); tell('plots'); } });
  }
  async write(library) { this.done = await call('hand_soc_write', { library, plan: this.given() }); this.library = library; tell('plots'); }
}
