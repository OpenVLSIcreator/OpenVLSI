// The layout viewer and editor. The triangles come from the desktop's own flattener (layout/flatten) and go straight to the graphics card, a buffer a layer,
// so a chip of a million shapes pans as a cell does. Edits are the desktop's layout commands.
import { ask, call, look, on } from './core.js';
import { Surface, color } from './canvas.js';
import { commandDialog, dialog, el, menu, save, si } from './ui.js';
import { ShipView } from './ship.js';
import { Solid } from './solid.js';
import { WaveView } from './waves.js';

const VERT = `#version 300 es
in vec2 p; uniform vec2 at, zoom; void main() { gl_Position = vec4((p - at) * zoom, 0., 1.); }`;
const FRAG = `#version 300 es
precision mediump float; uniform vec4 paint; out vec4 o; void main() { o = vec4(paint.rgb * paint.a, paint.a); }`;
const rgb = (hex) => { const n = parseInt((hex || '#888888').slice(1), 16); return [(n >> 16) / 255, ((n >> 8) & 255) / 255, (n & 255) / 255]; };

let clipboard = null;  // what was copied, for any layout

export class LayoutView {
  constructor(where, shell) {
    this.where = where; this.shell = shell; this.data = null; this.layers = []; this.off = new Set(); this.layer = 0; this.tool = 'select'; this.found = null; this.points = []; this.at = [0, 0]; this.lines = []; this.lit = []; this.chosen = new Map(); this.boxes = null; this.down = null; this.wide = 200;  // chosen: what is selected of this cell's own, its box by its id (an instance's below 0)
    this.surface = new Surface({ draw: (s, r) => this.draw(s, r) });
    this.over = el('canvas', { class: 'over' });
    this.surface.box.append(this.over);
    this.status = el('span', { class: 'said', role: 'status' });
    const b = (text, key, run) => el('button', { title: `${text} (${key})`, onclick: () => { run(); this.surface.canvas.focus(); } }, text, el('kbd', {}, key));
    this.bar = el('div', { class: 'toolbar', role: 'toolbar', 'aria-label': 'Layout tools' }, b('Rectangle', 'R', () => this.use('rect')), b('Wire', 'P', () => this.use('path')), b('Move', 'M', () => this.use('move')), b('Copy', 'C', () => this.use('copy')), b('Ruler', 'K', () => this.use('ruler')), b('Delete', 'Del', () => this.remove()), b('Undo', 'U', () => this.undo()), b('Redo', 'Shift+U', () => this.undo('edit_redo')), el('i'),
      b('From schematic', 'G', () => this.generate()), b('Route', 'W', () => this.do('layout_route', {}, (v) => `Routed ${v.routed?.length ?? 0} nets${v.failed?.length ? `, ${v.failed.length} not` : ''}`)), b('Unrouted', 'N', () => this.connect()), el('i'), b('DRC', 'D', () => this.verify('verify_drc')), b('LVS', 'V', () => this.verify('verify_lvs')), el('button', { title: 'What a shuttle run asks of a chip, and the folder to hand in', onclick: () => this.shell.show(new ShipView(this.where, this.shell), 'files', `Ship ${this.where.cell}`) }, 'Ship it'), el('i'), b('Fit', 'F', () => this.fit()), b('Export GDS', 'E', () => this.export()));
    this.bar.append(this.up = b('3D', '3', () => this.raise()));
    this.palette = el('div', { class: 'layers', 'aria-label': 'Layers' });
    this.element = el('div', { class: 'editor' }, this.bar, el('div', { class: 'split' }, this.surface.box, this.palette), el('div', { class: 'foot' }, this.status, this.coords = el('span', { class: 'coords' })));
    this.stop = on('changed', () => this.load().catch((e) => this.say(`✗ ${e.message}`)));
    this.listen();
    this.ready = this.load(true);
  }
  close() { this.stop(); this.solid?.end(); this.gl?.getExtension('WEBGL_lose_context')?.loseContext(); }
  shown() { this.surface.redraw(); this.surface.canvas.focus(); this.shell.panel(null); this.untold?.(); this.untold = null; }
  say(t) { this.status.textContent = t; }

