// The window: the project on the left, tools in tabs, what is selected on the right, every command below.
import { ask, call, commands, look, on, start, stop, tell } from './core.js';
import { LayoutView } from './layout.js';
import { jobs } from './jobs.js';
import { Lessons } from './lessons.js';
import { measurable, MeasureView } from './measure.js';
import { RtlView } from './rtl.js';
import { SchematicView } from './schematic.js';
import { SimulateView } from './simulate.js';
import { commandDialog, dialog, el, fields, icon, menu, renew, save, titled } from './ui.js';
import { unzip, zip } from './zip.js';

const $ = (id) => document.getElementById(id);
const TYPES = { schematic: 'design', symbol: 'symbol', layout: 'layout', maestro: 'maestro', wave: 'wave', rtl: 'rtl' };

const GIVEN = /^(analogLib|sg13g2|sky130)(_|$)/;  // what comes with the app or a process, not drawn here
class Shell {
  tabs = []; active = null; panes = [null, null]; at = 0; split = false; before = []; stage = 'design'; folded = new Set(JSON.parse(localStorage.getItem('studio.folded') ?? '["analogLib"]'));

  // ---- Tabs
  show(view, type, title, key = {}) {
    const tab = { view, type, title, key: JSON.stringify(key) === '{}' ? `${type}:${title}:${Date.now()}` : JSON.stringify(key) };
    this.tabs.push(tab);
    $('tools').append(view.element);
    this.pick(tab);
    return view;
  }
  open(where, type) {
    const key = JSON.stringify(where), had = this.tabs.find((t) => t.key === key);
    if (had) return this.pick(had), had.view;
    const Made = { schematic: SchematicView, symbol: SchematicView, layout: LayoutView, maestro: SimulateView }[type];
    if (!Made) { this.say(`${titled(type)} views open in the desktop app`); return null; }
    return this.show(new Made(where, this), type, `${where.cell} ${where.view}`, where);
  }
  pick(tab, clicked = false) {  // clicked: by a click in it, which nothing may move from under
    document.body.classList.remove('listing');  // (on a phone the list lies over the work)
    if (tab) this.before = [tab, ...this.before.filter((t) => t !== tab)];
    if (!this.split || !tab) { this.panes = [tab ?? null, null]; this.at = 0; if (!tab) this.split = false; } else if (this.panes.includes(tab)) this.at = this.panes.indexOf(tab); else this.panes[this.at] = tab;
    this.active = tab?.view ?? null;
    for (const t of this.tabs) { const k = this.panes.indexOf(t); t.view.element.hidden = k < 0; t.view.element.style.order = k; t.view.element.classList.toggle('front', this.split && t === tab); }
    $('tools').classList.toggle('split', this.split);
    $('start').hidden = !!tab;
    this.drawTabs();
    if (!clicked) { this.panel(null); tab?.view.shown?.(); }
    document.title = tab ? `${tab.title} · OpenVLSI` : 'OpenVLSI Studio';
  }
  // Two views at once: this one, and the last other one, of the same cell if there is
  beside() {
    if (this.split) { this.split = false; return this.pick(this.tabs.find((t) => t.view === this.active)); }
    const here = this.tabs.find((t) => t.view === this.active), others = this.before.filter((t) => t !== here && this.tabs.includes(t));
    const other = others.find((t) => t.view.where?.cell === here?.view.where?.cell) ?? others[0];
    if (!here || !other) return this.say('Open a second view, and it goes beside this one');
    this.split = true; this.panes = [here, other]; this.at = 0;
    this.pick(other); this.pick(here);
  }
  // A net or a part, by its name in a cell: every view of that cell shows it. From null: to those just opened
  probe(what, from) { this.probed = what; for (const t of this.tabs) if (t.view !== from) t.view.light?.(what); }
  plot(where, net) {
    const t = this.before.find((x) => this.tabs.includes(x) && x.type === 'wave' && x.view.where?.library === where.library && x.view.where?.cell === where.cell);
    if (!t) return this.say('Simulate this cell first: its waves then take any net');
    t.view.add(t.view.of(net)); if (!this.panes.includes(t)) this.pick(t);
  }
  shut(tab) {
    if (tab.view.dirty && !confirm(`${tab.title} has changes that are not saved. Close it?`)) return;
    tab.view.close?.(); tab.view.element.remove();
    const k = this.tabs.indexOf(tab);
    this.tabs.splice(k, 1);
    if (this.panes.includes(tab)) this.split = false;
    this.pick(tab.view === this.active || !this.active ? this.tabs[Math.min(k, this.tabs.length - 1)] : this.tabs.find((t) => t.view === this.active));
  }
  drawTabs() {
    $('tabs').replaceChildren(el('button', { role: 'tab', 'aria-selected': String(!this.active), onclick: () => this.pick(null) }, 'Start'),
      ...this.tabs.map((t) => el('div', { class: 'tab', 'aria-selected': String(t.view === this.active) }, el('button', { role: 'tab', 'aria-selected': String(t.view === this.active), onclick: () => this.pick(t) }, icon(TYPES[t.type]), t.title), el('button', { class: 'quiet', 'aria-label': `Close ${t.title}`, onclick: () => this.shut(t) }, '×'))),
      this.tabs.length < 2 || !this.active ? '' : el('button', { class: 'beside', 'aria-pressed': String(this.split), title: 'Two views at once; click in one to work there', onclick: () => this.beside() }, 'Side by side'));
    $('tabs').querySelector('.tab[aria-selected=true]')?.scrollIntoView({ block: 'nearest', inline: 'nearest' });
  }

