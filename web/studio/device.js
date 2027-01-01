// A transistor to try: bias it and see its channel, its energy bands and its curves; how it is made, step by step; and a whole chip by its numbers.
// The formulas are the engine's (sim/device_physics); what a design really does is for its process's models to say.
import { Bench } from './bench.js';
import { look, tell } from './core.js';
import { el, si, svg } from './ui.js';

const KINDS = ['Planar, one gate on top', 'Fin, a gate on three sides', 'Nanosheets, a gate all around', 'Stacked n and p (CFET)', 'A diode'];
const TABS = ['The transistor', 'Energy bands', 'Its curves', 'How it is made', 'A whole chip'], NODES = ['130 nm (SG13G2)', '28 nm', '7 nm, fins', '3 nm, nanosheets'];
const SLIDES = [['vgs', 'Gate voltage', 0, 1.8, 0.01, 'V'], ['vds', 'Drain voltage', 0, 1.8, 0.01, 'V'], ['vbs', 'Body voltage', -1.5, 0.3, 0.05, 'V'], ['lgNm', 'Gate length', 5, 500, 1, 'nm'],
  ['toxNm', 'Oxide', 0.6, 10, 0.1, 'nm'], ['naLog10', 'Doping, 10 to the', 15, 19, 0.1, 'per cm³'], ['tempK', 'Temperature', 200, 420, 5, 'K']];
const CHIP = [['cpuCores', 'Processor cores', 1, 16, 1, ''], ['npuDim', 'Matrix unit, rows', 4, 64, 4, ''], ['gpuCores', 'Graphics cores', 1, 16, 1, ''], ['clockGhz', 'Clock', 0.1, 4, 0.1, 'GHz'], ['memBwGbs', 'Memory', 8, 512, 8, 'GB/s']];

