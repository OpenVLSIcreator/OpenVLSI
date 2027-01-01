// The desktop app's lessons beside the work (docs/lessons.md): the engine reads them, looks at the design and ticks what is done; this shows where one is.
import { ask, call, going, look, on } from './core.js';
import { el, renew } from './ui.js';

// Where this window does a thing by another name than the desktop's, which the lessons were written for. web/studio/check.mjs sees that nothing is left over
export const HERE = [
  ['**New Schematic…**', '**New cell…**'], ['Make a schematic `amp`', 'Make a cell `amp`'], ['Make another schematic in', 'Make another cell in'], ['Then a new schematic `tb_amp`', 'Then a new cell `tb_amp`'],
  ['(it is **Create > Instance…**)', '(it is **Instance**, above the drawing)'], ['⌘R', 'T'], ['⇧R', 'Shift+R'], ['⇧M', 'Shift+M'], ['⇧-click', 'Shift-click'],
  ['**Check > Check** (**X**)', '**Check** (**X**)'], ['**Check > Check**', '**Check** (**X**)'], ['**Create > Symbol from Schematic**', '**Symbol** (**Y**), above the drawing'], ['**Select > All Instances**', '**Ctrl+A**, or **⌘A**'],
  ['press **Q** for its properties, and double-click the value of **Width per finger**: type', 'press **Q** for its properties, and set **Width per finger** to'], ['Double-click it to see', 'Click its icon to see'],
  ['**Simulation > Set Up Simulation**', '**Simulate** (**S**), above the drawing'], ['In the first row of **Tests**: name', 'It has a first test: name it'], ['analyses `tran step=5p stop=5n`', 'its analysis a **Transient** with step `5p` and stop `5n`'],
  ['In the first row of the results below: test `delay`, name', 'Then **+ Output**: name'], ['A line under the tables says at once', 'The line beside **Run** says at once'],
  ['Double-click the result `fall`: the waveform window opens on that run. Type `VT(in)` in its line at the bottom and press Return, then `VT(out)`.', 'Click the result `fall`: its waveforms open. If `VT(in)` or `VT(out)` is not there, type it into **Calculator** and press Return.'],
  ['`op; ac sweep=dec points=10 start=1k stop=10G`', 'an **Operating point** and an **AC** analysis, `10` points per decade from `1k` to `10G`'], ['• results, test `ac`:', '• **+ Output**, of the test `ac`:'], ['**Min**', '**Least**'], ['**Max**', '**Most**'],
  ['choose **Edit > Match Pair** (**Shift+M**)', 'choose **Match pair** with the right button (**Shift+M**)'], ['**Edit > Match Mirror**', '**Match mirror**'],
  ['In its schematic, choose **Create > Layout from Schematic**', 'In its schematic, choose **Layout** (**G**)'], ['**Create > Layout from Schematic**', '**Layout** (**G**) in the schematic'], ['**Route > All Nets**', '**Route** (**W**)'],
  ['**Check > Design Rules (DRC)**, and wait some seconds', '**DRC** (**D**). KLayout, which runs the factory\'s rules, is fetched the first time'], ['**Check > Against the Schematic (LVS)**, and wait some seconds', '**LVS** (**V**), and wait some seconds'],
  ['**Verify**, on the rail at the left, lists each check. This one comes back clean.', 'The panel at the right says what was found. This one comes back clean.'], ['from the menu **Check**: the design rules, then the comparison with the schematic. When it has ended, double-click the last `lvs` in **Verify**.', 'the design rules (**D**), then the comparison with the schematic (**V**).'],
  ['In the menu **Check**: **Design Rules (DRC)**, and **Against the Schematic (LVS)**.', 'In the layout: **DRC** (**D**), and **LVS** (**V**).'], ['In **Verify**, on the rail at the left: clean', 'Clean'],
  ['Open **Help > Physics Visualizer…**', 'Open **Project > A transistor to try…**'], ['Use Help > Physics Visualizer… from the top menu bar.', 'Project is at the top left.'], ['Open Help > Physics Visualizer… and click the SoC PPACT Explorer tab (5th tab).', 'Open Project > A transistor to try… and click A whole chip, its last tab.'],
  ['Open **Help > SI Eye & PEX…** on the **Eye Diagram** tab', 'Open **Project > A fast link to try…** on the tab **The eye**'], ['**Smith Chart & S21** tab', '**What comes back** tab'],
  ['Open **Help > 2.5D / 3D Layout & EM…**, select **M1-M3 Crossing Bus + Vias**, and switch to the **A-A\' E-Field & MoM Parasitics** tab', 'Open **Project > Wires and their field…**, choose **Crossing wires**, and go to the tab **The field**'],
  ['**2.5D / 3D HBM & Interposer** tab with mode **2.5D HBM on Silicon Interposer** and use **Take Apart**', '**Chips put together** tab, choose **Memory beside logic** and move **Taken apart**'],
  ['Open **Help > Virtual FPGA Workbench…**', 'Open **Project > A board to try…**'], ['go on by **8 Edges**', 'go on by **8 edges**'],
  ['The cycle in which the `ADD` stands still and an empty step (a bubble) goes ahead of it; and the one after, in which it gets `x1` handed on.', 'The cycle in which the `ADD` waits, and the one after, in which it gets `x1` handed on. Take the tick away, so that nothing is handed on, and count the cycles again.'],
  ['Go to the **States & Pipeline** tab', 'Go to the tab **A pipeline**'],
  ['Open **Tools > Physical & Floorplan > Manual Full-Custom SoC Builder…**, leave its policy at manual only, and scaffold', 'Open **Project > A chip by hand…** and **Write it as a layout…**:'],
  ['**Manual vs. Auto Stages** tab', '**By hand or by a tool** tab'],
  ['Cyan (Pre-Layout) and orange (Post-RC PEX) eyes overlay on the same axes', 'The eyes without the wiring (grey) and with it (coloured) lie over each other'], [', alongside the live capacitance and Elmore RC table', ', above a table of each wire\'s capacitance and resistance'],
  ['The Manual Full-Custom SoC Builder shows **8 blocks** with both `schematic` and `layout` views ready, and all auto-PnR buttons explicitly locked.', 'The library has a cell for each of the **8 blocks**, with a schematic and a layout, and `soc_top` with all of them in place.'],
  ['Stage 3 (ERC/TreeSPICE), Stage 6 (DRC/LVS), Stage 7 (PEX/3D EM/SI), and Stage 8 (Tapeout/GDS) remain **Verification Only (Always Active)**.', 'Simulation, rules and schematic, the wires\' own effects, and shipping are checks: always on, whoever drew the chip.'],
  // What a step still wants
  ['Check > Check finds something wrong in the drawing.', 'Check finds something wrong in the drawing.'],
  ['open Help > Virtual FPGA Workbench…', 'open Project > A board to try…'],
  ['open Help > 2.5D / 3D Layout & EM…', 'open Project > Wires and their field…'],
  ['switch to the A-A\' E-Field & MoM Parasitics tab.', 'go to the tab The field.'],
  ['ensure the A-A\' cut intersects conductors so C_gnd > 0.', 'move the cut until it meets a wire.'],
  ['open the 2.5D / 3D HBM & Interposer tab.', 'go to the tab Chips put together.'],
  ['select 2.5D HBM on Silicon Interposer mode.', 'choose Memory beside logic.'],
  ['open the Manual vs. Auto Stages tab.', 'go to the tab By hand or by a tool.'],
  ['open the Physics Visualizer first (Help > Physics Visualizer…).', 'open Project > A transistor to try…'],
  ['open the Energy Bands & DIBL tab.', 'go to the tab Energy bands.'],
  ['open the Fab Process Stackup tab.', 'go to the tab How it is made.'],
  ['open Help > SI Eye & PEX…', 'open Project > A fast link to try…'],
  ['view the Eye Diagram tab.', 'go to the tab The eye.'],
  ['open the Smith Chart & S21 tab.', 'go to the tab What comes back.'],
  ['switch to the SoC PPACT Explorer tab.', 'go to the tab A whole chip.'],
  ['switch to the I-V, gm/Id & C-V tab.', 'go to the tab Its curves.'],
  ['open the SoC PPACT Explorer tab.', 'go to the tab A whole chip.'],
  ['go to the States & Pipeline tab.', 'go to the tab A pipeline.'],
  ['**Planar Bulk MOSFET**', '**Planar**'], ['**GAA Nanosheet**', '**Nanosheets**'], ['**Energy Bands & DIBL** tab', '**Energy bands** tab'], ['**Fab Process Stackup** tab and advance the Fab Step slider', '**How it is made** tab and move its slider'],
  ['**SoC PPACT Explorer** tab', '**A whole chip** tab'], ['**I-V, gm/Id & C-V** tab', '**Its curves** tab'], ['The 5-axis PPACT radar plots Power, Perf, Area, Cost, and Traffic scores', 'The bars score its speed, power, area, cost and memory traffic'], ['the PPACT radar rebalance', 'the bars rebalance'],
  ['Increase the Vds spinbox in the Physics Visualizer', 'Move the drain voltage'], ['the status bar reports', 'the line below it says'], ['the white dot on the I-V tab', 'the dot on the curves'], ['Switch the Physics Visualizer to', 'Switch to'],
  ['choose **RTL**, press **New design…**, and call it', 'choose **Digital**, press **New design**, and call it'], ['Press **Simulate…** above', 'Press **Run the testbench** above'], ['press **Simulate…** again', 'press **Run the testbench** again'], ['and simulate once more', 'and run the testbench once more'],
  ['press **Implement**. It takes about a minute.', 'press **Build a chip…**, and **Build**. It takes half a minute, and the first time the tools are fetched.'], ['it says **Clean: timing met, DRC clean, LVS matched**', 'it says **Clean: it meets its clock and the checks**'],
  ["In the run's tab, press **Open layout**", "In the run's tab, press **Open the layout**"], ['press **Timing**', 'press **Timing and power**'],
  [' \u2014 either from the Library tree or by typing `cell_create library {library} cell rc_lpf type schematic` in the Tcl Console (or `ov.cell_create(library=\'{library}\', cell=\'rc_lpf\', type=\'schematic\')` in Python).', ', from the library\'s menu or as a command: open **Commands** at the lower left and type `cell_create {"library": "{library}", "cell": "rc_lpf"}`, then `view_create {"library": "{library}", "cell": "rc_lpf", "type": "schematic"}`.'],
  ['Open Window > Tcl Console or Python Console, or right-click', 'Open Commands at the lower left, or right-click'], ['New Schematic…', 'New cell…'],
];
const here = (t) => HERE.reduce((s, [a, b]) => s.replaceAll(a, b), t ?? '');

