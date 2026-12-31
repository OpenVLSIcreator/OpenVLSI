// Waveforms: calculator expressions of one run, as the engine evaluates them, on one plot with two cursors.
import { look, tell } from './core.js';
import { color } from './canvas.js';
import { el, si } from './ui.js';

const HUES = ['#4f9cf0', '#e0a03c', '#5bb98b', '#d472c4', '#e5636a', '#48b8c8', '#a18bf0', '#9aa94a'];
const ticks = (a, b, n) => { const s = 10 ** Math.floor(Math.log10((b - a) / n)), d = [1, 2, 5, 10].map((k) => k * s).find((v) => (b - a) / v <= n) || s, out = []; for (let t = Math.ceil(a / d) * d; t <= b + d * 1e-6; t += d) out.push(Math.abs(t) < d * 1e-6 ? 0 : t); return out; };

export class WaveView {
  constructor({ run, title, expressions = [], marks = [], where = null, of = (net) => `VT(${net})`, shell = null, beside = null }) {
    this.where = where; this.of = of; this.shell = shell; this.net = null;  // of: a net's voltage in this run, as an expression
    this.beside = beside;  // {run, name, own}: a second run of the same, each curve of it dashed beside the first's, and what the first is called
    this.run = run; this.title = title; this.traces = []; this.cursors = []; this.marks = marks;
    this.canvas = el('canvas', { tabIndex: 0 });
    this.legend = el('div', { class: 'legend' });
    this.line = el('input', { placeholder: 'An expression: dB20(VF(out)), VT(out), riseTime(VT(out))', 'aria-label': 'Calculator', spellcheck: false, onkeydown: (e) => { if (e.key === 'Enter' && e.target.value.trim()) this.add(e.target.value.trim()); } });
    this.said = el('span', { class: 'said', role: 'status' });
    this.element = el('div', { class: 'editor waves' }, el('div', { class: 'toolbar' }, el('label', { class: 'calc' }, 'Calculator', this.line), el('button', { onclick: () => { this.view = null; this.redraw(); } }, 'Fit'), el('button', { onclick: () => { this.traces = []; this.view = null; this.legends(); this.redraw(); } }, 'Clear')),
      el('div', { class: 'surface' }, this.canvas), this.legend, el('div', { class: 'foot' }, this.said));
    new ResizeObserver(() => this.redraw()).observe(this.canvas.parentElement);
    this.listen();
    this.ready = (async () => { for (const e of expressions) await this.add(e); })();
  }
  close() {}
  // The net an expression reads a voltage of; and the one another view has lit, its curves in front
  netOf(t) { return t.expression.match(/\bV(?:T|F|S|DC|OP|N)?\(\s*"?\/?([^\s",()]+)/i)?.[1] ?? null; }
  light(what) { this.net = what?.net && what.library === this.where?.library && what.cell === this.where?.cell ? what.net.toLowerCase() : null; this.redraw(); }
  isLit(t) { return !!this.net && this.netOf(t)?.toLowerCase() === this.net; }
  shown() { this.redraw(); }
  async add(expression) {
    await this.addOf(expression, this.run, this.beside?.own);
    if (this.beside) await this.addOf(expression, this.beside.run, this.beside.name, true);
    tell('plots');
  }
  async addOf(expression, run, name = '', dashed = false) {
    try {
      const v = await look('wave_eval', { run, expression });
      if (v && Array.isArray(v.x)) {
        const y = v.y ?? v.re.map((re, k) => Math.hypot(re, v.im[k]));
        const same = this.traces.find((t) => t.expression === expression && t.run !== run);  // (one hue for the two)
        this.traces = this.traces.filter((t) => t.expression !== expression || t.run !== run);
        this.traces.push({ expression, run, name, dashed, x: v.x, y, hue: same?.hue ?? HUES[new Set(this.traces.map((t) => t.expression)).size % HUES.length] });
        this.view = null; this.said.textContent = '';
      } else this.said.textContent = `${dashed ? `${this.said.textContent}; ` : ''}${name ? `${name}: ` : ''}${expression} = ${typeof v === 'object' && v ? `${si(v.re)} ${v.im < 0 ? '-' : '+'} ${si(Math.abs(v.im))}j` : si(v, 6)}`;
    } catch (e) { this.said.textContent = `✗ ${e.message}`; }
    this.legends(); this.redraw();
  }
  legends() {
    const at = (t, x) => { let k = t.x.findIndex((v) => v >= x); if (k <= 0) k = 1; const f = (x - t.x[k - 1]) / (t.x[k] - t.x[k - 1] || 1); return t.y[k - 1] + f * (t.y[k] - t.y[k - 1]); };
    this.legend.replaceChildren(...this.traces.map((t) => el('span', {}, el('i', { style: `background:${t.hue}` }), this.where && this.netOf(t) ? el('button', { class: 'net', title: 'Shows this net in the schematic and the layout', onclick: () => { const what = { library: this.where.library, cell: this.where.cell, net: this.netOf(t) }; this.light(what); this.shell?.probe(what, this); } }, t.expression) : t.expression, t.name && el('small', {}, t.name), this.cursors.map((x, k) => el('b', {}, `${'AB'[k]} ${si(at(t, x))}`)), this.cursors.length === 2 && el('b', {}, `Δ ${si(at(t, this.cursors[1]) - at(t, this.cursors[0]))}`),
      el('button', { 'aria-label': `Remove ${t.expression}`, onclick: () => { this.traces = this.traces.filter((u) => u !== t); this.view = null; this.legends(); this.redraw(); } }, '×'))),
      ...(this.cursors.length ? [el('span', {}, this.cursors.map((x, k) => el('b', {}, `${'AB'[k]} at ${si(x, 5)}`)), this.cursors.length === 2 && el('b', {}, `Δ ${si(this.cursors[1] - this.cursors[0], 5)}`))] : []));
  }
  frame() {
    const xs = this.traces.map((t) => [t.x[0], t.x.at(-1)]), ys = this.traces.map((t) => t.y.reduce(([a, b], v) => [Math.min(a, v), Math.max(b, v)], [Infinity, -Infinity]));
    let [x0, x1, y0, y1] = [Math.min(...xs.map((v) => v[0])), Math.max(...xs.map((v) => v[1])), Math.min(...ys.map((v) => v[0])), Math.max(...ys.map((v) => v[1]))];
    if (!this.traces.length) [x0, x1, y0, y1] = [0, 1, 0, 1];
    if (y1 - y0 < 1e-12 * Math.max(1, Math.abs(y1))) { y0 -= 0.5 * (Math.abs(y0) || 1); y1 += 0.5 * (Math.abs(y1) || 1); } else { const m = 0.06 * (y1 - y0); y0 -= m; y1 += m; }
    this.log = this.traces.some((t) => /V[FH]?F|freq|SP\(|VN/.test(t.expression) || (t.x[0] > 0 && t.x.at(-1) / t.x[0] > 50));
    return { x0, x1, y0, y1 };
  }
  get scale() {
    const v = this.view ??= this.frame(), w = this.canvas.clientWidth, h = this.canvas.clientHeight, l = 64, r = w - 14, t = 12, b = h - 28;
    const f = this.log ? Math.log10 : (x) => x, X0 = f(v.x0), X1 = f(v.x1);
    return { v, l, r, t, b, px: (x) => l + (f(x) - X0) / (X1 - X0) * (r - l), py: (y) => b - (y - v.y0) / (v.y1 - v.y0) * (b - t), ux: (p) => { const u = X0 + (p - l) / (r - l) * (X1 - X0); return this.log ? 10 ** u : u; }, uy: (p) => v.y0 + (b - p) / (b - t) * (v.y1 - v.y0) };
  }
  redraw() {
    if (this.waiting) return;
    this.waiting = true;
    requestAnimationFrame(() => {
      this.waiting = false;
      const c = this.canvas, r = devicePixelRatio || 1, w = c.clientWidth, h = c.clientHeight;
      if (!w || !h) return;
      c.width = w * r; c.height = h * r;
      const g = c.getContext('2d'), s = this.scale;
      g.setTransform(r, 0, 0, r, 0, 0); g.fillStyle = color('canvas'); g.fillRect(0, 0, w, h);
      g.font = '11px ui-monospace, Menlo, Consolas, monospace'; g.lineWidth = 1; g.strokeStyle = color('grid'); g.fillStyle = color('muted');
      const xt = this.log ? Array.from({ length: Math.floor(Math.log10(s.v.x1) + 1e-9) - Math.ceil(Math.log10(s.v.x0) - 1e-9) + 1 }, (_, k) => 10 ** (Math.ceil(Math.log10(s.v.x0) - 1e-9) + k)) : ticks(s.v.x0, s.v.x1, Math.max(2, (s.r - s.l) / 90));
      g.textAlign = 'center'; g.textBaseline = 'top';
      for (const x of xt) { const p = s.px(x); g.beginPath(); g.moveTo(p, s.t); g.lineTo(p, s.b); g.stroke(); g.fillText(si(x), p, s.b + 7); }
      g.textAlign = 'right'; g.textBaseline = 'middle';
      for (const y of ticks(s.v.y0, s.v.y1, Math.max(2, (s.b - s.t) / 42))) { const p = s.py(y); g.beginPath(); g.moveTo(s.l, p); g.lineTo(s.r, p); g.stroke(); g.fillText(si(y), s.l - 7, p); }
      g.save(); g.beginPath(); g.rect(s.l, s.t, s.r - s.l, s.b - s.t); g.clip();
      const some = this.traces.some((t) => this.isLit(t));
      for (const t of this.traces) {
        g.globalAlpha = some && !this.isLit(t) ? 0.3 : 1;
        g.strokeStyle = t.hue; g.lineWidth = some && this.isLit(t) ? 3 : 1.75; g.setLineDash(t.dashed ? [7, 5] : []); g.lineJoin = 'round'; g.beginPath();
        // at most one low and one high a pixel: a million points draw as fast as a thousand
        let col = -1, lo = 0, hi = 0;
        const flush = () => { if (col >= 0) { g.lineTo(col, lo); if (hi !== lo) g.lineTo(col, hi); } };
        const many = t.x.length > 4 * (s.r - s.l);
        for (let k = 0; k < t.x.length; ++k) {
          const x = s.px(t.x[k]), y = s.py(t.y[k]);
          if (!many) { k ? g.lineTo(x, y) : g.moveTo(x, y); continue; }
          const p = Math.round(x);
          if (p !== col) { flush(); col = p; lo = hi = y; } else { lo = Math.min(lo, y); hi = Math.max(hi, y); }
        }
        if (many) flush();
        g.stroke();
      }
      g.globalAlpha = 1; g.setLineDash([]);
      this.cursors.forEach((x, k) => { const p = s.px(x); g.strokeStyle = g.fillStyle = color('via'); g.lineWidth = 1; g.setLineDash(k ? [5, 3] : []); g.beginPath(); g.moveTo(p, s.t); g.lineTo(p, s.b); g.stroke(); g.setLineDash([]); g.textAlign = 'left'; g.fillText('AB'[k], p + 4, s.t + 8); });
      for (const m of this.marks) { const p = s.px(m); g.strokeStyle = color('warn'); g.setLineDash([2, 3]); g.beginPath(); g.moveTo(p, s.t); g.lineTo(p, s.b); g.stroke(); g.setLineDash([]); }
      g.restore();
      if (!this.traces.length) { g.fillStyle = color('muted'); g.textAlign = 'center'; g.font = '13px system-ui, sans-serif'; g.fillText('Type an expression above to plot it', w / 2, h / 2); }
    });
  }
  listen() {
    const c = this.canvas;
    c.addEventListener('pointerdown', (e) => {
      const s = this.scale, x = s.ux(e.offsetX);
      if (!this.traces.length || e.offsetX < s.l) return;
      if (e.shiftKey && this.cursors.length) this.cursors[1] = x; else this.cursors[0] = x;
      this.legends(); this.redraw();
    });
    c.addEventListener('wheel', (e) => {
      e.preventDefault();
      const s = this.scale, by = Math.exp(e.deltaY * 0.002), f = this.log ? Math.log10 : (x) => x, back = this.log ? (x) => 10 ** x : (x) => x;
      if (e.shiftKey) { const y = s.uy(e.offsetY); this.view = { ...s.v, y0: y - (y - s.v.y0) * by, y1: y + (s.v.y1 - y) * by }; } else { const x = f(s.ux(e.offsetX)); this.view = { ...s.v, x0: back(x - (x - f(s.v.x0)) * by), x1: back(x + (f(s.v.x1) - x) * by) }; }
      this.redraw();
    }, { passive: false });
  }
}