  // ---- Properties, on the right
  // The same panel drawn again (its view finished loading, a value changed elsewhere) keeps the field someone is in, and what they typed there so far
  panel(title, body) {
    const box = $('panel'), fields = () => [...box.querySelectorAll('input, select, button')], was = box.querySelector('h2')?.textContent === title ? fields().indexOf(document.activeElement) : -1, old = fields()[was];
    box.hidden = !title;
    if (!title) return;
    box.replaceChildren(el('h2', {}, title), body ?? '');
    const now = fields()[was], typed = old && old.value !== this.given?.get(old);
    this.given = new Map(fields().map((f) => [f, f.value]));
    if (now && now.type === old.type) { now.focus(); if (typed && old.type === 'text') now.value = old.value; }
  }
  panelFocus() { $('panel').querySelector('input:not([readonly])')?.focus(); }
  say(t) { $('kept').textContent = t; }

  // ---- The project, on the left
  async navigator() {
    const nav = $('nav'), filter = $('filter').value.trim().toLowerCase();
    for (const b of document.querySelectorAll('#rail button[data-stage]')) b.setAttribute('aria-pressed', String(b.dataset.stage === this.stage));
    if (this.stage === 'rtl') {
      const all = await look('rtl_design_list'), out = [el('button', { class: 'make', onclick: () => this.newRtl() }, icon('plus'), 'New design')];
      for (const d of all) out.push(el('div', { class: 'group' }, d.design ?? d), ...[...(d.verilog ?? []), ...(d.testbenches ?? [])].map((f) => el('button', { class: 'row', onclick: () => this.source(f, d.top) }, icon('rtl'), f.split('/').pop())));
      return nav.replaceChildren(...out);
    }
    if (this.stage === 'files') {
      const all = (await ask('list')).filter((f) => !f.path.includes('/.'));
      return nav.replaceChildren(...all.map((f) => el('button', { class: 'row', title: 'Download', onclick: async () => save(f.path.split('/').pop(), new Blob([await ask('read', { path: f.path })])) }, icon('view'), f.path.slice(6), el('small', {}, f.size > 1e6 ? `${(f.size / 1e6).toFixed(1)} MB` : `${Math.ceil(f.size / 1e3)} kB`))));
    }
    const libraries = await look('workspace_libraries'), out = [el('button', { class: 'make', onclick: () => this.newLibrary() }, icon('plus'), 'New library')];
    for (const library of libraries) {
      const held = await look('library_views', { library }).catch(() => null);  // null: its file is gone
      const cells = Object.entries(held ?? {}).filter(([c]) => !filter || c.toLowerCase().includes(filter) || library.toLowerCase().includes(filter));
      if (filter && !cells.length) continue;
      const open = filter || !this.folded.has(library);
      out.push(el('button', { class: 'row library', 'aria-expanded': String(!!open), onclick: () => this.fold(library), oncontextmenu: (e) => { e.preventDefault(); this.libraryMenu(e, library); } }, icon('library'), library, el('small', {}, String(cells.length))));
      if (!open) continue;
      for (const [cell, views] of cells) {
        out.push(el('div', { class: 'row cell', oncontextmenu: (e) => { e.preventDefault(); this.cellMenu(e, library, cell, views); } }, icon('cell'), el('span', {}, cell),
          el('span', { class: 'views' }, views.map((v) => el('button', { title: `Open ${cell} ${v.view}`, 'aria-label': `Open ${cell} ${v.view}`, onclick: () => this.open({ library, cell, view: v.view }, v.type) }, icon(TYPES[v.type] ?? 'view')))), el('button', { class: 'quiet', 'aria-label': `More for ${cell}`, onclick: (e) => this.cellMenu(e, library, cell, views) }, '⋯')));
      }
      if (!held) out.push(el('button', { class: 'row cell hint', onclick: () => call('library_undefine', { library }) }, 'Its file is missing. Take it out of the project'));
      else if (!cells.length) out.push(el('button', { class: 'row cell hint', onclick: () => this.newCell(library) }, 'New cell…'));
    }
    renew(nav, ...out);
  }
  fold(library) { this.folded.has(library) ? this.folded.delete(library) : this.folded.add(library); localStorage.setItem('studio.folded', JSON.stringify([...this.folded])); this.navigator(); }
  libraryMenu(e, library) { menu(e.clientX, e.clientY, [{ text: 'New cell…', run: () => this.newCell(library) }, { text: 'Import GDS…', run: () => this.importGds(library) }, '-', { text: 'Take out of the project', run: () => call('library_undefine', { library }).catch((x) => this.say(x.message)) }]); }
  cellMenu(e, library, cell, views) {
    const has = (t) => views.some((v) => v.type === t), make = (type) => async () => { try { const view = await call('view_create', { library, cell, type }); this.open({ library, cell, view: typeof view === 'string' ? view : type }, type); } catch (x) { this.say(x.message); } };
    menu(e.clientX, e.clientY, [...views.map((v) => ({ text: `Open ${v.view}`, run: () => this.open({ library, cell, view: v.view }, v.type) })), ...(measurable(library) ? [{ text: 'Measure its speed', run: () => this.show(new MeasureView({ library, cell }, this), 'design', `${cell} speed`) }] : []), '-', ...[['schematic', 'New schematic'], ['layout', 'New layout'], ['maestro', 'New simulation']].filter(([t]) => !has(t)).map(([t, text]) => ({ text, run: make(t) })), '-',
      { text: 'Copy…', run: () => commandDialog('cell_copy', { library, cell }) }, { text: 'Rename…', run: () => commandDialog('cell_rename', { library, cell }) }, { text: 'Delete…', run: () => dialog({ title: `Delete ${cell}?`, ok: 'Delete', body: el('p', {}, 'Its schematic, layout and other views go with it. Undo in the library brings it back.'), act: () => call('cell_delete', { library, cell }) }) }]);
  }

