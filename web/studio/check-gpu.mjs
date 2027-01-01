// node web/studio/check-gpu.mjs [address]: TreeSPICE's fast transient in the page, on this browser's GPU, beside the same circuits on its threads and the general
// solver. SIZES=3000,100000 (inverter stages) times larger ones.
import { at, button, check, js, on, run, send, troubles, until } from './browser.mjs';

const inverters = (n) => ['* inverters', 'VD vdd 0 1.2', 'VIX inx 0 PULSE(0 1.2 0.1n 50p 50p 1n 2n)', ...Array.from({ length: n }, (_, i) => { const g = i % 10 ? `o${i - 1}` : 'inx'; return `MP${i} o${i} ${g} vdd vdd pch w=2u l=1u\nMN${i} o${i} ${g} 0 0 nch w=1u l=1u\nC${i} o${i} 0 5f`; }),
  'CX o3 o17 2f', 'IX o4 0 3u', 'GX 0 w8 o6 0 1u', 'RW o8 w8 300', 'CW w8 0 4f', '.model nch nmos (level=1 vto=0.4 kp=200u lambda=0.05 cgso=0.3n cgdo=0.3n)', '.model pch pmos (level=1 vto=-0.4 kp=100u lambda=0.05 cgso=0.3n cgdo=0.3n)'].join('\n') + '\n';
await run(async () => {
  await send('Page.navigate', { url: `${at}/studio` }); await until(`!!document.querySelector('.welcome .example')`, 'the page', 60);
  const gpu = await js(`studio.ask('gpu')`);
  if (!gpu.gpu) { console.log(`SKIP: ${gpu.why}`); return; }
  await js(`(async () => { const s = (await studio.look('starter_list')).find((x) => /RC/.test(x.title)); await studio.call('starter_open', { starter: s.id }); })()`);
  const sim = async (n, options, from) => js(`(async () => {
    await studio.ask('gpu', { from: ${from} }); await studio.ask('write', { path: '/work/inverters.sp', bytes: new TextEncoder().encode(${JSON.stringify(inverters(n))}) });
    const t = performance.now(), r = await studio.call('simulate', { library: 'starter_analog', cell: 'rc_filter', view: 'schematic', cards: [${options.map((o) => `'${o}'`)}, '.include /work/inverters.sp', '.save v(o3) v(o9) v(w8)', '.tran 10p 3n ${options[0].includes('fast') ? '' : '0 2p'}'] });
    const ms = performance.now() - t, of = (e) => studio.look('wave_eval', { run: r.run, expression: e }), out = {};
    for (const s of ['o3', 'o9', 'w8']) { const w = await of('VT(' + s + ')'); out[s] = []; for (let k = 1; k < w.x.length; ++k) if ((w.y[k - 1] - 0.6) * (w.y[k] - 0.6) < 0) out[s].push(1e12 * (w.x[k - 1] + (0.6 - w.y[k - 1]) / (w.y[k] - w.y[k - 1]) * (w.x[k] - w.x[k - 1]))); }
    return { ms, out, ...(await studio.ask('gpu')) }; })()`);
  const apart = (a, b) => Math.max(...Object.keys(a.out).map((s) => (a.out[s].length === b.out[s].length && a.out[s].length ? Math.max(...a.out[s].map((t, k) => Math.abs(t - b.out[s][k]))) : Infinity)));
  const exact = await sim(20, ['.options reltol=1e-4'], 1e9), threads = await sim(20, ['.options fast'], 1e9), third = await sim(20, ['.options fast'], 0);
  check(apart(exact, threads) < 5, `twenty stages on the page's threads: every edge within ${apart(exact, threads).toFixed(2)} ps of the general solver, over 1 ns of stages`);
  check(third.runs === 1, `the GPU had the third ${third.said}`);
  check(apart(exact, third) < 5 && apart(threads, third) < 1, `and on the GPU within ${apart(exact, third).toFixed(2)} ps, ${apart(threads, third).toFixed(2)} ps from the threads' (${Math.round(third.ms)} ms)`);
  for (const n of (process.env.SIZES ?? '3000').split(',').map(Number)) {
    const a = await sim(n, ['.options fast'], 1e9), b = await sim(n, ['.options fast'], 0);
    check(b.runs === a.runs + 1 && apart(a, b) < 1, `${2 * n} transistors: ${Math.round(a.ms)} ms on threads, ${Math.round(b.ms)} ms on the GPU, ${apart(a, b).toFixed(2)} ps apart`);
  }
  await js(`void (window.long = studio.call('simulate', { library: 'starter_analog', cell: 'rc_filter', view: 'schematic', cards: ['.options fast', '.include /work/inverters.sp', '.save v(o9)', '.tran 10p 900n 0 1p'] }).then(() => 'ran', (e) => e.message).then((x) => { window.ended = performance.now(); return x; }))`);
  await until(button('Stop') + ' != null', 'Stop', 20); const pressed = await js('performance.now()'); await on(button('Stop'));
  const how = await js('window.long'), ms = Math.round(await js('window.ended') - pressed);
  check(/Cancelled|[Ss]topped/.test(how) && ms < 1500, `Stop ends a fast simulation in ${ms} ms (${how.split('\n')[0]})`);
  check(troubles.length === 0, `nothing went wrong unseen ${troubles.slice(0, 3)}`);
});
