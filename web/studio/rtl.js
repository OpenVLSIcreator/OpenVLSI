// A digital design's source, saved by the engine, and synthesized by Yosys in a worker of its own.
import { call, look } from './core.js';
import { forFpga } from './fpga.js';
import { el } from './ui.js';

let yosys = null, asked = 0;
const synth = (verilog, top) => new Promise((yes) => {
  yosys ??= new Worker('/yosys-worker.js', { type: 'module' });
  const id = ++asked, hear = (e) => { if (e.data.id === id) { yosys.removeEventListener('message', hear); yes(e.data); } };
  yosys.addEventListener('message', hear);
  yosys.postMessage({ id, type: 'synth', verilog, top });
});

export class RtlView {
  constructor(file, top, shell) {
    this.file = file; this.top = top; this.shell = shell;
    this.text = el('textarea', { class: 'source', spellcheck: false, wrap: 'off', 'aria-label': `Source of ${file}`, oninput: () => { this.dirty = true; this.said.textContent = 'Not saved'; }, onkeydown: (e) => {
      if ((e.metaKey || e.ctrlKey) && e.key === 's') { e.preventDefault(); this.save(); }
      if (e.key === 'Tab' && !e.shiftKey) { e.preventDefault(); this.text.setRangeText('    ', this.text.selectionStart, this.text.selectionEnd, 'end'); }
    } });
    this.said = el('span', { class: 'said', role: 'status' });
    this.out = el('pre', { class: 'log', hidden: true });
    this.element = el('div', { class: 'editor' }, el('div', { class: 'toolbar' }, el('button', { onclick: () => this.save() }, 'Save', el('kbd', {}, '⌘S')), el('button', { class: 'primary', onclick: () => this.synthesize() }, 'Synthesize'), el('button', { onclick: async () => { await this.save(); forFpga(this).catch((e) => { this.said.textContent = `✗ ${e.message}`; }); } }, 'Build for an FPGA…'), el('span', { class: 'about' }, 'Yosys, in this browser')), this.text, this.out, el('div', { class: 'foot' }, this.said));
    this.ready = look('rtl_read', { file }).then((t) => { this.text.value = t; }, (e) => { this.said.textContent = e.message; });
  }
  close() {}
  shown() { this.text.focus(); this.shell.panel(null); }
  async save() { try { await call('rtl_write', { file: this.file, text: this.text.value }); this.dirty = false; this.said.textContent = 'Saved'; } catch (e) { this.said.textContent = `✗ ${e.message}`; } }
  async synthesize() {
    await this.save();
    this.said.textContent = 'Synthesizing… (the first time fetches Yosys, about 20 MB, once)';
    const r = await synth(this.text.value, this.top);
    this.out.hidden = false; this.out.textContent = r.log; this.out.scrollTop = this.out.scrollHeight;
    this.said.textContent = r.ok && r.stats ? `${r.stats.totalCells} cells, ${r.stats.flipFlops} flip-flops, ${r.stats.nets} nets in ${(r.elapsedMs / 1000).toFixed(1)} s` : '✗ Yosys found an error: its last lines say where';
  }
}