// **bold**, `typed` and [[word|as written]] as elements; a line that starts with • is one of a list
function told(text, library, words) {
  const parts = (line) => line.split(/(\*\*[^*]+\*\*|`[^`]+`|\[\[[^\]]+\]\])/).filter(Boolean).map((p) => p.startsWith('**') ? el('b', {}, p.slice(2, -2)) : p.startsWith('`') ? el('code', {}, p.slice(1, -1)) : p.startsWith('[[') ? (([w, as]) => el('dfn', { title: words?.[w] ?? '' }, as ?? w))(p.slice(2, -2).split('|')) : p);
  const out = [];
  for (const line of here(text).replaceAll('{library}', library).split('\n')) {
    if (!line.startsWith('•')) { out.push(el('p', {}, parts(line))); continue; }
    if (out.at(-1)?.tagName !== 'UL') out.push(el('ul', {}));
    out.at(-1).append(el('li', {}, parts(line.slice(1).trim())));
  }
  return out;
}

export class Lessons {
  constructor(shell, box) {
    this.shell = shell; this.box = box; this.state = null;
    let later = null;
    const again = () => { if (this.state?.lesson && !this.busy) { clearTimeout(later); later = setTimeout(() => this.look(), 150); } };
    on('changed', again); on('plots', again);
    on('called', ({ name }) => { if (!name.startsWith('lesson_')) again(); });
    setInterval(() => { if (this.state?.lesson && !this.state.done && !this.busy && !document.hidden) this.look(); }, 1000);  // a check that runs in the background tells nobody it has ended
    let last = Promise.resolve();
    on('window', (e) => { last = last.then(() => this.window(e)).catch((x) => shell.say(x.message)); });  // one after the other: the second curve finds the first's plot
  }
  // The lessons that can be done here: each has only what this window has too
  async list() { return (await look('lesson_list')).filter((l) => !l.problems.length); }
  async start(id, from = false) {
    const l = (await this.list()).find((x) => x.lesson === id);
    if (!l) return;
    this.box.hidden = false;
    this.box.replaceChildren(el('h2', {}, l.title), el('p', { class: 'about' }, 'Getting it ready…'));
    try {
      await call('analog_lib_install');
      if (l.needs.some((n) => n.startsWith('sg13g2'))) await call('kit_install', { kit: 'ihp-sg13g2' });
      this.state = await this.quietly(() => call('lesson_start', { lesson: id, again: from }));
      localStorage.setItem('studio.lesson', id);
      if (!this.state.needs) await look('lesson_show');
    } catch (e) { return this.box.replaceChildren(this.head(l.title), el('p', { class: 'fail' }, e.message)); }
    this.draw();
  }
  async quietly(f) { this.busy = true; try { return await f(); } finally { this.busy = false; } }  // while it works in the design itself, nothing is ticked half done
  async look() {
    if (this.looking) return;
    this.looking = true;
    try { await this.see(); } finally { this.looking = false; }
  }
  async see() {
    await this.plots();
    const before = this.state, s = await look('lesson_check').catch(() => null);
    if (!s?.lesson || JSON.stringify(s) === JSON.stringify(before)) return;
    this.state = s; this.draw();
    if (s.step === before?.step) return;
    ask('changed');  // how far it has gone is kept with the project
    if (this.checked) { this.checked = false; const v = this.shell.active, run = v?.verify && (await look('verify_list')).filter((r) => r.library === v.where.library && r.cell === v.where.cell).at(-1); if (run) v.verify(`verify_${run.kind}`, run); }
  }
  async plots() { await ask('window', { tabs: this.shell.tabs.map((t) => t.title), benches: Object.fromEntries(this.shell.tabs.filter((t) => t.view.trial?.()).map((t) => [t.view.what, t.view.trial()])), plots: this.shell.tabs.filter((t) => t.view.traces).map((t) => ({ run: t.view.run, traces: t.view.traces.map((x) => ({ expression: x.expression })) })) }); }
  async do() {
    this.doing.disabled = true; this.doing.textContent = 'Doing it…';
    let why = '';
    try { await this.plots(); await this.quietly(() => call('lesson_do')); } catch (e) { why = e.message; }
    this.state = await look('lesson_state'); this.draw(why); this.look();
  }
  stop() { look('lesson_stop'); this.state = null; localStorage.removeItem('studio.lesson'); this.box.hidden = true; this.shell.recent(); }
  // What a lesson's own commands do in the window (web/core/window.cpp)
  async window({ what, args }) {
    const { shell } = this, { library, cell, view } = args;
    if (what === 'stage' && args.stage === 'rtl') { shell.stage = 'rtl'; return shell.navigator(); }
    if (['device', 'eye', 'field', 'board', 'soc'].includes(what)) { const had = shell.tabs.find((t) => t.view.what === what), v = had ? had.view : await shell.bench(what); if (had) shell.pick(had); await v.ready; return v.set(args); }
    if (what === 'rtl') { const v = shell.source(args.file); await v.ready; return v.load?.(); }
    if (what === 'test' || what === 'flow' || what === 'timing') return this.show(what, args.run);
    if (what === 'stage') { this.checked = args.stage === 'verify'; return; }  // what it finds is shown once it has ended
    if (what === 'plot') {
      let t = shell.tabs.find((x) => x.type === 'wave' && x.view.run === args.run);
      if (!t) { const { WaveView } = await import('./waves.js'); shell.show(new WaveView({ run: args.run, title: 'Waves', shell }), 'wave', 'waves'); t = shell.tabs.at(-1); }
      shell.pick(t);
      if (!t.view.traces.some((x) => x.expression === args.expression)) await t.view.add(args.expression);
      return;
    }
    const v = ((await look('library_views', { library }).catch(() => ({})))[cell] ?? []).find((x) => x.view === view);
    if (!v) return;
    const had = shell.tabs.some((t) => t.key === JSON.stringify({ library, cell, view })), open = shell.open({ library, cell, view }, v.type);
    await open?.ready;
    if (had) await open?.load?.();
    if (what !== 'ran') open?.fit?.();
  }

  // A test or a build, which may still be going on: shown when it has ended
  async show(what, run) {
    const { shell } = this, name = run.split('/')[0];
    if (what === 'timing') { const { TimingView } = await import('./timing.js'); return shell.show(new TimingView(run, shell), 'wave', `${name} timing`); }
    await going(what === 'test' ? 'test_run' : 'flow_run', { run }, `${what === 'test' ? 'testing' : 'implementation'}/${run}`).done;
    if (what === 'flow') { const { ChipView } = await import('./chip.js'); return shell.show(new ChipView(run, shell), 'rtl', `${run} chip`); }
    const { TestView } = await import('./test.js'), r = await look('test_status', { run }), had = shell.tabs.find((t) => t.view instanceof TestView && t.view.run.run.split('/')[0] === name), now = { ...r, run, log: r.log_tail };
    if (had) { await had.view.load(now); shell.pick(had); } else shell.show(new TestView(now, shell), 'wave', `${name} test`);
  }

  head(title) { return el('div', { class: 'head' }, el('h2', {}, title), el('button', { class: 'quiet', 'aria-label': 'Leave the lesson', title: 'Leave the lesson; it can be gone on with later', onclick: () => this.stop() }, '×')); }
  draw(why = '') {
    const s = this.state, n = s.now, step = async (k) => { this.state = await look('lesson_step', { step: k }); this.draw(); };
    const list = el('details', { open: this.open, ontoggle: (e) => { this.open = e.target.open; } }, el('summary', {}, s.done ? `All ${s.steps.length} steps done` : `Step ${s.step + 1} of ${s.steps.length}`),
      el('ol', {}, s.steps.map((t, k) => el('li', { class: k < s.step ? 'ticked' : '' }, el('button', { 'aria-current': n?.index === k ? 'step' : null, onclick: () => step(k) }, t)))));
    const out = [this.head(s.title), el('progress', { max: s.steps.length, value: s.step, 'aria-label': 'Steps done' }), list];
    if (s.needs) out.push(el('p', {}, `It cannot start here: ${s.needs.map((x) => x.say).join('; ')}`));
    if (s.done && !n) out.push(el('p', {}, `Done. What you made is in the library ${s.library}, yours to keep.`), el('button', { class: 'primary', onclick: () => this.stop() }, 'Close the lesson'));
    if (n) {
      const tell = (t) => told(t, s.library, n.words), now = n.index === s.step, more = (title, body) => body && [el('h4', {}, title), ...[body].flat()];
      out.push(el('h3', {}, n.title), ...tell(n.do));
      if (now) out.push(el('div', { class: 'acts' }, this.doing = el('button', { class: 'primary', onclick: () => this.do() }, 'Do it for me'), el('button', { class: 'plain', onclick: () => look('lesson_show') }, 'Show me where')), el('p', { class: why ? 'fail' : 'about', role: 'status' }, here(why) || (s.not_yet ? `Not yet: ${here(s.not_yet).replaceAll('{library}', s.library)}` : '')));
      else out.push(el('button', { class: 'plain', onclick: () => step(-1) }, 'Back to the step you are on'));
      out.push(...[more('Why', tell(n.why)), more('What to look for', n.look && tell(n.look)), more('The arithmetic', n.math && el('p', { class: 'math' }, n.math)), more('In the industry', n.industry && tell(n.industry)),
        n.hints && el('details', {}, el('summary', {}, 'Hints'), el('ul', {}, n.hints.map((h) => el('li', {}, ...told(h, s.library, n.words))))), n.quiz && this.quiz(n.quiz),
        Object.keys(n.words ?? {}).length && more('Words', el('dl', { class: 'words' }, Object.entries(n.words).flatMap(([w, t]) => [el('dt', {}, w), el('dd', {}, t)])))].flat().filter(Boolean));
    }
    const doing = this.doing;
    if (!renew(this.box, ...out)) this.doing = this.box.querySelector('.acts .primary') ?? doing;
  }
  quiz(q) {
    const said = el('p', { role: 'status' }), all = q.choices.map((c, k) => el('button', { class: 'choice', onclick: () => { said.textContent = `${k === q.answer ? 'Right.' : 'Not that one.'} ${k === q.answer ? q.explain : ''}`; all.forEach((b, i) => { b.className = `choice${i === k ? (k === q.answer ? ' pass' : ' fail') : ''}`; }); } }, c));
    return [el('h4', {}, 'A question'), el('p', {}, q.question), ...all, said];
  }
  // On the first page: each lesson, and how far it has gone
  async cards() { return (await this.list()).map((l) => el('button', { class: 'example', onclick: () => this.start(l.lesson) }, el('b', {}, l.title), el('span', {}, l.about.replace(/\[\[(?:[^\]|]*\|)?([^\]]+)\]\]/g, '$1')), el('small', {}, l.done ? 'Done' : l.begun ? `At step ${l.step + 1} of ${l.steps}` : `${l.minutes} minutes`))); }
  // One being done when the page was left goes on
  async resume() { const id = localStorage.getItem('studio.lesson'); if (id) await this.start(id); }
}
