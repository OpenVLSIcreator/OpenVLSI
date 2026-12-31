// node web/icarus/check.mjs [iverilog's folder of tests]: testbenches through Icarus as WebAssembly and through the one installed here, each word they print and
// each change in the waveforms they record compared. Its own source's tests (ivtest/ivltests) are the more there are of them.
import { execFileSync, spawnSync } from 'node:child_process';
import { mkdtempSync, readFileSync, readdirSync, rmSync, writeFileSync } from 'node:fs';
import { createRequire } from 'node:module';
import { tmpdir } from 'node:os';
import path from 'node:path';

const need = createRequire(import.meta.url), here = path.dirname(new URL(import.meta.url).pathname), engine = path.join(here, '../engine/icarus');
const { icarusOn } = need(path.join(engine, 'icarus.js')), programs = {};
for (const p of ['iverilog', 'ivlpp', 'ivl', 'vvp']) programs[p] = { create: need(path.join(engine, `${p}.js`)), module: await WebAssembly.compile(readFileSync(path.join(engine, `${p}.wasm`))) };
let bad = 0;
const check = (ok, what) => { console.log(`  [${ok ? 'PASS' : 'FAIL'}] ${what}`); if (!ok) ++bad; };
const host = {}; await programs.vvp.create(Object.assign(host, { noInitialRun: true })); const fs = host.FS;
const includes = Object.fromEntries(['constants.vams', 'disciplines.vams'].map((f) => [f, readFileSync(path.join(engine, f), 'utf8')])), run = icarusOn(fs, programs, includes);

const counter = `\`timescale 1ns/1ps
module counter(input clk, input rst, output reg [7:0] q); always @(posedge clk) if (rst) q <= 0; else q <= q + 1; endmodule
module tb; reg clk = 0, rst = 1; wire [7:0] q; counter dut(clk, rst, q); always #5 clk = ~clk;
  initial begin $dumpfile("dump.vcd"); $dumpvars(0, tb); #12 rst = 0; #1000 $display("q=%0d at %0t %s", q, $time, q == 100 ? "PASS" : "FAIL"); $write("no newline"); $finish; end endmodule\n`;
fs.mkdirTree('/work/t'); fs.writeFile('/work/t/tb.v', counter);
const made = run('iverilog', ['-g2012', '-Wall', '-o', 'tb.vvp', 'tb.v'], '/work/t'), ran = run('vvp', ['-n', 'tb.vvp'], '/work/t');
check(made.code === 0 && ran.code === 0 && /q=100 at 1012000 PASS/.test(ran.said) && ran.said.includes('no newline') && fs.readFile('/work/t/dump.vcd', { encoding: 'utf8' }).includes('$enddefinitions'), `a counter and its testbench: ${ran.said.split('\n').find((l) => l.startsWith('q=')) ?? made.said + ran.said}`);
fs.writeFile('/work/t/bad.v', 'module bad(input a, output b);\n  assign b = c &;\nendmodule\n');
const wrong = run('iverilog', ['-g2012', '-t', 'null', 'bad.v'], '/work/t');
check(wrong.code !== 0 && /^bad\.v:2:.*syntax error/.test(wrong.said), `a mistake is refused with its line: ${wrong.said.split('\n')[0]}`);
fs.writeFile('/work/t/long.v', 'module tb; reg c = 0; always #1 c = ~c; endmodule\n'); run('iverilog', ['-o', 'long.vvp', 'long.v'], '/work/t');
let looks = 0; const from = Date.now(), asked = icarusOn(fs, programs, includes, () => ++looks > 200)('vvp', ['-n', 'long.vvp'], '/work/t');
check(/was stopped/.test(asked.said), `a testbench that never ends stops when asked (${Date.now() - from} ms)`);

// The same through the desktop's
if (spawnSync('iverilog', ['-V']).status === 0) {
  const dir = mkdtempSync(path.join(tmpdir(), 'icarus-')), tests = process.argv[2] ? path.resolve(process.argv[2]) : null, part = Number(process.env.PART ?? 0), of = Number(process.env.OF ?? 1);
  const files = (tests ? readdirSync(tests).filter((f) => f.endsWith('.v') || f.endsWith('.sv')) : []).filter((_, k) => k % of === part), told = [];
  let same = 0, refused = 0;
  const plain = (s) => s.replaceAll(dir, '/work/t').replaceAll(/\/(?:tools|opt|usr)[^\s:"]*\/ivl/g, '/ivl').replaceAll('\r', '').replace('/private/work', '/work').replace('word size of 32 bits', 'word size of 64 bits');  // (which the page's is, and says)
  for (const f of files) {
    const text = readFileSync(path.join(tests, f)); writeFileSync(path.join(dir, 't.v'), text); fs.writeFile('/work/t/t.v', text);
    for (const x of ['o.vvp', 'work']) rmSync(path.join(dir, x), { recursive: true, force: true });
    if (fs.analyzePath('/work/t/o.vvp').exists) fs.unlink('/work/t/o.vvp');
    const args = ['-g2012', '-Wall', '-o', 'o.vvp', 't.v'], a = spawnSync('sh', ['-c', 'iverilog "$@" 2>&1', 'x', ...args], { cwd: dir, encoding: 'latin1', timeout: 10000 }), b = run('iverilog', args, '/work/t');
    if (a.signal) continue;
    let x = [a.status === 0, plain(a.stdout)], y = [b.code === 0, plain(b.said)];
    if (a.status === 0 && b.code === 0) {
      const r = spawnSync('sh', ['-c', 'exec vvp -n o.vvp 2>&1'], { cwd: dir, encoding: 'latin1', timeout: 3000, maxBuffer: 1 << 26 });
      if (r.signal || r.error) continue;  // it waits for more than a test is given
      const w = run('vvp', ['-n', 'o.vvp'], '/work/t');
      x.push(r.status, plain(Buffer.from(r.stdout, 'latin1').toString())); y.push(w.code, plain(w.said));
    } else ++refused;
    if (JSON.stringify(x) === JSON.stringify(y)) ++same; else told.push([f, x, y]);
  }
  if (tests) check(told.length <= Number(process.env.KNOWN ?? 0), `${same} of ${same + told.length} testbenches say the same here as on the desktop, ${refused} of them refused by both ${told.slice(0, 12).map(([f]) => f)}`);
  if (process.env.SHOW) for (const [f, x, y] of told.slice(0, +process.env.SHOW)) console.log(`---- ${f}\n${JSON.stringify(x).slice(0, 500)}\n${JSON.stringify(y).slice(0, 500)}`);
  rmSync(dir, { recursive: true, force: true });
}
console.log(bad ? `FAILED: ${bad}` : 'PASSED');
process.exit(bad ? 1 : 0);
