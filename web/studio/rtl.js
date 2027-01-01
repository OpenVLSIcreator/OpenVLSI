// A digital design's source: saved, checked, run, and made into gates, a chip or an FPGA's bitstream.
import { call, look } from './core.js';
import { forFpga } from './fpga.js';
import { build } from './chip.js';
import { explore } from './explore.js';
import { test, TestView } from './test.js';
import { dialog, el } from './ui.js';

export class RtlView {
  constructor(file, top, shell) {
    this.file = file; this.top = top; this.shell = shell;
    this.text = el('textarea', { class: 'source', spellcheck: false, wrap: 'off', 'aria-label': `Source of ${file}`, oninput: () => { this.dirty = true; this.said.textContent = 'Not saved'; }, onkeydown: (e) => {
      if ((e.metaKey || e.ctrlKey) && e.key === 's') { e.preventDefault(); this.save(); }
      if (e.key === 'Tab' && !e.shiftKey) { e.preventDefault(); this.text.setRangeText('    ', this.text.selectionStart, this.text.selectionEnd, 'end'); }
    } });
    this.said = el('span', { class: 'said', role: 'status' });
    this.out = el('div', { class: 'log', hidden: true });
    this.element = el('div', { class: 'editor' }, el('div', { class: 'toolbar' }, el('button', { onclick: () => this.save() }, 'Save', el('kbd', {}, '⌘S')), el('button', { onclick: () => this.check() }, 'Check'), el('button', { class: 'primary', onclick: () => this.test() }, 'Run the testbench'), el('button', { onclick: () => this.synthesize() }, 'Synthesize'), el('button', { onclick: async () => { const d = await this.design(); await this.save(); build(d, this); } }, 'Build a chip…'), el('button', { title: 'Several clock periods and sizes, compared', onclick: async () => { const d = await this.design(); await this.save(); explore(d, this); } }, 'Build several ways…'), el('button', { onclick: async () => { await this.save(); forFpga(this).catch((e) => { this.said.textContent = `✗ ${e.message}`; }); } }, 'Build for an FPGA…'), el('button', { title: 'Its gates run here, with switches and lights', onclick: async () => { const d = await this.design(); await this.save(); this.shell.bench('board', d); } }, 'Try on a board'), ''), this.text, this.out, el('div', { class: 'foot' }, this.said));
    this.ready = look('rtl_read', { file }).then((t) => { this.text.value = t; }, (e) => { this.said.textContent = e.message; });
  }
  close() {}
  shown() { this.text.focus(); this.shell.panel(null); }
  async save() { try { await call('rtl_write', { file: this.file, text: this.text.value }); this.dirty = false; this.said.textContent = 'Saved'; } catch (e) { this.said.textContent = `✗ ${e.message}`; } }
  // What a tool said; a line that names a place in a file goes there
  tell(text) {
    this.out.hidden = !text;
    this.out.replaceChildren(...text.trimEnd().split('\n').map((l) => { const [, file, line] = /^(\/work\/[^:]+):(\d+):/.exec(l) ?? []; return file ? el('button', { class: 'fail', onclick: () => this.shell.source(file, this.top).go(+line) }, l.replace(/^.*\//, '')) : el('div', {}, l); }));
  }
  async go(line) {
    await this.ready;
    const all = this.text.value.split('\n'), at = all.slice(0, line - 1).reduce((n, l) => n + l.length + 1, 0);
    this.text.focus(); this.text.setSelectionRange(at, at + (all[line - 1]?.length ?? 0));
    this.text.scrollTop = (line - 8) * parseFloat(getComputedStyle(this.text).lineHeight);
  }
  async design() {
    const d = (await look('rtl_design_list')).find((x) => [...x.verilog, ...(x.testbenches ?? [])].includes(this.file));
    for (const t of this.shell.tabs) if (t.view.dirty && t.view.save && [...d.verilog, ...(d.testbenches ?? [])].includes(t.view.file)) await t.view.save();
    return d;
  }
  async check() {
    const d = await this.design();
    this.said.textContent = 'Checking…';
    try {
      const r = await call('rtl_lint', { verilog: [...d.verilog, ...(d.testbenches ?? [])] });
      this.tell(r.log ?? r.diagnostics.map((x) => `${x.file}:${x.line}: ${x.severity}: ${x.message}`).join('\n'));
      this.said.textContent = r.clean ? (r.warnings ? `No error, ${r.warnings} warnings` : 'Nothing wrong') : `✗ ${r.errors} ${r.errors === 1 ? 'error' : 'errors'}`;
    } catch (e) { this.said.textContent = `✗ ${e.message}`; }
  }
  async test() {
    const d = await this.design();
    if (!d.testbenches?.length) return void dialog({ title: 'No testbench yet', ok: 'Write a first one', body: el('p', {}, `A testbench drives ${d.top}'s inputs and checks its outputs. The first one runs the clock, lets go of the reset, changes the inputs at random, and fails where an output is unknown. What the outputs should be is yours to add.`), act: async () => { const made = await call('rtl_testbench_new', { design: d.design }); this.shell.navigator(); this.shell.source(made.testbenches[0], d.top); } });
    this.said.textContent = 'Running the testbench…';
    try {
      const r = await test(d), had = this.shell.tabs.find((t) => t.view instanceof TestView && t.view.design === d.design);
      this.tell(r.passed ? '' : [r.error, r.log].filter(Boolean).join('\n'));
      this.said.textContent = r.passed ? `Passed, in ${Math.round(r.seconds * 1000)} ms` : '✗ Failed: what it said is above';
      if (!r.vcd) return;
      if (had) { await had.view.load(r); this.shell.pick(had); } else { const v = this.shell.show(new TestView(r, this.shell), 'wave', `${d.design} test`); v.design = d.design; }
    } catch (e) { this.said.textContent = `✗ ${e.message}`; }
  }
  async synthesize() {
    await this.save();
    this.said.textContent = 'Synthesizing…';
    const d = await this.design(), from = performance.now();
    try {
      const r = await call('rtl_gates', d ? { design: d.design } : { verilog: [this.file], top: this.top });
      this.tell(r.log); this.out.scrollTop = this.out.scrollHeight;
      this.said.textContent = `${Object.values(r.cells).reduce((a, n) => a + n, 0)} cells, ${r.flip_flops} flip-flops, in ${((performance.now() - from) / 1000).toFixed(1)} s`;
    } catch (e) { this.tell(e.message.replace(/^Yosys: /, '')); this.said.textContent = '✗ Yosys found an error: above it says where'; }
  }
}
