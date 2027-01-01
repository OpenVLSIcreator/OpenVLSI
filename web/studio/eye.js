// A fast link to try: every bit laid over the others is its eye, and what the wiring adds closes it. The formulas are the engine's (sim/channel_eye).
import { Bench } from './bench.js';
import { look } from './core.js';
import { el, svg } from './ui.js';

const SLIDES = [['bitRateGbps', 'Speed', 0.5, 32, 0.5, 'Gb/s'], ['lossDb', 'Lost in the channel', 0.5, 20, 0.5, 'dB'], ['pexCapFf', 'Capacitance of the wiring', 0, 1000, 10, 'fF'], ['pexResOhm', 'Resistance of the wiring', 0, 100, 1, 'Ω'], ['crosstalkPct', 'From the neighbour', 0, 30, 1, '%'], ['zLoadOhm', 'Load', 20, 120, 1, 'Ω']];

export class EyeView extends Bench {
  constructor(shell) {
    const link = { bitRateGbps: 4, lossDb: 3.5, pexCapFf: 180, pexResOhm: 18, crosstalkPct: 4, zLoadOhm: 55, enablePostRc: true };
    super(shell, 'eye', [link], ['The eye', 'Before and after', 'Along the line', 'What comes back']);
  }
  trial() { return this.is && { ...this.is, waves: undefined, along_ohm: undefined, s11: undefined, s21_db: undefined, ghz: undefined, open: true, tab: this.tab }; }
  async solve() { this.is = await look('channel_eye', this.of[0]); }
  controls() { return this.slides(this.of[0], SLIDES); }
  pages() { return [() => this.eye(), () => this.waves(), () => this.along(), () => this.back()]; }
  facts() {
    const m = this.is, mv = (v) => `${v.toFixed(0)} mV`, ps = (v) => `${v.toFixed(1)} ps`;
    return el('table', {}, el('tbody', {},
      this.row('Open by', `${mv(m.postEyeHeightMv)}, ${ps(m.postEyeWidthPs)}`, `of ${mv(1000)} and the ${ps(m.uiPs)} a bit lasts; without the wiring ${mv(m.preEyeHeightMv)}, ${ps(m.preEyeWidthPs)}`),
      this.row('Jitter', ps(m.postTiePpPs), 'how far its edges move about, from the earliest to the latest'), this.row('Later by', ps(m.delayDeltaPs), 'for the wiring\'s resistance and capacitance'),
      this.row('In the mask', String(m.postMaskHits), m.postMaskHits ? 'times a wave enters the middle, where a receiver could read it wrong' : 'no wave enters the middle, where a receiver reads')));
  }
  // Two bits wide, every pair of them laid over the others
  eye() {
    const { waves: w, uiPs } = this.is, W = 760, H = 320, n = 32, y = (v) => H - 34 - (v + 0.15) / 1.3 * (H - 60), g = svg('svg', { viewBox: `0 0 ${W} ${H}`, class: 'cut eye', role: 'img', 'aria-label': 'Eye diagram' });
    const text = (px, py, t, a = 'start') => { const e = svg('text', { x: px, y: py, 'text-anchor': a }); e.textContent = t; g.append(e); };
    for (const [key, name] of [['before', 'before'], ['after', 'after']]) for (let k = 8 * n + Math.round(this.is.postClockPs / uiPs * n); k + 2 * n < w[key].length; k += n) g.append(svg('path', { class: name, d: w[key].slice(k, k + 2 * n + 1).map((v, i) => `${i ? 'L' : 'M'}${(20 + i / (2 * n) * (W - 40)).toFixed(1)} ${y(v).toFixed(1)}`).join('') }));
    text(20, H - 10, '0'); text(W / 2, H - 10, `${uiPs.toFixed(0)} ps, a bit`, 'middle'); text(W - 20, H - 10, `${(2 * uiPs).toFixed(0)} ps`, 'end'); text(24, 16, '1 V'); text(24, H - 40, '0 V');
    return [g, el('p', { class: 'key' }, el('span', { class: 'before' }, 'without the wiring'), el('span', { class: 'after' }, 'with it')), this.facts(),
      el('p', { class: 'about' }, 'The receiver looks once in the middle of each bit. The wider and higher the eye, the surer it reads a one as a one. More speed, more loss and more capacitance each close it.')];
  }
  waves() {
    const { time_ps: x, before, after } = this.is.waves, n = 32 * 16, cut = (v) => v.slice(0, n);
    return [el('div', { class: 'delays' }, this.plot('The first sixteen bits', [{ x: cut(x), y: cut(before), dash: '5 4', shade: 0.6 }, { x: cut(x), y: cut(after) }], { x: [0, x[n - 1]], y: [-0.15, 1.15], left: '0', right: `${(x[n - 1] / 1000).toFixed(1)} ns`, top: '1 V', wide: 720, high: 260 })),
      this.facts(), el('p', { class: 'about' }, 'Dashed: without the wiring. A lone one between zeros suffers most: the line has not reached its level when it is called back.')];
  }
  along() {
    const ohm = this.is.along_ohm, x = ohm.map((_, k) => k), w = this.is.waves, n = 32 * 16, most = Math.max(20, ...w.crosstalk_mv.map(Math.abs));
    return [el('div', { class: 'pair delays' },
      this.plot('Its impedance, from end to end', [{ x, y: ohm }], { x: [0, x.length - 1], y: [Math.min(...ohm) - 8, Math.max(...ohm) + 8], left: 'the driver', right: 'the load', top: `${(Math.max(...ohm) + 8).toFixed(0)} Ω` }),
      this.plot('What the neighbour puts on it', [{ x: w.time_ps.slice(0, n), y: w.crosstalk_mv.slice(0, n) }], { x: [0, w.time_ps[n - 1]], y: [-most, most], left: '0', right: `${(w.time_ps[n - 1] / 1000).toFixed(1)} ns`, top: `${most.toFixed(0)} mV` })),
      el('p', { class: 'about' }, 'Where the impedance changes, a part of the signal turns back. Capacitance is a dip, resistance a hill, and a load that does not fit a step at the end.')];
  }
  back() {
    const { s11, s21_db: db, ghz } = this.is, R = 130, at = ([x, y]) => `${(150 + R * x).toFixed(1)} ${(150 - R * y).toFixed(1)}`, g = svg('svg', { viewBox: '0 0 300 318', width: 300, height: 318, class: 'ways', role: 'img', 'aria-label': 'Smith chart' });
    g.append(svg('path', { d: `M20 150H280` }));
    for (const r of [0, 0.5, 1, 2]) g.append(svg('ellipse', { class: 'grid', cx: 150 + R * r / (1 + r), cy: 150, rx: R / (1 + r), ry: R / (1 + r) }));
    g.append(svg('path', { class: 'line', d: s11.map((z, k) => `${k ? 'L' : 'M'}${at(z)}`).join('') })); const [cx, cy] = at(s11[0]).split(' '); g.append(svg('circle', { class: 'here', cx, cy, r: 4 }));
    const e = svg('text', { x: 20, y: 310 }); e.textContent = `From ${ghz[0].toFixed(1)} GHz, the dot, to ${ghz.at(-1).toFixed(1)} GHz`; g.append(e);
    return [el('div', { class: 'pair delays' }, g, this.plot('What gets through', [{ x: ghz, y: db }], { x: [ghz[0], ghz.at(-1)], y: [-30, 0], left: `${ghz[0].toFixed(1)} GHz`, right: `${ghz.at(-1).toFixed(1)} GHz`, top: '0 dB, all of it', bottom: '-30 dB' })),
      el('p', { class: 'about' }, 'The Smith chart: in its middle nothing comes back, on its rim all does. Capacitance pulls the line into the lower half, further the faster the signal.')];
  }
}
