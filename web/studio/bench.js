// What to try things on is made of: sliders at the left, tabs above, and pictures that follow. device.js and eye.js are made on it.
import { tell } from './core.js';
import { el, svg } from './ui.js';

export class Bench {
  // what: its name to the lessons (lessons.js); of: the objects whose values are set; tabs: their titles
  constructor(shell, what, of, tabs) {
    this.shell = shell; this.what = what; this.of = of; this.tabs = tabs; this.tab = 0;
    this.bar = el('div', { class: 'toolbar', role: 'tablist' }); this.body = el('div', { class: 'sheet device' });
    this.element = el('div', { class: 'editor' }, this.bar, this.body);
    this.ready = this.work();
  }
  close() { tell('plots'); }
  shown() { this.shell.panel(null); }
  // What a lesson sets
  set(a) {
    for (const o of this.of) for (const k of Object.keys(o)) if (a[k] !== undefined) o[k] = a[k];
    this.tab = a.tab ?? this.tab; this.held = null;
    return this.work();
  }
  async work() { await this.solve(); this.draw(); tell('plots'); }
  async moved() {  // one look at a time, and the last always
    if (this.busy) { this.again = true; return; }
    this.busy = true;
    try { do { this.again = false; await this.work(); } while (this.again); } finally { this.busy = false; }
  }
  slides(of, list) {
    return list.map(([key, name, least, most, step, unit]) => {
      const said = el('output', {}), show = () => { said.textContent = `${Number(of[key].toFixed(2))} ${unit}`; };
      const input = el('input', { type: 'range', min: Math.min(least, of[key]), max: Math.max(most, of[key]), step, value: of[key], 'aria-label': name, oninput: (e) => { of[key] = +e.target.value; show(); this.moved(); } });
      show();
      return el('label', { class: 'slide' }, el('span', {}, name), input, said);
    });
  }
  choice(of, key, names, label) {
    return el('label', { class: 'slide' }, el('span', {}, label), el('select', { 'aria-label': label, onchange: (e) => { of[key] = +e.target.value; this.moved(); } }, names.map((t, k) => el('option', { value: k, selected: k === of[key] }, t))), el('span', {}));
  }
  draw() {
    this.bar.replaceChildren(...this.tabs.map((t, k) => el('button', { role: 'tab', 'aria-selected': String(k === this.tab), onclick: () => { this.tab = k; this.draw(); tell('plots'); } }, t)));
    if (this.held !== this.tab) {  // (the sliders stay as they are while one is being moved)
      this.held = this.tab; this.view = el('div', { class: 'seen' });
      this.body.replaceChildren(el('div', { class: 'knobs' }, ...this.controls()), this.view);
    }
    this.view.replaceChildren(...this.pages()[this.tab]());
  }
  row(name, value, about) { return el('tr', {}, el('td', {}, name), el('td', { class: 'num' }, value), el('td', { class: 'about' }, about)); }
  // Lines over an axis: {x, y, name, dash, shade, near: where along x its name stands}
  plot(title, lines, { x: [x0, x1], y: [y0, y1], left, right, top, bottom, mark, dot, wide = 330, high = 230 }) {
    const W = wide, H = high, [l, r, t, b] = [12, 10, 28, 28], X = (v) => l + (v - x0) / (x1 - x0) * (W - l - r), Y = (v) => H - b - (Math.min(y1, Math.max(y0, v)) - y0) / (y1 - y0) * (H - t - b);
    const g = svg('svg', { viewBox: `0 0 ${W} ${H}`, width: W, height: H, class: 'ways', role: 'img', 'aria-label': title }, svg('path', { d: `M${l} ${t}V${H - b}H${W - r}` }));
    const text = (x, y, s, a = 'start', c = '') => { if (!s) return; const e = svg('text', { x, y, 'text-anchor': a, class: c }); e.textContent = s; g.append(e); };
    text(l, 13, title, 'start', 'title'); text(l + 4, t + 9, top); text(l, H - 10, left); text(W - r, H - 10, right, 'end'); text(l + 4, H - b - 5, bottom);
    for (const { x, y, name, dash, shade = 1, near } of lines) {
      g.append(svg('path', { class: 'line', 'stroke-opacity': shade, 'stroke-dasharray': dash ?? 'none', d: x.map((v, k) => `${k ? 'L' : 'M'}${X(v).toFixed(1)} ${Y(y[k]).toFixed(1)}`).join('') }));
      text(near === undefined ? W - r - 3 : X(near), Y(y.at(-1)) - 5, name, near === undefined ? 'end' : 'start');
    }
    if (mark) { g.append(svg('path', { class: 'mark', d: `M${X(mark[0])} ${t}V${H - b}` })); text(X(mark[0]) + 4, t + 22, mark[1]); }
    if (dot) g.append(svg('circle', { class: 'here', cx: X(dot[0]), cy: Y(dot[1]), r: 5 }));
    return g;
  }
}
