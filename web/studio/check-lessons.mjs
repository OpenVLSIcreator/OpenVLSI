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
    await until(`(studio.shell.lessons.state.done ? 99 : studio.shell.lessons.state.step) > ${k} || !!document.querySelector('#learn .acts + .fail')`, `step ${k + 1}`, 30).catch(async (e) => { throw new Error(`${e.message}: ${await js(`document.querySelector('#learn .acts + p')?.textContent + ' ' + [...document.querySelectorAll('#log div')].slice(-6).map((x) => x.textContent.slice(0, 300)).join(' | ')`)}`); });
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
  const texts = offered.flatMap((id) => JSON.parse(readFileSync(new URL(`../../lessons/${id}.json`, import.meta.url))).steps.flatMap((s) => [s.do, s.why, s.look ?? '', ...(s.hints ?? [])])), used = new Set();
  const after = texts.map((x) => HERE.reduce((s, [a, b]) => { if (s.includes(a)) used.add(a); return s.replaceAll(a, b); }, x));
  const words = { n: texts.length, left: after.filter((x) => /\*\*[^*]+ > |⇧|⌘R|Double-click|Verify\*\*|New Schematic|Console/.test(x)), idle: HERE.map(([a]) => a).filter((a) => !used.has(a)) };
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
  await send('Page.reload'); await until(`studio?.shell?.lessons?.state?.done === true`, 'the lesson again', 60);
  check(true, 'a reload finds the lesson where it was');

  await lesson('layout', "The inverter's layout");
  await finish('layout');
  await lesson('amplifier', 'An amplifier'); await finish('amplifier');
  const pair = await js(`studio.look('constraint_list', { library: 'lesson_amplifier', cell: 'amp', view: 'schematic' })`);
  check(pair.length === 2 && pair.every((p) => !p.problem), 'the amplifier has its matched pair and its mirror');
  // Several parts at once, in the panel: the amplifier's five transistors, a value typed once
  await js(`(async () => { const v = studio.shell.open({ library: 'lesson_amplifier', cell: 'amp', view: 'schematic' }, 'schematic'); await v.ready; v.chosen = new Set(v.scene.items.filter((i) => i.kind === 'instance').map((i) => 'instance:' + i.key)); await v.panel(); })()`);
  await until(`!!document.querySelector('#panel input[aria-label="Gate length"]')`, 'the form of five'); await on(`document.querySelector('#panel input[aria-label="Gate length"]')`); await js(`document.activeElement.select()`); await type('2u'); await key('Enter');
  await until(`studio.look('view_get', studio.shell.active.where).then((v) => v.instances.length === 5 && v.instances.every((i) => i.params.l === '2u'))`, 'the five to be 2u long', 5);
  check(true, 'a gate length typed once goes to all five transistors');
  await sleep(200);
  check(troubles.length === 0, `nothing went wrong unseen ${troubles.slice(0, 3)}`);
});
