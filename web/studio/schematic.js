// The schematic and symbol editor. What is drawn comes from the desktop's own scene code (ov_scene); what is done is the desktop's commands, under its keys.
import { ask, call, look, on, tell } from './core.js';
import { Surface, color, roles } from './canvas.js';
import { dialog, el, menu, si } from './ui.js';

const GRID = 25, TEXT = 40;
const TURNS = { R0: [1, 0, 0, 1], R90: [0, -1, 1, 0], R180: [-1, 0, 0, -1], R270: [0, 1, -1, 0], MX: [1, 0, 0, -1], MY: [-1, 0, 0, 1], MXR90: [0, 1, 1, 0], MYR90: [0, -1, -1, 0] };
const turned = (a, b) => { const p = TURNS[a], q = TURNS[b], r = [q[0] * p[0] + q[1] * p[2], q[0] * p[1] + q[1] * p[3], q[2] * p[0] + q[3] * p[2], q[2] * p[1] + q[3] * p[3]]; return Object.keys(TURNS).find((k) => TURNS[k].every((v, i) => v === r[i])); };
const snap = (v) => Math.round(v / GRID) * GRID;

export class SchematicView {
  constructor(where, shell) {
    this.where = where; this.shell = shell; this.scene = null; this.chosen = new Set(); this.tool = 'select'; this.points = []; this.at = [0, 0]; this.orient = 'R0'; this.names = []; this.notes = []; this.nets = null; this.lit = null;
    this.surface = new Surface({ draw: (s, r) => this.draw(s, r), closest: 0.55 });
    this.status = el('span', { class: 'said', role: 'status' });
    this.bar = el('div', { class: 'toolbar', role: 'toolbar', 'aria-label': 'Schematic tools' });
    this.element = el('div', { class: 'editor' }, this.bar, this.surface.box, el('div', { class: 'foot' }, this.status, this.where_ = el('span', { class: 'coords' })));
    this.off = on('changed', () => this.load().catch((e) => this.say(`✗ ${e.message}`)));
    this.listen();
    this.ready = this.load(true);
  }
  get args() { return this.where; }
  is(kind) { return this.scene?.type === kind; }
  say(t) { this.status.textContent = t; }
  close() { this.off(); }
  shown() { this.surface.redraw(); this.surface.canvas.focus(); this.panel(); }

  async load(first) {
    try {
      this.scene = await ask('scene', this.where);
      this.broken = null;
    } catch (e) { this.broken = e.message; this.scene = { type: '', items: [], junctions: [], bounds: [0, 0, 0, 0] }; }
    const there = new Set(this.scene.items.map((i) => `${i.kind}:${i.key}`));
    this.chosen = new Set([...this.chosen].filter((k) => there.has(k)));
    if (first) { this.tools(); this.fit(); this.say(this.broken ?? ''); }
    this.panel();
    this.surface.redraw();
    if (this.is('schematic')) look('schematic_check', this.where).then((v) => { this.nets = v; if (first) this.light(this.shell.probed); this.surface.redraw(); }, () => { this.nets = null; });
  }
  // The net a wire, a name or a pin is on; and what another view, or this one, has lit
  netOf(i) { return !i ? null : i.kind === 'wire' ? this.nets?.wires[i.key] : i.kind === 'label' ? this.nets?.labels[i.key] : i.kind === 'pin' ? i.key : null; }
  isLit(i) { const l = this.lit; return !!l && (l.net ? this.netOf(i) === l.net : i.kind === 'instance' && i.key === l.instance); }
  light(what) {
    this.lit = what && what.library === this.where.library && what.cell === this.where.cell ? what : null;
    this.surface.redraw();
  }
  probe() {
    const o = this.objects(), i = o.length === 1 ? this.scene.items.find((x) => x.kind === o[0].kind && x.key === o[0].key) : null, net = this.netOf(i);
    const what = i && this.is('schematic') && (net || i.kind === 'instance') ? { library: this.where.library, cell: this.where.cell, ...(net ? { net } : { instance: i.key }) } : null;
    if (net) this.say(`Net ${net}`);
    this.light(what); this.shell.probe(what, this);
  }
  plot() { const net = this.lit?.net; net ? this.shell.plot(this.where, net) : this.say('Click on a wire first: V plots its voltage'); }
  fit() {
    const [x0, y0, x1, y1] = this.scene.bounds;
    this.surface.fit(this.scene.items.length ? [x0, y0, x1, y1] : [-900, -600, 900, 600]);
  }

