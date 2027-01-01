// node web/studio/check-lessons.mjs [address]: the lessons on the Studio page. The first steps of the inverter by hand, which the page has to notice; the rest, and
// the layout and the amplifier, by "Do it for me", each step of which has to leave the design as its checks want it.
import { readFileSync } from 'node:fs';
import { at, button, check, click, js, key, on, part, run, send, sleep, troubles, type, until, world } from './browser.mjs';

const step = () => js(`studio.shell.lessons.state?.done ? 99 : studio.shell.lessons.state?.step ?? -1`);
const lesson = async (id, title) => {
  await js(`studio.shell.pick(null); studio.shell.recent()`); await until(`!!${button(title)}`, 'the lesson'); await on(button(title));
  await until(`studio.shell.lessons.state?.lesson === '${id}' && !document.querySelector('#learn').textContent.includes('Getting it ready')`, `${title} to begin`, 60);
};
const finish = async (id) => {
  const from = Date.now();
  for (let k = await step(); k !== 99; ) {
    await until(`!!${button('Do it for me')} && !${button('Do it for me')}.disabled`, 'the step'); await on(button('Do it for me'));
    await until(`(studio.shell.lessons.state.done ? 99 : studio.shell.lessons.state.step) > ${k} || !!document.querySelector('#learn .acts + .fail')`, `step ${k + 1}`, 60).catch(async (e) => { throw new Error(`${e.message}: ${await js(`document.querySelector('#learn .acts + p')?.textContent + ' ' + [...document.querySelectorAll('#log div')].slice(-6).map((x) => x.textContent.slice(0, 300)).join(' | ')`)}`); });
    const now = await step();
    if (now <= k) throw new Error(`step ${k + 1} of ${id}: ${await js(`document.querySelector('#learn .acts + p')?.textContent`)}`);
    k = now;
  }
  const s = await js(`studio.look('lesson_state')`);
  check(s.done, `${s.title}: all ${s.steps.length} steps, in ${Math.round((Date.now() - from) / 1000)} s`);
};