  // ---- Making things
  async kits(kitName = null) {
    const { KitView } = await import('./kits.js');
    return this.show(new KitView(this, kitName), 'design', 'Process kits', { kits: true });
  }
  async analysis(kind = 'congestion', run = '') {
    const { ANALYSIS_VIEWS } = await import('./analysis.js');
    const spec = ANALYSIS_VIEWS[kind];
    if (!spec) throw new Error(`Unknown analysis view: ${kind}`);
    const view = new spec.Ctor(this, run);
    return this.show(view, spec.stage, run ? `${run.split('/')[0]} ${spec.title.toLowerCase()}` : spec.title, { analysis: kind, run });
  }
  async bench(what = 'device', design = null) {
    const loaders = {
      device: () => import('./device.js'),
      eye: () => import('./eye.js'),
      field: () => import('./field.js'),
      board: () => import('./board.js'),
      soc: () => import('./soc.js'),
    };
    const of = { device: ['DeviceView', 'A transistor'], eye: ['EyeView', 'A fast link'], field: ['FieldView', 'Wires and their field'], board: ['BoardView', design ? `${design.design} on a board` : 'A board'], soc: ['SocView', 'A chip by hand'] }[what];
    const v = new (await loaders[what]())[of[0]](this, this.active, design);
    this.show(v, 'wave', of[1]); return v;
  }
  standardCells() {
    const kit = el('select', {}, [['ihp-sg13g2', 'IHP SG13G2, 130 nm'], ['sky130hd', 'SkyWater 130 nm']].map(([v, t]) => el('option', { value: v }, t)));
    dialog({ title: 'Standard cells', ok: 'Bring them in', body: el('div', { class: 'fields' }, el('div', { class: 'field' }, el('label', {}, 'Process'), kit, el('small', {}, 'The gates and flip-flops the foundry drew, as a library to open, learn from, use and measure.'))), act: async () => {
      await call('kit_install', { kit: kit.value }); const library = { 'ihp-sg13g2': 'sg13g2_stdcell', sky130hd: 'sky130_fd_sc_hd' }[kit.value];
      if (!(await look('workspace_libraries')).includes(library)) await call('pdk_install_cells', { kit: kit.value, set: 'stdcell' });
      this.folded.delete(library); this.stage = 'design'; this.navigator();
    } });
  }
  newLibrary() {
    const name = el('input', { value: 'mychip', spellcheck: false }), kit = el('select', {}, el('option', { value: '' }, 'None: ideal parts only'));
    look('kit_list').then((ks) => kit.append(...ks.filter((k) => k.for.includes('layout')).map((k) => el('option', { value: k.name }, k.title))));
    dialog({ title: 'New library', ok: 'Create', body: el('div', { class: 'fields' }, el('div', { class: 'field' }, el('label', {}, 'Name'), name), el('div', { class: 'field' }, el('label', {}, 'Process'), kit, el('small', {}, 'Its layers, rules and devices. The kits here are open ones.'))), act: async () => {
      const library = name.value.trim();
      await call('analog_lib_install');
      let process;
      if (kit.value) { const k = await call('kit_install', { kit: kit.value }); process = k.library; }
      await call('library_create', { library, ...(process && { process }) });
      this.newCell(library);
    } });
  }
  newCell(library) {
    const cell = el('input', { spellcheck: false, placeholder: 'amp' });
    dialog({ title: `New cell in ${library}`, ok: 'Create', body: el('div', { class: 'fields' }, el('div', { class: 'field' }, el('label', {}, 'Name'), cell)), act: async () => { const c = cell.value.trim(); await call('cell_create', { library, cell: c }); const v = await call('view_create', { library, cell: c, type: 'schematic' }); this.open({ library, cell: c, view: typeof v === 'string' ? v : 'schematic' }, 'schematic'); } });
  }
  async offerParts() { await call('analog_lib_install'); this.active?.askInstance?.(); }
  // A digital design from an example: under its own name, or that with a number where there is one
  async example(id) {
    const taken = (await look('rtl_design_list')).map((d) => d.design); let name = id;
    for (let k = 2; taken.includes(name); ++k) name = `${id}_${k}`;
    try { const d = await call('rtl_design_new', { design: name, example: id }); this.source(d.verilog[0], d.top); } catch (e) { dialog({ title: 'The example did not open', body: el('p', {}, e.message) }); }
  }
  async newRtl() { const f = el('input', { spellcheck: false, placeholder: 'counter' }); dialog({ title: 'New digital design', ok: 'Create', body: el('div', { class: 'fields' }, el('div', { class: 'field' }, el('label', {}, 'Name'), f, el('small', {}, 'It starts as a small working counter with a testbench.'))), act: async () => { const d = await call('rtl_design_new', { design: f.value.trim() }); this.source(d.verilog[0], d.top); } }); }
  source(file, top) { const had = this.tabs.find((t) => t.key === JSON.stringify({ file })); if (had) { this.pick(had); return had.view; } return this.show(new RtlView(file, top, this), 'rtl', file.split('/').pop(), { file }); }
  async simulate({ library, cell }) {
    const views = (await look('library_views', { library }))[cell] ?? [];
    let v = views.find((x) => x.type === 'maestro')?.view;
    if (!v) { const made = await call('view_create', { library, cell, type: 'maestro' }); v = typeof made === 'string' ? made : 'maestro'; }
    this.open({ library, cell, view: v }, 'maestro');
  }
  // A cell's layout, made from its schematic when there is none
  async layOut({ library, cell }) {
    const v = ((await look('library_views', { library }))[cell] ?? []).find((x) => x.type === 'layout');
    if (v) return this.open({ library, cell, view: v.view }, 'layout');
    try { const made = await call('view_create', { library, cell, type: 'layout' }), view = this.open({ library, cell, view: typeof made === 'string' ? made : 'layout' }, 'layout'); await view.ready; await view.generate(); } catch (e) { this.say(e.message); }
  }
  async importGds(library) {
    const f = await pickFile('.gds,.gds2,.gdsii');
    if (!f) return;
    try { const path = await ask('write', { path: `/work/${f.name.replace(/[^\w.-]/g, '_')}`, bytes: new Uint8Array(await f.arrayBuffer()) }); const r = await call('layout_import_gds', { library, file: path }); this.say(`${r.cells?.length ?? r.cells} cells read from ${f.name}`); if (r.top?.[0] ?? r.tops?.[0]) this.open({ library, cell: (r.top ?? r.tops)[0], view: 'layout' }, 'layout'); } catch (e) { dialog({ title: 'That file was not read', body: el('p', {}, e.message) }); }
  }
  async starter(id) {
    this.say('Making the project…');
    try { const r = await call('starter_open', { starter: id, simulate: true }); this.say(''); const [library, cell, view] = (r.open_view ?? '').split('/'); if (view) { this.open({ library, cell, view }, view.includes('layout') ? 'layout' : 'schematic'); } else { this.stage = 'rtl'; this.navigator(); if (r.rtl) this.source(r.rtl, r.design); } } catch (e) { this.say(e.message); }
  }

