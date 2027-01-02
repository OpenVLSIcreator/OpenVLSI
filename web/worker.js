// Dedicated Web Worker running TreeSPICE WebAssembly off the UI thread.
let compiledModule = null;
let factoryFn = null;
let wasmByteLength = 0;
let eng = null;

async function ensureLoaded() {
  if (!eng) {
    eng = await import('/studio/engine.js');
    await eng.ready();
  }
  const modPromise = compiledModule ? null : eng.wasmWithSize('wasm/treespice.wasm');
  modPromise?.catch(() => {});
  if (!factoryFn) {
    await eng.importScript('wasm/treespice.js');
    factoryFn = self.createTreeSpice || (typeof createTreeSpice === 'function' ? createTreeSpice : null);
    if (!factoryFn) throw new Error('createTreeSpice factory not found');
  }
  if (!compiledModule) {
    const res = await modPromise;
    compiledModule = res.module;
    wasmByteLength = res.bytes;
  }
}

self.onmessage = async (ev) => {
  const { id, type, netlist } = ev.data || {};
  if (type === 'init') {
    try {
      await ensureLoaded();
      self.postMessage({ id, type: 'ready', bytes: wasmByteLength });
    } catch (err) {
      self.postMessage({ id, type: 'error', error: String(err) });
    }
    return;
  }
  if (type !== 'run') return;

  const logs = [];
  const t0 = performance.now();
  try {
    await ensureLoaded();
    const mod = await factoryFn({
      locateFile: (p) => eng.at(`wasm/${p}`),
      instantiateWasm: (imports, receiveInstance) => {
        WebAssembly.instantiate(compiledModule, imports).then((instance) => {
          receiveInstance(instance, compiledModule);
        }).catch((err) => {
          logs.push(String(err));
        });
        return {};
      },
      print: (line) => logs.push(line),
      printErr: (line) => logs.push(line),
    });
    mod.FS.writeFile('/deck.cir', netlist);
    let rc = 0;
    try {
      rc = mod.callMain(['/deck.cir', '--csv', '/out.csv']);
    } catch (e) {
      logs.push(String(e));
      rc = 1;
    }
    let csv = '';
    try {
      csv = mod.FS.readFile('/out.csv', { encoding: 'utf8' });
    } catch (_) {
      csv = '';
    }
    const elapsedMs = performance.now() - t0;
    self.postMessage({ id, type: 'result', ok: rc === 0, rc, elapsedMs, log: logs.join('\n'), csv });
  } catch (err) {
    self.postMessage({ id, type: 'result', ok: false, rc: -1, elapsedMs: performance.now() - t0, log: String(err), csv: '' });
  }
};