  tools() {
    const b = (text, key, run) => el('button', { title: `${text} (${key})`, onclick: () => { run(); this.surface.canvas.focus(); } }, text, el('kbd', {}, key));
    const sch = this.is('schematic');
    this.bar.replaceChildren(
      ...(sch ? [b('Instance', 'I', () => this.askInstance()), b('Wire', 'W', () => this.use('wire')), b('Name', 'L', () => this.askNames('label')), b('Pin', 'P', () => this.askNames('pin')), el('i')]
        : [b('Line', 'L', () => this.use('line')), b('Rectangle', 'R', () => this.use('rect')), b('Pin', 'P', () => this.askNames('pin')), el('i')]),
      b('Rotate', sch ? 'R' : 'Shift+O', () => this.turn('R90')), b('Flip', sch ? 'Shift+R' : 'Y', () => this.turn('MY')), b('Delete', 'Del', () => this.remove()), b('Undo', 'U', () => this.undo()), b('Redo', 'Shift+U', () => this.undo('edit_redo')), el('i'),
      b('Fit', 'F', () => this.fit()), ...(sch ? [b('Check', 'X', () => this.check()), b('Symbol', 'Y', () => this.symbol()), b('Simulate', 'S', () => this.shell.simulate(this.where)), b('Layout', 'G', () => this.shell.layOut(this.where))] : []));
  }

  use(tool) {
    this.tool = tool; this.points = [];
    this.say({ select: '', wire: 'Wire: point at where it starts', line: 'Line: point at its start; a double click ends it', rect: 'Rectangle: point at a corner', instance: `${this.master?.cell}: point at where to place it (R turns it, Shift+R and T flip it, Esc ends)`, label: `Name a wire "${this.names[0]}": click on it`, pin: `Pin "${this.names[0]}": click at its place`, move: 'Move: point at where from, then where to' }[tool] ?? '');
    this.surface.canvas.style.cursor = tool === 'select' ? 'default' : 'crosshair';
    this.surface.redraw();
  }
  objects() { return [...this.chosen].map((k) => ({ kind: k.slice(0, k.indexOf(':')), key: k.slice(k.indexOf(':') + 1) })); }
  async do(name, args) {
    try { const v = await call(name, { ...this.where, ...args }); return v ?? true; } catch (e) { this.say(`✗ ${e.message}`); return undefined; }
  }
  async undo(which = 'edit_undo') {
    try { const v = await call(which, { library: this.where.library }); this.say(typeof v === 'string' ? `${which === 'edit_undo' ? 'Undone' : 'Done again'}: ${v}` : ''); } catch (e) { this.say(e.message); }
  }
  async remove() { if (this.chosen.size) { const objects = this.objects(); this.chosen.clear(); await this.do('objects_delete', { objects }); } }
  async turn(by) {
    if (this.tool === 'instance') { this.orient = turned(this.orient, by); await this.preview(); return; }
    if (!this.chosen.size) return this.say('Select something to turn');
    const all = this.scene.items.filter((i) => this.chosen.has(`${i.kind}:${i.key}`));
    const view = await look('view_get', this.where), one = all.length === 1 && all[0].kind === 'instance' ? view.instances.find((i) => i.name === all[0].key).at : null;
    const mid = one ?? [snap((Math.min(...all.map((i) => i.box[0])) + Math.max(...all.map((i) => i.box[2]))) / 2), snap((Math.min(...all.map((i) => i.box[1])) + Math.max(...all.map((i) => i.box[3]))) / 2)];
    await this.do('objects_turn', { objects: this.objects(), orient: by, x: mid[0], y: mid[1] });
  }