  // ---- The project as a file
  async exportProject() { const out = {}; for (const f of await ask('list')) out[f.path.slice(6)] = await ask('read', { path: f.path }); save('openvlsi-project.zip', zip(out)); }
  async importProject() {
    const f = await pickFile('.zip');
    if (!f) return;
    dialog({ title: `Open ${f.name}?`, ok: 'Open it', body: el('p', {}, 'It takes the place of the project here now. Export that first if you want to keep it.'), act: async () => { const entries = await unzip(await f.arrayBuffer()); for (const t of [...this.tabs]) { t.view.close?.(); t.view.element.remove(); } this.tabs = []; this.pick(null); await ask('replace', { entries }); this.navigator(); this.recent(); } });
  }

  // ---- Any command
  palette() {
    const find = el('input', { placeholder: 'Find a command or a cell', 'aria-label': 'Find a command or a cell', autocomplete: 'off' }), list = el('div', { class: 'choices', role: 'listbox' });
    const all = [{ name: 'New library', run: () => this.newLibrary() }, { name: 'New digital design', run: () => this.newRtl() }, { name: 'Process kits', about: 'Create, inspect, and edit process kits', run: () => this.kits() }, { name: 'Standard cells of a process', run: () => this.standardCells() }, { name: 'A transistor to try', run: () => this.bench() }, { name: 'A fast link to try', run: () => this.bench('eye') }, { name: 'Wires and their field, of this layout or an example', run: () => this.bench('field') }, { name: 'A board to try, its design run gate by gate', run: () => this.bench('board') }, { name: 'A chip put together by hand', run: () => this.bench('soc') }, { name: 'Jobs', run: jobs }, { name: 'Export the project', run: () => this.exportProject() }, { name: 'Open a project file', run: () => this.importProject() }, { name: 'Keyboard shortcuts', run: keys }, { name: 'What it is made of (licenses)', run: notices },
      ...[...cellsKnown].sort((a, b) => GIVEN.test(a.library) - GIVEN.test(b.library)).map((c) => ({ name: `${c.cell} ${c.view}`, about: c.library, run: () => this.open(c, c.type) })), ...[...commands.values()].map((c) => ({ name: c.name, about: c.description, run: () => this.command(c.name) }))];
    let shown = [], k = 0;
    const show = () => {
      const w = find.value.trim().toLowerCase().split(/[\s_]+/).filter(Boolean);
      shown = all.map((a) => { const n = a.name.toLowerCase(), t = `${n} ${(a.about ?? '').toLowerCase()}`; return [a, w.every((x) => t.includes(x)) ? w.reduce((s, x) => s + (n.startsWith(x) ? 3 : n.includes(x) ? 2 : 0), 0) : -1]; }).filter(([, s]) => s >= 0).sort((a, b) => b[1] - a[1]).slice(0, 60).map(([a]) => a);
      k = Math.max(0, Math.min(k, shown.length - 1));
      list.replaceChildren(...shown.map((a, n) => el('button', { type: 'button', role: 'option', 'aria-selected': String(n === k), onclick: () => { d.close(); a.run(); } }, a.name, a.about && el('small', {}, a.about))));
      list.querySelector('[aria-selected=true]')?.scrollIntoView({ block: 'nearest' });
    };
    const d = el('dialog', { class: 'palette', 'aria-label': 'Find a command' }, find, list);
    find.addEventListener('input', () => { k = 0; show(); });
    find.addEventListener('keydown', (e) => { const by = { ArrowDown: 1, ArrowUp: -1 }[e.key]; if (by) { e.preventDefault(); k += by; show(); } if (e.key === 'Enter' && shown[k]) { e.preventDefault(); d.close(); shown[k].run(); } });
    d.addEventListener('close', () => { d.remove(); tell('closed'); }); d.addEventListener('click', (e) => { if (e.target === d) d.close(); });
    document.body.append(d); d.showModal(); show();
  }
  command(name, args = {}) {
    const c = commands.get(name), here = { ...this.active?.where, ...args }, given = Object.fromEntries(Object.keys(c.params.properties ?? {}).filter((p) => here[p]).map((p) => [p, here[p]])), f = fields(c.params, given), out = el('pre', { class: 'log', hidden: true });
    dialog({ title: titled(name), ok: 'Run', wide: true, body: el('div', {}, el('p', { class: 'about', title: c.description }, c.description.split(/\.\s+(?=[A-Z])|;\s+[Rr]eturns\b/)[0].replace(/\.?$/, '.')), f.box, out), act: async () => { const v = await call(name, f.read()); out.hidden = false; out.textContent = typeof v === 'string' ? v : JSON.stringify(v, null, 2); return false; } });
  }

