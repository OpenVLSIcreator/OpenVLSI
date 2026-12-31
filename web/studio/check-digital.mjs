// node web/studio/check-digital.mjs [address]: a digital design on the Studio page: its testbench run, a mistake found and mended, and its bitstream for an FPGA
// (which needs the network: Yosys and nextpnr come from it; OFFLINE=1 leaves it out).
import { at, button, check, click, js, on, run, send, sleep, troubles, type, until } from './browser.mjs';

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
  await edit('count + + ; 8', 'count + 8'); await on(button('Check')); await until(`/Nothing wrong|No error/.test(studio.shell.active.said.textContent)`, 'it to be right again'); check(true, `mended: ${await said()}`);

  // A chip of it: Yosys, OpenROAD and KLayout in the page, from the dialog to the layout on the screen
  await js(`studio.shell.source('/work/rtl/blinky/blinky.v'); true`); await on(button('Build a chip')); await until(`!!document.querySelector('dialog[open] select')`, 'the form');
  let started = Date.now(); await on(`document.querySelector('dialog[open] .primary')`); await until(`!!studio.shell.active.verdict?.textContent || /✗/.test(studio.shell.active.said?.textContent)`, 'the chip', 120);
  const built = await js(`(() => { const v = studio.shell.active; return v.verdict ? [v.verdict.textContent, [...v.element.querySelectorAll('tbody tr')].slice(0, 8).map((r) => r.textContent).join(' | ')] : [v.said.textContent + ' ' + [...document.querySelectorAll('#log div')].slice(-4).map((x) => x.textContent.slice(0, 300)).join(' ')]; })()`);
  check(/^Clean/.test(built[0]), `Verilog to a chip, ${Math.round((Date.now() - started) / 1000)} s with the tools' download: ${built}`);
  await on(button('Open the layout')); await until(`studio.shell.active?.data?.shapes > 100`, 'its layout', 60);
  check(true, `and its layout is on the screen: ${await js(`studio.shell.active.data.shapes`)} shapes`);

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