export class DeviceView extends Bench {
  constructor(shell) {
    const device = { arch: 0, vgs: 0.85, vds: 0.6, vbs: 0, lgNm: 130, toxNm: 2.5, naLog10: 17.3, tempK: 300 }, chip = { nodeIndex: 0, cpuCores: 4, npuDim: 16, gpuCores: 4, clockGhz: 1, memBwGbs: 64 };
    super(shell, 'device', [device, chip], TABS);
  }
  get device() { return this.of[0]; }
  get chip() { return this.of[1]; }
  get step() { return this.at ?? 0; }  // of its making
  set(a) { this.at = a.processStep ?? this.at; return super.set(a); }
  trial() { return this.is && { ...this.is, curves: undefined, steps: undefined, open: true, tab: this.tab, processStep: this.step, ppact: this.worth }; }
  async solve() { [this.is, this.worth] = await Promise.all([look('device_physics', this.device), look('soc_budget', this.chip)]); }
  pages() { return [() => [this.section(), ...this.facts()], () => this.bands(), () => this.curves(), () => this.made(), () => this.whole()]; }
  controls() {
    if (this.tab === 3) return [el('label', { class: 'slide' }, el('span', {}, 'Step'), el('input', { type: 'range', min: 0, max: 7, value: this.step, 'aria-label': 'Step', oninput: (e) => { this.at = +e.target.value; this.draw(); tell('plots'); } }), el('span', {}))];
    if (this.tab === 4) return [this.choice(this.chip, 'nodeIndex', NODES, 'Process'), ...this.slides(this.chip, CHIP)];
    return [this.choice(this.device, 'arch', KINDS, 'Kind'), ...this.slides(this.device, SLIDES)];
  }
  facts() {
    const m = this.is, row = this.row;
    const region = el('p', {}, el('b', {}, 'Region: '), el('b', { class: 'pass' }, m.region), this.device.arch === 4 ? `, ${si(m.idMa * 1e-3, 3)}A` : '');
    if (this.device.arch === 4) return [region];
    return [region, el('table', {}, el('tbody', {},
      row('Current', `${si(m.idMa * 1e-3, 3)}A`, 'for each µm of width'), row('Threshold', `${m.vth.toFixed(3)} V`, 'the gate voltage a channel needs'),
      row('Saturates from', `${m.vdsat.toFixed(3)} V`, 'of drain voltage: past it the channel is pinched off'), row('gm', `${si(m.gmMs * 1e-3, 3)}S`, 'current gained for each volt more on the gate'),
      row('gm/Id', `${m.gmOverId.toFixed(1)} /V`, 'the same for each ampere spent'), row('Gain', m.intrinsicGain.toFixed(1), 'the most one transistor can amplify'),
      row('Swing', `${m.ssMvDec.toFixed(1)} mV`, 'of gate voltage for ten times the current below threshold; no less than 60 at room temperature'), row('DIBL', `${m.diblMvV.toFixed(1)} mV/V`, 'threshold lost for each volt on the drain')))];
  }
  picture(height, about) {
    const g = svg('svg', { viewBox: `0 0 760 ${height}`, class: 'cut', role: 'img', 'aria-label': about });
    return { g, box: (x, y, w, h, c) => g.append(svg('rect', { x, y, width: Math.max(0, w), height: Math.max(0, h), class: c })),
      text: (x, y, t, c = '') => { const e = svg('text', { x, y, 'text-anchor': 'middle', class: c }); e.textContent = t; g.append(e); }, path: (c, d, more = {}) => g.append(svg('path', { class: c, d, ...more })) };
  }
  // A cut along the channel, and one across it, where the kinds differ
  section() {
    const m = this.is, { vds, vgs, arch, toxNm } = this.device, { g, box, text, path } = this.picture(300, `${m.arch}, ${m.region}`);
    if (arch === 4) {
      const half = Math.min(150, 62 * Math.sqrt(Math.max(0.05, 0.75 - vds)));
      box(60, 70, 320, 150, 'p'); box(380, 70, 320, 150, 'n'); box(380 - half, 70, 2 * half, 150, 'bare');
      text(110, 95, 'p', 'on'); text(650, 95, 'n', 'on'); text(380, 245, 'Between them nothing is free to move; a forward voltage narrows it');
      return g;
    }
    const top = 130, L = 190, R = 380, ox = Math.min(14, Math.max(4, toxNm * 2.2)), over = vgs - m.vth, past = over > 0.02 && vds > m.vdsat;
    const deep = Math.min(80, Math.max(14, m.wdMaxNm * 0.55)), far = Math.min(105, deep * (1 + 0.55 * vds));
    box(20, top, 530, 130, 'body');
    path('bare', `M30 ${top}V${top + 48 + deep * 0.5}C${L} ${top + 48 + deep * 0.75} ${R} ${top + 48 + far * 0.8} 540 ${top + 48 + far * 0.55}V${top}Z`);
    box(45, top, 135, 46, 'n'); box(390, top, 135, 46, 'n'); box(L - 10, top, 10, 20, 'n'); box(R, top, 10, 20, 'n');
    if (over > -0.15) {  // the channel: thinner towards the drain, and gone before it once the drain is past saturation
      const much = Math.min(1, Math.max(0.05, (over + 0.15) / 0.85)), a = 4 + 16 * much, b = over > 0.02 ? a * Math.max(0, 1 - vds / Math.max(0.05, m.vdsat)) : a * 0.3;
      const x = past ? R - (R - L) * Math.min(0.32, Math.max(0.04, (vds - m.vdsat) / (vds + 0.6))) : R;
      path('channel', `M${L} ${top}H${x}V${top + Math.max(1.5, b)}L${L} ${top + a}Z`, { 'fill-opacity': 0.35 + 0.6 * much });
      if (vds > 0.02 && m.idMa > 1e-6) for (let k = 0; k < 4; ++k) path('flow', `M${L + 16 + k * 44} ${top + 6}h16m-5 -3l5 3l-5 3`);
    }
    box(L, top - ox, R - L, ox, 'oxide'); box(L, top - ox - 50, R - L, 50, 'gate'); box(104, top - 56, 16, 56, 'metal'); box(450, top - 56, 16, 56, 'metal');
    text(112, top - 64, 'Source, 0 V'); text(458, top - 64, `Drain, ${vds.toFixed(2)} V`); text(285, top - ox - 20, `Gate, ${vgs.toFixed(2)} V`, 'on');
    text(112, top + 28, 'n', 'on'); text(458, top + 28, 'n', 'on'); text(285, 250, 'p, the body', 'on'); text(285, 285, 'Along the channel');
    const X = 660;
    text(X, 285, 'Across it');
    if (arch === 0) { box(X - 75, top, 150, 130, 'body'); box(X - 75, top - ox, 150, ox, 'oxide'); box(X - 75, top - ox - 50, 150, 50, 'gate'); box(X - 75, top, 150, 7, 'channel'); }
    else if (arch === 1) { box(X - 75, 210, 150, 50, 'body'); box(X - 60, 100, 120, 110, 'gate'); box(X - 18, 128, 36, 82, 'oxide'); box(X - 13, 133, 26, 127, 'channel'); }
    else {
      const n = arch === 3 ? 4 : 3;
      box(X - 75, 210, 150, 50, 'body'); box(X - 60, 84, 120, 126, 'gate');
      for (let k = 0; k < n; ++k) { const y = 96 + k * (108 / n); box(X - 45, y, 90, 20, 'oxide'); box(X - 40, y + 5, 80, 10, arch === 3 && k < 2 ? 'hole' : 'channel'); }
    }
    return g;
  }
  curves() {
    const c = this.is.curves, most = Math.max(1e-6, this.is.idMa * 1.1, ...c.output.flatMap((o) => o.y)) * 1.12, log = (v) => Math.log10(Math.max(1e-13, v * 1e-3));
    return [el('div', { class: 'pair delays' },
      this.plot('Current over the drain voltage', c.output.map((o, k) => ({ ...o, name: `gate ${o.vgs} V`, shade: 0.4 + 0.2 * k })), { x: [0, 1.5], y: [0, most], left: '0 V', right: '1.5 V', top: `${si(most * 1e-3, 2)}A`, dot: [Math.min(1.5, this.device.vds), this.is.idMa] }),
      this.plot('Over the gate voltage; each tenth up is ten times more', [{ x: c.transfer.x, y: c.transfer.y.map(log) }], { x: [-0.2, 1.5], y: [-12, -1], left: '-0.2 V', right: '1.5 V', top: '100 mA', bottom: '1 pA', mark: [Math.min(1.5, Math.max(-0.2, this.is.vth)), 'threshold'] }),
      this.plot('The gate\'s capacitance', [{ ...c.slow, name: 'slow' }, { ...c.fast, name: 'fast', dash: '5 4' }], { x: [-0.8, 1.5], y: [0, 1.1], left: '-0.8 V', right: '1.5 V', top: 'the oxide\'s' })),
      el('p', { class: 'about' }, 'The dot is where it is biased. In the second, the slope below the threshold is the swing: the steeper, the less leaks when it is off. In the third, the charge under the gate moves with a slow signal; a fast one leaves it behind.')];
  }
  bands() {
    const m = this.is, { vds, vgs } = this.device, n = 48, x = Array.from({ length: n + 1 }, (_, k) => k / n), psi = Math.min(1.3, Math.max(-0.6, m.psiS)), mid = x.map((u) => m.phiF - psi * Math.exp(-4.2 * u));
    const wall = Math.max(0.05, 0.72 - 0.62 * vgs - m.diblMvV * 1e-3 * vds), lost = m.diblMvV * 1e-3 * vds, soft = (u) => u * u * (3 - 2 * u), low = -Math.max(0.3, vds) - 0.15;
    const along = (h) => x.map((u) => (u < 0.3 ? 0 : u < 0.5 ? h * soft((u - 0.3) / 0.2) : u < 0.72 ? h - (h + vds) * soft((u - 0.5) / 0.22) : -vds)), near = (_, k) => x[k] > 0.3 && x[k] < 0.7;
    return [el('div', { class: 'pair delays' },
      this.plot('From the oxide into the body', [{ x, y: mid.map((v) => v + 0.56), name: 'free above' }, { x, y: mid, dash: '2 4', shade: 0.6 }, { x, y: mid.map((v) => v - 0.56), name: 'bound below' }, { x, y: x.map(() => 0), dash: '6 4', shade: 0.6, name: 'Fermi level', near: 0.34 }], { x: [0, 1], y: [-1.6, 1.6], left: 'oxide', right: 'deep in the body' }),
      this.plot('From source to drain: the wall the gate lowers', [{ x, y: along(wall) }, ...(lost > 0.005 ? [{ x: x.filter(near), y: along(wall + lost).filter(near), dash: '5 4', shade: 0.6 }] : [])], { x: [0, 1], y: [low, 0.95], left: 'source', right: 'drain' })),
      el('p', {}, el('b', {}, 'DIBL: '), `${m.diblMvV.toFixed(1)} mV/V. Swing: ${m.ssMvDec.toFixed(1)} mV.`),
      el('p', { class: 'about' }, `Electrons pass once the wall is low enough, and the gate should be the only one to lower it. Here the drain takes ${(1000 * lost).toFixed(0)} mV off it too${lost > 0.005 ? ', from the dashed height' : ''}. In a short transistor that is a leak the gate cannot close; a gate around the channel holds it better.`)];
  }
  made() {
    const s = this.step, { g, box } = this.picture(270, this.is.steps[s].title), at = (x, up, w, h, c) => box(20 + 720 * x, 250 - up, w <= 1 ? 720 * w : w, h, c);
    at(0, 64, 1, 64, 'body'); for (const x of [0, 0.45, 0.9]) at(x, 64, 0.1, 28, 'trench');
    if (s >= 1) { at(0.1, 64, 0.35, 50, 'p'); at(0.55, 64, 0.35, 50, 'nwell'); }
    if (s >= 2) for (const x of [0.22, 0.67]) at(x, 70, 0.11, 6, 'oxide');
    if (s >= 3) for (const x of [0.23, 0.68]) { at(x, 94, 0.09, 24, 'gate'); at(x - 0.02, 88, 0.02, 24, 'trench'); at(x + 0.09, 88, 0.02, 24, 'trench'); }
    if (s >= 4) { for (const x of [0.12, 0.33]) at(x, 64, 0.1, 18, 'n'); for (const x of [0.57, 0.78]) at(x, 64, 0.1, 18, 'hole'); }
    if (s >= 5) for (const x of [0.16, 0.37, 0.61, 0.82]) at(x, 116, 8, 52, 'metal');
    if (s >= 6) { for (const [x, w] of [[0.12, 0.14], [0.34, 0.33], [0.76, 0.14]]) at(x, 130, w, 14, 'copper'); at(0.48, 146, 8, 16, 'metal'); at(0.2, 162, 0.6, 16, 'copper'); at(0.26, 178, 10, 16, 'metal'); at(0.1, 198, 0.8, 20, 'copper'); }
    if (s >= 7) { at(0, 210, 1, 12, 'oxide'); g.append(svg('ellipse', { cx: 380, cy: 36, rx: 20, ry: 11, class: 'metal' })); }
    return [el('h3', {}, this.is.steps[s].title), g, el('p', {}, this.is.steps[s].about)];
  }
  whole() {
    const m = this.worth, n = m.scores, row = (name, value, score, about) => el('tr', {}, el('td', {}, name), el('td', { class: 'num' }, value), el('td', {}, el('span', { class: 'takes', style: `width:${Math.round(1.4 * score)}px` })), el('td', { class: 'about' }, about));
    return [el('p', {}, el('b', {}, 'Status: '), el('b', { class: /^Balanced/.test(m.bottleneck) ? 'pass' : 'fail' }, m.bottleneck)),
      el('table', {}, el('thead', {}, el('tr', {}, ['', '', 'Longer is better', ''].map((h) => el('th', {}, h)))), el('tbody', {},
        row('Speed', `${m.perfTops.toFixed(2)} TOPS`, n.speed, 'thousand billion small operations a second'), row('Power', `${m.powerW.toFixed(1)} W`, n.power, 'a phone bears some 5, a laptop some 20'),
        row('Die', `${m.areaMm2.toFixed(0)} mm²`, n.area, 'a larger one catches more defects'), row('Cost', `$${m.costUsd.toFixed(2)}`, n.cost, 'of one good die on a wafer'), row('Memory traffic', `${m.trafficUtilPct.toFixed(0)} %`, n.traffic, 'of what the memory can bring'))),
      el('p', { class: 'about' }, 'Rough figures, to see what holds what back: a faster unit gains nothing while it waits for its memory.')];
  }
}