  async load(first) {
    try {
      const [data, table] = await Promise.all([ask('layout', this.where), look('layout_layers', { library: this.where.library }).catch(() => [])]);
      this.data = data; this.boxes = null;
      if (this.chosen.size) await this.choose(this.chosen.keys());
      const known = new Map(table.map((l) => [`${l.layer}/${l.datatype}`, l]));
      const used = new Map(data.layers.map((l) => [`${l.layer}/${l.datatype}`, l]));
      this.layers = [...new Set([...table.map((l) => `${l.layer}/${l.datatype}`), ...used.keys()])].map((key, n) => ({ key, ...(known.get(key) ?? { layer: +key.split('/')[0], datatype: +key.split('/')[1], name: key, color: `hsl(${(n * 47) % 360} 60% 55%)` }), ...used.get(key) }));
      if (first) for (const l of this.layers) if (l.visible === false) this.off.add(l.key);
      this.upload();
      if (first) { this.layer = Math.max(0, this.layers.findIndex((l) => l.shapes && /met1|metal1/i.test(l.name))); this.fit(); }
      this.say(`${data.shapes.toLocaleString()} shapes, ${data.instances.toLocaleString()} instances${data.box.length ? `, ${this.um(data.box[2] - data.box[0])} by ${this.um(data.box[3] - data.box[1])} µm` : ''}`);
      this.from = (await look('prop_get', { ...this.where, key: 'connectivity' }).catch(() => null))?.instances ?? {};  // of a generated layout: whose each placed cell is
      this.light(first ? this.shell.probed : this.what, first);
    } catch (e) { this.say(`✗ ${e.message}`); }
    this.list();
    this.surface.redraw();
  }
  // What a view of this cell has lit: a net's metal, all its pieces; or a part's own cells
  async light(what, quiet) {
    this.what = what && what.library === this.where.library && what.cell === this.where.cell ? what : null;
    const now = this.what;
    let boxes = [];
    if (now?.net) boxes = (await look('layout_net', { ...this.where, net: now.net }).catch(() => ({ shapes: [] }))).shapes.map((r) => r.slice(1));
    else if (now?.instance) boxes = await this.partBoxes(now.instance);
    if (this.what !== now) return;
    this.lit = boxes.slice(0, 20000);
    if (now && !quiet) {
      this.say(boxes.length ? `${now.net ? 'Net' : 'Part'} ${now.net ?? now.instance}` : `${now.net ?? now.instance} is not in this layout`);
      const s = this.surface, seen = ([x0, y0, x1, y1]) => s.px(x1) > 0 && s.px(x0) < s.w && s.py(y0) > 0 && s.py(y1) < s.h;
      if (boxes.length && !boxes.some(seen)) this.fit();
    }
    this.surface.redraw();
  }
  async partBoxes(name) {
    const ids = Object.entries(this.from ?? {}).filter(([, v]) => v.instance === name).map(([id]) => Number(id));
    if (!ids.length) return [];
    const { instances } = await look('layout_objects_get', { ...this.where, instances: ids });
    return Promise.all(instances.map(async (i) => {
      const [x0, y0, x1, y1] = (await ask('layout', { library: i.library || this.where.library, cell: i.cell, view: i.view || 'layout' })).box, a = i.angle * Math.PI / 180;
      const at = [[x0, y0], [x1, y0], [x1, y1], [x0, y1]].map(([x, y]) => { const v = i.mirrorX ? -y : y; return [i.at[0] + x * Math.cos(a) - v * Math.sin(a), i.at[1] + x * Math.sin(a) + v * Math.cos(a)]; });
      return [Math.min(...at.map((p) => p[0])), Math.min(...at.map((p) => p[1])), Math.max(...at.map((p) => p[0])), Math.max(...at.map((p) => p[1]))];
    }));
  }
  // What is under a click, to every view of the cell: the net of a metal there, else the part a placed cell is
  async probe(p, f) {
    let what = null;
    if (f) {
      const { library, cell } = this.where, on = await look('layout_net', { ...this.where, at: p.map(Math.round) }).catch(() => null), net = on && (on.nets[0] ?? on.labels[0]), part = this.from?.[-f.object]?.instance;
      if (net) what = { library, cell, net }; else if (part && !part.startsWith('tie ')) what = { library, cell, instance: part };
      if (on?.nets.length > 1) this.say(`Shorted: ${on.nets.join(', ')}`);
    }
    await this.light(what); this.shell.probe(what, this);
  }
  um(dbu) { return Number((dbu * (this.data?.unit_m || 1e-9) * 1e6).toFixed(3)); }
  // As it is built, and back
  async raise() {
    if (this.solid) { this.solid.end(); this.solid = null; this.say(''); this.up.setAttribute('aria-pressed', 'false'); this.list(); return this.surface.redraw(); }
    if (!this.gl || !this.data?.box.length) return this.say('Nothing is drawn yet');
    const t = await look('layout_tech_get', { library: this.where.library }).catch(() => null);
    if (!t?.stack?.length) return this.say('The process of this library is not known, nor how high its layers lie');
    this.use('select'); this.solid = new Solid(this, Object.fromEntries(t.stack.map((l) => [`${l.layer}/${l.datatype}`, [l.z0_um, l.z1_um]]))); this.up.setAttribute('aria-pressed', 'true'); this.list();
    this.say('Drag to turn it, Shift-drag to move it, the wheel to come closer; 3 goes back'); this.surface.redraw();
  }
  fit() { if (this.solid) { this.solid.fit(); return this.surface.redraw(); } const b = this.data?.box; this.surface.fit(b?.length ? b : [-2000, -2000, 2000, 2000]); }

  list() {
    this.palette.replaceChildren(...this.layers.filter((l) => (this.solid ? this.solid.levels[l.key] && l.shapes : l.name)).map((l) => {
      const n = this.layers.indexOf(l);
      return el('div', { class: `layer${n === this.layer ? ' on' : ''}${l.shapes ? '' : ' bare'}` },
        el('input', { type: 'checkbox', checked: !this.off.has(l.key), 'aria-label': `Show ${l.name}`, onchange: (e) => { e.target.checked ? this.off.delete(l.key) : this.off.add(l.key); this.surface.redraw(); } }),
        el('button', { onclick: () => { this.layer = n; this.list(); } }, el('i', { style: `background:${l.color}` }), l.name, el('small', {}, l.key)));
    }));
  }

