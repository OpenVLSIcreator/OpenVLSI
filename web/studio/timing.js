// A finished chip's timing at every corner of its process, its worst paths step by step, and its power with what its supply wires lose.
import { call, look } from './core.js';
import { el, si } from './ui.js';

const ns = (v) => (v === undefined || v === null ? '' : `${Number(v.toFixed(3))} ns`), good = (v) => (v >= 0 ? 'pass' : 'fail');
const CORNER = { slow: 'slow: cells at their slowest, low supply, hot', typ: 'typical', fast: 'fast: cells at their quickest, high supply, cold' };

export class TimingView {
  constructor(run, shell) {
    this.run = run; this.shell = shell; this.time = null; this.power = null;
    this.verdict = el('b', {}); this.said = el('span', { class: 'said', role: 'status' }); this.body = el('div', { class: 'sheet' });
    this.near = el('input', { type: 'checkbox', onchange: () => this.load() });
    this.element = el('div', { class: 'editor' }, el('div', { class: 'toolbar' }, this.verdict, el('label', { title: 'A wire is slower while its neighbours switch the other way, and quicker while they switch with it' }, this.near, ' Count what neighbouring wires do'), this.said), this.body);
    this.ready = this.load();
  }
  close() {}
  shown() { this.shell.panel(null); }
  async load() {
    this.said.textContent = 'Working out every corner…';
    try {
      this.time = await call('timing_analyze', { run: this.run, ...(this.near.checked && { crosstalk: true }) });
      if (this.time.error) throw new Error(this.time.error);
      this.draw(); this.said.textContent = 'and the power…';
      this.power ??= await call('power_analyze', { run: this.run }); this.said.textContent = this.power.error ? `✗ ${this.power.error}` : '';
      this.draw();
    } catch (e) { this.said.textContent = `✗ ${e.message}`; }
  }
  draw() {
    const t = this.time, p = this.power?.power ? this.power : null, mw = (v) => `${si(v / 1000, 3)}W`;
    this.verdict.textContent = t.met ? 'Meets its clock at every corner' : 'Too slow, or too quick, at a corner'; this.verdict.className = t.met ? 'pass' : 'fail';
    const limit = Math.max(...t.corners.flatMap((c) => c.clocks.map((k) => k.min_period_ns)));
    this.body.replaceChildren(...[
      el('section', {}, el('h3', {}, 'Corners'), el('table', {}, el('thead', {}, el('tr', {}, ['', 'Time to spare', 'Held long enough by', 'Shortest clock period', 'Fastest clock'].map((h) => el('th', {}, h)))), el('tbody', {}, t.corners.map((c) => el('tr', {}, el('td', { title: CORNER[c.corner] ?? '' }, c.corner), el('td', { class: good(c.setup_slack_ns) }, ns(c.setup_slack_ns)), el('td', { class: good(c.hold_slack_ns) }, ns(c.hold_slack_ns)),
        el('td', {}, c.clocks.map((k) => ns(k.min_period_ns)).join(', ')), el('td', {}, c.clocks.map((k) => `${si(k.fmax_mhz * 1e6, 3)}Hz`).join(', ')))))),
      el('p', { class: 'about' }, `A chip has to work at all of them. Between its registers this one could run at ${si(1e9 / limit, 3)}Hz; what comes in and goes out may ask for more time. Wires: ${t.parasitics}.`)),
      this.paths('Slowest paths', t.setup, 'The signal has to be there before the next edge of the clock'), this.paths('Quickest paths', t.hold, 'The signal must not change before the register has read the last one'),
      p && el('section', {}, el('h3', {}, 'Power'), el('table', {}, el('thead', {}, el('tr', {}, ['', 'In cells', 'In wires', 'Leaking', 'All'].map((h) => el('th', {}, h)))), el('tbody', {}, Object.entries(p.power).map(([k, v]) => el('tr', {}, el('td', {}, k), ...['internal_mw', 'switching_mw', 'leakage_mw', 'total_mw'].map((x) => el('td', {}, mw(v[x]))))))), el('p', { class: 'about' }, `Activity: ${p.activity}.`)),
      p?.nets?.length && el('section', {}, el('h3', {}, 'Supply wires'), el('table', {}, el('thead', {}, el('tr', {}, ['Net', 'Most it loses', 'On average', 'Largest current', 'Of what the metal bears'].map((h) => el('th', {}, h)))), el('tbody', {}, p.nets.map((n) => el('tr', {}, el('td', {}, n.net), el('td', { title: `at ${n.worst_instance}` }, `${si(n.worst_drop_mv / 1000, 3)}V, ${n.worst_percent.toFixed(2)} %`), el('td', {}, `${si(n.average_drop_mv / 1000, 3)}V`), el('td', {}, `${si(n.max_current_ma / 1000, 3)}A`), el('td', { class: n.em ? good(-n.em.over_limit) : '' }, n.em ? `${(100 * n.em.worst_of_limit).toFixed(1)} %${n.em.over_limit ? `, ${n.em.over_limit} over` : ''}` : '')))))),
    ].filter(Boolean));
  }
  paths(title, list, about) {
    return list?.length > 0 && el('section', {}, el('h3', {}, title), el('p', { class: 'about' }, about), el('table', {}, el('thead', {}, el('tr', {}, ['From', 'To', 'Corner', 'To spare', ''].map((h) => el('th', {}, h)))), el('tbody', {}, list.slice(0, 8).map((p) => el('tr', {}, el('td', {}, p.startpoint), el('td', {}, p.endpoint), el('td', {}, p.corner), el('td', { class: good(p.slack_ns) }, ns(p.slack_ns)), el('td', {}, el('button', { class: 'quiet', onclick: () => this.steps(p, list === this.time.hold) }, 'Its steps')))))));
  }
  // One path, each step with the time it takes as a bar
  steps(p, hold) {
    // (a cell is two pins of it, in and out: a row for each, with its wire's time in it)
    const all = []; for (const s of p.steps) { const was = all.at(-1); if (was && s.instance && was.instance === s.instance) was.arrival_ns = s.arrival_ns; else all.push({ ...s }); }
    all.forEach((s, k) => { s.takes = k ? s.arrival_ns - all[k - 1].arrival_ns : 0; });
    const most = Math.max(...all.map((s) => s.takes), 1e-6), three = (v) => v.toFixed(3);
    this.shell.panel(`To ${p.endpoint}`, el('div', {}, el('p', { class: 'about' }, `There after ${ns(p.arrival_ns)}, ${hold ? 'and not wanted before' : 'wanted by'} ${ns(p.required_ns)}, at the ${p.corner} corner.`),
      el('table', { class: 'steps' }, el('thead', {}, el('tr', {}, ['Through', 'Takes, ns', 'At'].map((h) => el('th', {}, h)))), el('tbody', {}, all.map((s) => el('tr', { title: `${s.pin} ${s.cell}` }, el('td', {}, s.instance || s.pin), el('td', {}, el('span', { class: 'takes', style: `width:${Math.round(36 * Math.max(0, s.takes) / most)}px` }), three(s.takes)), el('td', {}, three(s.arrival_ns))))))));
  }
}
