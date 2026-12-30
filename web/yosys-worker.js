// Dedicated ES module Web Worker running real @yowasp/yosys WebAssembly synthesis in the browser.
let yosysMod = null;

async function ensureYosys() {
  if (!yosysMod) {
    yosysMod = await import('https://cdn.jsdelivr.net/npm/@yowasp/yosys/gen/bundle.js');
  }
  return yosysMod;
}

self.onmessage = async (ev) => {
  const { id, type, verilog, top } = ev.data || {};
  if (type !== 'synth') return;

  const decoder = new TextDecoder();
  const outChunks = [];
  const capture = (chunk) => {
    if (chunk == null) return;
    if (typeof chunk === 'string') outChunks.push(chunk);
    else if (chunk instanceof Uint8Array) outChunks.push(decoder.decode(chunk, { stream: true }));
    else if (chunk.buffer) outChunks.push(decoder.decode(new Uint8Array(chunk.buffer), { stream: true }));
  };

  const t0 = performance.now();
  try {
    const { runYosys, Exit } = await ensureYosys();
    const safeTop = (top || 'top').replace(/[^A-Za-z0-9_]/g, '') || 'top';
    const script = `read_verilog design.v; hierarchy -check -top ${safeTop}; proc; opt; fsm; opt; memory; opt; techmap; opt; stat; write_json out.json`;
    let outFiles = {};
    try {
      outFiles = await runYosys(['-p', script], { 'design.v': verilog }, {
        stdout: capture,
        stderr: capture,
        decodeASCII: true,
      });
    } catch (e) {
      if (Exit && e instanceof Exit) {
        const log = outChunks.join('') + decoder.decode();
        self.postMessage({ id, ok: false, elapsedMs: performance.now() - t0, log: log || String(e), stats: null });
        return;
      }
      throw e;
    }

    const log = outChunks.join('') + decoder.decode();
    let stats = null;
    const rawJson = outFiles && outFiles['out.json'];
    if (rawJson) {
      const jsonStr = typeof rawJson === 'string' ? rawJson : decoder.decode(rawJson);
      const netlist = JSON.parse(jsonStr);
      const mod = (netlist.modules && (netlist.modules[safeTop] || Object.values(netlist.modules)[0])) || null;
      if (mod) {
        const cellCounts = {};
        let totalCells = 0;
        let flipFlops = 0;
        for (const cell of Object.values(mod.cells || {})) {
          const t = cell.type || 'unknown';
          cellCounts[t] = (cellCounts[t] || 0) + 1;
          totalCells++;
          if (/DFF|LATCH|SDFF/i.test(t)) flipFlops++;
        }
        stats = {
          module: safeTop,
          ports: Object.keys(mod.ports || {}).length,
          nets: Object.keys(mod.netnames || {}).length,
          totalCells,
          flipFlops,
          cellCounts,
        };
      }
    }
    self.postMessage({ id, ok: true, elapsedMs: performance.now() - t0, log, stats });
  } catch (err) {
    const log = outChunks.join('') + '\n' + String(err);
    self.postMessage({ id, ok: false, elapsedMs: performance.now() - t0, log: log.trim(), stats: null });
  }
};