  // ---- The graphics card's part
  upload() {
    const gl = this.gl ??= this.surface.canvas.getContext('webgl2', { antialias: true, alpha: false, premultipliedAlpha: true });
    if (!gl) return this.say('This browser has no WebGL 2, which layouts are drawn with');
    if (!this.program) {
      const make = (type, src) => { const s = gl.createShader(type); gl.shaderSource(s, src); gl.compileShader(s); return s; };
      this.program = gl.createProgram();
      gl.attachShader(this.program, make(gl.VERTEX_SHADER, VERT)); gl.attachShader(this.program, make(gl.FRAGMENT_SHADER, FRAG));
      gl.linkProgram(this.program);
      this.u = Object.fromEntries(['at', 'zoom', 'paint'].map((n) => [n, gl.getUniformLocation(this.program, n)]));
      this.buffers = [];
    }
    for (const b of this.buffers) gl.deleteBuffer(b);
    this.buffers = [];
    for (const l of this.layers) for (const k of ['tri', 'line']) {
      if (!l[k]?.length) continue;
      const b = gl.createBuffer();
      gl.bindBuffer(gl.ARRAY_BUFFER, b); gl.bufferData(gl.ARRAY_BUFFER, l[k], gl.STATIC_DRAW);
      this.buffers.push(b);
      l[`${k}Count`] = l[k].length / 2; l[`${k}Buffer`] = b; l[k] = null;  // the card has it now
    }
  }
  draw(s, r) {
    const gl = this.gl;
    if (this.solid && gl) { this.solid.draw(s); const c = this.over; c.width = s.canvas.width; c.height = s.canvas.height; return; }
    if (gl && this.program) {
      gl.viewport(0, 0, s.canvas.width, s.canvas.height);
      gl.clearColor(...rgb(color('canvas')), 1); gl.clear(gl.COLOR_BUFFER_BIT);
      gl.useProgram(this.program); gl.enable(gl.BLEND); gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
      const [ox, oy] = this.data?.origin ?? [0, 0];
      gl.uniform2f(this.u.at, s.x - ox, s.y - oy); gl.uniform2f(this.u.zoom, 2 * s.scale / s.w, 2 * s.scale / s.h);
      const p = gl.getAttribLocation(this.program, 'p');
      gl.enableVertexAttribArray(p);
      for (const l of this.layers) {
        if (this.off.has(l.key)) continue;
        const c = this.paintOf(l);
        for (const [k, mode, a] of [['tri', gl.TRIANGLES, 0.32], ['line', gl.LINES, 0.95]]) {
          if (!l[`${k}Buffer`] || (k === 'tri' && /bound|outline/i.test(l.name))) continue;  // a cell's outline is one
          gl.bindBuffer(gl.ARRAY_BUFFER, l[`${k}Buffer`]); gl.vertexAttribPointer(p, 2, gl.FLOAT, false, 0, 0);
          gl.uniform4f(this.u.paint, ...c, a); gl.drawArrays(mode, 0, l[`${k}Count`]);
        }
      }
    }
    this.drawOver(s, r);
  }
  paintOf(l) {
    if (l.color?.startsWith('#')) return rgb(l.color);
    const e = el('i', { style: `color:${l.color}` }); document.body.append(e);
    const c = getComputedStyle(e).color.match(/[\d.]+/g).slice(0, 3).map((v) => v / 255); e.remove();
    l.color = `#${c.map((v) => Math.round(v * 255).toString(16).padStart(2, '0')).join('')}`;
    return c;
  }
  drawOver(s, r) {  // names, what is selected, what is being drawn: over the picture
    const c = this.over, g = c.getContext('2d');
    if (c.width !== s.canvas.width || c.height !== s.canvas.height) { c.width = s.canvas.width; c.height = s.canvas.height; }
    g.setTransform(r, 0, 0, r, 0, 0); g.clearRect(0, 0, s.w, s.h);
    const [ox, oy] = this.data?.origin ?? [0, 0];
    g.font = '11px ui-monospace, Menlo, Consolas, monospace'; g.fillStyle = color('canvas-ink');
    // A label that would lie over one already written is left out: a chip's cells name their supplies hundreds of times. The longest lists are the nested cells', so the last come first
    const taken = new Set();
    if ((this.data?.labels.length ?? 0) < 20000) for (let k = (this.data?.labels.length ?? 0) - 1; k >= 0; --k) {
      const [x, y, , t] = this.data.labels[k], px = s.px(x + ox), py = s.py(y + oy);
      if (px < -50 || px > s.w || py < 0 || py > s.h + 12) continue;
      const row = Math.floor(py / 13), from = Math.floor(px / 24), to = Math.floor((px + 3 + 6.5 * t.length) / 24);
      let free = true;
      for (let c = from; c <= to && free; ++c) free = !taken.has(`${c},${row}`);
      if (!free) continue;
      for (let c = from; c <= to; ++c) taken.add(`${c},${row}`);
      g.fillText(t, px + 3, py - 3);
    }
    const box = ([x0, y0, x1, y1], how, dash = []) => { g.strokeStyle = how; g.lineWidth = 2; g.setLineDash(dash); g.strokeRect(s.px(x0), s.py(y1), (x1 - x0) * s.scale, (y1 - y0) * s.scale); g.setLineDash([]); };
    g.save(); g.fillStyle = color('mark0'); g.globalAlpha = 0.55;
    for (const [x0, y0, x1, y1] of this.lit) g.fillRect(s.px(x0), s.py(y1), Math.max(1, (x1 - x0) * s.scale), Math.max(1, (y1 - y0) * s.scale));
    g.restore();
    for (const b of this.chosen.values()) box(b, color('via'));
    const by = this.down?.moved && this.down.what === 'move' ? [this.at[0] - this.down.at[0], this.at[1] - this.down.at[1]] : this.moving() && this.points.length ? [this.at[0] - this.points[0][0], this.at[1] - this.points[0][1]] : null;
    if (by) for (const [x0, y0, x1, y1] of this.chosen.values()) box([x0 + by[0], y0 + by[1], x1 + by[0], y1 + by[1]], color('preview'), [5, 3]);
    if (this.down?.moved && this.down.what === 'window') { const [a, b] = [this.down.at, this.at]; box([Math.min(a[0], b[0]), Math.min(a[1], b[1]), Math.max(a[0], b[0]), Math.max(a[1], b[1])], color('muted'), [3, 3]); }
    g.strokeStyle = color('warn'); g.lineWidth = 1.25; g.beginPath();
    for (const [a, b] of this.lines) { g.moveTo(s.px(a[0]), s.py(a[1])); g.lineTo(s.px(b[0]), s.py(b[1])); }
    g.stroke();
    if (this.points.length) {
      const a = this.points[0], b = this.points[1] ?? this.at;
      if (this.tool === 'path') {
        g.save(); g.strokeStyle = this.layers[this.layer]?.color ?? color('via'); g.globalAlpha = 0.6; g.lineWidth = Math.max(1, this.wide * s.scale); g.beginPath(); this.points.concat([this.straight(this.at)]).forEach(([x, y], k) => (k ? g.lineTo(s.px(x), s.py(y)) : g.moveTo(s.px(x), s.py(y)))); g.stroke(); g.restore();
      } else if (this.moving()) { /* (drawn above) */ } else if (this.side) box(this.stretched(this.at), color('preview'), [5, 3]); else if (this.tool === 'rect' || this.tool === 'chop') box([Math.min(a[0], b[0]), Math.min(a[1], b[1]), Math.max(a[0], b[0]), Math.max(a[1], b[1])], this.tool === 'chop' ? color('warn') : this.layers[this.layer]?.color ?? color('via'), [5, 3]);
      else {
        g.strokeStyle = color('preview'); g.lineWidth = 1.5; g.beginPath(); g.moveTo(s.px(a[0]), s.py(a[1])); g.lineTo(s.px(b[0]), s.py(b[1])); g.stroke();
        g.fillStyle = color('preview'); g.fillText(`${this.um(Math.hypot(b[0] - a[0], b[1] - a[1]))} µm  (${this.um(Math.abs(b[0] - a[0]))}, ${this.um(Math.abs(b[1] - a[1]))})`, s.px(b[0]) + 10, s.py(b[1]) - 8);
      }
    }
    // a scale bar of a round length
    const unit = (this.data?.unit_m || 1e-9) * 1e6, wide = 110 / s.scale * unit, e = 10 ** Math.floor(Math.log10(wide)), len = [5, 2, 1].find((k) => k * e <= wide) * e, w = len / unit * s.scale;
    g.fillStyle = color('canvas-ink'); g.fillRect(14, s.h - 16, w, 2); g.fillText(`${Number(len.toPrecision(3))} µm`, 14, s.h - 22);
    if (this.data && !this.data.shapes) { g.fillStyle = color('muted'); g.font = '13px system-ui, sans-serif'; g.textAlign = 'center'; g.fillText('Nothing drawn. Pick a layer and press R, or G to start from the schematic.', s.w / 2, s.h / 2); g.textAlign = 'left'; }
  }