  async askInstance() {
    const libraries = await look('workspace_libraries'), all = [];
    for (const library of libraries) {
      const views = await look('library_views', { library });
      for (const [cell, vs] of Object.entries(views)) for (const v of vs) if (v.type === 'symbol' && !(library === this.where.library && cell === this.where.cell)) all.push({ library, cell, view: v.view });
    }
    if (!all.length) return this.shell.offerParts();
    const find = el('input', { placeholder: 'Find a part', 'aria-label': 'Find a part', autocomplete: 'off' }), list = el('div', { class: 'choices', role: 'listbox' });
    let shown = [], k = 0;
    const show = () => {
      const w = find.value.trim().toLowerCase();
      shown = all.filter((a) => `${a.cell} ${a.library}`.toLowerCase().includes(w)).slice(0, 200);
      k = Math.min(k, Math.max(0, shown.length - 1));
      list.replaceChildren(...shown.map((a, n) => el('button', { type: 'button', role: 'option', 'aria-selected': String(n === k), ondblclick: () => d.querySelector('form').requestSubmit(), onclick: () => { k = n; show(); find.focus(); } }, a.cell, el('small', {}, a.library))));
      list.querySelector('[aria-selected=true]')?.scrollIntoView({ block: 'nearest' });
    };
    find.addEventListener('input', () => { k = 0; show(); });
    find.addEventListener('keydown', (e) => { const by = { ArrowDown: 1, ArrowUp: -1 }[e.key]; if (by) { e.preventDefault(); k = Math.max(0, Math.min(shown.length - 1, k + by)); show(); } });
    const d = dialog({ title: 'Place a part', ok: 'Place', body: el('div', {}, find, list), act: async () => {
      if (!shown[k]) throw new Error('No part has that name');
      this.master = shown[k]; this.orient = 'R0';
      await this.preview();
      this.use('instance');
    } });
    show();
  }
  async preview() { this.ghost = await ask('placed', { ...this.master, orient: this.orient }); this.surface.redraw(); }
  askNames(tool) {
    const names = el('input', { placeholder: tool === 'pin' ? 'vin vout' : 'out', autocomplete: 'off', spellcheck: false, 'aria-label': 'Names' });
    const way = tool === 'pin' && el('select', { 'aria-label': 'Direction' }, ['input', 'output', 'inputOutput'].map((d) => el('option', {}, d)));
    dialog({ title: tool === 'pin' ? 'Pins' : 'Name a wire', ok: 'Place', body: el('div', { class: 'fields' }, el('div', { class: 'field' }, el('label', {}, 'Names, one per click'), names), way && el('div', { class: 'field' }, el('label', {}, 'Direction'), way)), act: () => {
      this.names = names.value.split(/\s+/).filter(Boolean);
      if (!this.names.length) throw new Error('Type a name');
      this.direction = way?.value;
      this.use(tool);
    } });
  }
  instances() { return this.objects().filter((o) => o.kind === 'instance').map((o) => o.key); }
  async match(type) {
    const all = await this.do('constraint_add', { type, instances: this.instances() });
    if (all) { const made = all.at(-1); this.say(made?.problem ? `Kept, but it cannot be drawn yet: ${made.problem}` : `Drawn as one in the layout: ${this.instances().join(' and ')}`); this.panel(); }
  }
  async check() {
    const r = await this.do('schematic_check', {});
    if (!r) return;
    const all = [...(r.errors ?? []).map((t) => ['fail', t]), ...(r.warnings ?? []).map((t) => ['warn', t])];
    this.say(all.length ? `${r.errors.length} errors, ${r.warnings.length} warnings` : `Clean: ${r.nets.length} nets`);
    if (all.length) dialog({ title: 'Check', body: el('ul', { class: 'found' }, all.map(([k, t]) => el('li', { class: k }, t))) });
  }
  async symbol() { if (await this.do('symbol_generate', { view: undefined, library: this.where.library, cell: this.where.cell })) this.shell.open({ ...this.where, view: 'symbol' }, 'symbol'); }

