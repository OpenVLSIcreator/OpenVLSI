// A design on an FPGA: the board and its pins, then what came of it: does it reach its clock, what it uses, where everything lies with the slowest path
// through it, and the bitstream.
import { alongside, ask, look } from './core.js';
import { color } from './canvas.js';
import { dialog, el, save } from './ui.js';

// Each board's own pins, as its maker names them: clock, buttons (all read low when pressed but where `high` says so), lights in order
export const BOARDS = [
  { name: 'iCEBreaker', family: 'ice40', device: 'up5k', package: 'sg48', dsp: true, mhz: 12, clock: '35', buttons: ['10'], lights: ['11', '37', '39', '40', '41'], rx: '6', tx: '9' },
  { name: 'iCEstick', family: 'ice40', device: 'hx1k', package: 'tq144', mhz: 12, clock: '21', buttons: [], lights: ['99', '98', '97', '96', '95'], rx: '9', tx: '8' },
  { name: 'iCE40-HX8K breakout', family: 'ice40', device: 'hx8k', package: 'ct256', mhz: 12, clock: 'J3', buttons: [], lights: ['B5', 'B4', 'A2', 'A1', 'C5', 'C4', 'B3', 'C3'], rx: 'B10', tx: 'B12' },
  { name: 'TinyFPGA BX', family: 'ice40', device: 'lp8k', package: 'cm81', mhz: 16, clock: 'B2', buttons: [], lights: ['B3'] },
  { name: 'ULX3S 85F', family: 'ecp5', device: '85k', package: 'CABGA381', mhz: 25, clock: 'G2', buttons: ['R1'], high: true, lights: ['B2', 'C2', 'C1', 'D2', 'D1', 'E2', 'E1', 'H3'], rx: 'M1', tx: 'L4' },
];

let worker = null, asked = 0;
function build(work, heard) {
  worker ??= new Worker('/studio/fpga-worker.js', { type: 'module' });
  let end;
  return alongside(`building for ${work.board.name}`, new Promise((yes, no) => {
    end = () => { worker.terminate(); worker = null; no(new Error('Stopped')); };
    const id = ++asked, hear = ({ data }) => { if (data.id !== id) return; if (data.step) return heard(data.step); worker.removeEventListener('message', hear); yes(data); };
    worker.addEventListener('message', hear);
    worker.onerror = (e) => no(new Error(e.message || 'the FPGA tools did not load'));
    worker.postMessage({ id, ...work });
  }), () => end());
}

