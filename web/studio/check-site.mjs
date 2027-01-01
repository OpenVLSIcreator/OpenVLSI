// The site's first page in a real Chrome: every tab draws, Verilog becomes gates that compute what they should, and each tab's way into the Studio leads there.
import { at, button, check, js, on, run, send, sleep, troubles, until } from './browser.mjs';

await run(async () => {
  await send('Page.navigate', { url: `${at}/` }); await until(`document.querySelectorAll('#academy-grid .lesson-card').length === 14`, 'the page', 30);
  const tab = async (t) => { await js(`document.querySelector('.tab-btn[data-tab="${t}"]').click()`); await sleep(400); };
  for (const [t, canvas] of [['layout', 'lay-canvas'], ['physics', 'phys-iv-canvas'], ['em', 'em-field-canvas'], ['si', 'si-eye-canvas']]) {
    await tab(t);
    check(await js(`(() => { const c = document.getElementById('${canvas}'), d = c.getContext('2d').getImageData(0, 0, c.width, c.height).data, seen = new Set(); for (let k = 0; k < d.length; k += 404) seen.add(d[k] << 16 | d[k + 1] << 8 | d[k + 2]); return c.offsetParent !== null && seen.size > 3; })()`), `the ${t} tab draws`);
  }
  // The eye: open at first, and narrower with more from the neighbour and with a slower channel
  const eye = (id, v) => js(`(() => { const i = document.getElementById('${id}'); i.value = ${v}; i.dispatchEvent(new Event('input')); return parseFloat(document.querySelector('#si-metrics .v').textContent); })()`);
  const open = await eye('si-xtalk', 0.1), beside = await eye('si-xtalk', 0.4); await eye('si-xtalk', 0.1); const slow = await eye('si-tau', 170);
  check(open > 60 && beside < open - 5 && slow < open - 10, `the eye is ${open} % open, ${beside} % beside a loud neighbour, ${slow} % in a slow channel`);
  // A schematic: its parts drawn and joined, what is wrong with it said, and what it simulates to
  await tab('schematic');
  const said2 = () => js(`document.getElementById('sch-erc').textContent`), example = (k) => js(`(() => { const s = document.getElementById('sch-preset'); s.value = '${k}'; s.dispatchEvent(new Event('change')); })()`);
  const field = (label, v) => js(`(() => { const i = [...document.querySelectorAll('#sch-inspector .insp-field')].find((f) => f.firstChild.textContent === '${label}').lastChild; i.value = '${v}'; i.dispatchEvent(new Event('input')); })()`);
  await example('cmos_inv');
  const parts = await js(`document.querySelectorAll('#sch-canvas [data-part]').length`), well = await said2();
  await on(button('NMOS')); await on(button('Delete Selected')); await on(button('NMOS'));
  const names = await js(`[...document.querySelectorAll('#sch-canvas [data-part]')].map((g) => g.dataset.part)`);
  await field('Net at gate', 'alone'); const loose = await said2(); await field('Name', 'MP1'); const twice = await said2();
  check(parts === 5 && well === 'Every pin connected' && new Set(names).size === names.length && loose === 'net alone ends at MN2' && /two parts are called MP1/.test(twice), `a schematic of ${parts} parts; "${loose}"; "${twice}"`);
  await example('cmos_inv'); await on(button('Simulate in TreeSPICE')); await until(`/^Done|^Exit/.test(document.getElementById('run-meta').textContent)`, 'its simulation', 60);
  const ran = await js(`[document.getElementById('run-meta').textContent, document.getElementById('netlist-editor').value.includes('MP1 out in vdd vdd pch'), document.getElementById('plot-legend').textContent]`);
  check(/^Done/.test(ran[0]) && ran[1] && /out/i.test(ran[2]), `and its simulation: ${ran[0]}, ${ran[2].trim().replace(/\s+/g, ' ').slice(0, 60)}`);
  // Gates: an accumulator of products, against the same sum worked out here
  await tab('yosys'); await on(button('Synthesize in Browser')); await until(`/Synthesized|Failed/.test(document.getElementById('rtl-status').textContent)`, 'the gates', 60);
  const ui = [3, 5, 2, 4, 7, 1, 6, 3, 2, 5, 4, 1, 3, 6, 2, 1], uio = [2, 4, 3, 5, 1, 6, 2, 4, 3, 2, 5, 4, 1, 3, 2, 7], sum = ui.slice(1).reduce((s, v, k) => s + v * uio[k + 1], 0) & 255;
  const got = await js(`window.lastWaves?.samples.at(-1).vals.uo_out`), said = await js(`document.getElementById('rtl-status').textContent`);
  check(got === sum, `${said}: sixteen cycles of its gates add up to ${got}, as they should`);
  await js(`document.getElementById('rtl-editor').value = 'module oops (input a, output b); assign b = a +; endmodule'`); await on(button('Synthesize in Browser')); await until(`/Failed/.test(document.getElementById('rtl-status').textContent)`, 'the mistake', 30);
  check(/design\.v:1: ERROR/.test(await js(`document.getElementById('rtl-log').textContent`)), 'a mistake is named with its line');
  // Into the Studio, from each
  const ways = await js(`[...document.querySelectorAll('.to-studio a')].map((a) => a.getAttribute('href'))`), led = [];
  for (const way of ways) {
    await send('Page.navigate', { url: at + way }); const [, kind, what] = /\?(\w+)=(\w+)/.exec(way);
    await until(kind === 'lesson' ? `window.studio?.shell.lessons.state?.lesson === '${what}'` : `window.studio?.shell.active?.what === '${what}'`, way, 60); led.push(what);
    await js(`localStorage.removeItem('studio.lesson')`);
  }
  check(ways.length === 6, `each tab leads to its like in the Studio: ${led.join(', ')}`);
  // A page left while it saves: the project opens all the same, each library it names there; and so does one whose library's file is gone
  const visit = async () => { await send('Page.navigate', { url: `${at}/studio` }); await until(`window.studio && !document.getElementById('loading')`, 'the project', 30); };
  await send('Page.addScriptToEvaluateOnNewDocument', { source: `{ const W = Worker; window.Worker = class extends W { constructor(at, ...a) { super(at, ...a); if (/core-worker/.test(at)) window.engine = this; } }; }` });
  for (let k = 0; k < 12; ++k) {  // (the engine gone k half milliseconds into the save)
    await visit();
    await js(`(async () => { const { on } = await import('/studio/core.js'); await new Promise((f) => { on('saving', () => { const t = performance.now(); while (performance.now() - t < ${k / 2}); engine.terminate(); f(); }); studio.call('library_create', { library: 'left${k}' }); }); })()`);
  }
  const held = () => js(`(async () => { const out = {}; for (const l of await studio.look('workspace_libraries')) out[l] = await studio.look('library_views', { library: l }).then(() => true, () => false); return out; })()`);
  await visit(); const kept = await held(), one = Object.keys(kept).find((l) => l.startsWith('lesson_'));
  await send('Page.navigate', { url: `${at}/` }); await sleep(300);
  await js(`(async () => { const d = await (await navigator.storage.getDirectory()).getDirectoryHandle('openvlsi-project'); await d.removeEntry('${one}.oalib'); })()`);
  await visit(); const gone = (await held())[one]; await js(`studio.shell.folded.clear(); studio.shell.navigator()`);
  await on(button('Its file is missing')); await until(`studio.look('workspace_libraries').then((l) => !l.includes('${one}'))`, 'it to be taken out');
  check(Object.values(kept).every(Boolean) && gone === false, `the engine gone twelve times as it saved: ${Object.keys(kept).filter((l) => l.startsWith('left')).length} of the libraries kept, none broken; without ${one}'s file the project opens, and says so`);
  check(troubles.length === 0, `nothing went wrong unseen ${troubles.slice(0, 3)}`);
});