  // ---- Tools
use(t) {
    if (/^(move|copy)$/.test(t) && !this.chosen.size) return this.say(`Select what to ${t} first`);
    if (/^(stretch|chop)$/.test(t) && !this.picked().shapes.length) return this.say(`Select the shapes to ${t === 'chop' ? 'cut' : t} first`);
    this.side = null;
    this.tool = t; this.points = []; const on = this.layers[this.layer]?.name ?? 'no layer';
    this.say({ select: '', rect: `Rectangle on ${on}: two corners`, ruler: 'Ruler: from, then to', path: `Wire on ${on}: a click at each corner, Enter at its end`, move: 'Move: from a point, then to where it goes', copy: 'Copy: from a point, then to where it goes', stretch: 'Stretch: click an edge of what is selected, then where it goes', chop: 'Cut: two corners of what is to go from the selected shapes', label: `Label “${this.text}” on ${on}: where` }[t]);
    if (t === 'path') this.shell.panel('Wire', el('div', { class: 'fields' }, el('div', { class: 'field' }, el('label', {}, 'Width, µm'), el('input', { value: this.um(this.wide), onchange: (e) => { const w = this.dbu(e.target.value); if (w > 0) this.wide = w; this.surface.redraw(); this.surface.canvas.focus(); } }))));
    this.surface.canvas.style.cursor = t === 'select' ? 'default' : 'crosshair'; this.surface.redraw();
  }
  moving() { return this.tool === 'move' || this.tool === 'copy'; }
  dbu(text) { return Math.round(Number(text) / ((this.data?.unit_m || 1e-9) * 1e6)); }
  straight([x, y]) { const a = this.points.at(-1); return !a ? [x, y] : Math.abs(x - a[0]) >= Math.abs(y - a[1]) ? [x, a[1]] : [a[0], y]; }
  layerName() { const l = this.layers[this.layer]; return l.name && l.name !== l.key ? l.name : l.key; }
  // This cell's own shapes and instances, each one's box by its id: an instance's is its cell's, where and as it is placed
  async own() {
    if (this.boxes) return this.boxes;
    const o = await look('layout_objects_get', this.where), out = new Map(), cells = new Map(), around = (ps, by = 0) => [Math.min(...ps.map((p) => p[0])) - by, Math.min(...ps.map((p) => p[1])) - by, Math.max(...ps.map((p) => p[0])) + by, Math.max(...ps.map((p) => p[1])) + by];
    for (const s of o.shapes) out.set(s.id, around(s.points, s.kind === 'path' ? s.width / 2 : 0));
    await Promise.all([...new Set(o.instances.map((i) => `${i.library || this.where.library}/${i.cell}`))].map(async (k) => { const b = (await look('layout_info', { library: k.split('/')[0], cell: k.split('/')[1] }).catch(() => null))?.box; cells.set(k, b ? [b.x0, b.y0, b.x1, b.y1].map((v) => this.dbu(v)) : [0, 0, 0, 0]); }));
    for (const i of o.instances) {
      const [x0, y0, x1, y1] = cells.get(`${i.library || this.where.library}/${i.cell}`), a = i.angle * Math.PI / 180, cos = Math.round(Math.cos(a)), sin = Math.round(Math.sin(a)), ps = [];
      for (const [x, y] of [[x0, y0], [x1, y0], [x1, y1], [x0, y1]]) { const X = x * i.mag, Y = (i.mirrorX ? -y : y) * i.mag; for (const c of [0, i.cols - 1]) for (const r of [0, i.rows - 1]) ps.push([i.at[0] + cos * X - sin * Y + c * i.colStep[0] + r * i.rowStep[0], i.at[1] + sin * X + cos * Y + c * i.colStep[1] + r * i.rowStep[1]]); }
      out.set(-i.id, around(ps));
    }
    return this.boxes = out;
  }
  async choose(ids) {
    this.chosen = new Map([...ids].map((id) => [id, this.chosen.get(id) ?? [0, 0, 0, 0]]));  // (now, so that a drawing read meanwhile keeps these and not those before)
    const all = await this.own();
    this.chosen = new Map([...this.chosen.keys()].filter((id) => all.has(id)).map((id) => [id, all.get(id)])); this.surface.redraw();
  }
  picked() { const ids = [...this.chosen.keys()]; return { shapes: ids.filter((i) => i > 0), instances: ids.filter((i) => i < 0).map((i) => -i) }; }
  async shift(dx, dy, copy) {
    if (!dx && !dy) return;
    const v = await this.do(copy ? 'layout_objects_copy' : 'layout_objects_move', { ...this.picked(), dx, dy }, () => `${this.chosen.size} ${copy ? 'copied' : 'moved'} by ${this.um(dx)}, ${this.um(dy)} µm`);
    if (!v) return;
    this.boxes = null; await this.choose(copy ? [...(v.shapes ?? []), ...(v.instances ?? []).map((i) => -i)] : this.chosen.keys());
    const [[id, box]] = this.chosen.size === 1 ? [...this.chosen] : [[0]];
    if (id > 0 && this.found) this.found = { ...this.found, object: id, box }; this.details(this.found);
  }
  // The side of a selected shape nearest to a point, within a few pixels: which shape, the axis it moves along, and whether it is the far one
  edgeAt([x, y]) {
    let best = null, near = 10 / this.surface.scale;
    for (const [id, b] of this.chosen) if (id > 0) for (const k of [0, 1, 2, 3]) {
      const axis = k % 2, along = axis ? x : y, off = Math.abs((axis ? y : x) - b[k]), beyond = Math.max(0, b[1 - axis] - along, along - b[3 - axis]);
      if (off + beyond < near) { near = off + beyond; best = { id, axis, k, box: b }; }
    }
    return best;
  }
  stretched(to) { const { box, k, axis } = this.side, b = [...box]; b[k] = to[axis]; return b; }
  async stretch(to) {
    const { id, axis, k, box } = this.side, by = to[axis] - box[k], deep = Math.floor(Math.min(box[2] - box[0], box[3] - box[1]) / 2) + 1, w = [box[0] - 1, box[1] - 1, box[2] + 1, box[3] + 1];  // (a wire's end lies half its width in)
    w[(k + 2) % 4] = box[k] + (k < 2 ? deep : -deep); this.side = null;
    if (by && await this.do('layout_stretch', { shapes: [id], window: w, dx: axis ? 0 : by, dy: axis ? by : 0 }, () => `Stretched by ${this.um(by)} µm`)) { this.boxes = null; await this.choose(this.chosen.keys()); }
  }
  async chop([a, b]) {
    const v = await this.do('layout_chop', { shapes: this.picked().shapes, window: [Math.min(a[0], b[0]), Math.min(a[1], b[1]), Math.max(a[0], b[0]), Math.max(a[1], b[1])] }, () => 'Cut');
    if (v) { this.boxes = null; await this.choose(Array.isArray(v) ? v : v.shapes ?? []); }
  }
  async turn(orient) {
    if (!this.chosen.size) return this.say('Select what to turn first');
    const b = [...this.chosen.values()], mid = (k) => Math.round((Math.min(...b.map((x) => x[k])) + Math.max(...b.map((x) => x[k + 2]))) / 2 / 5) * 5;
    await this.do('layout_objects_turn', { ...this.picked(), orient, x: mid(0), y: mid(1) });
  }
  // Copy and paste, into this layout or another: where the pointer is
  async clip() { if (!this.chosen.size) return this.say('Select what to copy first'); const b = [...this.chosen.values()]; clipboard = { content: await look('layout_objects_get', { ...this.where, ...this.picked() }), at: [Math.min(...b.map((x) => x[0])), Math.min(...b.map((x) => x[1]))] }; this.say(`${this.chosen.size} copied: paste them in any layout`); }
  async paste() {
    if (!clipboard) return this.say('Nothing was copied');
    const v = await this.do('layout_objects_add', { content: clipboard.content, dx: this.at[0] - Math.round(clipboard.at[0] / 5) * 5, dy: this.at[1] - Math.round(clipboard.at[1] / 5) * 5 }, () => 'Pasted');
    if (v) { this.boxes = null; await this.choose([...(v.shapes ?? []), ...(v.instances ?? []).map((i) => -i)]); }
  }
  async merge() { const { shapes } = this.picked(); if (shapes.length < 2) return this.say('Select the shapes to join first'); const v = await this.do('layout_merge', { shapes }); if (v) { this.boxes = null; await this.choose(Array.isArray(v) ? v : v.shapes ?? []); } }
  via() { commandDialog('layout_via_add', { ...this.where, at: this.at, from: this.layerName() }, { title: 'Via' }); }
  label() { const t = el('input', { spellcheck: false }); dialog({ title: 'Label', ok: 'Place it', body: el('div', { class: 'fields' }, el('div', { class: 'field' }, el('label', {}, 'Its text'), t, el('small', {}, 'On a net\'s metal it names the net'))), act: () => { if (!t.value.trim()) throw new Error('Give it a text'); this.text = t.value.trim(); this.use('label'); this.surface.canvas.focus(); } }); }
  async finish() {
    if (this.tool !== 'path') return;
    const points = this.points.filter((p, k, all) => !k || p[0] !== all[k - 1][0] || p[1] !== all[k - 1][1]); this.points = []; this.surface.redraw();
    if (points.length > 1) await this.do('layout_shape_add', { layer: this.layerName(), kind: 'path', points, width: this.wide });
  }
  // What is selected, in the panel; a shape of this cell's own with its place and size to type
  details(f) {
    const many = this.chosen.size > 1; if (!f && !many) return this.shell.panel(null);
    if (many) return this.shell.panel(`${this.chosen.size} selected`, el('p', { class: 'about' }, 'Drag them, or M to move, C to copy, Shift+O to turn, Shift+M to join, Shift+S to cut a piece out, Del to delete.'));
    const name = this.layers.find((l) => l.layer === f.layer && l.datatype === f.datatype)?.name ?? `${f.layer}/${f.datatype}`, [x0, y0, x1, y1] = f.box, mine = f.object > 0;
    const set = (key, v) => this.do('layout_objects_set', { shapes: [f.object], values: { [key]: v } }, () => 'Changed'), size = (label, key, v) => [el('dt', {}, `${label}, µm`), el('dd', {}, mine ? el('input', { value: this.um(v), 'aria-label': `${label}, µm`, onchange: (e) => { const n = this.dbu(e.target.value); if (Number.isFinite(n)) set(key, n); } }) : this.um(v))];
    this.shell.panel(name, el('dl', {}, el('dt', {}, 'Layer'), el('dd', {}, mine ? el('select', { 'aria-label': 'Layer', onchange: (e) => set('layer', e.target.value) }, this.layers.map((l) => { const n = l.name && l.name !== l.key ? l.name : l.key; return el('option', { selected: l.layer === f.layer && l.datatype === f.datatype, value: n }, l.name ?? l.key); })) : `${name} ${f.layer}/${f.datatype}`),
      size('Width', 'w', x1 - x0), size('Height', 'h', y1 - y0), size('Left', 'x', x0), size('Bottom', 'y', y0), el('dt', {}, 'In'), el('dd', {}, String(f.cell))));
  }
  async do(name, args, said) {
    const { library, cell, view } = this.where;
    this.say('Working…');
    try { const v = await call(name, { library, cell, view, ...args }); this.say(said ? said(v) : ''); return v ?? true; } catch (e) { this.say(`✗ ${e.message}`); }
  }
  undo(which = 'edit_undo') { return call(which, { library: this.where.library }).then((v) => this.say(typeof v === 'string' ? v : ''), (e) => this.say(e.message)); }
  async remove() {
    if (!this.chosen.size) return this.say('Select something to delete');
    const what = this.picked();
    this.found = null; this.chosen = new Map(); this.shell.panel(null);
    await this.do('layout_objects_delete', what);
  }
  async connect() {
    const v = await this.do('layout_connectivity', {}, (x) => { const open = x.nets.filter((n) => n.flightLines.length).length; return open || x.shorts.length ? `${open} nets not joined yet${x.shorts.length ? `, ${x.shorts.length} shorted` : ''}` : 'Every net is joined'; });
    this.lines = (v?.nets ?? []).flatMap((n) => n.flightLines.map(([x0, y0, x1, y1]) => [[x0, y0], [x1, y1]]));
    this.surface.redraw();
  }
  // The process's own rule decks, run by KLayout: what they find, by rule, and each place marked in the layout
  async verify(check, done = null) {  // done: a check that has run already, to show
    const drc = check === 'verify_drc', { library, cell, view } = this.where;
    this.say(drc ? 'Checking the design rules…' : 'Comparing with the schematic…');
    let run, found;
    try { run = done ?? await call(check, { library, cell, view }); if (run.error) throw new Error(run.error); found = await look('verify_markers', { run: run.run }); } catch (e) { return this.say(`✗ ${e.message}`); }
    const good = drc ? run.clean : run.matched, total = found.total;
    this.say(drc ? (good ? 'No design rule is broken' : `${total} places break ${found.rules.length} design rules`) : (good ? `Layout and schematic match: ${run.devices_layout} devices, ${run.nets_layout} nets` : 'Layout and schematic differ'));
    const boxOf = (points) => { const k = 1e-6 / (this.data?.unit_m || 1e-9), xs = points.map((p) => p[0] * k), ys = points.map((p) => p[1] * k); return [Math.min(...xs), Math.min(...ys), Math.max(...xs), Math.max(...ys)]; };
    const show = (markers, zoom) => {
      const here = markers.filter((m) => m.points.length && (m.cell || cell) === cell).map((m) => boxOf(m.points));
      this.lines = here.flatMap(([x0, y0, x1, y1]) => [[[x0, y0], [x1, y0]], [[x1, y0], [x1, y1]], [[x1, y1], [x0, y1]], [[x0, y1], [x0, y0]]]);
      if (zoom && here.length) { const b = [Math.min(...here.map((h) => h[0])), Math.min(...here.map((h) => h[1])), Math.max(...here.map((h) => h[2])), Math.max(...here.map((h) => h[3]))], pad = Math.max(b[2] - b[0], b[3] - b[1], 400); this.surface.fit([b[0] - pad, b[1] - pad, b[2] + pad, b[3] + pad]); this.surface.fitTo = null; }
      this.surface.redraw();
    };
    show(found.rules.flatMap((r) => r.markers));
    const tell = () => this.shell.panel(drc ? 'Design rules' : 'Layout and schematic', el('div', { class: 'finds' }, el('p', {}, this.status.textContent), !drc && good && el('button', { class: 'primary', onclick: () => this.asLaidOut(run.run) }, 'Simulate it as laid out'),
      ...found.rules.map((r) => { let at = -1; const n = el('small', {}, String(r.count)); return el('button', { title: 'Shows each place in turn', onclick: () => { at = (at + 1) % Math.max(1, r.markers.length); const m = r.markers[at]; if (!m) return; n.textContent = `${at + 1} of ${r.count}`; show([m], true); if ((m.cell || cell) !== cell) this.say(`It is inside the cell ${m.cell}`); else if (m.label) this.say(m.label); } }, el('b', {}, r.rule), n, el('span', {}, r.description ?? '')); })));
    if (this.shell.active === this) tell(); else this.untold = tell;  // (a check that ends behind another tab waits for this one to be in front)
  }
  // The matched layout's wires read back, resistance and capacitance, and the cell's own test bench run on them beside the schematic
  async asLaidOut(run) {
    const { library, cell } = this.where;
    try {
      this.say('Reading the wires back…');
      const wires = await call('verify_extract', { run, resistance: true, coupling: true });
      this.say('Simulating the two…');
      const r = await call('ade_layout_compare', { library, cell }), [lib, tb, view] = r.bench.split('/'), at = { library: lib, cell: tb, view };
      const { points } = await look('ade_history_get', { ...at, history: r.history }), of = (test) => points.find((p) => p.test === test), a = of(r.test), b = of(r.copy);
      const wrong = [a, b].find((p) => p?.status !== 'done');
      if (wrong || !a || !b) throw new Error(wrong?.error ?? 'the bench gave no results');
      this.say(`${wires.nets.length} nets read back; both simulated on ${tb}`);
      const end = r.copy.slice(r.test.length), names = Object.keys(a.outputs ?? {}), num = (o) => (typeof o?.value === 'number' ? o.value : null);
      if (names.length) this.shell.panel('Schematic and layout', el('table', { class: 'keys' }, el('thead', {}, el('tr', {}, ['', 'Schematic', 'Layout', ''].map((h) => el('th', {}, h)))), el('tbody', {}, names.map((n) => { const x = num(a.outputs[n]), y = num(b.outputs[n + end] ?? b.outputs[n]); return el('tr', {}, el('td', {}, n), el('td', {}, x === null ? '' : si(x, 4)), el('td', {}, y === null ? '' : si(y, 4)), el('td', {}, x && y !== null ? `${y >= x ? '+' : ''}${(100 * (y - x) / Math.abs(x)).toFixed(1)} %` : '')); }))));
      const first = await look('results_get', { run: a.dir, plot: 0 }), nets = Object.keys(first.vectors).filter((v) => /^v\(/.test(v)).map((v) => v.slice(2, -1)), best = ['out', 'vout', 'y'].find((n) => nets.includes(n)) ?? nets[0];
      const net = (n) => (first.complex ? `dB20(VF(${n}))` : /^DC/i.test(first.name) ? `VDC(${n})` : `VT(${n})`), side = this.shell.split;
      this.shell.show(new WaveView({ run: a.dir, title: cell, expressions: best ? [net(best)] : [], of: net, shell: this.shell, where: { library: lib, cell: tb, view: 'schematic' }, beside: { run: b.dir, name: 'layout', own: 'schematic' } }), 'wave', `${cell} as laid out`);
      if (!side && !names.length) this.shell.panel(null);
    } catch (e) { this.say(`✗ ${e.message}`); }
  }
  generate() { return this.do('layout_generate', { view: this.where.view }, (v) => `${v.devices} devices placed; Route joins them`).then(() => { this.fit(); return this.connect(); }); }
  async export() {
    const file = `/work/${this.where.cell}.gds`;
    if (await this.do('layout_export_gds', { file }, (n) => `${n} structures written`)) save(`${this.where.cell}.gds`, new Blob([await ask('read', { path: file })]));
  }
  listen() {
    const c = this.surface.canvas, grid = 5, snap = (v) => Math.round(v / grid) * grid;
    c.addEventListener('pointermove', (e) => { const p = this.surface.world(e); this.at = [snap(p[0]), snap(p[1])]; this.coords.textContent = `${this.um(this.at[0])}, ${this.um(this.at[1])} µm`; const d = this.down; if (d && !d.moved && Math.hypot(e.clientX - d.px[0], e.clientY - d.px[1]) > 4) d.moved = true; if (this.points.length || d?.moved) this.surface.redraw(); });
    c.addEventListener('pointerdown', async (e) => {
      if (e.button !== 0 || e.altKey) return;
      const p = this.surface.world(e), s = [snap(p[0]), snap(p[1])];
      if (this.tool === 'select') {
        // A click selects, again the next one under it, with Shift one more; a drag moves what is selected, or from an empty place selects all within
        const d = this.down = { at: s, px: [e.clientX, e.clientY], moved: false, what: null }; c.setPointerCapture(e.pointerId);
        d.ready = (async () => {
          const hits = (await ask('layoutHit', { ...this.where, x: p[0], y: p[1], tolerance: 3 / this.surface.scale })).filter((h) => !this.off.has(`${h.layer}/${h.datatype}`)), on = hits.find((h) => this.chosen.has(h.object));
          const same = this.found && hits.findIndex((h) => h.object === this.found.object && h.layer === this.found.layer && h.datatype === this.found.datatype && `${h.box}` === `${this.found.box}`);
          d.what = hits.length ? 'move' : 'window';
          if (on && !e.shiftKey && (this.chosen.size > 1 || d.moved)) { d.held = true; d.next = hits[0]; return; }  // (one of several: they go together; a click without a drag then takes it alone)
          const f = this.found = hits.length ? hits[same >= 0 ? (same + 1) % hits.length : 0] : null;
          if (!e.shiftKey) this.chosen = new Map(); else if (f && this.chosen.delete(f.object)) { d.what = null; return this.surface.redraw(); }
          if (f) this.chosen.set(f.object, f.object > 0 ? f.box : (await this.own().catch(() => new Map())).get(f.object) ?? f.box);
          this.surface.redraw();
        })();
        d.point = p;
        return;
      }
      if (this.tool === 'label') { const text = this.text; this.use('select'); return void this.do('layout_shape_add', { layer: this.layerName(), kind: 'text', points: [s], text }); }
      if (this.tool === 'path') { this.points.push(this.straight(s)); if (e.detail > 1) await this.finish(); return this.surface.redraw(); }
      if (this.moving()) { this.points.push(s); if (this.points.length === 2) { const [a, b] = this.points, copy = this.tool === 'copy'; this.use('select'); await this.shift(b[0] - a[0], b[1] - a[1], copy); } return this.surface.redraw(); }
      if (this.tool === 'stretch') { if (this.side) { await this.stretch(s); this.use('select'); } else if (!(this.side = this.edgeAt(p))) this.say('Stretch: click on an edge of what is selected'); else this.points = [s]; return this.surface.redraw(); }
      if (this.points.length === 2) this.points = [];
      this.points.push(s);
      if (this.tool === 'chop' && this.points.length === 2) { const two = this.points; this.use('select'); if (two[0][0] !== two[1][0] && two[0][1] !== two[1][1]) await this.chop(two); }
      if (this.tool === 'rect' && this.points.length === 2) { const l = this.layers[this.layer], points = this.points; this.points = []; if (points[0][0] !== points[1][0] && points[0][1] !== points[1][1]) await this.do('layout_shape_add', { layer: l.name && l.name !== l.key ? l.name : l.key, kind: 'rect', points }); }
      this.surface.redraw();
    });
    c.addEventListener('pointerup', async () => {
      const d = this.down; if (!d) return;
      const to = this.at; await d.ready; this.down = null;
      // (the panel opens now and not at the press: it takes room from the drawing)
      if (!d.moved) { if (d.held) { this.found = d.next; await this.choose([d.next.object]); } this.details(this.chosen.size ? this.found : null); this.probe(d.point, this.found); return this.surface.redraw(); }
      if (d.what === 'move') await this.shift(to[0] - d.at[0], to[1] - d.at[1]);
      else if (d.what === 'window') {
        const [x0, x1] = [d.at[0], to[0]].sort((a, b) => a - b), [y0, y1] = [d.at[1], to[1]].sort((a, b) => a - b), all = await this.own();
        await this.choose([...this.chosen.keys(), ...[...all].filter(([, b]) => b[0] >= x0 && b[1] >= y0 && b[2] <= x1 && b[3] <= y1).map(([id]) => id)]); this.details(null);
      }
      this.surface.redraw();
    });
    c.addEventListener('contextmenu', (e) => { e.preventDefault(); menu(e.clientX, e.clientY, [{ text: 'Move', key: 'M', off: !this.chosen.size, run: () => this.use('move') }, { text: 'Copy', key: 'C', off: !this.chosen.size, run: () => this.use('copy') }, { text: 'Turn', key: 'Shift+O', off: !this.chosen.size, run: () => this.turn('R90') }, { text: 'Flip left to right', off: !this.chosen.size, run: () => this.turn('MY') }, { text: 'Flip top to bottom', off: !this.chosen.size, run: () => this.turn('MX') },
      { text: 'Stretch an edge', key: 'S', off: !this.picked().shapes.length, run: () => this.use('stretch') }, { text: 'Cut a piece out', key: 'Shift+S', off: !this.picked().shapes.length, run: () => this.use('chop') },
      { text: 'Join', key: 'Shift+M', off: this.picked().shapes.length < 2, run: () => this.merge() }, { text: 'Guard ring around it…', off: !this.chosen.size, run: () => commandDialog('layout_guard_ring', { ...this.where, ...this.picked() }, { title: 'Guard ring' }) }, { text: 'Delete', key: 'Del', off: !this.chosen.size, run: () => this.remove() }, '-', { text: 'Rectangle', key: 'R', run: () => this.use('rect') }, { text: 'Wire', key: 'P', run: () => this.use('path') }, { text: 'Label…', key: 'L', run: () => this.label() },
      { text: 'Via…', key: 'O', run: () => this.via() }, { text: 'Pin here…', off: this.picked().shapes.length !== 1, run: () => commandDialog('layout_pin_add', { ...this.where, box: [...this.chosen.values()][0], metal: this.found ? this.layers.find((l) => l.layer === this.found.layer)?.name : undefined }, { title: 'Pin' }) }, { text: 'Ruler', key: 'K', run: () => this.use('ruler') }, '-', { text: 'Place a device…', run: () => commandDialog('layout_device', { library: this.where.library }, { title: 'Device', done: (master) => this.do('layout_instance_add', { master, at: this.at }) }) }, { text: 'Fit', key: 'F', run: () => this.fit() }]); });
    c.addEventListener('keydown', (e) => {
      if (e.metaKey || e.ctrlKey || e.altKey) { if (e.key.toLowerCase() === 'z') { e.preventDefault(); this.undo(e.shiftKey ? 'edit_redo' : 'edit_undo'); } if (e.key.toLowerCase() === 'c') { e.preventDefault(); this.clip(); } if (e.key.toLowerCase() === 'v') { e.preventDefault(); this.paste(); } if (e.key.toLowerCase() === 'a') { e.preventDefault(); this.own().then((all) => this.choose(all.keys())).then(() => this.details(null)); } return; }
      const k = (e.shiftKey ? 'Shift+' : '') + (e.key.length === 1 ? e.key.toUpperCase() : e.key), pan = { ArrowLeft: [-1, 0], ArrowRight: [1, 0], ArrowUp: [0, 1], ArrowDown: [0, -1] }[e.key];
      const run = { Escape: () => { this.use('select'); this.lines = []; }, Delete: () => this.remove(), Backspace: () => this.remove(), U: () => this.undo(), 'Shift+U': () => this.undo('edit_redo'), F: () => this.fit(), R: () => this.use('rect'), P: () => this.use('path'), M: () => this.use('move'), C: () => this.use('copy'), L: () => this.label(), O: () => this.via(), 'Shift+O': () => this.turn('R90'), 'Shift+M': () => this.merge(), Enter: () => this.finish(), K: () => this.use('ruler'), S: () => this.use('stretch'), 'Shift+S': () => this.use('chop'), G: () => this.generate(), W: () => this.do('layout_route', {}, (v) => `Routed ${v.routed?.length ?? 0} nets`), N: () => this.connect(), D: () => this.verify('verify_drc'), V: () => this.verify('verify_lvs'), E: () => this.export(), ']': () => this.surface.zoom(1.5), '[': () => this.surface.zoom(1 / 1.5) }[k];
      if (k === '3') { e.preventDefault(); return void this.raise(); }
      if (pan) { e.preventDefault(); this.surface.fitTo = null; this.surface.x += pan[0] * 60 / this.surface.scale; this.surface.y += pan[1] * 60 / this.surface.scale; this.surface.redraw(); } else if (run) { e.preventDefault(); run(); }
    });
  }
}
export { dialog };
