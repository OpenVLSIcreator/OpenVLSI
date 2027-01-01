// A drawing surface: pan (drag with the middle or right button, two fingers, arrows), zoom about the pointer, y up as in the database.
import { el } from './ui.js';

export class Surface {
  constructor({ draw, moved, closest = Infinity }) {
    this.closest = closest;  // the scale a small drawing is fitted at, at most
    this.canvas = el('canvas', { tabIndex: 0 });
    this.box = el('div', { class: 'surface' }, this.canvas);
    this.x = 0; this.y = 0; this.scale = 0.2; this.fitTo = null;  // pixels per unit; x, y in the middle
    this.paint = draw; this.moved = moved ?? (() => {}); this.waiting = false;
    // Its area changes, as when the panel opens beside it: a drawing just fitted is fitted again, any other stays where it is under the pointer
    let had = null;
    new ResizeObserver(() => { const now = [this.w, this.h]; if (this.fitTo) this.fit(this.fitTo); else if (had?.[0] && now[0]) { this.x += (now[0] - had[0]) / 2 / this.scale; this.y -= (now[1] - had[1]) / 2 / this.scale; } had = now; this.redraw(); }).observe(this.box);
    const c = this.canvas;
    c.addEventListener('wheel', (e) => {
      e.preventDefault();
      this.fitTo = null;
      if (e.ctrlKey || e.deltaMode || (Math.abs(e.deltaY) >= 40 && !e.deltaX)) this.zoom(Math.exp(-e.deltaY * (e.ctrlKey ? 0.01 : 0.002)), e);
      else { this.x += e.deltaX / this.scale; this.y -= e.deltaY / this.scale; }
      this.redraw();
    }, { passive: false });
    c.addEventListener('pointerdown', (e) => {
      c.focus(); this.fitTo = null;
      if (e.button !== 1 && !(e.button === 0 && e.altKey)) return;
      e.preventDefault();
      c.setPointerCapture(e.pointerId);
      this.pan = [e.clientX, e.clientY];
    });
    c.addEventListener('pointermove', (e) => {
      if (!this.pan) return;
      this.fitTo = null;
      this.x -= (e.clientX - this.pan[0]) / this.scale; this.y += (e.clientY - this.pan[1]) / this.scale;
      this.pan = [e.clientX, e.clientY];
      this.redraw();
    });
    for (const n of ['pointerup', 'pointercancel']) c.addEventListener(n, () => { this.pan = null; });
    c.addEventListener('auxclick', (e) => e.preventDefault());
  }
  get w() { return this.canvas.clientWidth; }
  get h() { return this.canvas.clientHeight; }
  world(e) { const r = this.canvas.getBoundingClientRect(); return [this.x + (e.clientX - r.left - r.width / 2) / this.scale, this.y - (e.clientY - r.top - r.height / 2) / this.scale]; }
  px(x) { return (x - this.x) * this.scale + this.w / 2; }
  py(y) { return this.h / 2 - (y - this.y) * this.scale; }
  zoom(by, e) {
    this.fitTo = null;
    const at = e ? this.world(e) : [this.x, this.y], s = Math.min(1e4, Math.max(1e-7, this.scale * by));
    this.x = at[0] - (at[0] - this.x) * this.scale / s; this.y = at[1] - (at[1] - this.y) * this.scale / s;
    this.scale = s;
    this.redraw();
  }
  fit(box, margin = 0.86) {
    const [x0, y0, x1, y1] = box, w = Math.max(x1 - x0, 1e-9), h = Math.max(y1 - y0, 1e-9);
    this.fitTo = box;
    this.x = (x0 + x1) / 2; this.y = (y0 + y1) / 2;
    if (this.w && this.h) this.scale = Math.min(this.closest, margin * Math.min(this.w / w, this.h / h));
    this.redraw();
  }
  redraw() {
    if (this.waiting) return;
    this.waiting = true;
    requestAnimationFrame(() => {
      this.waiting = false;
      const r = devicePixelRatio || 1, W = Math.round(this.w * r), H = Math.round(this.h * r);
      if (!W || !H) return;
      if (this.canvas.width !== W || this.canvas.height !== H) { this.canvas.width = W; this.canvas.height = H; }
      this.paint(this, r);
      this.moved(this);
    });
  }
}

export const color = (name) => getComputedStyle(document.documentElement).getPropertyValue(`--${name}`).trim();
export const roles = () => ['grid', 'device', 'pin', 'wire', 'label', 'annotate', 'marker', 'via', 'preview', 'mark0', 'mark1', 'mark2', 'mark3', 'mark4', 'mark5'].map(color);
