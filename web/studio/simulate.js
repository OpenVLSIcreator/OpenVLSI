// A simulation view: its tests and their analyses, variables, corners and outputs with limits; Run, and the results against the limits.
import { call, look, on, stop } from './core.js';
import { WaveView } from './waves.js';
import { dialog, el, si } from './ui.js';

export class SimulateView {
  constructor(where, shell) {
    this.where = where; this.shell = shell; this.setup = null; this.history = null;
    this.body = el('div', { class: 'sheet' });
    this.said = el('span', { class: 'said', role: 'status' });
    this.go = el('button', { class: 'primary', onclick: () => (this.running ? stop() : this.run()) }, 'Run');
    this.element = el('div', { class: 'editor' }, el('div', { class: 'toolbar' }, this.go, this.said), this.body);
    this.stop = on('changed', (e) => { if (e.name === 'edit_undo' || e.name === 'edit_redo') this.load(); });
    this.ready = this.load();
  }
  close() { this.stop(); }
  shown() { this.shell.panel(null); }
  async load() {
    this.forms ??= new Map((await look('analysis_forms')).map((f) => [f.type, f]));
    let s = await look('ade_setup_get', this.where);
    if (!s.tests?.length) {
      const g = await look('ade_setup_suggest', this.where);
      s = g.setup ?? {}; this.said.textContent = g.notice ?? '';
      if (s.tests?.length) await this.keep(s, true);
    }
    this.setup = { variables: {}, corners: [], outputs: [], tests: [], nominal: true, ...s };
    const all = await look('ade_history_list', this.where).catch(() => []);
    if (all.length) this.history = await look('ade_history_get', { ...this.where, history: all.at(-1) }).catch(() => null);
    this.draw();
  }
  async keep(s = this.setup, quiet) {
    try { await call('ade_setup_set', { ...this.where, setup: s }); if (!quiet) this.said.textContent = ''; return true; } catch (e) { this.said.textContent = `Not saved: ${e.message}`; return false; }
  }
  async change(f) { f(this.setup); this.draw(); await this.keep(); }

  analysis(test, k) {
    const now = test.analyses[k], kinds = [...this.forms.values()], box = el('div', { class: 'fields' }), about = el('p', { class: 'about' });
    let inputs = [];
    const show = (type) => {
      const f = this.forms.get(type);
      about.textContent = f.about;
      inputs = f.fields.map((p) => [p, p.choices?.length ? el('select', {}, p.choices.map((c) => el('option', { selected: c === (now?.[p.name] ?? p.standard) }, c))) : el('input', { value: now?.type === type ? now[p.name] ?? '' : p.standard ?? '', spellcheck: false })]);
      box.replaceChildren(...inputs.map(([p, i]) => el('div', { class: 'field' }, el('label', {}, p.title, p.unit && el('small', {}, ` ${p.unit}`)), i, p.help && el('small', {}, p.help))));
    };
    const pick = el('select', { onchange: (e) => show(e.target.value) }, kinds.map((f) => el('option', { value: f.type, selected: f.type === (now?.type ?? 'ac') }, f.title)));
    show(now?.type ?? 'ac');
    dialog({ title: now ? 'Analysis' : 'Add an analysis', body: el('div', {}, el('div', { class: 'field' }, el('label', {}, 'Analysis'), pick), about, box), act: async () => {
      const a = { type: pick.value };
      for (const [p, i] of inputs) { if (i.value.trim()) a[p.name] = i.value.trim(); else if (p.required) throw new Error(`${p.title} is needed`); }
      await look('analysis_card', { analysis: a });  // refuses what will not run, with why
      await this.change(() => { now ? (test.analyses[k] = a) : test.analyses.push(a); });
    } });
  }