  async recent() {
    const [all, whole, learn] = await Promise.all([look('starter_list'), look('rtl_examples'), this.lessons.cards()]), mine = cellsKnown.filter((c) => c.type !== 'symbol' && !GIVEN.test(c.library)).slice(0, 12);
    renew($('start'), el('div', { class: 'welcome' }, el('h1', {}, 'OpenVLSI Studio'), el('p', {}, 'Draw, simulate and lay out a circuit. The engine is the desktop app\'s own, running in this browser; your designs stay on this computer.'),
      el('div', { class: 'cols' },
        el('section', {}, el('h2', {}, 'Start'), el('button', { class: 'link', onclick: () => this.newLibrary() }, 'New library'), el('button', { class: 'link', onclick: () => this.newRtl() }, 'New digital design'), el('button', { class: 'link', onclick: () => this.kits() }, 'Process kits'), el('button', { class: 'link', onclick: () => this.importProject() }, 'Open a project file'), el('button', { class: 'link', onclick: () => this.palette() }, 'Find a command'),
          mine.length ? el('h2', {}, 'In this project') : null, mine.map((c) => el('button', { class: 'link', onclick: () => this.open(c, c.type) }, `${c.cell} ${c.view}`, el('small', {}, c.library)))),
        el('section', {}, el('h2', {}, 'Learn by doing: the app looks at your drawing and ticks each step'), learn, el('h2', {}, 'Examples, made and simulated here'), whole.map((s) => el('button', { class: 'example', title: s.whose, onclick: () => this.example(s.example) }, el('b', {}, s.title), el('span', {}, s.summary))), all.map((s) => el('button', { class: 'example', onclick: () => this.starter(s.id) }, el('b', {}, s.title), el('span', {}, s.summary)))))));
  }
}

