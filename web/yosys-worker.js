// Yosys for the site's Verilog tab: the site's own, the one the Studio builds chips with.
let program = null;
let loadedJs = false;
async function load() {
  const eng = await import('/studio/engine.js');
  await eng.ready();
  const modPromise = eng.wasm('openroad/yosys.wasm.gz');
  modPromise.catch(() => {});
  if (!loadedJs) { await eng.importScript('openroad/yosys.js'); loadedJs = true; }
  return modPromise;
}

self.onmessage = async ({ data: { id, type, verilog, top } }) => {
  if (type !== 'synth') return;
  const from = performance.now(), said = [], line = (t) => said.push(t.replace(/\x1b\[[0-9;]*m/g, '')), safe = (top || 'top').replace(/[^A-Za-z0-9_]/g, '') || 'top';
  const over = (more) => self.postMessage({ id, elapsedMs: performance.now() - from, log: said.join('\n').trim(), ...more });
  try {
    const module = await (program ??= load().catch((e) => { program = null; throw e; }));
    const m = await createYosys({ noInitialRun: true, print: line, printErr: line, stdin: () => null, instantiateWasm(imports, done) { const i = new WebAssembly.Instance(module, imports); done(i, module); return i.exports; } });
    m.FS.writeFile('/design.v', verilog);
    // (ending with the flip-flops studio/gates.js runs)
    const code = m.callMain(['-Q', '-T', '-p', `read_verilog -sv /design.v; hierarchy -check -top ${safe}; flatten; proc; opt; fsm; opt; memory; opt; techmap; opt; dfflegalize -cell $_DFF_P_ 01 -cell $_DFF_PP?_ 01 -cell $_DLATCH_P_ 01; opt_clean; stat; write_json /out.json`]) ?? 0;
    if (code) return over({ ok: false, stats: null });
    const mod = JSON.parse(m.FS.readFile('/out.json', { encoding: 'utf8' })).modules[safe], types = {};
    for (const c of Object.values(mod.cells)) types[c.type] = (types[c.type] ?? 0) + 1;
    over({ ok: true, netlist: { name: safe, ports: mod.ports, cells: mod.cells, netnames: mod.netnames }, stats: { module: safe, ports: Object.keys(mod.ports).length, nets: Object.keys(mod.netnames).length, totalCells: Object.keys(mod.cells).length, flipFlops: Object.entries(types).reduce((n, [t, k]) => n + (/DFF|DLATCH/.test(t) ? k : 0), 0), cellCounts: types } });
  } catch (e) { said.push(String(e?.message ?? e)); over({ ok: false, stats: null }); }
};
