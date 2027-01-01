// node web/studio/check-digital.mjs [address]: a digital design on the Studio page: its testbench run, a mistake found and mended, and its bitstream for an FPGA
// (which needs the network: Yosys and nextpnr come from it; OFFLINE=1 leaves it out).
import { at, button, check, click, js, key, on, run, send, sleep, troubles, type, until } from './browser.mjs';

const edit = async (a, b) => { await js(`(() => { const t = studio.shell.active.text, k = t.value.indexOf(${JSON.stringify(a)}); t.focus(); t.setSelectionRange(k, k + ${a.length}); return k; })()`); await type(b); };
const said = () => js(`studio.shell.active.said.textContent`);

await run(async () => {
  await send('Page.navigate', { url: `${at}/studio` }); await until(`!!document.querySelector('.welcome .example')`, 'the page', 60);
  await js(`(async () => { const d = await studio.call('rtl_design_new', { design: 'blinky' }); studio.shell.source(d.verilog[0], d.top); await studio.shell.active.ready; })()`);
  await on(button('Run the testbench')); await until(`!!studio.shell.active.verdict?.textContent`, 'the test', 30); await until(`studio.shell.active.lanes.length > 0`, 'its signals');
  const t = await js(`(() => { const v = studio.shell.active, q = v.lanes.find((l) => l.name.endsWith('.count')); return [v.verdict.textContent, v.log.textContent.trim(), v.lanes.map((l) => l.name), v.at(q, v.end), v.at(q, 225000)]; })()`);
  check(t[0] === 'Passed' && /PASS/.test(t[1]) && t[2].includes('tb_blinky.clk') && /^0+$/.test(t[3]), `the starter counter passes its testbench, ${t[2].length} signals recorded: ${t[2].slice(0, 4)}`);
  const place = await js(`(() => { const c = studio.shell.active.canvas.getBoundingClientRect(); return [c.left + 210 + (c.width - 210) * 0.5, c.top + 60]; })()`); await click(...place);
  const cursor = await js(`(() => { const v = studio.shell.active; return [v.cursor, v.at(v.lanes.find((l) => l.name.endsWith('.count')), v.cursor), v.said.textContent]; })()`);
  check(cursor[0] > 0 && /^[0-9a-f]+$/.test(cursor[1]) && /^at /.test(cursor[2]), `a click reads every signal there: count is ${cursor[1]} ${cursor[2]}`);

  await js(`studio.shell.source('/work/rtl/blinky/blinky.v'); true`); await edit('count + 8', 'count - 8'); await on(button('Run the testbench'));
  await until(`studio.shell.active.verdict?.textContent === 'Failed'`, 'the failure', 20);
  const wrong = await js(`studio.shell.active.log.textContent`);
  check(/FAIL: count is 236, not 20/.test(wrong), `counting down is caught: ${wrong.split('\n').find((l) => /FAIL: /.test(l))}`);
  await js(`studio.shell.source('/work/rtl/blinky/blinky.v'); true`); await edit('count - 8', 'count + + ; 8'); await on(button('Check')); await until(`/✗/.test(studio.shell.active.said.textContent)`, 'the mistake');
  const line = await js(`document.querySelector('.log button')?.textContent`); await on(`[...document.querySelectorAll('.log button')].find((b) => b.offsetParent)`); await sleep(200);
  const there = await js(`(() => { const x = studio.shell.active.text; return x.value.slice(x.selectionStart, x.selectionEnd); })()`);
  check(/blinky\.v:10: .*syntax/i.test(line) && there.includes('+ + ;'), `a mistake is named, and a click goes to it: ${line}`);
  await on(button('Synthesize')); await until(`/✗ Yosys/.test(studio.shell.active.said.textContent)`, 'what Yosys says of it', 60); const told = await js(`studio.shell.active.out.textContent`);
  await edit('count + + ; 8', 'count + 8'); await on(button('Check')); await until(`/Nothing wrong|No error/.test(studio.shell.active.said.textContent)`, 'it to be right again'); check(true, `mended: ${await said()}`);
  await on(button('Synthesize')); await until(`/cells|✗/.test(studio.shell.active.said.textContent) && !/Synth/.test(studio.shell.active.said.textContent)`, 'its gates', 60); check(/blinky\.v:\d+/.test(told) && /^\d+ cells, [1-9]\d* flip-flops/.test(await said()), `the page's own Yosys finds the mistake (${told.slice(0, 80)}), and makes ${await said()}`);

  // A chip of it: Yosys, OpenROAD and KLayout in the page, from the dialog to the layout on the screen
  await js(`studio.shell.source('/work/rtl/blinky/blinky.v'); true`); await on(button('Build a chip')); await until(`!!document.querySelector('dialog[open] select')`, 'the form');
  let started = Date.now(); await on(`document.querySelector('dialog[open] .primary')`); await until(`/clock tree|Routing/.test(studio.shell.active.said?.textContent)`, 'the clock tree', 120);
  const halted = Date.now(); await on(`document.getElementById('halt')`); await until(`${button('Go on')} != null && studio.shell.active.verdict?.textContent === 'Did not finish'`, 'it to stop', 15); const ended = Date.now() - halted;
  check(ended < 3000, `Stop ends the build ${ended} ms later`);
  await on(button('Go on')); await until(`/^(Clean|Not clean)/.test(studio.shell.active.verdict?.textContent) || /✗/.test(studio.shell.active.said?.textContent)`, 'the chip', 120);
  const built = await js(`(() => { const v = studio.shell.active; return v.verdict ? [v.verdict.textContent, [...v.element.querySelectorAll('tbody tr')].slice(0, 8).map((r) => r.textContent).join(' | ')] : [v.said.textContent + ' ' + [...document.querySelectorAll('#log div')].slice(-4).map((x) => x.textContent.slice(0, 300)).join(' ')]; })()`);
  check(/^Clean/.test(built[0]), `Verilog to a chip, ${Math.round((Date.now() - started) / 1000)} s with the tools' download: ${built}`);
  await until(`${button('Run its transistors')} != null`, 'its tests', 20); await on(button('Test its gates')); await until(`!!studio.shell.active.tried?.textContent || /✗/.test(studio.shell.active.said.textContent)`, 'the gates', 30);
  check(/^Passed its gates/.test(await js(`studio.shell.active.tried.textContent`)), 'the routed gates pass the testbench, with their wires\' delays');
  await on(button('Run its transistors')); await until(`!!document.querySelector('dialog[open] input')`, 'how long'); await js(`document.querySelector('dialog[open] input').select()`); await type('120'); await key('Enter');
  await until(`/its transistors/.test(studio.shell.active.tried.textContent) || /✗/.test(studio.shell.active.said.textContent)`, 'the transistors', 60);
  const silicon = await js(`studio.shell.active.tried.textContent + studio.shell.active.said.textContent`);
  check(/^Passed its transistors: \d{4} of them/.test(silicon), `and its transistors: ${silicon.slice(0, 130)}`);
  await on(button('Look inside')); await until(`studio.shell.active.paths?.length > 0`, 'what is inside', 30); await on(`studio.shell.active.clock`); await until(`studio.shell.active.clocks`, 'the clock tree');
  await on(`studio.shell.active.list.querySelector('.path')`);
  const inside = await js(`(() => { const v = studio.shell.active; return [v.map.values.length, v.map.max, v.plan.die_um[2], v.clocks[0].sinks, document.querySelectorAll('#panel .hops tbody tr').length, v.paths[0].steps.length]; })()`);
  check(inside[0] > 100 && inside[1] > 10 && inside[2] > 50 && inside[3] === 8 && inside[4] === inside[5] && inside[4] > 5, `inside it: a map of ${inside[0]} tiles, a clock to ${inside[3]} registers, a slowest path of ${inside[4]} pins`);
  await on(`[...document.querySelectorAll('#tabs .tab')].find((t) => /blinky chip/.test(t.textContent)).querySelector('button, span') ?? document.querySelector('#tabs')`); await until(`/^Clean/.test(studio.shell.active.verdict?.textContent ?? '')`, 'the chip again');
  await on(button('Open the layout')); await until(`studio.shell.active?.data?.shapes > 100`, 'its layout', 60);
  check(true, `and its layout is on the screen: ${await js(`studio.shell.active.data.shapes`)} shapes`);

  // Timing at every corner, each with figures of its own; the steps of the slowest path; and the power
  await on(`[...document.querySelectorAll('#tabs .tab')].find((t) => /blinky chip/.test(t.textContent)).querySelector('button, span')`); await until(`${button('Timing and power')} != null`, 'Timing'); await on(button('Timing and power')); await until(`!!studio.shell.active.power || /✗/.test(studio.shell.active.said?.textContent)`, 'the corners', 60); await on(button('Its steps'));
  const timed = await js(`(() => { const v = studio.shell.active; return [v.time.corners.map((c) => [c.corner, c.setup_slack_ns, c.clocks[0].min_period_ns]), v.power.power.total.total_mw, v.power.nets.length, document.querySelectorAll('#panel .steps tbody tr').length, v.verdict.textContent]; })()`), [slow, typ, fast] = timed[0];
  check(slow[0] === 'slow' && slow[2] > typ[2] && typ[2] > fast[2] && slow[1] < typ[1] && typ[1] < fast[1] && timed[1] > 0.001 && timed[2] === 2 && timed[3] > 4 && /^Meets/.test(timed[4]), `timing at every corner: the shortest clock ${timed[0].map((c) => `${c[2]} ns ${c[0]}`).join(', ')}; ${(timed[1] * 1000).toFixed(0)} µW, ${timed[2]} supplies, a path of ${timed[3]} steps. ${timed[4]}`);

  // Ship It: what a shuttle asks of the run, a fact filled in, and a draft of the folder
  await on(`[...document.querySelectorAll('#tabs .tab')].find((t) => /blinky chip/.test(t.textContent)).querySelector('button, span')`); await until(`${button('Ship it')} != null`, 'Ship it'); await on(button('Ship it')); await until(`studio.shell.active.list?.lines.length > 5`, 'what is asked', 30);
  const before = await js(`studio.shell.active.verdict.textContent`); await on(`[...document.querySelectorAll('.asked tr')].find((r) => /title/i.test(r.querySelector('b').textContent)).querySelector('button')`); await until(`document.activeElement.id === 'fact-title'`, 'its field'); await type('A counter'); await key('Tab');
  await until(`studio.shell.active.facts.facts.title === 'A counter' && studio.shell.active.verdict.textContent !== ${JSON.stringify(before)}`, 'it to count');
  await on(button('Write the package')); await until(`!!document.querySelector('dialog[open]')`, 'the question'); await on(`document.querySelector('dialog[open] .primary')`); await until(`studio.shell.active.wrote?.length > 5 || /✗/.test(studio.shell.active.said.textContent)`, 'the folder', 60);
  const ship = await js(`[studio.shell.active.pick.options.length, studio.shell.active.verdict.textContent, studio.shell.active.wrote ?? studio.shell.active.said.textContent]`);
  const hidden = await js(`[...studio.shell.active.body.children].filter((s) => s.scrollHeight > s.clientHeight + 2).length`);
  check(hidden === 0 && ship[0] >= 2 && Array.isArray(ship[2]) && ship[2].some((f) => f.endsWith('.gds') || f.endsWith('.gds.gz')) && ship[2].some((f) => f.endsWith('README.md')), `Ship it: ${ship[0]} shuttle runs, ${before}, then ${ship[1]}; a draft of ${ship[2].length} files`);

  // The foundry's own inverter, measured on its transistors beside what the foundry says
  await js(`studio.shell.standardCells(); true`); await on(`document.querySelector('dialog[open] .primary')`); await until(`/sg13g2_nand2_1/.test(document.getElementById('nav').innerText)&& !document.querySelector('dialog[open]')`, 'the standard cells', 60);
  await js(`studio.shell.cellMenu({ clientX: 50, clientY: 50 }, 'sg13g2_stdcell', 'sg13g2_inv_1', []); true`); await on(`[...document.querySelectorAll('[role=menuitem], .menu button')].find((b) => /Measure its speed/.test(b.textContent))`);
  await until(button('Measure') + ' != null', 'the view'); await on(button('Measure')); await until(`/simulations in|✗/.test(studio.shell.active.said.textContent)`, 'its figures', 120);
  const gate = await js(`(() => { const v = studio.shell.active, r = v.result; return r ? { off: r.arcs[0].compare.cell_rise.mean_relative, lines: v.element.querySelectorAll('.delays .line').length, s: r.seconds, text: v.element.innerText } : v.said.textContent; })()`);
  check(gate.off < 0.01 && gate.lines === 6 && /Loads its driver/.test(gate.text), `an inverter measured at every slope and load in ${Math.round(gate.s)} s: ${(100 * gate.off).toFixed(2)} % off the foundry's delays ${typeof gate === 'string' ? gate : ''}`);
  await js(`studio.shell.source('/work/rtl/blinky/blinky.v'); true`);

  // The same counter built two ways, side by side
  await js(`studio.shell.source('/work/rtl/blinky/blinky.v'); true`); await on(button('Build several ways')); await until(`document.querySelectorAll('dialog[open] input').length === 2`, 'which ways');
  await js(`(() => { const [a, b] = document.querySelectorAll('dialog[open] input'); a.value = '5'; b.value = '8 16'; for (const i of [a, b]) i.dispatchEvent(new Event('input')); })()`); await on(`document.querySelector('dialog[open] .primary')`);
  await until(`!!studio.shell.active.report || /✗/.test(studio.shell.active.said?.textContent)`, 'both', 150);
  const ways = await js(`studio.shell.active.report?.points.map((p) => [p.passes, p.values.core_utilization, p.die_area_um2, p.fmax_mhz]) ?? studio.shell.active.said.textContent`);
  check(ways.length === 2 && ways.every((w) => w[0]) && ways[0][2] > ways[1][2] * 1.3 && (await js(`document.querySelectorAll('.ways:not(.delays) circle').length`)) === 2, `built two ways: ${ways.map((w) => `${w[1]} % full is ${Math.round(w[2])} µm² at ${Math.round(w[3])} MHz`).join(', ')}`);
  await js(`studio.shell.source('/work/rtl/blinky/blinky.v'); true`);

  // A whole chip of the counter, with IHP's pads around it. They are 72 MB from GitHub, in a browser that starts empty: only when asked for (PADS=1)
  if (process.env.PADS) {
    await on(`[...document.querySelectorAll('#tabs .tab')].find((t) => /blinky chip/.test(t.textContent)).querySelector('button, span')`); await on(button('Put pads around it')); await until(`document.querySelectorAll('dialog[open] input').length === 2`, 'what to do');
    if (process.env.PADS !== 'all') await on(`document.querySelectorAll('dialog[open] input')[0]`);  // its fill takes a minute or two
    const began = Date.now(); await on(`document.querySelector('dialog[open] .primary')`); await until(`studio.shell.active?.where?.cell === 'blinky_chip' || /✗/.test(studio.shell.active?.said?.textContent)`, 'the chip with pads', 900);
    const die = await js(`studio.shell.tabs.map((t) => t.view.dieSaid?.innerText ?? '').join('') || studio.shell.active.said.textContent`);
    await on(`[...document.querySelectorAll('#tabs .tab')].find((t) => /blinky chip/.test(t.textContent)).querySelector('button, span')`); await until(`${button('Test it at its pads')} != null`, 'its test', 30); await on(button('Test it at its pads')); await until(`/at its pads/.test(studio.shell.active.tried?.textContent) || /✗/.test(studio.shell.active.said?.textContent)`, 'the chip at its pads', 90);
    check(/^Passed at its pads/.test(await js(`studio.shell.active.tried.textContent`)), `the whole chip passes the testbench from outside: ${(await js(`studio.shell.active.tried.textContent + studio.shell.active.said.textContent`)).slice(0, 120)}`);
    check(/^Made: 1120 by 1120 µm with 15 pads, every net wired, it matches its schematic/.test(die) && die.trim().split('\n').filter((l) => /^\S+, \d+: /.test(l)).every((l) => l.startsWith('Seal.m')), `a chip with pads, ${Math.round((Date.now() - began) / 1000)} s with the pads' download: ${die.replace(/\s+/g, ' ')}`);
  }

  // The RISC-V computer from the start page: 23 files and a memory of the process's own, which its test fetches (needs the network)
  if (!process.env.OFFLINE) {
    await js(`studio.shell.pick(null); true`); await on(`[...document.querySelectorAll('.example')].find((b) => /RISC-V/.test(b.textContent))`); await until(`/soc_core/.test(studio.shell.active?.text?.value ?? '')`, 'the example');
    await on(button('Check')); await until(`/Nothing wrong|✗/.test(studio.shell.active.said.textContent)`, 'its check', 60); const checked = await said();
    await on(button('Run the testbench')); await until(`!!studio.shell.active.verdict?.textContent`, 'its test', 30); const spoke = await js(`[studio.shell.active.verdict.textContent, studio.shell.active.log.textContent.trim()]`);
    check(checked === 'Nothing wrong' && spoke[0] === 'Passed' && /^Hello, world!/m.test(spoke[1]), `the RISC-V computer: ${checked}, and it says ${spoke[1].split('\n')[0]}`);
  }

  // A testbench that never ends by itself, and Stop
  await js(`(async () => { await studio.ask('write', { path: '/work/rtl/blinky/tb_blinky.v', bytes: new TextEncoder().encode('module tb; reg c = 0; always #1 c = ~c; endmodule\\n') }); })()`);
  await js(`window.long = studio.call('test_run', { name: 'long', testbench: ['/work/rtl/blinky/tb_blinky.v'], top: 'tb', level: 'rtl', verilog: ['/work/rtl/blinky/blinky.v'], time_limit_ns: 1e9 }).then((r) => JSON.stringify(r), (e) => e.message); true`);
  await until(`document.getElementById('busy').offsetParent`, 'it to say that it runs'); const from = Date.now(); await on(`document.getElementById('halt')`); const end = await js(`window.long`);
  check(Date.now() - from < 2500 && /"passed":false/.test(end), `Stop ends a testbench in ${Date.now() - from} ms`);

  // Verilog to an FPGA's bitstream: the starter counter on a board, by the dialog (needs the network: Yosys and nextpnr come from it)
  if (!process.env.OFFLINE) {
    await js(`studio.shell.source('/work/rtl/blinky/blinky.v', 'blinky'); true`);
    await on(button('Build for an FPGA')); await until(`document.querySelectorAll('dialog[open] .pins input').length === 11`, 'its pins');
    await on(`document.querySelector('dialog[open] .primary')`); await until(`document.getElementById('busy').offsetParent && /Building for iCEBreaker/.test(document.getElementById('doing').textContent)`, 'the build to say so'); await on(`document.getElementById('halt')`);
    await until(`/Stopped/.test(studio.shell.active.said.textContent) && document.getElementById('busy').hidden`, 'the build to stop', 5); check(true, 'Stop ends an FPGA build too');
    await on(button('Build for an FPGA')); await until(`document.querySelectorAll('dialog[open] .pins input').length === 11`, 'its pins'); const since = Date.now();
    await on(`document.querySelector('dialog[open] .primary')`); await until(`/^Slowest path/.test([...document.querySelectorAll('.fpga h3')].at(-1)?.textContent) || /✗/.test(studio.shell.active.said?.textContent)`, 'the bitstream', 90);
    const chip = await js(`(() => { const v = studio.shell.active; return v.r ? [Object.values(v.r.report.fmax)[0].achieved, v.r.cells.length, v.r.bits.length, v.r.bits[0], [...document.querySelectorAll('.fpga td')][0].textContent] : [v.said.textContent]; })()`);
    check(chip[0] > 12 && chip[1] > 8 && chip[2] > 1e5 && chip[4] === 'clk', `the starter counter on an iCEBreaker: reaches ${Math.round(chip[0])} MHz, ${chip[1]} cells placed, a bitstream of ${chip[2]} bytes (${Math.round((Date.now() - since) / 1000)} s with the tools' download)`);
  }
  check(troubles.length === 0, `nothing went wrong unseen ${troubles.slice(0, 3)}`);
});