const pickFile = (accept) => new Promise((yes) => { const i = el('input', { type: 'file', accept, onchange: () => yes(i.files[0]) }); i.addEventListener('cancel', () => yes(null)); i.click(); });
let cellsKnown = [];
async function learnCells() {
  const out = [];
  for (const library of await look('workspace_libraries')) for (const [cell, views] of Object.entries(await look('library_views', { library }).catch(() => ({})))) for (const v of views) if (['schematic', 'symbol', 'layout', 'maestro'].includes(v.type)) out.push({ library, cell, view: v.view, type: v.type });
  cellsKnown = out;
}
function keys() {
  const rows = [['Anywhere', '⌘K', 'Find a command'], ['Drawing', 'F', 'Fit'], ['', '[ ]', 'Zoom out, in; or the wheel'], ['', 'Arrows, middle button', 'Move the view'], ['', 'U, Shift+U', 'Undo, redo'], ['', 'Del', 'Delete'], ['Schematic', 'I', 'Place a part'], ['', 'W', 'Wire'], ['', 'L', 'Name a wire'], ['', 'P', 'Pin'], ['', 'R, Shift+R, T', 'Rotate, flip, turn upside down'], ['', 'Shift+M', 'Match two parts'], ['', 'G', 'Lay it out'], ['', 'M', 'Move'], ['', 'Q', 'Properties'], ['', 'X', 'Check'], ['', 'Shift+E', 'Open what a part places'], ['', 'V', 'Plot a wire\'s voltage'], ['', 'S', 'Simulate'], ['Layout', 'R', 'Rectangle'], ['', 'P', 'Wire: a click a corner, Enter ends it'], ['', 'Click, Shift+click, drag', 'Select, one more, all within; drag what is selected to move it'], ['', 'M, C', 'Move, copy'], ['', '⌘C, ⌘V', 'Copy, paste in any layout'], ['', 'Shift+O', 'Turn'], ['', '3', 'As it is built, in 3D'], ['', 'S', 'Stretch an edge'], ['', 'Shift+S', 'Cut a piece out'], ['', 'Shift+M', 'Join shapes'], ['', 'L, O', 'Label, via'], ['', 'K', 'Ruler'], ['', 'G', 'Start from the schematic'], ['', 'W', 'Route every net'], ['', 'N', 'Show what is not joined']];
  dialog({ title: 'Keyboard shortcuts', body: el('table', { class: 'keys' }, el('tbody', {}, rows.map((r) => el('tr', {}, el('th', {}, r[0]), el('td', {}, el('kbd', {}, r[1])), el('td', {}, r[2]))))) });
}

