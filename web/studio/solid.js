// A layout as it is built: each layer raised to where the process puts it. The layout view's own buffers on the graphics card are drawn, its triangles as the
// tops and its outlines as the walls, so a chip costs nothing more than it did flat. Drag turns it, Shift or the right button moves it, the wheel comes closer;
// its layers come off one by one from the top.
import { color } from './canvas.js';
import { el } from './ui.js';

const FACES = `#version 300 es
in vec2 p; uniform mat4 see; uniform vec3 um; uniform float top; void main() { gl_Position = see * vec4(p * um.x + um.yz, top, 1.); }`;
const WALLS = `#version 300 es
in vec4 side; uniform mat4 see; uniform vec3 um; uniform vec2 z; out float lit;
void main() {
  int v = gl_VertexID; vec2 c = vec2(v == 1 || v == 2 || v == 4, v == 2 || v == 4 || v == 5), d = side.zw - side.xy;
  lit = .5 + .32 * abs(dot(normalize(vec2(d.y, -d.x) + 1e-9), vec2(.35, .94)));
  gl_Position = see * vec4(mix(side.xy, side.zw, c.x) * um.x + um.yz, mix(z.x, z.y, c.y), 1.);
}`;
const PAINT = `#version 300 es
precision mediump float; uniform vec3 paint; uniform float shade; out vec4 o; void main() { o = vec4(paint * shade, 1.); }`;
const PAINT_WALL = `#version 300 es
precision mediump float; uniform vec3 paint; in float lit; out vec4 o; void main() { o = vec4(paint * lit, 1.); }`;

const rgb = (hex) => { const n = parseInt((hex || '#888888').slice(1), 16); return [(n >> 16) / 255, ((n >> 8) & 255) / 255, (n & 255) / 255]; };
const less = (a, b) => a.map((v, k) => v - b[k]), dot = (a, b) => a.reduce((s, v, k) => s + v * b[k], 0), cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]], unit = (a) => { const n = Math.hypot(...a); return a.map((v) => v / n); };

