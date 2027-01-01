// A board to try a design on: Yosys makes gates of its Verilog, and they run here, with its inputs as switches and its outputs as lights.
import { Bench } from './bench.js';
import { call, look, tell } from './core.js';
import { Gates } from './gates.js';
import { el } from './ui.js';

let EXAMPLES = [];  // {title, about, verilog, netlist}: the engine's, the same as the desktop app's
const CLOCKS = [['One edge a second', 1], ['Ten a second', 10], ['A thousand a second', 1000], ['As fast as it goes', Infinity]], LOW = /^n_?(rst|reset)|(rst|reset)_?(n|ni|b|l)$/i;

export class BoardView extends Bench {
  // design: one of the workspace's own ({design, top, verilog}), or an example where there is none
  constructor(shell, _, design = null) {
    const what = { demoProgram: 0, speed: 1 };
    super(shell, 'board', [what], design ? ['The board', 'Inside'] : ['The board', 'A pipeline', 'Inside']);
    this.design = design;
  }
  get now() { return this.of[0]; }
  // What a lesson sets: the example, its switches and buttons, and how many edges to go on by
  async set(a) {
    await super.set(a);
    if (a.switches !== undefined) this.put('sw', a.switches);
    if (a.buttons !== undefined) this.put('btn', a.buttons);
    if (a.reset) this.restart();
    if (a.stepCycles) this.step(a.stepCycles);
    this.held = null; this.draw(); tell('plots');
  }
  trial() { return { open: true, tab: this.tab, demoProgram: this.design ? -1 : this.now.demoProgram, design: this.design?.design ?? EXAMPLES[this.now.demoProgram]?.title, cycle: this.cycle ?? 0, switches: Number(this.given?.sw ?? 0), buttons: Number(this.given?.btn ?? 0), gates: this.gates?.size ?? 0, registers: this.gates?.registers.length ?? 0,
    said: this.talk?.text ?? '', leds: this.gates?.ports.led ? Number(this.gates.get('led')) : 0, sevenSegHex: this.gates?.ports.hex ? Number(this.gates.get('hex')) : 0 }; }
  close() { this.pause(); super.close(); }
  async solve() {
    await 0;  // (the first is asked for before the design is known)
    if (!EXAMPLES.length) EXAMPLES = await look('board_examples');
    const of = this.design ?? this.now.demoProgram;
    if (this.made === of) return;
    this.pause(); this.gates = null; this.why = ''; this.making = true; this.draw();
    try { this.netlist = this.design ? (await call('rtl_gates', { design: this.design.design })).netlist : EXAMPLES[of].netlist; this.restart(); } catch (e) { this.gates = null; this.why = e.message; }
    this.making = false; this.made = of; this.held = null;
  }
  restart() {
    const g = this.gates = new Gates(this.netlist), into = Object.keys(g.ports).filter((p) => g.ports[p].direction === 'input');
    this.clock = into.find((p) => g.ports[p].bits.length === 1 && /clk|clock/i.test(p)); this.reset = into.find((p) => g.ports[p].bits.length === 1 && /rst|reset/i.test(p));
    this.inputs = into.filter((p) => p !== this.clock && p !== this.reset); this.outputs = Object.keys(g.ports).filter((p) => g.ports[p].direction === 'output' && !/^pixel(_[xy])?$/.test(p));
    this.screen = ['pixel', 'pixel_x', 'pixel_y'].every((p) => g.ports[p]) ? new ImageData(64, 32) : null; this.past = []; this.cycle = 0;
    const valid = this.outputs.find((p) => /valid$/.test(p) && g.ports[p].bits.length === 1 && g.ports[p.replace(/valid$/, 'data')]?.bits.length === 8); this.talk = valid && { valid, data: valid.replace(/valid$/, 'data'), text: '' };  // letters it sends, one at a time
    this.given = Object.fromEntries(this.inputs.map((p) => [p, this.given?.[p] ?? 0n])); for (const p of this.inputs) g.set(p, this.given[p]);
    if (this.reset) { const on = LOW.test(this.reset) ? 0 : 1; g.set(this.reset, on); g.settle(); if (this.clock) { g.tick(this.clock); g.tick(this.clock); } g.set(this.reset, 1 - on); }
    g.settle(); this.keep();
  }
  put(port, value) { const g = this.gates; if (!g?.ports[port]) return; this.given[port] = BigInt.asUintN(g.ports[port].bits.length, BigInt(value)); if (this.clock) g.set(this.clock, 0); g.set(port, this.given[port]); g.settle(); this.paint(); tell('plots'); }
  keep() { this.past.push([this.cycle, ...this.gates.registers.slice(0, 40).map((r) => (r.bits.length > 32 ? this.gates.read(r.bits) : this.gates.small(r.bits)))]); if (this.past.length > 16) this.past.shift(); }
  edge() {
    const g = this.gates; g.tick(this.clock); ++this.cycle;
    if (this.screen) { const at = (g.small(g.ports.pixel_y.bits) % 32 * 64 + g.small(g.ports.pixel_x.bits) % 64) * 4, on = g.small(g.ports.pixel.bits); this.screen.data.set(on ? [94, 224, 245, 255] : [16, 24, 34, 255], at); }
    if (this.talk && g.small(g.ports[this.talk.valid].bits)) this.talk.text = (this.talk.text + String.fromCharCode(g.small(g.ports[this.talk.data].bits))).slice(-4000);
    this.keep();
  }
  step(n) { if (!this.gates || !this.clock) return; for (let k = 0; k < n; ++k) this.edge(); this.paint(); tell('plots'); }
  pause() { cancelAnimationFrame(this.frame); this.frame = 0; if (this.go) this.go.textContent = 'Run'; }
  run() {
    if (this.frame) { this.pause(); return tell('plots'); }
    this.go.textContent = 'Stop'; let last = performance.now(), owed = 1;
    const turn = (now) => {
      if (!this.element.isConnected) return this.pause();
      owed = Math.min(owed + (now - last) / 1000 * CLOCKS[this.now.speed][1], 1e6); last = now;
      try { for (const until = performance.now() + 10; owed >= 1 && performance.now() < until; --owed) this.edge(); } catch (e) { this.pause(); this.why = e.message; return this.draw(); }
      this.paint(); this.frame = requestAnimationFrame(turn);
    };
    this.frame = requestAnimationFrame(turn);
  }
  paint() { for (const f of this.live ?? []) f(); }
  controls() {
    const speed = this.choice(this.now, 'speed', CLOCKS.map((c) => c[0]), 'Clock'), no = !this.gates || !this.clock, b = (text, act, off = no) => el('button', { type: 'button', disabled: off, onclick: act }, text);
    this.go = b(this.frame ? 'Stop' : 'Run', () => this.run());
    return [this.design ? '' : this.choice(this.now, 'demoProgram', EXAMPLES.map((e) => e.title), 'Design'), speed, el('div', { class: 'go' }, this.go, b('One edge', () => this.step(1)), b('8 edges', () => this.step(8)), b('Reset', () => { this.restart(); this.held = null; this.draw(); tell('plots'); }, !this.gates))];
  }
  pages() { return this.design ? [() => this.board(), () => this.inside()] : [() => this.board(), () => this.pipeline(), () => this.inside()]; }
  waiting() { return this.making ? [el('p', { role: 'status' }, 'Yosys is making gates of the Verilog…')] : [el('p', {}, 'This design cannot run here:'), el('pre', {}, this.why)]; }
  board() {
    this.live = [];
    if (!this.gates) return this.waiting();
    const g = this.gates, bits = (port, of) => {  // the highest at the left
      const n = g.ports[port].bits.length, out = [];
      for (let k = Math.min(n, 32) - 1; k >= 0; --k) out.push(of(k));
      return el('span', { class: 'bits' }, out);
    };
    const hex = (port) => { const o = el('output', { class: 'hex' }), n = Math.ceil(g.ports[port].bits.length / 4), show = () => { o.textContent = g.get(port).toString(16).toUpperCase().padStart(n, '0'); }; show(); this.live.push(show); return o; };
    const given = this.inputs.map((p) => el('tr', {}, el('th', {}, p), el('td', {}, bits(p, (k) => { const b = el('button', { type: 'button', class: 'switch', role: 'switch', 'aria-label': `${p}[${k}]`, title: `${p}[${k}]`, onclick: () => this.put(p, this.given[p] ^ 1n << BigInt(k)) }), show = () => b.setAttribute('aria-checked', String(!!(this.given[p] >> BigInt(k) & 1n))); show(); this.live.push(show); return b; })), el('td', {}, hex(p))));
    const shown = this.outputs.map((p) => el('tr', {}, el('th', {}, p), el('td', {}, bits(p, (k) => { const b = el('i', { class: 'light', title: `${p}[${k}]` }), show = () => b.classList.toggle('on', !!(g.get(p) >> BigInt(k) & 1n)); show(); this.live.push(show); return b; })), el('td', {}, hex(p))));
    const said = el('p', { class: 'said' }), tellCycle = () => { said.textContent = `${this.cycle.toLocaleString('en')} clock edges. ${g.size.toLocaleString('en')} gates, ${g.flops.length.toLocaleString('en')} flip-flops${g.rams.length ? `, ${g.rams.length} ${g.rams.length === 1 ? 'memory' : 'memories'}` : ''}.`; }; tellCycle(); this.live.push(tellCycle);
    let screen = '';
    if (this.screen) { screen = el('canvas', { class: 'screen', width: 64, height: 32, role: 'img', 'aria-label': 'The screen' }); const show = () => screen.getContext('2d').putImageData(this.screen, 0, 0); show(); this.live.push(show); }
    let says = ''; if (this.talk) { const pre = el('pre', {}), show = () => { pre.textContent = this.talk.text || ' '; }; show(); this.live.push(show); says = el('div', {}, el('b', {}, `What it sends (${this.talk.data})`), pre); }
    return [el('p', {}, this.design ? `${this.design.top}, as its Verilog is now saved.` : EXAMPLES[this.now.demoProgram].about), this.clock ? '' : el('p', { class: 'about' }, 'It has no input named for a clock: its outputs follow its inputs at once.'), screen,
      el('table', { class: 'pins' }, el('tbody', {}, given, shown)), says, said, this.design ? '' : el('details', {}, el('summary', {}, 'Its Verilog'), el('pre', {}, EXAMPLES[this.now.demoProgram].verilog)),
      el('p', { class: 'about' }, 'These are the design\'s own gates, each worked out at every edge: what it does, not how fast. Flip-flops start at 0, or as its Verilog says.')];
  }
  // What its registers held after each of the last edges
  inside() {
    this.live = [];
    if (!this.gates) return this.waiting();
    const box = el('div', { class: 'past' }), all = this.gates.registers.slice(0, 40), more = this.gates.registers.length - all.length, show = () => box.replaceChildren(el('table', {}, el('thead', {}, el('tr', {}, el('th', {}, 'After edge'), this.past.map((p) => el('th', { class: 'num' }, p[0])))),
      el('tbody', {}, all.map((r, k) => el('tr', {}, el('td', {}, r.name), this.past.map((p, j) => el('td', { class: `num${j && this.past[j - 1][k + 1] !== p[k + 1] ? ' new' : ''}` }, p[k + 1].toString(16).toUpperCase())))))));
    show(); this.live.push(show);
    return [el('p', {}, 'What each register held after each of the last sixteen edges, in hexadecimal; what changed is marked.'), box, more > 0 ? el('p', { class: 'about' }, `And ${more} more registers.`) : ''];
  }
  // Five steps to an instruction, one a cycle: who waits, and for whom
  pipeline() {
    this.live = []; this.on ??= { forward: true };
    const steps = ['Fetch', 'Decode', 'Execute', 'Memory', 'Write back'], code = [['LW x1, 0(x2)', 1, [2], true], ['ADD x3, x1, x4', 3, [1, 4]], ['SUB x5, x3, x6', 5, [3, 6]], ['SW x5, 4(x2)', 0, [5, 2]]], rows = schedule(code, this.on.forward), last = rows.at(-1).at[4];
    const box = el('input', { type: 'checkbox', checked: this.on.forward, onchange: (e) => { this.on.forward = e.target.checked; this.draw(); } });
    return [el('p', {}, 'A processor starts an instruction each cycle, before the one ahead has ended. One that needs a result not there yet must wait.'), el('label', {}, box, ' Results go straight to the instruction that waits for them'),
      el('table', { class: 'pipe' }, el('thead', {}, el('tr', {}, el('th', {}, 'Cycle'), Array.from({ length: last }, (_, k) => el('th', { class: 'num' }, k + 1)))), el('tbody', {}, rows.map(({ at, why }, i) => el('tr', { title: why }, el('td', {}, code[i][0]), Array.from({ length: last }, (_, k) => {
        const s = at.findLastIndex((c) => c <= k + 1), just = at[s] === k + 1; return s < 0 || (s === 4 && !just) ? el('td', {}) : el('td', { class: just ? 'step' : 'wait', title: steps[s] }, just ? steps[s][0] : 'waits'); }))))),
      ...rows.filter((r) => r.why).map((r) => el('p', {}, r.why)), el('p', { class: 'about' }, `${last} cycles in all. F fetch, D decode, E execute, M memory, W write back. Even with results handed on, what a load brings is there only after its memory step, so the instruction right behind it waits one cycle.`)];
  }
}

// When each instruction is in each step: [text, the register it writes (0: none), those it reads, whether it is a load]
export function schedule(code, forward) {
  const rows = [];
  code.forEach(([text, , reads], i) => {
    const before = rows[i - 1]?.at, at = [before ? before[1] : 1]; let why = '';  // it is fetched when the one ahead goes on to decode
    at[1] = Math.max(at[0] + 1, before ? before[2] : 0); let go = Math.max(at[1] + 1, before ? before[3] : 0);
    for (let k = i - 1; k >= 0; --k) {
      const [who, to, , load] = code[k]; if (!to || !reads.includes(to)) continue;
      const there = forward ? rows[k].at[load ? 3 : 2] + 1 : rows[k].at[4] + 1;  // the cycle it can execute in: handed on, or read from the registers in decode as they are written
      if (there > go) { why = `${text.split(' ')[0]} waits ${there - go} ${there - go === 1 ? 'cycle' : 'cycles'} for x${to}, from ${who.split(' ')[0]}.`; go = there; }
    }
    at.push(go, go + 1, go + 2); rows.push({ at, why });
  });
  return rows;
}