  // ---- The pointer and the keys
  listen() {
    const c = this.surface.canvas;
    let down = null;
    const at = (e) => this.surface.world(e);
    c.addEventListener('pointerdown', async (e) => {
      if (e.button !== 0 || e.altKey) return;
      const p = at(e), s = [snap(p[0]), snap(p[1])];
      if (this.tool !== 'select') return this.click(s, e);
      c.setPointerCapture(e.pointerId);
      down = { p, moved: false, id: e.pointerId };
      const { item } = await ask('hit', { ...this.where, x: p[0], y: p[1], tolerance: 6 / this.surface.scale });
      const i = this.scene.items[item], key = i && `${i.kind}:${i.key}`;
      if (!down) down = null; else down.key = key;
      if (!key) { if (!e.shiftKey) this.chosen.clear(); } else if (e.shiftKey) { this.chosen.has(key) ? this.chosen.delete(key) : this.chosen.add(key); } else if (!this.chosen.has(key)) this.chosen = new Set([key]);
      this.panel(); this.probe(); this.surface.redraw();
    });
    c.addEventListener('pointermove', (e) => {
      const p = at(e);
      this.at = [snap(p[0]), snap(p[1])];
      this.where_.textContent = `${this.at[0]}, ${this.at[1]}`;
      if (down && Math.hypot(p[0] - down.p[0], p[1] - down.p[1]) * this.surface.scale > 4) down.moved = true;
      this.drag = down?.moved ? { from: down.p, to: p, box: !down.key } : null;
      if (this.drag || this.tool !== 'select') this.surface.redraw();
    });
    c.addEventListener('pointerup', async () => {
      const d = this.drag; down = null; this.drag = null;
      if (!d) return this.surface.redraw();
      if (d.box) {
        const [x0, x1] = [Math.min(d.from[0], d.to[0]), Math.max(d.from[0], d.to[0])], [y0, y1] = [Math.min(d.from[1], d.to[1]), Math.max(d.from[1], d.to[1])];
        for (const i of this.scene.items) if (i.box[0] >= x0 && i.box[2] <= x1 && i.box[1] >= y0 && i.box[3] <= y1) this.chosen.add(`${i.kind}:${i.key}`);
        this.panel(); return this.surface.redraw();
      }
      const dx = snap(d.to[0] - d.from[0]), dy = snap(d.to[1] - d.from[1]);
      if (dx || dy) await this.do('objects_move', { objects: this.objects(), dx, dy });
      this.surface.redraw();
    });
    c.addEventListener('dblclick', () => { if (this.tool === 'wire' || this.tool === 'line') this.finish(); else if (this.tool === 'select' && this.chosen.size === 1 && [...this.chosen][0].startsWith('instance:')) this.shell.panelFocus(); });
    c.addEventListener('contextmenu', (e) => {
      e.preventDefault();
      const some = this.chosen.size > 0, inst = this.objects().find((o) => o.kind === 'instance'), two = this.instances().length;
      menu(e.clientX, e.clientY, [{ text: 'Rotate', key: 'R', off: !some, run: () => this.turn('R90') }, { text: 'Flip', key: 'Shift+R', off: !some, run: () => this.turn('MY') }, { text: 'Upside down', key: 'T', off: !some, run: () => this.turn('MX') }, { text: 'Match pair', key: 'Shift+M', off: two < 2, run: () => this.match('matched_pair') }, { text: 'Match mirror', off: two < 2, run: () => this.match('current_mirror') }, { text: 'Delete', key: 'Del', off: !some, run: () => this.remove() },
        { text: 'Open what it places', key: 'Shift+E', off: !inst, run: () => this.descend() }, { text: 'Plot its voltage', key: 'V', off: !this.lit?.net, run: () => this.plot() }, '-', { text: 'Place a part…', key: 'I', run: () => this.askInstance() }, { text: 'Wire', key: 'W', run: () => this.use('wire') }, { text: 'Fit', key: 'F', run: () => this.fit() }]);
    });
    c.addEventListener('keydown', (e) => {
      if (e.metaKey || e.ctrlKey || e.altKey) {
        if ((e.metaKey || e.ctrlKey) && e.key.toLowerCase() === 'z') { e.preventDefault(); this.undo(e.shiftKey ? 'edit_redo' : 'edit_undo'); }
        if ((e.metaKey || e.ctrlKey) && e.key.toLowerCase() === 'a') { e.preventDefault(); this.chosen = new Set(this.scene.items.map((i) => `${i.kind}:${i.key}`)); this.panel(); this.surface.redraw(); }
        return;
      }
      const sch = this.is('schematic'), k = (e.shiftKey ? 'Shift+' : '') + (e.key.length === 1 ? e.key.toUpperCase() : e.key);
      const run = { Escape: () => { if (this.points.length > 1) this.finish(); this.use('select'); }, Delete: () => this.remove(), Backspace: () => this.remove(), U: () => this.undo(), 'Shift+U': () => this.undo('edit_redo'), F: () => this.fit(), Q: () => this.shell.panelFocus(), M: () => this.chosen.size && this.use('move'), P: () => this.askNames('pin'), 'Shift+E': () => this.descend(), ']': () => this.surface.zoom(1.5), '[': () => this.surface.zoom(1 / 1.5), Enter: () => this.finish(),
        ...(sch ? { I: () => this.askInstance(), W: () => this.use('wire'), L: () => this.askNames('label'), R: () => this.turn('R90'), 'Shift+R': () => this.turn('MY'), T: () => this.turn('MX'), G: () => this.shell.layOut(this.where), 'Shift+M': () => this.match('matched_pair'), X: () => this.check(), Y: () => this.symbol(), S: () => this.shell.simulate(this.where), V: () => this.plot() } : { L: () => this.use('line'), R: () => this.use('rect'), 'Shift+O': () => this.turn('R90'), Y: () => this.turn('MY') }) }[k];
      const pan = { ArrowLeft: [-1, 0], ArrowRight: [1, 0], ArrowUp: [0, 1], ArrowDown: [0, -1] }[e.key];
      if (pan) { this.surface.fitTo = null; this.surface.x += pan[0] * 60 / this.surface.scale; this.surface.y += pan[1] * 60 / this.surface.scale; this.surface.redraw(); e.preventDefault(); } else if (run) { e.preventDefault(); run(); }
    });
  }
  async click(p) {
    if (this.tool === 'instance') { await this.do('instance_add', { master_library: this.master.library, master_cell: this.master.cell, master_view: this.master.view, x: p[0], y: p[1], orient: this.orient }); return; }
    if (this.tool === 'label' || this.tool === 'pin') {
      if (await this.do(`${this.tool}_add`, { name: this.names[0], x: p[0], y: p[1], ...(this.tool === 'pin' && { direction: this.direction }) })) { this.names.shift(); this.use(this.names.length ? this.tool : 'select'); }
      return;
    }
    if (this.tool === 'move') {
      this.points.push(p);
      if (this.points.length === 2) { const [a, b] = this.points; this.use('select'); await this.do('objects_move', { objects: this.objects(), dx: b[0] - a[0], dy: b[1] - a[1] }); }
      return;
    }
    if (this.tool === 'rect') { this.points.push(p); if (this.points.length === 2) { const points = this.points; this.points = []; await this.do('shape_add', { kind: 'rect', points }); } return this.surface.redraw(); }
    const last = this.points.at(-1);
    if (last && last[0] === p[0] && last[1] === p[1]) return;
    if (last && this.tool === 'wire') this.points.push(...this.corner(last, p));
    this.points.push(p);
    this.say(this.tool === 'wire' ? 'Next point; it ends on a pin or a wire, or with a double click' : 'Next point; a double click ends it');
    if (this.tool === 'wire' && this.points.length > 1 && (await ask('hit', { ...this.where, x: p[0], y: p[1], tolerance: 1 })).connects) this.finish();
    this.surface.redraw();
  }
  // The bend between two points that are not in line: the longer way first, unless that runs over a part's pin and the other way does not
  corner(a, b) {
    if (a[0] === b[0] || a[1] === b[1]) return [];
    const ways = [[b[0], a[1]], [a[0], b[1]]], pins = this.scene.pins ?? [];
    if (Math.abs(b[0] - a[0]) < Math.abs(b[1] - a[1])) ways.reverse();
    const on = (p, q, x, y) => (p[0] === q[0] ? x === p[0] && (y - p[1]) * (y - q[1]) <= 0 : y === p[1] && (x - p[0]) * (x - q[0]) <= 0);
    const over = (c) => { let n = 0; for (let k = 0; k < pins.length; k += 2) { const [x, y] = [pins[k], pins[k + 1]]; if (!(x === a[0] && y === a[1]) && !(x === b[0] && y === b[1]) && (on(a, c, x, y) || on(c, b, x, y))) ++n; } return n; };
    return [over(ways[1]) < over(ways[0]) ? ways[1] : ways[0]];
  }
  async finish() {
    const points = this.points; this.points = [];
    if (points.length > 1 && await (this.tool === 'wire' ? this.do('wire_add', { points }) : this.do('shape_add', { kind: 'line', points }))) this.say(this.tool === 'wire' ? 'Wire: point at where the next one starts (Esc ends)' : '');
    this.surface.redraw();
  }
  async descend() {
    const o = this.objects().find((x) => x.kind === 'instance');
    if (!o) return this.say('Select a part to open what it places');
    const [library, cell, view] = (await look('view_get', this.where)).instances.find((i) => i.name === o.key).master.split('/');
    const views = (await look('library_views', { library }))[cell] ?? [], s = views.find((v) => v.type === 'schematic') ?? views.find((v) => v.view === view);
    if (s) this.shell.open({ library, cell, view: s.view }, s.type);
  }