const shell = new Shell();
shell.lessons = new Lessons(shell, $('learn'));
window.studio = { shell, call, look, ask };  // for tests, and for whoever likes a console

$('rail').append(...[['design', 'design', 'Design'], ['rtl', 'rtl', 'Digital'], ['files', 'files', 'Files']].map(([s, i, t]) => el('button', { 'data-stage': s, title: t, 'aria-label': t, onclick: () => { document.body.classList.toggle('listing', shell.stage !== s || !document.body.classList.contains('listing')); shell.stage = s; $('filter').hidden = s !== 'design'; shell.navigator(); } }, icon(i), el('span', {}, t))),
  el('button', { title: 'Commands', 'aria-label': 'Commands', class: 'low', onclick: () => { $('below').hidden = !$('below').hidden; } }, icon('console'), el('span', {}, 'Commands')));
$('filter').addEventListener('input', () => shell.navigator());
$('find').addEventListener('click', () => shell.palette());
async function notices() {
  const eng = await import('./engine.js');
  await eng.ready();
  const [own, models] = await Promise.all([
    fetch('/studio/notices.txt').then((r) => (r.ok ? r.text() : '')),
    eng.text('models-notices.txt').catch(() => ''),
  ]);
  dialog({ title: 'What OpenVLSI Studio is made of', wide: true, body: el('pre', { class: 'notices', tabindex: '0' }, `${own}\n${models}`) });
}
$('project').addEventListener('click', (e) => { const r = e.currentTarget.getBoundingClientRect(); menu(r.left, r.bottom + 4, [{ text: 'New library…', run: () => shell.newLibrary() }, { text: 'New digital design…', run: () => shell.newRtl() }, { text: 'Process kits…', run: () => shell.kits() }, { text: 'Standard cells of a process…', run: () => shell.standardCells() }, '-', { text: 'Scan chains…', run: () => shell.analysis('scan') }, { text: 'Power grid pattern…', run: () => shell.analysis('pg') }, { text: 'Channel congestion…', run: () => shell.analysis('congestion') }, { text: 'Timing budget…', run: () => shell.analysis('budget') }, { text: 'Path compare…', run: () => shell.analysis('compare') }, '-', { text: 'A transistor to try…', run: () => shell.bench() }, { text: 'A fast link to try…', run: () => shell.bench('eye') }, { text: 'Wires and their field…', run: () => shell.bench('field') }, { text: 'A board to try…', run: () => shell.bench('board') }, { text: 'A chip by hand…', run: () => shell.bench('soc') }, { text: 'Jobs…', run: jobs }, '-', { text: 'Export the project (.zip)', run: () => shell.exportProject() }, { text: 'Open a project file…', run: () => shell.importProject() }, '-', { text: 'What it is made of', run: notices }, '-', { text: 'Keyboard shortcuts', run: keys }]); });
// A key pressed while nothing has the focus is for the drawing in front: its shortcuts work without a click in it first
addEventListener('keydown', (e) => {
  const c = shell.active?.surface?.canvas;
  if (e.target !== document.body || !c || document.querySelector('dialog[open]')) return;
  c.focus();
  if (!c.dispatchEvent(new KeyboardEvent('keydown', { key: e.key, code: e.code, shiftKey: e.shiftKey, metaKey: e.metaKey, ctrlKey: e.ctrlKey, altKey: e.altKey, cancelable: true }))) e.preventDefault();
});
addEventListener('keydown', (e) => { if ((e.metaKey || e.ctrlKey) && e.key.toLowerCase() === 'k') { e.preventDefault(); if (!document.querySelector('dialog[open]')) shell.palette(); } });
// The drawing in front has the keys again once a dialog is done
on('closed', () => setTimeout(() => { if (!document.querySelector('dialog[open]')) shell.active?.surface?.canvas.focus(); }));
$('tools').addEventListener('pointerdown', (e) => { const t = shell.split && shell.tabs.find((x) => x.view !== shell.active && x.view.element.contains(e.target)); if (t) shell.pick(t, true); }, true);
on('busy', ({ name, seconds }) => { $('busy').hidden = false; $('doing').textContent = `${titled(name)}, ${seconds} s`; });
on('idle', () => { $('busy').hidden = true; $('halt').disabled = false; $('halt').textContent = 'Stop'; });
$('halt').addEventListener('click', () => { $('halt').disabled = true; $('halt').textContent = 'Stopping…'; stop(); });
addEventListener('beforeunload', (e) => { if (shell.tabs.some((t) => t.view.dirty)) e.preventDefault(); });

