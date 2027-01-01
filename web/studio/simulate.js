// A simulation view: its tests and their analyses, variables, corners and outputs with limits; Run, and the results against the limits.
import { background, call, look, on, stop } from './core.js';
import { WaveView } from './waves.js';
import { dialog, el, si, svg } from './ui.js';

export class SimulateView {
  constructor(where, shell) {
    this.where = where; this.shell = shell; this.setup = null; this.history = null;
    this.body = el('div', { class: 'sheet' });
    this.said = el('span', { class: 'said', role: 'status' });
    this.go = el('button', { class: 'primary', onclick: () => (this.running ? this.running.end() : this.run()) }, 'Run');
    this.mode = el('select', { 'aria-label': 'What to run', title: 'Monte Carlo runs the circuit again and again, each time with parts as they might come out of the factory' }, el('option', { value: 'corners' }, 'Corners and sweeps'), el('option', { value: 'montecarlo' }, 'Monte Carlo'));
    this.element = el('div', { class: 'editor' }, el('div', { class: 'toolbar' }, this.go, this.mode, this.said), this.body);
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
    await this.past();
    this.process = (await this.sections()).filter((f) => !/^mc/.test(f.section));
    this.draw();
  }
  // The runs there are, and one of them: the last, unless named
  async past(name) {
    this.runs = await look('ade_history_list', this.where).catch(() => []);
    if (this.runs.length) this.history = await look('ade_history_get', { ...this.where, history: name ?? this.runs.at(-1) }).catch(() => null);
  }
  // The sections of the process's model files: its corners, and those named mc..., which Monte Carlo draws from
  async sections() {
    // (a test may leave its models to its parts: then those a new simulation would name)
    const parts = (await look('ade_setup_suggest', this.where).catch(() => null))?.setup?.tests ?? [], files = new Set([...this.setup.tests, ...parts].flatMap((t) => t.models ?? []).filter((m) => m.section).map((m) => m.file)), found = [];
    for (const file of files) for (const [, section] of (await look('rtl_read', { file }).catch(() => '')).matchAll(/^\s*\.lib\s+(\w+)\s*$/gim)) if (section !== 'common') found.push({ file, section });
    return found;
  }
  async monteCarlo() {
    const had = this.setup.montecarlo ?? {}, found = (await this.sections()).filter((f) => /^mc/.test(f.section)), called = { mc: 'The whole chip and each part by itself', mc_process: 'The whole chip: all parts alike move together', mc_mismatch: 'Each part by itself: two alike differ' };
    const samples = el('input', { type: 'number', min: 1, value: had.samples ?? 100 }), seed = el('input', { type: 'number', min: 1, value: had.seed ?? 1 }), now = had.models?.[0]?.section;
    const what = el('select', {}, [...new Set(found.map((f) => f.section))].map((x) => el('option', { value: x, selected: x === (now ?? 'mc') }, called[x] ?? x)));
    const field = (label, input, note) => el('div', { class: 'field' }, el('label', {}, label), input, note && el('small', {}, note));
    return dialog({ title: 'Monte Carlo', ok: 'Set', body: el('div', { class: 'fields' }, field('Samples', samples, 'How many chips to try'), field('First random number', seed, 'The same one gives the same samples again'), found.length ? field('What varies', what) : el('p', { class: 'about' }, 'The models of this circuit have no statistics of their own. A variable can vary instead: give it a value such as agauss(1k, 100, 1), 1k with a spread of 100.')),
      act: () => this.change((s) => { const n = Math.round(Number(samples.value)); if (!(n > 0)) throw new Error('Samples is a whole number above 0'); s.montecarlo = { ...had, samples: n, seed: Math.max(1, Math.round(Number(seed.value)) || 1), ...(found.length && { models: found.filter((f) => f.section === what.value) }) }; }).then(() => true) });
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
    const s = this.setup, cell = (o, key, props = {}) => el('input', { value: o[key] ?? '', size: Math.min(44, Math.max(10, `${o[key] ?? ''}`.length + 1)), spellcheck: false, 'aria-label': props.label ?? key, placeholder: props.placeholder ?? '', onchange: (e) => this.change(() => { const v = e.target.value.trim(); if (v) o[key] = v; else delete o[key]; }) });
    const gone = (list, k, what) => el('button', { class: 'quiet', 'aria-label': `Remove ${what}`, onclick: () => this.change(() => list.splice(k, 1)) }, '×');
    const many = this.history?.mode === 'montecarlo', vars = Object.entries(s.variables ?? {}), p = many ? [] : this.history?.points ?? [];
    const valueOf = (o) => (!o ? '' : o.error ? 'error' : typeof o.value === 'number' ? si(o.value, 5) : o.value?.wave ? 'waveform' : o.value?.re !== undefined ? `${si(o.value.re)}, ${si(o.value.im)}j` : '');
    this.body.replaceChildren(
      el('section', {}, el('h3', {}, 'Tests'), el('table', {}, el('thead', {}, el('tr', {}, ['On', 'Name', 'Design', 'Analyses', 'Fast', ''].map((h) => el('th', {}, h)))), el('tbody', {}, s.tests.map((t, k) => el('tr', {},
        el('td', {}, el('input', { type: 'checkbox', checked: t.enabled !== false, 'aria-label': `Run ${t.name}`, onchange: (e) => this.change(() => { t.enabled = e.target.checked; }) })), el('td', {}, cell(t, 'name')), el('td', {}, cell(t, 'design')),
        el('td', { class: 'chips' }, t.analyses.map((a, n) => el('span', {}, el('button', { onclick: () => this.analysis(t, n) }, [a.type, a.start && `${a.start} to ${a.stop}`, !a.start && a.stop && `to ${a.stop}`].filter(Boolean).join(' ')), gone(t.analyses, n, a.type))), el('button', { class: 'quiet', onclick: () => this.analysis(t) }, '+ Analysis')), el('td', {}, el('input', { type: 'checkbox', checked: t.acceleration?.fast === '1', 'aria-label': `Fast transients for ${t.name}`, title: 'Transients of large transistor circuits: every distinct transistor is sampled from its model once, and only what moves is solved. Within about a picosecond of the general solver.', onchange: (e) => this.change(() => { const { fast, ...rest } = t.acceleration ?? {}; if (e.target.checked) rest.fast = '1'; if (Object.keys(rest).length) t.acceleration = rest; else delete t.acceleration; }) })), el('td', {}, gone(s.tests, k, t.name))))))),
      el('section', {}, el('h3', {}, 'Outputs'), el('table', {}, el('thead', {}, el('tr', {}, ['Name', 'Expression', 'Least', 'Most', ...p.map((x) => `${x.corner}${x.temperature !== '27' ? ` ${x.temperature}°` : ''}`), ''].map((h) => el('th', {}, h)))),
        el('tbody', {}, s.outputs.map((o, k) => el('tr', {}, el('td', {}, cell(o, 'name')), el('td', { class: 'long' }, cell(o, 'expression')), el('td', {}, cell(o, 'min')), el('td', {}, cell(o, 'max')),
          p.map((x) => { const r = x.outputs?.[o.name]; return el('td', {}, x.test === o.test && r && el('button', { class: `value ${r.pass === true ? 'pass' : r.pass === false || r.error ? 'fail' : ''}`, title: r.error ?? r.steps?.join('\n') ?? '', onclick: () => this.behind(x, o) }, valueOf(r))); }), el('td', {}, gone(s.outputs, k, o.name))))),
      ), el('button', { class: 'quiet', onclick: () => this.output() }, '+ Output'), !s.outputs.length && el('p', { class: 'about' }, 'An output is a number read from the results, as bandwidth(VF(out), 3), held to a least and a most.')),
      el('div', { class: 'two' }, el('section', {}, el('h3', {}, 'Variables'), el('table', {}, el('tbody', {}, vars.map(([n, v]) => el('tr', {}, el('td', {}, n), el('td', {}, el('input', { value: v, 'aria-label': n, onchange: (e) => this.change(() => { s.variables[n] = e.target.value; }) })), el('td', {}, el('button', { class: 'quiet', 'aria-label': `Remove ${n}`, onclick: () => this.change(() => { delete s.variables[n]; }) }, '×'))))), ),
        el('button', { class: 'quiet', onclick: () => this.named('Variable', 'Values, a space between them to sweep', (n, v) => { s.variables[n] = v; }) }, '+ Variable')),
      el('section', {}, el('h3', {}, 'Corners'), el('table', {}, el('tbody', {}, s.corners.map((c, k) => el('tr', {}, el('td', {}, el('input', { type: 'checkbox', checked: c.enabled !== false, 'aria-label': `Run ${c.name}`, onchange: (e) => this.change(() => { c.enabled = e.target.checked; }) })), el('td', {}, cell(c, 'name')), el('td', {}, cell(c, 'temperature', { placeholder: '27', label: 'Temperature' }), ' °C'), el('td', {}, this.speed(c)), el('td', {}, gone(s.corners, k, c.name)))))),
        el('button', { class: 'quiet', onclick: () => this.named('Corner', 'Temperature, °C', (n, v) => { s.corners.push({ name: n, temperature: v || '27' }); }) }, '+ Corner'))),
      el('section', {}, el('h3', {}, 'Monte Carlo'), s.montecarlo ? el('p', {}, `${s.montecarlo.samples} samples`, ' ', el('button', { class: 'quiet', onclick: () => this.monteCarlo() }, 'Change…')) : el('button', { class: 'quiet', onclick: () => this.monteCarlo() }, '+ Monte Carlo')),
      ...(this.runs?.length > 1 ? [el('section', {}, el('h3', {}, 'Results of'), el('select', { 'aria-label': 'Run', onchange: async (e) => { await this.past(e.target.value); this.draw(); } }, this.runs.toReversed().map((n) => el('option', { selected: n === this.history?.name }, n))), ' ', el('select', { 'aria-label': 'Beside', onchange: (e) => this.beside(e.target.value) }, el('option', { value: '' }, 'beside another…'), this.runs.toReversed().filter((n) => n !== this.history?.name).map((n) => el('option', {}, n))), this.compared = el('div', {}))] : []),
      ...(many ? [this.spread()] : []),
      ...(p.length ? [el('section', {}, el('h3', {}, this.history.name), el('table', {}, el('tbody', {}, p.map((x) => el('tr', {}, el('td', {}, x.test), el('td', {}, `${x.corner}, ${x.temperature} °C`), el('td', { class: x.status === 'done' ? 'pass' : 'fail' }, x.error ?? x.status, x.note && el('p', { class: 'about' }, x.note)), el('td', {}, x.dir && x.status === 'done' && el('button', { class: 'quiet', onclick: () => this.plot(x) }, 'Plot')))))))] : []));
  }
  // A Monte Carlo run: each output over the samples, as a histogram with its limits, and the share that meets them
  spread() {
    const h = this.history, rows = this.setup.outputs.map((o) => {
      const s = h.statistics?.[o.name], xs = h.points.filter((x) => x.test === o.test && typeof x.outputs?.[o.name]?.value === 'number').map((x) => ({ v: x.outputs[o.name].value, pass: x.outputs[o.name].pass, point: x }));
      if (!s?.n) return el('tr', {}, el('td', {}, o.name), el('td', { colspan: 5, class: 'fail' }, h.status === 'done' ? 'no sample gave a number' : h.status));
      const bins = Math.min(30, Math.max(8, Math.round(Math.sqrt(xs.length) * 1.5))), wide = (s.max - s.min) / bins || 1, all = Array.from({ length: bins }, () => [0, 0]);
      for (const x of xs) ++all[Math.min(bins - 1, Math.floor((x.v - s.min) / wide))][x.pass === false ? 1 : 0];
      const top = Math.max(...all.map(([a, b]) => a + b)), bar = (k, from, n, cls) => n > 0 && svg('rect', { x: k * 8, y: 48 - ((from + n) / top) * 48, width: 7, height: (n / top) * 48, class: cls });
      const worst = o.min || o.max ? xs.toSorted((a, b) => (a.pass === b.pass ? Math.abs(b.v - s.mean) - Math.abs(a.v - s.mean) : a.pass ? 1 : -1))[0] : null;
      return el('tr', {}, el('td', {}, o.name), el('td', {}, svg('svg', { viewBox: `0 0 ${bins * 8} 48`, width: bins * 8, height: 48, class: 'spread', role: 'img', 'aria-label': `${o.name}: ${s.n} samples from ${si(s.min, 4)} to ${si(s.max, 4)}` }, all.flatMap(([a, b], k) => [bar(k, 0, a, 'in'), bar(k, a, b, 'out')]))),
        el('td', {}, si(s.mean, 4)), el('td', {}, si(s.sd, 3)), el('td', {}, `${si(s.min, 4)} to ${si(s.max, 4)}`), el('td', { class: s.yield === undefined ? '' : s.yield === 1 ? 'pass' : 'fail' }, s.yield === undefined ? '' : `${(100 * s.yield).toFixed(1)} %`),
        el('td', {}, worst?.point.dir && el('button', { class: 'quiet', title: 'The waves of the sample furthest off', onclick: () => this.behind(worst.point, o) }, 'Its worst')));
    });
    const bad = h.points.filter((x) => x.status === 'error');
    return el('section', {}, el('h3', {}, `${h.name}, ${h.points.length} samples`), rows.length ? el('table', {}, el('thead', {}, el('tr', {}, ['Output', 'Spread', 'Mean', 'Deviation', 'From, to', 'Within limits', ''].map((x) => el('th', {}, x)))), el('tbody', {}, rows)) : el('p', { class: 'about' }, 'Add an output: Monte Carlo shows how it spreads, and how many samples keep its limits.'),
      bad.length ? el('p', { class: 'fail' }, `${bad.length} did not run: ${bad[0].error}`) : null);
  }
  // This run's figures beside an earlier one's, point by point
  async beside(other) {
    if (!other) return this.compared.replaceChildren();
    try {
      const c = await look('ade_compare', { ...this.where, history: this.history.name, against: other }), num = (v) => (typeof v === 'number' ? si(v, 4) : '');
      this.compared.replaceChildren(c.rows.length ? el('table', {}, el('thead', {}, el('tr', {}, ['Output', 'At', other, this.history.name, 'Change', ''].map((h) => el('th', {}, h)))), el('tbody', {}, c.rows.map((r) => el('tr', {}, el('td', {}, r.output), el('td', {}, `${r.point.corner ?? ''} ${r.point.temperature ?? ''} °C`), el('td', {}, num(r.b)), el('td', {}, num(r.a)),
        el('td', {}, typeof r.a === 'number' && typeof r.b === 'number' ? `${r.a >= r.b ? '+' : ''}${num(r.a - r.b)}${r.b ? ` (${(100 * (r.a - r.b) / Math.abs(r.b)).toFixed(1)} %)` : ''}` : ''), el('td', { class: /fails/.test(r.spec ?? '') ? 'fail' : 'pass' }, r.spec ?? ''))))) : el('p', { class: 'about' }, 'The two have no point in common'));
    } catch (e) { this.compared.replaceChildren(el('p', { class: 'fail' }, e.message)); }
  }
  // A corner's transistors: slow, fast, or as the tests have them
  speed(corner) {
    const names = [...new Set(this.process.map((f) => f.section))], called = { tt: 'typical', ss: 'slow', ff: 'fast', sf: 'slow n, fast p', fs: 'fast n, slow p', lo: 'passives at their least', hi: 'passives at their most', ll: 'capacitors at their least', hh: 'capacitors at their most' };
    const now = corner.models?.find((m) => names.includes(m.section))?.section ?? '';
    return names.length > 0 && el('select', { 'aria-label': `Process of ${corner.name}`, onchange: (e) => this.change(() => { const own = (corner.models ?? []).filter((m) => !this.process.some((f) => f.file === m.file)), more = this.process.filter((f) => f.section === e.target.value); if (own.length + more.length) corner.models = [...own, ...more]; else delete corner.models; }) },
      el('option', { value: '', selected: !now }, 'process as in the test'), names.map((n) => el('option', { value: n, selected: n === now }, called[n] ? `${n}: ${called[n]}` : n)));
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
    const mode = this.mode.value;
    if (mode === 'montecarlo' && !this.setup.montecarlo) return void this.monteCarlo();
    this.running = { end: stop }; this.go.textContent = 'Stop'; this.said.textContent = 'Running…';
    const t = performance.now();
    try {
      const job = this.running = await background('ade_run', { ...this.where, mode }); await job.done;
      this.history = await look('ade_history_get', { ...this.where, history: job.job.split('/').pop() }); this.runs = await look('ade_history_list', this.where);
      const bad = this.history.points.filter((x) => x.status !== 'done');
      this.said.textContent = bad.length ? `✗ ${bad[0].error ?? bad[0].status}` : `${this.history.points.length} ${this.history.points.length === 1 ? 'point' : 'points'} in ${si((performance.now() - t) / 1000, 3)}s, on this computer`;
      this.draw();
      if (!this.setup.outputs.length && !bad.length && mode === 'corners') this.plot(this.history.points[0]);
    } catch (e) { this.said.textContent = `✗ ${e.message}`; } finally { this.running = null; this.go.textContent = 'Run'; }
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
