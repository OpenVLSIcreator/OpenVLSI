// node web/core/check.mjs <build>/web/core: the browser's core driven as a page drives it, from an empty workspace to a simulated circuit and a layout.
import { createRequire } from 'node:module';
import path from 'node:path';

const dir = path.resolve(process.argv[2] ?? 'build-web/web/core');
const create = createRequire(import.meta.url)(path.join(dir, 'openvlsi_core.js'));
let bad = 0;
const check = (ok, what) => { console.log(`  [${ok ? 'PASS' : 'FAIL'}] ${what}`); if (!ok) ++bad; };

const t0 = performance.now();
const m = await create({ locateFile: (f) => path.join(dir, f) });
const raw = (f, ...a) => JSON.parse(m.ccall(f, 'string', a.map((x) => typeof x), a));
const call = (name, args = {}) => raw('ov_call', name, JSON.stringify(args));
const must = (name, args) => { const r = call(name, args); if (!r.ok) throw new Error(`${name}: ${r.error}`); return r.value; };

check(m.ccall('ov_threads', 'number') === 1000, 'a thousand threads start, run and end, ten at a time');
check(!call('library_list').ok, 'nothing runs before a workspace is open');
check(raw('ov_open', '/work/openvlsi.libs').ok, `a workspace opens (${Math.round(performance.now() - t0)} ms from nothing)`);
const commands = raw('ov_commands').value;
check(commands.length > 200 && commands.some((c) => c.name === 'ade_run'), `${commands.length} commands, as openvlsi-mcp has them`);
check(!call('library_create', { nmae: 'x' }).ok && !raw('ov_call', 'library_list', '[').ok, 'a misspelt parameter and broken JSON are refused');

must('library_create', { library: 'demo' });
must('cell_create', { library: 'demo', cell: 'rc' });
check(must('cell_list', { library: 'demo' }).length === 1, 'the design database keeps a library and a cell (SQLite)');
check(call('edit_undo', { library: 'demo' }).ok && must('cell_list', { library: 'demo' }).length === 0, 'and undoes');

// The starters that need no other program, each made and simulated
const starters = must('starter_list').filter((s) => !s.requires_external_tools);
for (const s of starters) {
  const t = performance.now(), r = call('starter_open', { starter: s.id, simulate: true });
  check(r.ok, `${s.title}: ${Math.round(performance.now() - t)} ms ${r.error ?? ''}`);
}
// TreeSPICE inside the module, against the closed form: |H| of 1 kOhm and 10 pF at its corner is 1/sqrt(2)
const run = must('simulate', { library: 'starter_analog', cell: 'rc_filter', view: 'schematic', cards: ['.ac lin 1 15.915494309meg 15.915494309meg'] });
const h = must('wave_eval', { run: run.dir ?? run.run, expression: 'mag(VF(out))' });
check(Math.abs(h.y[0] - Math.SQRT1_2) < 1e-6, `the RC filter at its corner: ${h.y[0]}, 1 over the root of 2`);
check(!call('verify_drc', { library: 'starter_pex', cell: 'miller_amp' }).ok, 'a check that needs KLayout is refused, not faked');

const scene = raw('ov_scene', 'starter_analog', 'rc_filter', 'schematic').value;
check(scene.items.some((i) => i.kind === 'instance' && i.key === 'R1' && i.segs.length > 20) && scene.items.some((i) => i.kind === 'wire'), `its drawing, by the desktop's own code: ${scene.items.length} objects`);
const lay = raw('ov_layout', 'starter_pex', 'miller_amp', 'layout', -1).value ?? {};
check(lay.layers?.length > 3 && lay.layers.every((l) => l.triFloats % 6 === 0) && lay.shapes > 5, `the op-amp's layout as triangles: ${lay.shapes} shapes on ${lay.layers?.length} layers`);
must('layout_export_gds', { library: 'starter_pex', cell: 'miller_amp', file: '/work/amp.gds' });
const gds = m.FS.readFile('/work/amp.gds');
check(gds[2] === 0 && gds[3] === 2 && gds.length > 500, `and as GDSII: ${gds.length} bytes`);

process.exitCode = bad ? 1 : 0;
console.log(bad ? `FAILED: ${bad}` : 'PASSED');
process.exit();