await run(async () => {
  await send('Page.navigate', { url: `${at}/studio` }); await until(`!!document.querySelector('.welcome .example')`, 'the page', 60);
  // Every place named is one of this window's: nothing of the desktop's menus is left, and no replacement is for words no lesson has any more
  const HERE = await js(`import('/studio/lessons.js').then((m) => m.HERE)`), offered = await js(`studio.shell.lessons.list().then((all) => all.map((l) => l.lesson))`);
  const texts = offered.flatMap((id) => JSON.parse(readFileSync(new URL(`../../lessons/${id}.json`, import.meta.url))).steps.flatMap((s) => [s.do, s.why, s.look ?? '', ...(s.hints ?? []), ...(s.done ?? []).map((d) => d.say ?? '')])), used = new Set();
  const after = texts.map((x) => HERE.reduce((s, [a, b]) => { if (s.includes(a)) used.add(a); return s.replaceAll(a, b); }, x));
  const words = { n: texts.length, left: after.filter((x) => /\*\*(?!Project)[^*]+ > |⇧|⌘R|Double-click|Verify\*\*|New Schematic|Console|Help >|Check > Check|tab \(|\(tab/.test(x)), idle: HERE.map(([a]) => a).filter((a) => !used.has(a)) };
  check(words.n > 60 && !words.left.length && !words.idle.length, `the lessons speak of this window: ${JSON.stringify([words.left, words.idle])}`);

  await lesson('inverter', 'An inverter');
  check(await step() === 0, 'the inverter begins with an empty library');
  await js(`studio.shell.newCell('lesson_inverter')`); await until(`!!document.querySelector('dialog[open] input')`, 'the form'); await type('inv'); await key('Enter');
  await until(`studio.shell.lessons.state.step === 1 && studio.shell.active?.where?.cell === 'inv'`, 'the step to be ticked');
  await part('lv_nmos', 0, -200);
  await key('i'); await until(`!!document.querySelector('dialog[open] input')`, 'the parts'); await type('lv_pmos'); await key('Enter'); await until(`!document.querySelector('dialog[open]')`, 'the part');
  await key('t'); await until(`studio.shell.active.orient === 'MX'`, 'the turn'); await click(...await world(0, 200)); await key('Escape');
  await until(`studio.shell.lessons.state.step === 2`, 'the second step to be ticked');
  check(true, 'a cell made and two transistors placed by hand are noticed, the upper one upside down');
  await finish('inverter');
  const waves = await js(`studio.shell.tabs.filter((t) => t.type === 'wave').map((t) => t.view.traces.map((x) => x.expression).join())`);
  check(waves.some((w) => w.includes('VT(in)') && w.includes('VT(out)')), `its waves are on the screen: ${waves}`);
  await js(`window.before = true`); await send('Page.reload'); await until(`!window.before && studio?.shell?.lessons?.state?.done === true`, 'the lesson again', 60);
  check(true, 'a reload finds the lesson where it was');

  await lesson('layout', "The inverter's layout");
  await finish('layout');
  await lesson('amplifier', 'An amplifier'); await finish('amplifier');
  const pair = await js(`studio.look('constraint_list', { library: 'lesson_amplifier', cell: 'amp', view: 'schematic' })`);
  check(pair.length === 2 && pair.every((p) => !p.problem), 'the amplifier has its matched pair and its mirror');
  // Several parts at once, in the panel: the amplifier's five transistors, a value typed once
  await js(`(() => { const was = studio.shell.panel.bind(studio.shell); window.drawn = []; studio.shell.panel = (t, b) => { window.drawn.push([t, Math.round(performance.now()), document.activeElement?.tagName]); was(t, b); }; })()`);
  await js(`(async () => { const v = studio.shell.open({ library: 'lesson_amplifier', cell: 'amp', view: 'schematic' }, 'schematic'); await v.ready; v.chosen = new Set(v.scene.items.filter((i) => i.kind === 'instance').map((i) => 'instance:' + i.key)); await v.panel(); })()`);
  await until(`!!document.querySelector('#panel input[aria-label="Gate length"]')`, 'the form of five'); await on(`document.querySelector('#panel input[aria-label="Gate length"]')`); if (!(await js(`document.activeElement.matches('#panel input')`))) throw new Error(`the field lost the focus: ${await js(`JSON.stringify([window.drawn, Math.round(performance.now()), document.activeElement.tagName, document.activeElement.id])`)}`); await js(`document.activeElement.select()`); await type('2u'); await key('Enter');
  await until(`studio.look('view_get', studio.shell.active.where).then((v) => v.instances.length === 5 && v.instances.every((i) => i.params.l === '2u'))`, 'the five to be 2u long', 5);
  check(true, 'a gate length typed once goes to all five transistors');
  // The chip's lesson, tools fetched: a test that passes, one that fails, a build, its layout and its timing; then the rest of those offered
  await lesson('counter', 'A first digital chip'); await finish('counter');
  const seen = await js(`(() => { const a = document.querySelector('#tabs .tab[aria-selected=true]').getBoundingClientRect(), b = document.getElementById('tabs').getBoundingClientRect(); return [studio.shell.active.constructor.name, a.left >= b.left - 1 && a.right <= b.right + 1]; })()`);
  check(seen[0] === 'TimingView' && seen[1], `it ends at the chip's timing, whose tab is in sight of ${await js('studio.shell.tabs.length')}`);
  for (const l of await js(`studio.shell.lessons.list().then((all) => all.map((l) => [l.lesson, l.title, l.done]))`)) if (!l[2]) { await lesson(l[0], l[1]); await finish(l[0]); }
  // The transistor by hand: past saturation the channel is pinched off, and the line says so
  await js(`studio.shell.bench().then((v) => v.ready).then(() => 1)`);
  const region = () => js(`studio.shell.active.is.region`), drag = (name, v) => js(`(() => { const i = studio.shell.active.element.querySelector('input[aria-label="${name}"]'); i.value = ${v}; i.dispatchEvent(new Event('input')); })()`);
  await drag('Gate voltage', 1); await drag('Drain voltage', 0.05); await until(`/Linear/.test(studio.shell.active.is.region)`, 'the linear region', 5); const low = await region(); await drag('Drain voltage', 1); await until(`/Saturat/.test(studio.shell.active.is.region)`, 'saturation', 5);
  check(await js(`!!studio.shell.active.element.querySelector('.channel')`), `a transistor by its sliders: ${low}, then ${await region()}`);
  // The other things to try: each against what it must give
  const open = (what, more = '') => js(`studio.shell.bench('${what}'${more}).then((v) => v.ready).then(() => 1)`), set = (a) => js(`studio.shell.active.set(${JSON.stringify(a)}).then(() => studio.shell.active.trial())`);
  await open('eye'); const eyes = []; for (const pexCapFf of [50, 350, 900]) eyes.push((await set({ pexCapFf })).postEyeHeightMv);
  check(eyes[0] > eyes[1] && eyes[1] > eyes[2] && eyes[1] > 300, `more capacitance closes the eye: ${eyes.map((v) => v.toFixed(0)).join(', ')} mV`);
  await open('field'); const c = []; for (const epsR of [2, 4]) c.push(await set({ preset: 3, tab: 1, epsR }));
  check(Math.abs(c[1].cGndFfPerUm / c[0].cGndFfPerUm - 2) < 1e-6 && await js(`document.querySelectorAll('.cut .wire').length`) === 5, 'five wires and their field; twice the permittivity, twice the capacitance');
  await open('board'); const count = await set({ demoProgram: 0, switches: 5, reset: true, stepCycles: 20 });
  let lit = 0; for (let y = 0; y < 32; ++y) for (let x = 0; x < 64; ++x) lit += (x - 6) * 6 - (y - 4) * 30 <= 0 && (x - 36) * 18 + (y - 10) * 20 <= 0 && (y - 28) * 10 - (x - 16) * 24 <= 0;
  const drawn = await set({ demoProgram: 2, switches: 0, reset: true, stepCycles: 2048 });
  check(count.sevenSegHex === 100 && drawn.sevenSegHex === lit && lit > 200, `gates count twenty fives to ${count.sevenSegHex}, and draw a triangle of ${drawn.sevenSegHex} pixels`);
  await js(`studio.call('rtl_design_new', { design: 'cpu', example: 'rv32i' }).then(() => studio.look('rtl_design_get', { design: 'cpu' })).then((d) => studio.shell.bench('board', d)).then((v) => v.ready).then(() => 1)`); const cpu = await set({ stepCycles: 3000 });
  check(cpu.said.trim() === 'Hello, world!', `the RISC-V computer's ${cpu.gates} gates say ${JSON.stringify(cpu.said.trim())}`);
  await open('soc'); await set({ tab: 0 }); const joined = (await js(`studio.shell.active.trial()`)).routedNets, far = await set({ moveBlock: { name: 'pll_analog', x: 1030, y: 700 } });
  check(joined === 3 && far.routedNets === 2 && far.drcRules.includes('FP.MACRO.OVERLAP'), 'a block moved over another is told, and its wire joins it no more');
  await sleep(200);
  check(troubles.length === 0, `nothing went wrong unseen ${troubles.slice(0, 3)}`);
});