  draw() {
    const s = this.setup, cell = (o, key, props = {}) => el('input', { value: o[key] ?? '', spellcheck: false, 'aria-label': props.label ?? key, placeholder: props.placeholder ?? '', onchange: (e) => this.change(() => { const v = e.target.value.trim(); if (v) o[key] = v; else delete o[key]; }) });
    const gone = (list, k, what) => el('button', { class: 'quiet', 'aria-label': `Remove ${what}`, onclick: () => this.change(() => list.splice(k, 1)) }, '×');
    const vars = Object.entries(s.variables ?? {}), p = this.history?.points ?? [];
    const valueOf = (o) => (!o ? '' : o.error ? 'error' : typeof o.value === 'number' ? si(o.value, 5) : o.value?.wave ? 'waveform' : o.value?.re !== undefined ? `${si(o.value.re)}, ${si(o.value.im)}j` : '');
    this.body.replaceChildren(
      el('section', {}, el('h3', {}, 'Tests'), el('table', {}, el('thead', {}, el('tr', {}, ['On', 'Name', 'Design', 'Analyses', ''].map((h) => el('th', {}, h)))), el('tbody', {}, s.tests.map((t, k) => el('tr', {},
        el('td', {}, el('input', { type: 'checkbox', checked: t.enabled !== false, 'aria-label': `Run ${t.name}`, onchange: (e) => this.change(() => { t.enabled = e.target.checked; }) })), el('td', {}, cell(t, 'name')), el('td', {}, cell(t, 'design')),
        el('td', { class: 'chips' }, t.analyses.map((a, n) => el('span', {}, el('button', { onclick: () => this.analysis(t, n) }, [a.type, a.start && `${a.start} to ${a.stop}`, !a.start && a.stop && `to ${a.stop}`].filter(Boolean).join(' ')), gone(t.analyses, n, a.type))), el('button', { class: 'quiet', onclick: () => this.analysis(t) }, '+ Analysis')), el('td', {}, gone(s.tests, k, t.name))))))),
      el('section', {}, el('h3', {}, 'Outputs'), el('table', {}, el('thead', {}, el('tr', {}, ['Name', 'Expression', 'Least', 'Most', ...p.map((x) => `${x.corner}${x.temperature !== '27' ? ` ${x.temperature}°` : ''}`), ''].map((h) => el('th', {}, h)))),
        el('tbody', {}, s.outputs.map((o, k) => el('tr', {}, el('td', {}, cell(o, 'name')), el('td', { class: 'long' }, cell(o, 'expression')), el('td', {}, cell(o, 'min')), el('td', {}, cell(o, 'max')),
          p.map((x) => { const r = x.outputs?.[o.name]; return el('td', {}, x.test === o.test && r && el('button', { class: `value ${r.pass === true ? 'pass' : r.pass === false || r.error ? 'fail' : ''}`, title: r.error ?? r.steps?.join('\n') ?? '', onclick: () => this.behind(x, o) }, valueOf(r))); }), el('td', {}, gone(s.outputs, k, o.name))))),
      ), el('button', { class: 'quiet', onclick: () => this.output() }, '+ Output'), !s.outputs.length && el('p', { class: 'about' }, 'An output is a number read from the results, as bandwidth(VF(out), 3), held to a least and a most.')),
      el('div', { class: 'two' }, el('section', {}, el('h3', {}, 'Variables'), el('table', {}, el('tbody', {}, vars.map(([n, v]) => el('tr', {}, el('td', {}, n), el('td', {}, el('input', { value: v, 'aria-label': n, onchange: (e) => this.change(() => { s.variables[n] = e.target.value; }) })), el('td', {}, el('button', { class: 'quiet', 'aria-label': `Remove ${n}`, onclick: () => this.change(() => { delete s.variables[n]; }) }, '×'))))), ),
        el('button', { class: 'quiet', onclick: () => this.named('Variable', 'Values, a space between them to sweep', (n, v) => { s.variables[n] = v; }) }, '+ Variable')),
      el('section', {}, el('h3', {}, 'Corners'), el('table', {}, el('tbody', {}, s.corners.map((c, k) => el('tr', {}, el('td', {}, el('input', { type: 'checkbox', checked: c.enabled !== false, 'aria-label': `Run ${c.name}`, onchange: (e) => this.change(() => { c.enabled = e.target.checked; }) })), el('td', {}, cell(c, 'name')), el('td', {}, cell(c, 'temperature', { placeholder: '27', label: 'Temperature' }), ' °C'), el('td', {}, gone(s.corners, k, c.name)))))),
        el('button', { class: 'quiet', onclick: () => this.named('Corner', 'Temperature, °C', (n, v) => { s.corners.push({ name: n, temperature: v || '27' }); }) }, '+ Corner'))),
      ...(p.length ? [el('section', {}, el('h3', {}, this.history.name), el('table', {}, el('tbody', {}, p.map((x) => el('tr', {}, el('td', {}, x.test), el('td', {}, `${x.corner}, ${x.temperature} °C`), el('td', { class: x.status === 'done' ? 'pass' : 'fail' }, x.error ?? x.status), el('td', {}, x.dir && x.status === 'done' && el('button', { class: 'quiet', onclick: () => this.plot(x) }, 'Plot')))))))] : []));
  }
  named(what, second, put) {
    const a = el('input', { spellcheck: false }), b = el('input', { spellcheck: false });
    dialog({ title: `Add a ${what.toLowerCase()}`, ok: 'Add', body: el('div', { class: 'fields' }, el('div', { class: 'field' }, el('label', {}, 'Name'), a), el('div', { class: 'field' }, el('label', {}, second), b)), act: () => { if (!/^[A-Za-z_]\w*$/.test(a.value.trim())) throw new Error('A name is letters, digits and _'); return this.change(() => put(a.value.trim(), b.value.trim())).then(() => true); } });
  }
  output() {
    const n = el('input', { spellcheck: false }), e = el('input', { spellcheck: false, placeholder: 'bandwidth(VF(out), 3)' }), t = el('select', {}, this.setup.tests.map((x) => el('option', {}, x.name)));
    dialog({ title: 'Add an output', ok: 'Add', body: el('div', { class: 'fields' }, el('div', { class: 'field' }, el('label', {}, 'Name'), n), el('div', { class: 'field' }, el('label', {}, 'Expression'), e), el('div', { class: 'field' }, el('label', {}, 'Of the test'), t)), act: () => { if (!n.value.trim() || !e.value.trim()) throw new Error('Give a name and an expression'); return this.change((s) => s.outputs.push({ name: n.value.trim(), expression: e.value.trim(), test: t.value })).then(() => true); } });
  }
  async run() {
    if (!(await this.keep())) return;
    this.running = true; this.go.textContent = 'Stop'; this.said.textContent = 'Running…';
    const t = performance.now();
    try {
      this.history = await call('ade_run', this.where);
      const bad = this.history.points.filter((x) => x.status !== 'done');
      this.said.textContent = bad.length ? `✗ ${bad[0].error ?? bad[0].status}` : `${this.history.points.length} ${this.history.points.length === 1 ? 'point' : 'points'} in ${Math.round(performance.now() - t)} ms, on this computer`;
      this.draw();
      if (!this.setup.outputs.length && !bad.length) this.plot(this.history.points[0]);
    } catch (e) { this.said.textContent = `✗ ${e.message}`; } finally { this.running = false; this.go.textContent = 'Run'; }
  }
  async plot(point) {
    const first = await look('results_get', { run: point.dir, plot: 0 }).catch(() => null);
    const names = Object.keys(first?.vectors ?? {}).filter((v) => /^v\(/.test(v)).map((v) => v.slice(2, -1)), freq = first?.complex, op = !first || Object.values(first.vectors)[0]?.length === 1;
    const best = ['out', 'vout'].find((n) => names.includes(n)) ?? names[0];
    if (op) { const all = Object.entries(first?.vectors ?? {}); return dialog({ title: 'Operating point', body: el('dl', { class: 'op' }, all.flatMap(([k, v]) => [el('dt', {}, k), el('dd', {}, si(typeof v[0] === 'object' ? v[0].re : v[0], 5))])) }); }
    const of = (n) => (freq ? `dB20(VF(${n}))` : /^DC/i.test(first?.name) ? `VDC(${n})` : `VT(${n})`);
    this.shell.show(new WaveView({ run: point.dir, title: `${point.test} ${point.corner}`, expressions: best ? [of(best)] : [], of, ...this.design(point) }), 'wave', `${this.where.cell} waves`);
  }
  design(point) { const [library, cell, view] = (this.setup.tests.find((t) => t.name === point.test)?.design ?? '').split('/'); return { shell: this.shell, where: cell ? { library, cell, view } : null }; }
  async behind(point, output) {
    const b = await look('wave_behind', { run: point.dir, expression: output.expression }).catch(() => null);
    this.shell.show(new WaveView({ run: point.dir, title: output.name, expressions: b?.waves?.length ? b.waves : [output.expression], marks: (b?.places ?? []).map((p) => p.x), of: (n) => (/VF\(/.test(output.expression) ? `dB20(VF(${n}))` : /VDC\(/.test(output.expression) ? `VDC(${n})` : `VT(${n})`), ...this.design(point) }), 'wave', output.name);
  }
}