  // ---- The Properties panel, from the device's own form
  async panel() {
    if (this.shell.active !== this) return;
    const all = this.objects(), one = all.length === 1 ? all[0] : null;
    if (!one && this.instances().length > 1) return this.several(this.instances());
    if (!one) return this.shell.panel(all.length ? `${all.length} selected` : null);
    if (one.kind !== 'instance') return this.shell.panel(`${one.kind} ${one.key}`);
    const [f, held] = await Promise.all([look('device_form', { ...this.where, instance: one.key }).catch(() => null), this.is('schematic') ? look('constraint_list', this.where).catch(() => []) : []]);
    const with_ = held.filter((x) => x.instances.includes(one.key)).map((x) => `${{ matched_pair: 'Matched with', current_mirror: 'A mirror with', symmetry: 'Symmetric with' }[x.type] ?? x.type} ${x.instances.filter((i) => i !== one.key).join(', ')}`);
    if (!f || this.objects()[0]?.key !== one.key) return;
    this.shell.panel(f.title, el('div', { class: 'fields' }, el('div', { class: 'field' }, el('label', {}, 'Name'), el('input', { value: one.key, onchange: async (e) => { const to = e.target.value; if (await this.do('instance_rename', { instance: one.key, name: to })) { this.chosen = new Set([`instance:${to}`]); this.panel(); } } })),
      with_.map((t) => el('p', { class: 'about' }, t)),
      f.fields.map((p) => {
        const set = (v) => this.do('instance_set_params', { instance: one.key, params: { [p.name]: v } });
        const input = p.choices?.length ? el('select', { onchange: (e) => set(e.target.value) }, p.choices.map((c) => el('option', { selected: String(c) === p.value }, String(c)))) : el('input', { value: p.value ?? '', readOnly: !!p.fixed, spellcheck: false, onchange: (e) => set(e.target.value) });
        return el('div', { class: `field${p.standard ? ' standard' : ''}`, title: p.about ?? '' }, el('label', {}, p.title ?? p.name, p.unit && el('small', {}, ` ${p.unit}`)), input);
      })));
  }