export class Solid {
  // view: the layout view; levels: {"8/0": [z0, z1]}, um
  constructor(view, levels) {
    this.view = view; this.levels = levels; this.turn = -0.9; this.tilt = 0.62; this.at = [0, 0, 0];
    const box = view.data.box, k = this.um = view.data.unit_m * 1e6, wide = Math.max(box[2] - box[0], box[3] - box[1], 1) * k, used = view.layers.filter((l) => levels[l.key] && l.shapes).map((l) => levels[l.key]);
    this.low = Math.min(0, ...used.map((z) => z[0])); this.high = Math.max(0.1, ...used.map((z) => z[1]));
    this.taller = Math.min(20, Math.max(1, Math.round(0.3 * wide / (this.high - this.low))));
    this.home = [(box[0] + box[2]) / 2 * k, (box[1] + box[3]) / 2 * k]; this.far = 1.75 * Math.hypot(box[2] - box[0], box[3] - box[1]) * k; this.fit();
    const said = el('output', {}, `${this.taller}×`), name = el('output', {}), levelsHere = [...new Map(view.layers.filter((l) => levels[l.key] && l.shapes).sort((a, b) => levels[a.key][0] - levels[b.key][0]).map((l) => [levels[l.key][0], l.name.split('.')[0]]))];
    const upTo = (k) => { this.top = levelsHere[k]?.[0] ?? Infinity; name.textContent = levelsHere[k]?.[1] ?? ''; view.surface.redraw(); }, last = levelsHere.length - 1;
    this.control = el('div', { class: 'taller' }, el('label', {}, 'Height'), el('input', { type: 'range', min: 1, max: 20, value: this.taller, 'aria-label': 'Height', oninput: (e) => { this.taller = +e.target.value; said.textContent = `${this.taller}×`; view.surface.redraw(); } }), said,
      el('label', {}, 'Up to'), el('input', { type: 'range', min: 0, max: last, value: last, 'aria-label': 'Up to which layer', oninput: (e) => upTo(+e.target.value) }), name); upTo(last);
    const s = view.surface, host = s.box; host.append(this.control);
    this.ends = [];
    const on = (name, f) => { const g = (e) => { if (e.target === s.canvas) { e.stopPropagation(); f(e); s.redraw(); } }; host.addEventListener(name, g, { capture: true, passive: false }); this.ends.push(() => host.removeEventListener(name, g, { capture: true })); };
    on('pointerdown', (e) => { s.canvas.focus(); s.canvas.setPointerCapture(e.pointerId); this.held = [e.clientX, e.clientY, e.button > 0 || e.shiftKey]; e.preventDefault(); });
    on('pointermove', (e) => { if (!this.held) return; const dx = e.clientX - this.held[0], dy = e.clientY - this.held[1]; this.held[0] = e.clientX; this.held[1] = e.clientY; this.held[2] ? this.move(dx, dy) : this.spin(-dx * 0.008, dy * 0.008); });
    for (const n of ['pointerup', 'pointercancel']) on(n, () => { this.held = null; });
    on('wheel', (e) => { e.preventDefault(); this.back *= Math.exp((e.ctrlKey ? 0.01 : 0.0015) * e.deltaY); });
    for (const n of ['contextmenu', 'auxclick']) on(n, (e) => e.preventDefault());
    on('keydown', (e) => {
      const turn = { ArrowLeft: [0.15, 0], ArrowRight: [-0.15, 0], ArrowUp: [0, 0.1], ArrowDown: [0, -0.1] }[e.key], nearer = { '+': 0.8, '=': 0.8, ']': 0.8, '-': 1.25, '[': 1.25 }[e.key];
      if (turn) this.spin(...turn); else if (nearer) this.back *= nearer; else if (e.key === 'f' || e.key === 'F') this.fit(); else if (e.key === '3' || e.key === 'Escape') view.raise(); else return;
      e.preventDefault();
    });
  }
  end() { this.control.remove(); for (const f of this.ends) f(); const gl = this.view.gl; if (this.faces) { gl.deleteProgram(this.faces); gl.deleteProgram(this.walls); gl.deleteVertexArray(this.list); } gl.disable(gl.DEPTH_TEST); }
  fit() { this.at = [...this.home, (this.low + this.high) / 2]; this.back = this.far; }
  spin(a, b) { this.turn += a; this.tilt = Math.min(1.5, Math.max(0.05, this.tilt + b)); }
  move(dx, dy) { const k = this.back / this.view.surface.h * 0.75, [c, s] = [Math.cos(this.turn), Math.sin(this.turn)]; this.at[0] += (dx * s + dy * -c) * k; this.at[1] += (-dx * c + dy * -s) * k; }
  // From um, heights drawn taller, to the screen
  eye(w, h) {
    const t = this.taller, to = [this.at[0], this.at[1], this.at[2] * t], from = [to[0] + this.back * Math.cos(this.tilt) * Math.cos(this.turn), to[1] + this.back * Math.cos(this.tilt) * Math.sin(this.turn), to[2] + this.back * Math.sin(this.tilt)];
    const z = unit(less(from, to)), x = unit(cross([0, 0, 1], z)), y = cross(z, x), f = 1 / Math.tan(0.3), near = this.back * 0.03, far = this.back + 3 * this.far + 2 * t * (this.high - this.low), a = (far + near) / (near - far), b = 2 * far * near / (near - far), g = f * h / w;
    const row = (v, k) => [v[0] * k, v[1] * k, v[2] * k * t, -dot(v, from) * k], [X, Y, Z] = [row(x, g), row(y, f), row(z, 1)];
    return [0, 1, 2, 3].flatMap((c) => [X[c], Y[c], a * Z[c] + (c === 3 ? b : 0), -Z[c]]);
  }
  make() {
    const gl = this.view.gl, one = (vert, frag) => {
      const p = gl.createProgram();
      for (const [type, src] of [[gl.VERTEX_SHADER, vert], [gl.FRAGMENT_SHADER, frag]]) { const s = gl.createShader(type); gl.shaderSource(s, src); gl.compileShader(s); gl.attachShader(p, s); }
      gl.linkProgram(p); if (!gl.getProgramParameter(p, gl.LINK_STATUS)) throw new Error(gl.getProgramInfoLog(p));
      return p;
    };
    this.faces = one(FACES, PAINT); this.walls = one(WALLS, PAINT_WALL); this.list = gl.createVertexArray();
    this.place = Object.fromEntries([['faces', ['see', 'um', 'top', 'paint', 'shade']], ['walls', ['see', 'um', 'z', 'paint']]].map(([p, names]) => [p, Object.fromEntries(names.map((n) => [n, gl.getUniformLocation(this[p], n)]))]));
  }
  draw(s) {
    const { gl, view: { layers, off, data } } = { gl: this.view.gl, view: this.view };
    if (!this.faces) this.make();
    gl.viewport(0, 0, s.canvas.width, s.canvas.height); gl.clearColor(...rgb(color('canvas')), 1); gl.enable(gl.DEPTH_TEST); gl.disable(gl.BLEND); gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT); gl.bindVertexArray(this.list);
    const see = this.eye(s.w, s.h), um = [this.um, data.origin[0] * this.um, data.origin[1] * this.um]; this.drawn = 0;
    for (const which of ['faces', 'walls']) {
      const p = this[which], at = this.place[which], a = gl.getAttribLocation(p, which === 'faces' ? 'p' : 'side');
      gl.useProgram(p); gl.uniformMatrix4fv(at.see, false, see); gl.uniform3fv(at.um, um); gl.enableVertexAttribArray(a);
      for (const l of layers) {
        const z = this.levels[l.key]; if (!z || z[0] > this.top || off.has(l.key) || !l.triBuffer) continue;
        gl.uniform3fv(at.paint, this.view.paintOf(l));
        if (which === 'faces') {
          gl.bindBuffer(gl.ARRAY_BUFFER, l.triBuffer); gl.vertexAttribPointer(a, 2, gl.FLOAT, false, 0, 0); gl.vertexAttribDivisor(a, 0);
          gl.uniform1f(at.top, z[1]); gl.uniform1f(at.shade, 1); gl.drawArrays(gl.TRIANGLES, 0, l.triCount); ++this.drawn;
        } else if (l.lineBuffer) {  // each side of an outline, twice six corners of a wall
          gl.bindBuffer(gl.ARRAY_BUFFER, l.lineBuffer); gl.vertexAttribPointer(a, 4, gl.FLOAT, false, 0, 0); gl.vertexAttribDivisor(a, 1);
          gl.uniform2f(at.z, z[0], z[1]); gl.drawArraysInstanced(gl.TRIANGLES, 0, 6, l.lineCount / 2);
        }
      }
      gl.disableVertexAttribArray(a);
    }
    gl.bindVertexArray(null); gl.disable(gl.DEPTH_TEST);
  }
}
