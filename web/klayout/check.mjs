// node web/klayout/check.mjs <desktop's klayout> <OpenROAD-flow-scripts>/flow/platforms: each foundry's DRC deck on a layout of random shapes, in klayout.wasm
// and in the desktop's KLayout: the same markers, or it says which rules differ.
import { execFileSync } from 'node:child_process';
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { createRequire } from 'node:module';
import { tmpdir } from 'node:os';
import path from 'node:path';

const [desk, platforms] = process.argv.slice(2), engine = path.join(import.meta.dirname, '../engine'), work = mkdtempSync(path.join(tmpdir(), 'decks-'));
if (!platforms) { console.log('usage: check.mjs <klayout> <flow/platforms>'); process.exit(2); }
const createKLayout = createRequire(import.meta.url)(path.join(engine, 'klayout.js'));
const at = (f) => path.join(work, f), markers = (text) => [...text.matchAll(/<item>[^]*?<category>(.*?)<\/category>[^]*?<value>(.*?)<\/value>/g)].map((m) => `${m[1]} ${m[2]}`).sort();
let bad = 0;
// Shapes of every layer the kit names, over and beside each other: nearly every rule meets something
writeFileSync(at('shapes.rb'), `srand(7); ly = RBA::Layout::new; c = ly.create_cell("TOP")
$layers.split(",").each { |n| l = ly.layer(*n.split("/").map(&:to_i)); 40.times { x, y = 5 * rand(1600), 5 * rand(1600); c.shapes(l).insert(RBA::Box::new(x, y, x + 5 * (10 + rand(160)), y + 5 * (10 + rand(160)))) } }
ly.write($to)\n`);
for (const [kit, deck, edit] of [['sky130hd', 'drc/sky130hd.lydrc', (t) => t.replace('\nFEOL    = false', '\nFEOL    = true')], ['ihp-sg13g2', 'drc/sg13g2_maximal.lydrc', (t) => t]]) {
  const layers = JSON.parse(readFileSync(path.join(import.meta.dirname, `../../kits/${kit}/kit.json`))).layout.layers.map((l) => l.gds).join();
  execFileSync(desk, ['-b', '-rd', `layers=${layers}`, '-rd', `to=${at('in.gds')}`, '-r', at('shapes.rb')]);
  writeFileSync(at('deck.lydrc'), edit(readFileSync(path.join(platforms, kit, deck), 'utf8')));
  let t = performance.now();
  execFileSync(desk, ['-b', '-rd', `in_gds=${at('in.gds')}`, '-rd', `report_file=${at('desk.lyrdb')}`, '-rd', 'densityRules=false', '-r', at('deck.lydrc')], { stdio: 'ignore' });
  const there = markers(readFileSync(at('desk.lyrdb'), 'utf8')), slow = Math.round(performance.now() - t);
  const m = await createKLayout({ locateFile: (f) => path.join(engine, f), print() {}, printErr() {} });
  for (const f of ['in.gds', 'deck.lydrc']) m.FS.writeFile(`/${f}`, readFileSync(at(f)));
  t = performance.now();
  const code = m.callMain(['/run.rb', '-v', 'deck=/deck.lydrc', '-v', 'in_gds=/in.gds', '-v', 'report_file=/out.lyrdb', '-v', 'densityRules=false']);
  const here = code ? [] : markers(m.FS.readFile('/out.lyrdb', { encoding: 'utf8' })), same = there.length > 100 && `${here}` === `${there}`;
  console.log(`  [${same ? 'PASS' : 'FAIL'}] ${kit}: ${here.length} markers of ${new Set(here.map((h) => h.split(' ')[0])).size} rules in ${Math.round(performance.now() - t)} ms; the desktop's KLayout ${there.length} in ${slow} ms`);
  if (!same) { ++bad; console.log('    ', [...new Set([...there.filter((x) => !here.includes(x)), ...here.filter((x) => !there.includes(x))].map((x) => x.split(' ')[0]))].slice(0, 20).join(' ')); }
}
rmSync(work, { recursive: true });
console.log(bad ? `FAILED: ${bad}` : 'PASSED');
process.exit(bad ? 1 : 0);