  // Several parts: the values all of them have. One typed goes to each, as one step
  async several(names) {
    const forms = await Promise.all(names.map((instance) => look('device_form', { ...this.where, instance }).catch(() => null)));
    if (this.instances().join() !== names.join()) return;
    const same = forms.every(Boolean) ? forms[0].fields.filter((p) => !p.fixed && forms.every((f) => f.fields.some((q) => q.name === p.name && !q.fixed))) : [];
    this.shell.panel(`${names.length} parts`, el('div', { class: 'fields' }, same.map((p) => {
      const values = new Set(forms.map((f) => f.fields.find((q) => q.name === p.name).value)), one = values.size === 1;
      const set = async (e) => { if (e.target.value.trim() && await this.do('instances_set_params', { changes: names.map((instance) => ({ instance, params: { [p.name]: e.target.value } })) })) this.panel(); };
      return el('div', { class: `field${p.standard && one ? ' standard' : ''}`, title: p.about ?? '' }, el('label', {}, p.title ?? p.name, p.unit && el('small', {}, ` ${p.unit}`)), el('input', { value: one ? p.value ?? '' : '', placeholder: one ? '' : 'several values', spellcheck: false, 'aria-label': p.title ?? p.name, onchange: set }));
    })));
  }

  // ---- Drawing
  draw(s, r) {
    const g = s.canvas.getContext('2d'), c = roles();
    g.setTransform(r, 0, 0, r, 0, 0);
    g.fillStyle = color('canvas'); g.fillRect(0, 0, s.w, s.h);
    const step = GRID * 4 * s.scale;
    if (step > 7) {
      g.fillStyle = c[0];
      const x0 = ((s.px(0) % step) + step) % step, y0 = ((s.py(0) % step) + step) % step;
      for (let x = x0; x < s.w; x += step) for (let y = y0; y < s.h; y += step) g.fillRect(x - 0.5, y - 0.5, 1.5, 1.5);
    }
    const put = (item, dx = 0, dy = 0, role = null) => {
      const by = new Map();
      for (let k = 0; k < item.segs.length; k += 5) { const q = role ?? item.segs[k + 4]; if (!by.has(q)) by.set(q, []); by.get(q).push(k); }
      for (const [q, ks] of by) {
        g.strokeStyle = c[q]; g.lineWidth = q === 3 ? 1.5 : 1.25; g.beginPath();
        for (const k of ks) { g.moveTo(s.px(item.segs[k] + dx), s.py(item.segs[k + 1] + dy)); g.lineTo(s.px(item.segs[k + 2] + dx), s.py(item.segs[k + 3] + dy)); }
        g.stroke();
      }
      for (let k = 0; k < item.dots.length; k += 4) { g.fillStyle = c[role ?? item.dots[k + 3]]; const h = Math.max(1.5, item.dots[k + 2] * s.scale); g.fillRect(s.px(item.dots[k] + dx) - h, s.py(item.dots[k + 1] + dy) - h, 2 * h, 2 * h); }
      const size = TEXT * s.scale;
      if (size > 4) for (const [x, y, t, j, q] of item.texts) {
        g.font = `${size}px ui-monospace, Menlo, Consolas, monospace`; g.fillStyle = c[role ?? q];
        g.textAlign = j.endsWith('Left') ? 'left' : j.endsWith('Right') ? 'right' : 'center'; g.textBaseline = j.startsWith('lower') ? 'alphabetic' : j.startsWith('upper') ? 'top' : 'middle';
        g.fillText(t, s.px(x + dx), s.py(y + dy));
      }
    };
    const move = this.drag && !this.drag.box ? [snap(this.drag.to[0] - this.drag.from[0]), snap(this.drag.to[1] - this.drag.from[1])] : null;
    for (const i of this.scene?.items ?? []) {
      const sel = this.chosen.has(`${i.kind}:${i.key}`);
      if (this.isLit(i)) {  // under it, a broad band
        g.save(); g.strokeStyle = g.fillStyle = color('mark0'); g.globalAlpha = 0.5; g.lineWidth = 7; g.lineCap = 'round'; g.beginPath();
        for (let k = 0; k < i.segs.length; k += 5) { g.moveTo(s.px(i.segs[k]), s.py(i.segs[k + 1])); g.lineTo(s.px(i.segs[k + 2]), s.py(i.segs[k + 3])); }
        g.stroke();
        if (!i.segs.length) { const [x0, y0, x1, y1] = i.box; g.fillRect(s.px(x0) - 3, s.py(y1) - 3, (x1 - x0) * s.scale + 6, (y1 - y0) * s.scale + 6); }
        g.restore();
      }
      put(i, 0, 0, sel ? 7 : null);
      if (sel && move) put(i, ...move, 8);
      if (sel && this.tool === 'move' && this.points.length) put(i, this.at[0] - this.points[0][0], this.at[1] - this.points[0][1], 8);
    }
    put({ segs: [], dots: this.scene?.junctions ?? [], texts: this.notes });
    if (this.tool === 'instance' && this.ghost) put(this.ghost, ...this.at, 8);
    if ((this.tool === 'label' || this.tool === 'pin') && this.names[0]) put({ segs: [], dots: [0, 0, 8, 8], texts: [[0, 0, this.names[0], 'lowerLeft', 8]] }, ...this.at);
    if (this.points.length && ['wire', 'line', 'rect'].includes(this.tool)) {
      const last = this.points.at(-1), a = this.at;
      const path = this.tool === 'rect' ? [last, [a[0], last[1]], a, [last[0], a[1]], last] : [...this.points, ...(this.tool === 'wire' ? this.corner(last, a) : []), a];
      put({ segs: path.slice(1).flatMap((p, k) => [...path[k], ...p, 8]), dots: [], texts: [] });
    }
    if (this.drag?.box) { g.strokeStyle = c[7]; g.lineWidth = 1; g.setLineDash([4, 3]); g.strokeRect(s.px(this.drag.from[0]), s.py(this.drag.from[1]), (this.drag.to[0] - this.drag.from[0]) * s.scale, -(this.drag.to[1] - this.drag.from[1]) * s.scale); g.setLineDash([]); }
    if (this.scene && !this.scene.items.length) { g.fillStyle = color('muted'); g.font = '13px system-ui, sans-serif'; g.textAlign = 'center'; g.textBaseline = 'middle'; g.fillText(this.broken ?? (this.is('schematic') ? 'Empty. Press I to place a part, W to wire, P for a pin.' : 'Empty. Press L, R or P to draw.'), s.w / 2, s.h / 2); }
  }
  annotate(notes) { this.notes = notes; this.surface.redraw(); }
}
export { si, tell };