// The top module's ports, bit by bit, from its text: what the pins are asked for
// ponytail: ANSI ports with literal ranges; a port given otherwise is placed where nextpnr likes, and the log says so
export function portsOf(text, top) {
  const bare = text.replace(/\/\/.*$|\/\*[^]*?\*\//gm, ''), head = new RegExp(`\\bmodule\\s+${top}\\b\\s*(?:#\\s*\\([^]*?\\)\\s*)?\\(([^]*?)\\)\\s*;`).exec(bare)?.[1] ?? '', out = [];
  let way = 'input', from = null, to = null;
  for (const one of head.split(',')) {
    const m = /^\s*(?:(input|output|inout)\b)?\s*(?:(?:wire|reg|logic|signed)\b\s*)*(?:\[\s*(\d+)\s*:\s*(\d+)\s*\])?\s*([A-Za-z_]\w*)\s*$/.exec(one);
    if (!m) continue;
    if (m[1]) { way = m[1]; from = to = null; }
    if (m[2] !== undefined) { from = +m[2]; to = +m[3]; }
    if (from === null) out.push({ name: m[4], way });
    else for (let k = Math.min(from, to); k <= Math.max(from, to); ++k) out.push({ name: `${m[4]}[${k}]`, way });
  }
  return out;
}
export function pinsFor(ports, board) {
  const buttons = [...board.buttons], lights = [...board.lights];
  return ports.map((p) => {
    if (/^(clk|clock|sysclk|clk_?\w*)$/i.test(p.name) && p.way === 'input') return board.clock;
    if (/(^|_)rxd?$/i.test(p.name) && p.way === 'input') return board.rx ?? '';
    if (/(^|_)txd?$/i.test(p.name) && p.way === 'output') return board.tx ?? '';
    return (p.way === 'input' ? buttons.shift() : lights.shift()) ?? '';
  });
}

export async function forFpga(view) {
  const all = await look('rtl_design_list'), design = all.find((d) => d.verilog?.includes(view.file)), names = design?.verilog ?? [view.file], top = design?.top ?? view.top;
  const files = Object.fromEntries(await Promise.all(names.map(async (f) => [f.split('/').pop(), await look('rtl_read', { file: f })])));
  const ports = portsOf(Object.values(files).join('\n'), top);
  const last = localStorage.getItem('studio.board'), pick = el('select', {}, BOARDS.map((b) => el('option', { selected: b.name === last }, b.name))), mhz = el('input', { inputMode: 'decimal' }), rows = el('div', { class: 'pins' });
  let inputs = [];
  const board = () => BOARDS.find((b) => b.name === pick.value), show = () => {
    const b = board(), given = pinsFor(ports, b);
    mhz.value = b.mhz;
    inputs = ports.map((p, k) => el('input', { value: given[k], spellcheck: false, placeholder: 'any', 'aria-label': `Pin of ${p.name}` }));
    rows.replaceChildren(...ports.flatMap((p, k) => [el('label', {}, p.name, el('small', {}, ` ${p.way}`)), inputs[k]]));
  };
  pick.addEventListener('change', show); show();
  dialog({ title: `${top} on an FPGA`, ok: 'Build', body: el('div', { class: 'fields' }, el('div', { class: 'field' }, el('label', {}, 'Board'), pick), el('div', { class: 'field' }, el('label', {}, 'Clock ', el('small', {}, 'MHz')), mhz), el('div', { class: 'field' }, el('label', {}, 'Pins'), rows, el('small', {}, 'An empty one is put anywhere. The tools are fetched the first time, some 40 MB.'))), act: async () => {
    const b = board(), f = Number(mhz.value);
    if (!(f > 0)) throw new Error('The clock is a number of MHz');
    localStorage.setItem('studio.board', b.name);
    const pins = ports.map((p, k) => [p.name, inputs[k].value.trim()]).filter(([, site]) => site);
    go(view, { files, top, board: b, pins, mhz: f });
  } });
}
async function go(view, work) {
  const t = performance.now();
  view.said.textContent = 'Starting…';
  const r = await build(work, (s) => { view.said.textContent = `${s}…`; }).catch((e) => ({ ok: false, log: '', why: e.message }));
  view.out.hidden = false; view.out.textContent = r.log.trim(); view.out.scrollTop = view.out.scrollHeight;
  if (!r.ok) { view.said.textContent = `✗ ${r.why}`; return; }
  view.said.textContent = `Built for ${work.board.name} in ${((performance.now() - t) / 1000).toFixed(1)} s`;
  const file = `/work/fpga/${work.top}_${work.board.device}.bin`;
  await ask('write', { path: file, bytes: r.bits });
  view.shell.show(new FpgaView(work, r, file, view.shell), 'rtl', `${work.top} on ${work.board.name}`);
}

export class FpgaView {
  constructor(work, r, file, shell) {
    this.work = work; this.r = r; this.shell = shell;
    const clocks = Object.entries(r.report.fmax ?? {}), used = Object.entries(r.report.utilization ?? {}).filter(([, u]) => u.used > 0);
    this.paths = (r.report.critical_paths ?? []).filter((p) => p.path?.length);
    const ns = (p) => p.path.reduce((s, x) => s + x.delay, 0);
    this.path = this.paths.toSorted((a, b) => ns(b) - ns(a))[0];
    this.map = el('canvas', { role: 'img', 'aria-label': `Where the ${r.cells.length} cells lie on the chip` });
    this.told = el('span', { class: 'said' });
    this.element = el('div', { class: 'editor' }, el('div', { class: 'toolbar' }, el('button', { class: 'primary', onclick: () => save(file.split('/').pop(), new Blob([r.bits])) }, 'Save the bitstream'), el('span', { class: 'about' }, `${r.bits.length.toLocaleString()} bytes for ${work.board.name}`)),
      el('div', { class: 'split' }, el('div', { class: 'sheet fpga' },
        el('section', {}, el('h3', {}, 'Clocks'), clocks.length ? el('table', {}, el('thead', {}, el('tr', {}, ['Clock', 'Reaches', 'Needs'].map((h) => el('th', {}, h)))), el('tbody', {}, clocks.map(([n, c]) => el('tr', {}, el('td', {}, n.replace(/^\$glbnet\$/, '').split('$')[0]), el('td', { class: c.achieved >= c.constraint ? 'pass' : 'fail' }, `${c.achieved.toFixed(1)} MHz`), el('td', {}, `${c.constraint.toFixed(1)} MHz`))))) : el('p', { class: 'about' }, 'No clock: nothing in it is registered.')),
        el('section', {}, el('h3', {}, 'Uses'), el('table', {}, el('tbody', {}, used.map(([n, u]) => el('tr', {}, el('td', {}, n), el('td', {}, `${u.used} of ${u.available}`), el('td', {}, `${(100 * u.used / u.available).toFixed(1)} %`)))))),
        this.path && el('section', {}, el('h3', {}, `Slowest path, ${ns(this.path).toFixed(2)} ns`), el('table', {}, el('tbody', {}, this.path.path.map((s) => el('tr', {}, el('td', {}, s.type), el('td', { class: 'long' }, s.type === 'routing' ? s.net : (s.to?.cell ?? s.from?.cell ?? '')), el('td', {}, `${s.delay.toFixed(2)} ns`))))))),
      el('div', { class: 'surface' }, this.map)), el('div', { class: 'foot' }, this.told));
    new ResizeObserver(() => this.draw()).observe(this.map.parentElement);
    this.map.addEventListener('pointermove', (e) => { const s = this.scale(), x = Math.floor((e.offsetX - s.x) / s.k), y = s.high - 1 - Math.floor((e.offsetY - s.y) / s.k), at = r.cells.filter((c) => c.x === x && c.y === y); this.told.textContent = at.length ? `${x}, ${y}: ${at.map((c) => c.name.replace(/^\$[^.]*\./, '')).slice(0, 4).join(', ')}${at.length > 4 ? ` and ${at.length - 4} more` : ''}` : ''; });
  }
  shown() { this.draw(); this.shell.panel(null); }
  scale() {
    const [wide, high] = { up5k: [26, 32], hx1k: [14, 18], hx8k: [34, 34], lp8k: [34, 34], '85k': [127, 96] }[this.work.board.device], w = this.map.clientWidth, h = this.map.clientHeight, k = Math.min((w - 32) / wide, (h - 32) / high);
    return { wide, high, k, x: (w - k * wide) / 2, y: (h - k * high) / 2 };
  }
  draw() {
    const c = this.map, r = devicePixelRatio || 1, w = c.clientWidth, h = c.clientHeight;
    if (!w || !h) return;
    c.width = w * r; c.height = h * r;
    const g = c.getContext('2d'), s = this.scale(), at = (x, y) => [s.x + x * s.k, s.y + (s.high - 1 - y) * s.k], held = new Map();
    g.setTransform(r, 0, 0, r, 0, 0); g.fillStyle = color('canvas'); g.fillRect(0, 0, w, h);
    g.strokeStyle = color('grid'); g.lineWidth = 0.5;
    if (s.k > 8) for (let x = 0; x < s.wide; ++x) for (let y = 0; y < s.high; ++y) g.strokeRect(...at(x, y), s.k, s.k);
    else g.strokeRect(s.x, s.y, s.k * s.wide, s.k * s.high);
    for (const cell of this.r.cells) { const key = `${cell.x},${cell.y}`; if (!held.has(key)) held.set(key, []); held.get(key).push(cell); }
    for (const [key, cells] of held) {  // the fuller a tile, the darker; pads and memories in their own colours
      const [x, y] = key.split(',').map(Number), kind = cells[0].type;
      g.globalAlpha = 0.3 + 0.7 * Math.min(1, cells.length / 8); g.fillStyle = color(/IO|IOB/.test(kind) ? 'pin' : /RAM|DP16/.test(kind) ? 'mark2' : /GB|DCC/.test(kind) ? 'mark0' : 'wire');
      const [px, py] = at(x, y); g.fillRect(px + 0.5, py + 0.5, s.k - 1, s.k - 1);
    }
    g.globalAlpha = 1;
    const spots = (this.path?.path ?? []).flatMap((p) => [p.from?.loc, p.to?.loc]).filter(Boolean);
    if (spots.length) { g.strokeStyle = color('fail'); g.lineWidth = 2; g.lineJoin = 'round'; g.beginPath(); spots.forEach(([x, y], n) => { const [px, py] = at(x + 0.5, y - 0.5); n ? g.lineTo(px, py) : g.moveTo(px, py); }); g.stroke(); }
  }
}
