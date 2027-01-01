// Ship It: what a shuttle run asks of a chip, line by line, each with what was found and a button that mends it; what the project says of itself; and the folder to hand in.
import { ChipView } from './chip.js';
import { ask, call, look, on } from './core.js';
import { TimingView } from './timing.js';
import { dialog, el, save } from './ui.js';
import { zip } from './zip.js';

const MARK = { met: '✓', 'not met': '✗', 'not checked': '?', 'does not apply': '' }, CLASS = { met: 'pass', 'not met': 'fail', 'not checked': 'warn' };

export class ShipView {
  constructor(what, shell) {  // what: { library, cell, view } of a layout, or { run }
    this.what = what; this.shell = shell; this.shuttle = null;
    this.pick = el('select', { 'aria-label': 'Shuttle', onchange: () => { this.shuttle = this.pick.value; this.load(); } });
    this.verdict = el('b', {}); this.said = el('span', { class: 'said', role: 'status' });
    this.body = el('div', { class: 'sheet' });
    this.element = el('div', { class: 'editor' }, el('div', { class: 'toolbar' }, this.pick, this.verdict, el('button', { class: 'plain', onclick: () => this.pack() }, 'Write the package…'), this.said), this.body);
    this.stop = on('changed', (e) => { if (/^(verify_|timing_analyze|layout_|edit_)/.test(e.name) && !this.busy && this.element.offsetParent) this.load(); });
    this.ready = look('shuttle_list', what.run ? { run: what.run } : { library: what.library }).then((all) => {
      this.all = all; this.shuttle = all[0]?.name;
      this.pick.replaceChildren(...all.map((s) => el('option', { value: s.name, title: s.about }, s.title)));
      if (!all.length) this.said.textContent = 'No shuttle run is known for this process';
      return all.length ? this.load() : null;
    });
  }
  close() { this.stop(); }
  shown() { this.shell.panel(null); if (this.list) this.load(); }
  async load() {
    const [list, facts] = await Promise.all([look('ship_checklist', { ...this.what, shuttle: this.shuttle }), look('project_get', { shuttle: this.shuttle })]).catch((e) => { this.said.textContent = `✗ ${e.message}`; return []; });
    if (!list) return;
    this.list = list; this.facts = facts;
    const open = list.lines.filter((l) => l.required && l.state !== 'met' && l.state !== 'does not apply').length;
    this.verdict.textContent = list.ready ? 'Ready to hand in' : `${open} of ${list.lines.filter((l) => l.required).length} things still asked for`;
    this.verdict.className = list.ready ? 'pass' : 'warn';
    this.draw();
  }
  draw() {
    const about = this.all.find((s) => s.name === this.shuttle)?.about;
    const line = (l) => el('tr', {}, el('td', { class: CLASS[l.state] ?? '', title: l.state }, MARK[l.state] ?? l.state), el('td', {}, el('b', {}, l.title), l.required ? null : el('small', {}, ' (not required)'), el('div', { class: 'about' }, l.found), l.note && el('div', { class: 'about' }, l.note)),
      el('td', {}, l.fix?.title && l.state !== 'met' && el('button', { class: 'plain', onclick: () => this.mend(l) }, l.fix.title), l.fix?.fact === 'explained' && l.state !== 'met' && el('button', { class: 'quiet', onclick: () => this.explain(l) }, 'Explain…')),
      el('td', {}, l.source?.url && el('a', { href: l.source.url, target: '_blank', rel: 'noopener noreferrer', title: `${l.source.title}, read ${l.source.read}` }, 'Who asks')));
    this.body.replaceChildren(
      el('section', {}, el('h3', {}, 'What is asked'), about && el('p', { class: 'about' }, about), el('table', { class: 'asked' }, el('tbody', {}, this.list.lines.map(line)))),
      el('section', {}, el('h3', {}, 'The project'), el('p', { class: 'about' }, 'What a data sheet needs, and the answers to what only the shuttle knows. Kept with the project; nothing is sent anywhere.'), el('div', { class: 'fields' }, this.facts.known.map((f) => this.fact(f)))));
  }
  // A fact's field, by its type; a table (pins, answers) has a row for each thing there is to say something of
  fact(f) {
    const now = this.facts.facts[f.name], put = (value) => this.set({ [f.name]: value === '' ? null : value }), id = `fact-${f.name}`;
    const input = f.type === 'lines' ? el('textarea', { id, rows: 3, value: now ?? '', onchange: (e) => put(e.target.value.trim()) })
      : f.type === 'choice' ? el('select', { id, onchange: (e) => put(e.target.value) }, el('option', { value: '' }, ''), (f.choices ?? f.values ?? []).map((c) => el('option', { value: c, selected: c === now }, c)))
      : f.type === 'texts' ? el('input', { id, value: (now ?? []).join(', '), placeholder: 'a comma between two', onchange: (e) => { const all = e.target.value.split(',').map((x) => x.trim()).filter(Boolean); put(all.length ? all : ''); } })
      : f.type === 'number' ? el('input', { id, type: 'number', value: now ?? '', onchange: (e) => put(e.target.value === '' ? '' : Number(e.target.value)) })
      : f.type === 'map' ? this.table(f, now ?? {})
      : el('input', { id, value: now ?? '', onchange: (e) => put(e.target.value.trim()) });
    return input && el('div', { class: 'field' }, el('label', { for: id }, f.title), input, el('small', {}, f.about));
  }
  table(f, now) {
    const asked = this.list.lines.filter((l) => l.fix?.fact === f.name && l.fix.key).map((l) => l.fix.key), keys = [...new Set([...(f.name === 'pins' ? this.list.pins ?? [] : asked), ...Object.keys(now)])];
    if (!keys.length) return null;
    const titled = (k) => this.list.lines.find((l) => l.fix?.key === k && f.name === 'answers')?.title ?? k;
    return el('table', { id: `fact-${f.name}` }, el('tbody', {}, keys.map((k) => el('tr', {}, el('td', {}, titled(k)), el('td', {}, el('input', { value: now[k] ?? '', 'aria-label': `${f.title}: ${titled(k)}`, 'data-key': k, onchange: (e) => this.set({ [f.name]: { [k]: e.target.value.trim() || null } }) }))))));
  }
  async set(facts) { try { await call('project_set', { facts }); this.said.textContent = ''; await this.load(); } catch (e) { this.said.textContent = `✗ ${e.message}`; } }
  async doing(what, work) { this.busy = true; this.said.textContent = `${what}…`; try { await work(); this.said.textContent = ''; } catch (e) { this.said.textContent = `✗ ${e.message}`; } finally { this.busy = false; } await this.load(); }
  // What a line's button does: goes to the fact, runs the check, shows the markers, or asks for what the command wants
  mend(l) {
    const { command, args, fact, key, form } = l.fix;
    if (command === 'project_set') {
      const at = key ? this.body.querySelector(`#fact-${fact} [data-key="${CSS.escape(key)}"]`) : document.getElementById(`fact-${fact}`);
      at?.scrollIntoView({ block: 'center' }); return at?.focus();
    }
    if (command === 'layout_view_markers') return this.shell.open({ library: args.library, cell: args.cell, view: args.view }, 'layout')?.ready?.then(() => this.shell.active.verify('verify_drc', { run: args.run }));
    // (what the desktop opens a window for: here the run's page, where a chip with pads is made too, or the editor)
    if (command === 'timing_view') return this.shell.show(new TimingView(args.run ?? this.what.run, this.shell), 'wave', `${(args.run ?? this.what.run).split('/')[0]} timing`);
    if (/^(flow_view|floorplan_view|flow_make_macro)$/.test(command)) return this.shell.show(new ChipView(args.run ?? this.what.run, this.shell), 'rtl', `${(args.run ?? this.what.run).split('/')[0]} chip`);
    if (command === 'editor_open') return this.shell.open({ library: args.library, cell: args.cell, view: args.view ?? 'layout' }, args.view === 'schematic' ? 'schematic' : 'layout');
    if (command === 'cell_rename') {
      const to = el('input', { spellcheck: false });
      return dialog({ title: `Rename ${args.cell}`, ok: 'Rename', body: el('div', { class: 'fields' }, el('div', { class: 'field' }, el('label', {}, 'Its new name'), to, el('small', {}, l.found))), act: async () => {
        await call('cell_rename', { library: args.library, cell: args.cell, to: to.value.trim() });
        if (this.what.cell === args.cell) this.what = { ...this.what, cell: to.value.trim() };
        await this.load();
      } });
    }
    if (form) return this.shell.command(command, args);
    return this.doing(l.fix.title === 'Run it' ? l.title : l.fix.title, () => call(command, { ...args, wait: true }));
  }
  explain(l) {
    const rules = this.list.broken ?? [l.fix.key], why = rules.map((r) => el('input', { value: this.facts.facts.explained?.[r] ?? '', spellcheck: true }));
    dialog({ title: 'Why this is right', ok: 'Keep', body: el('div', { class: 'fields' }, el('p', { class: 'about' }, 'A rule broken on purpose, and the reason, which goes into the package for the shuttle to read.'), rules.map((r, k) => el('div', { class: 'field' }, el('label', {}, r), why[k]))),
      act: () => this.set({ explained: Object.fromEntries(rules.map((r, k) => [r, why[k].value.trim() || null])) }).then(() => true) });
  }
  // The folder to hand in, as one .zip; a draft where something is missing
  pack() {
    const draft = !this.list.ready;
    dialog({ title: draft ? 'Write a draft' : 'Write the package', ok: 'Write it', body: el('p', {}, draft ? 'Something that is required is still missing, so this is a draft, and its files say so. ' : '', 'The layout, the netlists, the reports, what the project says of itself and every file\'s checksum, as one .zip. Nothing is sent: its README says how you hand it in.'), act: async () => {
      this.doing('Writing the package', async () => {
        const r = await call('ship_package', { ...this.what, shuttle: this.shuttle, draft }), files = {};
        for (const f of r.files) files[`${r.folder.split('/').pop()}/${f.file}`] = await ask('read', { path: `${r.folder}/${f.file}` });
        save(`${r.folder.split('/').pop()}.zip`, zip(files)); this.wrote = Object.keys(files);
      });
    } });
  }
}
