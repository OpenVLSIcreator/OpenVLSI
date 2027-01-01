// A digital design's testbench, run by Icarus Verilog beside the engine (web/icarus): did it pass, what it said, and every signal it recorded.
import { call, look } from './core.js';
import { color } from './canvas.js';
import { el, si } from './ui.js';

// The testbench's own module: the one no other in its text places
export function benchOf(text) {
  const bare = text.replace(/\/\/.*$|\/\*[^]*?\*\//gm, ''), names = [...bare.matchAll(/\bmodule\s+(\w+)/g)].map((m) => m[1]);
  return names.find((n) => !new RegExp(`(?<!module\\s+)\\b${n}\\s+(#\\s*\\(|\\w+\\s*\\()`).test(bare)) ?? names[0];
}
export async function test(design) {
  const testbench = design.testbenches ?? [];
  if (!testbench.length) throw new Error('This design has no testbench yet: Run the testbench, beside its source, writes a first one');
  const top = benchOf(await look('rtl_read', { file: testbench[0] })), r = await call('test_run', { name: `${design.design}_rtl`, testbench, top, level: 'rtl', verilog: design.verilog });
  const log = (await look('test_status', { run: r.run })).log_tail ?? '';
  return { ...r, log: r.passed ? log.replace(/^(\/work\/testing\/\S+: warning: |VCD info: ).*\n?/gm, '') : log };  // (a process's memory model has warnings of its own, and every run says where it records)
}

const LANE = 26, NAMES = 210, HEAD = 24;
export class TestView {
  constructor(run, shell) {
    this.shell = shell; this.lanes = []; this.from = 0; this.to = 1; this.cursor = null;
    this.canvas = el('canvas', { tabIndex: 0, 'aria-label': 'Signals over time' });
    this.list = el('div', { class: 'layers signals', 'aria-label': 'Signals' });
    this.verdict = el('b', {}); this.said = el('span', { class: 'said', role: 'status' }); this.log = el('pre', { class: 'log' });
    this.element = el('div', { class: 'editor' }, el('div', { class: 'toolbar' }, this.verdict, el('button', { onclick: () => { this.from = 0; this.to = this.end; this.draw(); } }, 'Fit'), el('button', { onclick: () => this.zoom(0.5) }, 'Zoom in'), el('button', { onclick: () => this.zoom(2) }, 'Zoom out'), el('span', { class: 'about' }, 'A click sets the cursor; the wheel zooms, a drag moves')),
      el('div', { class: 'split' }, el('div', { class: 'surface' }, this.canvas), this.list), this.log, el('div', { class: 'foot' }, this.said));
    new ResizeObserver(() => this.draw()).observe(this.canvas.parentElement);
    this.listen();
    this.ready = this.load(run);
  }
  close() {}
  shown() { this.draw(); this.shell.panel(null); }
  async load(run) {
    this.run = run;
    this.verdict.textContent = run.passed ? 'Passed' : 'Failed'; this.verdict.className = run.passed ? 'pass' : 'fail';
    this.log.textContent = [run.passed ? '' : run.error, run.log].filter(Boolean).join('\n');
    const all = await look('test_signals', { run: run.run }).catch(() => ({ signals: [] })), before = new Set(this.lanes.map((l) => l.name));
    this.unit = all.seconds_per_unit;
    // Those of the testbench first, then those inside the design that are not its ports over again
    const depth = (n) => n.split('.').length, seen = new Set();
    this.signals = all.signals.toSorted((a, b) => depth(a.name) - depth(b.name));
    const first = this.signals.filter((s) => { const last = s.name.split('.').pop(); return s.width <= 64 && !seen.has(last) && seen.add(last); }).slice(0, 24).map((s) => s.name);
    const shown = this.signals.filter((s) => (before.size ? before.has(s.name) : first.includes(s.name)));
    this.lanes = await Promise.all(shown.map((s) => this.lane(s)));
    this.end = Math.max(1, ...this.lanes.map((l) => l.end)); this.from = 0; this.to = this.end;
    this.list.replaceChildren(...this.signals.map((s) => el('label', { class: 'layer' }, el('input', { type: 'checkbox', checked: shown.includes(s), onchange: async (e) => {
      if (e.target.checked) this.lanes.push(await this.lane(s)); else this.lanes = this.lanes.filter((l) => l.name !== s.name);
      this.draw();
    } }), el('span', {}, s.name.split('.').slice(1).join('.') || s.name), el('small', {}, s.width > 1 ? String(s.width) : ''))));
    this.draw();
  }
  // ponytail: the engine reads the recording anew for each signal, and gives the first 20,000 changes; one reading for all, once recordings are of many megabytes
  async lane(s) { const v = await look('test_value', { run: this.run.run, signal: s.name, changes: 20000 }); return { ...s, end: v.end, count: v.count, changes: v.changes }; }
  at(lane, t) { let a = 0, b = lane.changes.length; while (a < b) { const m = (a + b) >> 1; if (lane.changes[m][0] <= t) a = m + 1; else b = m; } return a ? lane.changes[a - 1][1] : 'x'; }
  zoom(by, about = this.cursor ?? (this.from + this.to) / 2) { const w = Math.min(this.end * 1.02, Math.max(4, (this.to - this.from) * by)), k = (about - this.from) / (this.to - this.from); this.from = Math.max(0, about - k * w); this.to = this.from + w; this.draw(); }
  time(x) { return this.from + (x - NAMES) / (this.canvas.clientWidth - NAMES) * (this.to - this.from); }
  listen() {
    const c = this.canvas; let down = null;
    c.addEventListener('wheel', (e) => { e.preventDefault(); if (e.shiftKey || Math.abs(e.deltaX) > Math.abs(e.deltaY)) this.move((e.deltaX || e.deltaY) / (c.clientWidth - NAMES)); else this.zoom(1.0025 ** e.deltaY, this.time(e.offsetX)); }, { passive: false });
    c.addEventListener('pointerdown', (e) => { down = { x: e.offsetX, from: this.from, moved: false }; c.setPointerCapture(e.pointerId); });
    c.addEventListener('pointermove', (e) => { if (!down) return; const d = e.offsetX - down.x; if (Math.abs(d) > 3) down.moved = true; if (down.moved) { const w = this.to - this.from; this.from = Math.max(0, down.from - d / (c.clientWidth - NAMES) * w); this.to = this.from + w; this.draw(); } });
    c.addEventListener('pointerup', (e) => { if (down && !down.moved && e.offsetX > NAMES) { this.cursor = Math.round(this.time(e.offsetX)); this.draw(); } down = null; });
    c.addEventListener('keydown', (e) => { const by = { ArrowLeft: () => this.move(-0.1), ArrowRight: () => this.move(0.1), '[': () => this.zoom(2), ']': () => this.zoom(0.5), f: () => { this.from = 0; this.to = this.end; this.draw(); } }[e.key]; if (by) { e.preventDefault(); by(); } });
  }
  move(part) { const w = this.to - this.from; this.from = Math.max(0, this.from + part * w); this.to = this.from + w; this.draw(); }
  draw() {
    const c = this.canvas, r = devicePixelRatio || 1, w = c.parentElement?.clientWidth, h = c.parentElement?.clientHeight;
    if (!w || !h) return;
    c.width = w * r; c.height = h * r;
    const g = c.getContext('2d'), x = (t) => NAMES + (t - this.from) / (this.to - this.from) * (w - NAMES), mono = '12px ui-monospace, Menlo, monospace';
    g.setTransform(r, 0, 0, r, 0, 0); g.fillStyle = color('canvas'); g.fillRect(0, 0, w, h); g.font = mono; g.textBaseline = 'middle';
    if (!this.lanes.length) { g.fillStyle = color('muted'); g.fillText('Nothing was recorded', 16, 24); return; }
    const each = 10 ** Math.floor(Math.log10((this.to - this.from) / 5)), step = [1, 2, 5, 10].map((k) => k * each).find((s) => (this.to - this.from) / s <= Math.max(2, (w - NAMES) / 110)) ?? each * 10;
    for (let t = Math.ceil(this.from / step) * step; t <= this.to; t += step) { g.strokeStyle = color('grid'); g.beginPath(); g.moveTo(x(t), HEAD); g.lineTo(x(t), h); g.stroke(); g.fillStyle = color('muted'); g.fillText(`${si(t * this.unit)}s`, x(t) + 4, HEAD / 2); }
    this.lanes.forEach((l, k) => {
      const y = HEAD + k * LANE, top = y + 5, low = y + LANE - 5, of = (v) => (/x/i.test(v) ? 'fail' : /z/i.test(v) ? 'warn' : 'wire');
      if (y > h) return;
      g.save(); g.beginPath(); g.rect(NAMES, y, w - NAMES, LANE); g.clip(); g.lineWidth = 1.25;
      let a = 0, b = l.changes.length; while (a < b) { const m = (a + b) >> 1; if (l.changes[m][0] <= this.from) a = m + 1; else b = m; }
      let last = -1;
      for (let n = Math.max(0, a - 1); n < l.changes.length && l.changes[n][0] <= this.to; ++n) {
        const [t, v] = l.changes[n], x0 = Math.max(NAMES - 2, x(t)), x1 = Math.min(w + 2, x(l.changes[n + 1]?.[0] ?? this.end));
        g.strokeStyle = g.fillStyle = color(of(v));
        if (x1 - x0 < 0.5 && x0 - last < 0.5) continue;  // finer than a pixel: the one before it stands for it
        last = x0;
        g.beginPath();
        if (l.width === 1 && /[01]/.test(v)) { const at = v === '1' ? top : low; g.moveTo(x0, n ? (v === '1' ? low : top) : at); g.lineTo(x0, at); g.lineTo(x1, at); }
        else if (l.width === 1) { g.moveTo(x0, (top + low) / 2); g.lineTo(x1, (top + low) / 2); }
        else { const e = Math.min(3, (x1 - x0) / 2); g.moveTo(x0, (top + low) / 2); g.lineTo(x0 + e, top); g.lineTo(x1 - e, top); g.lineTo(x1, (top + low) / 2); g.lineTo(x1 - e, low); g.lineTo(x0 + e, low); g.closePath(); if (g.measureText(v).width < x1 - x0 - 8) { g.fillStyle = color('ink'); g.fillText(v, x0 + 6, (top + low) / 2 + 0.5); } }
        g.stroke();
      }
      g.restore();
      const now = this.cursor === null ? '' : this.at(l, this.cursor), wide = g.measureText(now).width;
      g.fillStyle = color('ink'); g.save(); g.beginPath(); g.rect(0, y, NAMES - wide - 18, LANE); g.clip(); g.fillText(l.name.split('.').slice(1).join('.') || l.name, 10, y + LANE / 2); g.restore();
      g.fillStyle = color('via'); g.fillText(now, NAMES - wide - 8, y + LANE / 2);
    });
    if (this.cursor !== null && this.cursor >= this.from && this.cursor <= this.to) { g.strokeStyle = color('via'); g.lineWidth = 1; g.beginPath(); g.moveTo(x(this.cursor), 0); g.lineTo(x(this.cursor), h); g.stroke(); }
    const cut = this.lanes.filter((l) => l.count > l.changes.length);
    this.said.textContent = [this.cursor === null ? `${this.lanes.length} of ${this.signals.length} signals, ${si(this.end * this.unit)}s` : `at ${si(this.cursor * this.unit, 6)}s`, cut.length && `${cut[0].name} has ${cut[0].count} changes, the first ${cut[0].changes.length} are shown`].filter(Boolean).join('; ');
  }
}