// The command window: what was run, and a line to run more
const log = (line, kind = '') => { const l = $('log'); l.append(el('div', { class: kind }, line)); while (l.childElementCount > 400) l.firstChild.remove(); l.scrollTop = l.scrollHeight; };
on('called', ({ name, args, value, error }) => { log(`${name} ${JSON.stringify(args)}`, 'ran'); log(error ? `✗ ${error}` : `→ ${JSON.stringify(value)?.slice(0, 400)}`, error ? 'fail' : 'gave'); });
on('log', ({ line }) => log(line, 'gave'));
on('saving', () => shell.say('Saving…'));
on('saved', () => shell.say('Saved in this browser'));
on('not-saved', ({ why }) => shell.say(`Not saved: ${why}. Export the project to keep it`));
on('fetching', ({ what }) => shell.say(`Fetching ${what}…`));
on('fetched', ({ what }) => shell.say(`${what} loaded`));
on('broken', ({ why }) => { $('loading').replaceChildren(el('p', {}, `The engine did not start: ${why}`)); });
$('run').addEventListener('keydown', async (e) => {
  if (e.key !== 'Enter' || !e.target.value.trim()) return;
  const [, name, args] = e.target.value.trim().match(/^(\S+)\s*(.*)$/s);
  try { const a = args ? JSON.parse(args) : {}; if (!commands.has(name)) throw new Error(`no command is called ${name}`); await call(name, a); e.target.value = ''; } catch (x) { if (!commands.has(name) || x instanceof SyntaxError) log(`✗ ${x.message}`, 'fail'); }
});

let waiting = null;
on('changed', () => { clearTimeout(waiting); waiting = setTimeout(async () => { await learnCells(); shell.navigator(); shell.recent(); }, 60); });

let step = 'starting';
on('step', ({ what }) => { step = what; if ($('loading')) $('loading').firstChild.textContent = `${titled(what)}…`; });
const slow = setTimeout(() => $('loading')?.append(el('p', {}, `This is taking longer than it should (${step}). `, el('button', { class: 'primary', onclick: () => location.reload() }, 'Reload'))), 15000);
try {
  if (!crossOriginIsolated) throw new Error('this page has to be served with its isolation headers (web/serve.mjs, or Vercel)');
  const storage = await start();
  $('count').textContent = `${commands.size} commands`;
  step = 'reading your project';
  await learnCells();
  await shell.navigator();
  await shell.recent();
  clearTimeout(slow);
  $('loading').remove();
  shell.drawTabs();
  const asked = new URLSearchParams(location.search), lesson = asked.get('lesson'), view = asked.get('open');  // (from the site's first page)
  if (lesson || view) history.replaceState(null, '', location.pathname);
  if (lesson && (await shell.lessons.list()).some((l) => l.lesson === lesson)) shell.lessons.start(lesson);
  else if (view === 'kits') shell.kits();
  else if (['scan', 'pg', 'congestion', 'budget', 'compare'].includes(view)) shell.analysis(view);
  else if (['device', 'eye', 'field', 'board', 'soc'].includes(view)) shell.bench(view);
  else shell.lessons.resume();
  shell.say({ kept: cellsKnown.length ? 'Your project, as you left it' : '', 'other-tab': 'Open in another tab too: what you do here is not kept', none: 'This browser keeps no files here (a private window?): export the project to keep it' }[storage]);
} catch (e) { $('loading')?.replaceChildren(el('p', {}, `The engine did not start: ${e.message}`)); }

if ('serviceWorker' in navigator && (location.protocol === 'https:' || location.hostname === 'localhost')) {
  navigator.serviceWorker.register('/sw.js').catch(() => {});
}
