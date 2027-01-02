// Owns the engine (openvlsi_core.wasm) and the project. The project is the folder /work in the module's memory; each change is written through to the
// browser's private storage (OPFS), so nothing leaves this computer and a reload finds it again.
/* global importScripts, createOpenVLSI, createKLayout, createOpenROAD, createYosys, icarusOn, toolOn, makeOn */
const WORK = '/work', FILE = `${WORK}/openvlsi.libs`, KEPT = 'openvlsi-project';
let gpuReady = { gpu: false, why: 'this browser has no WebGPU' }, m = null, folder = null, kept = new Map(), saving = null, again = false;

// Text goes in by the heap: Emscripten's own way is the stack, which a command with a big drawing in it overflows
function text(f, ...a) {
  const held = a.map((x) => (typeof x === 'number' ? 0 : m.stringToNewUTF8(x)));
  try { return JSON.parse(m.ccall(f, 'string', a.map(() => 'number'), a.map((x, k) => held[k] || x))); } finally { held.forEach((p) => p && m._free(p)); }
}

// ---- The project's files, in memory
function* files(dir = WORK) {
  for (const name of m.FS.readdir(dir)) {
    if (name === '.' || name === '..') continue;
    const path = `${dir}/${name}`, st = m.FS.stat(path);
    if (m.FS.isDir(st.mode)) yield* files(path);
    else yield { path, stamp: `${st.mtime?.getTime?.() ?? st.mtime}:${st.size}` };
  }
}
function put(path, bytes) {
  m.FS.mkdirTree(path.slice(0, path.lastIndexOf('/')));
  m.FS.writeFile(path, bytes);
}

// ---- And in the browser's storage
async function place(path, create) {
  const parts = path.slice(WORK.length + 1).split('/');
  let d = folder;
  for (const p of parts.slice(0, -1)) d = await d.getDirectoryHandle(p, { create });
  return [d, parts.at(-1)];
}
async function restore(dir = folder, at = WORK) {
  for await (const [name, h] of dir.entries()) {
    if (h.kind === 'directory') await restore(h, `${at}/${name}`);
    else put(`${at}/${name}`, new Uint8Array(await (await h.getFile()).arrayBuffer()));
  }
}
// A file's handle stays open for the next save: Chrome sometimes never answers when one is asked for again just after it was closed, and a project's databases
// are written at every step. The 64 written last are kept; one the last page still holds (Stop restarts the engine) is asked for again.
const handles = new Map();
async function handle(path) {
  let h = handles.get(path);
  handles.delete(path);
  if (!h) {
    const [d, name] = await place(path, true), file = await d.getFileHandle(name, { create: true });
    for (let k = 0; !h; ++k) h = await file.createSyncAccessHandle().catch(async (e) => { if (k > 20) throw e; await new Promise((f) => setTimeout(f, 100)); });
  }
  handles.set(path, h);
  if (handles.size > 64) release(handles.keys().next().value);
  return h;
}
const release = (path) => { handles.get(path)?.close(); handles.delete(path); };
// The list of the project's libraries goes after the libraries, and before what it no longer names goes: whoever leaves halfway finds a project that opens
async function writeThrough() {
  const now = new Map([...files()].map((f) => [f.path, f.stamp]));
  for (const [path, stamp] of [...now].sort(([a], [b]) => (a === FILE) - (b === FILE))) {
    if (kept.get(path) === stamp) continue;
    const bytes = m.FS.readFile(path), h = await handle(path);
    h.write(bytes, { at: 0 }); h.truncate(bytes.length); h.flush();
    kept.set(path, stamp);
  }
  for (const path of [...kept.keys()]) {
    if (now.has(path)) continue;
    release(path);
    const [d, name] = await place(path, false).catch(() => []);
    if (d) await d.removeEntry(name).catch(() => {});
    kept.delete(path);
  }
}
// One writer at a time; what changes meanwhile is written after it
function save() {
  if (!folder) return;
  if (saving) { again = true; return; }
  postMessage({ event: 'saving' });
  saving = writeThrough().then(() => postMessage({ event: 'saved' }), (e) => postMessage({ event: 'not-saved', why: String(e.message ?? e) })).finally(() => {
    saving = null;
    if (again) { again = false; save(); }
  });
}

let eng = null;
async function ensureEngine() {
  if (!eng) {
    eng = await import('/studio/engine.js');
    await eng.ready();
  }
  return eng;
}
// Preload engine.json and openvlsi_core.wasm as soon as the worker spawns, while main.js finishes initializing
const preloadedCore = ensureEngine().then((e) => e.wasm('openvlsi_core.wasm'));
preloadedCore.catch(() => {});

function progressOf(label) {
  return ({ loaded, total }) => {
    const mb = (n) => (n / (1024 * 1024)).toFixed(1);
    const detail = total > 0 ? `${label} (${mb(loaded)} / ${mb(total)} MB)` : `${label} (${mb(loaded)} MB)`;
    postMessage({ event: 'fetching', what: detail });
  };
}

// ---- The processes' own model files (web/core/models/build.sh), fetched when a project first simulates in that process
const PACKS = ['sky130hd', 'ihp-sg13g2'], packs = new Map();
let ready = Promise.resolve();  // what a command that writes or simulates waits for; reading and drawing go on
const reads = new Set();
function pack(kit) {
  if (!PACKS.includes(kit)) return null;
  if (!packs.has(kit)) {
    packs.set(kit, (async () => {
      postMessage({ event: 'fetching', what: `the models and rules of ${kit}` });
      const e = await ensureEngine(), [{ unzip }, buf] = await Promise.all([
        import('/studio/zip.js'),
        e.bytes(`packs/${kit}.zip`, { onProgress: progressOf(`models and rules of ${kit}`) }),
      ]);
      for (const [f, bytes] of Object.entries(await unzip(buf))) put(f.startsWith('flow/') ? `/flow/platforms/${kit}/${f.slice(5)}` : `/packs/${kit}/${f}`, bytes);
      put('/flow/Makefile', new Uint8Array());  // where the engine looks for rule decks
      postMessage({ event: 'fetched', what: `The models and rules of ${kit}` });
    })());
    packs.get(kit).catch(() => packs.delete(kit));  // the next one that needs them tries again
  }
  return packs.get(kit);
}
// Without them its devices can still be drawn: a simulation says what it lacks
const fetchFor = (kits) => { ready = ready.then(() => Promise.all([...new Set(kits)].map(pack))).catch((e) => postMessage({ event: 'log', line: String(e.message ?? e) })); return ready; };

// ---- KLayout, which runs a process's own rule decks (web/klayout): a program beside the engine, fetched with the first check. The engine starts it as the
// desktop app does (flow/subprocess_web.cpp), and it reads and writes the engine's files.
const KLAYOUT = new Set(['lesson_do', 'verify_drc', 'verify_lvs', 'verify_lvs_report', 'verify_erc', 'verify_extract', 'verify_markers', 'layout_fill']);
let klayout = null, lessonChecks = false, lessonBuilds = false;  // the lesson being done checks a layout; builds a chip
function fetchKlayout() {
  return klayout ??= (async () => {
    postMessage({ event: 'fetching', what: 'KLayout, which checks layouts' });
    const e = await ensureEngine();
    const programPromise = e.wasm('klayout.wasm', { onProgress: progressOf('KLayout') });
    programPromise.catch(() => {});
    await e.importScript('klayout.js');
    const program = await programPromise;
    (m.tools ??= {}).klayout = (args, dir) => {
      const check = /report(?:_file)?=\S*\/6_(drc|lvs)\./.exec(args.join(' '))?.[1];
      if (check) postMessage({ event: 'flow', what: check });
      return runKlayout(program, args, dir);
    };
    m.FS.mkdirTree('/tools'); m.FS.writeFile('/tools/klayout', 'in the page\n'); m.FS.chmod('/tools/klayout', 0o755);
    postMessage({ event: 'fetched', what: 'KLayout' });
  })().catch((e) => { klayout = null; throw new Error(`KLayout did not load: ${e.message ?? e}`); });
}
// ---- Icarus Verilog, which runs testbenches (web/icarus): four small programs, fetched with the first test, that start one another as on a desktop
const ICARUS = new Set(['rtl_lint', 'test_run', 'flow_test_chip']);
let icarus = null;
function fetchIcarus() {
  return icarus ??= (async () => {
    postMessage({ event: 'fetching', what: 'Icarus Verilog' });
    const e = await ensureEngine();
    const names = ['iverilog', 'ivlpp', 'ivl', 'vvp'];
    const modsPromise = Promise.all(names.map(async (n) => [n, await e.wasm(`icarus/${n}.wasm`)]));
    const incPromise = Promise.all(['constants.vams', 'disciplines.vams'].map(async (f) => [f, await e.text(`icarus/${f}`)]));
    modsPromise.catch(() => {}); incPromise.catch(() => {});
    await e.importScript('icarus/icarus.js');
    for (const n of names) await e.importScript(`icarus/${n}.js`);
    const programs = Object.fromEntries((await modsPromise).map(([n, module]) => [n, { create: self[`create_${n}`], module }]));
    const includes = Object.fromEntries(await incPromise);
    const stop = m.ccall('ov_stop', 'number'), run = icarusOn(m.FS, programs, includes, () => Atomics.load(new Uint8Array(m.HEAPF32.buffer), stop) === 1);
    m.FS.mkdirTree('/tools');
    for (const n of ['iverilog', 'vvp']) { (m.tools ??= {})[n] = (args, dir) => run(n, args, dir); m.FS.writeFile(`/tools/${n}`, 'in the page\n'); m.FS.chmod(`/tools/${n}`, 0o755); }
    postMessage({ event: 'fetched', what: 'Icarus Verilog' });
  })().catch((e) => { icarus = null; throw new Error(`Icarus Verilog did not load: ${e.message ?? e}`); });
}
// ---- From Verilog to a layout (web/openroad): Yosys and OpenROAD, by OpenROAD-flow-scripts' own scripts, and what stands in for the make that starts them.
// Fetched with the first run, and with it the process's cells.
const FLOW = /^(flow_(run|continue|make_chip|make_macro|stage|eco|explore|slacks|clock_tree|heat_map|inspect|modules|stage_layout|cell_alternatives|floorplan)|timing_analyze|power_analyze)$/, cells = new Map();
let flow = null;
const unpack = async (name, to) => { const e = await ensureEngine(), [{ unzip }, buf] = await Promise.all([import('/studio/zip.js'), e.bytes(`packs/${name}.zip`)]); for (const [f, bytes] of Object.entries(await unzip(buf))) if (!f.endsWith('/')) put(to(f), bytes); };
function fetchCells(kit) {
  if (PACKS.includes(kit) && !cells.has(kit)) { cells.set(kit, unpack(`${kit}-flow`, (f) => (f.startsWith('home/') ? `/home/web_user/${f.slice(5)}` : `/flow/platforms/${kit}/${f.replace(/^flow\//, '')}`))); cells.get(kit).catch(() => cells.delete(kit)); }
  return Promise.all([cells.get(kit), pack(kit)]);
}
// What only some designs use, such as a memory, comes from the open project that publishes it, at the version and with the checksum assets.json has; the browser
// keeps it. Nothing of it is in this site.
const things = new Map();
async function fetchThings(kit, paths, more = []) {  // those the files name, and more by name
  const e = await ensureEngine();
  const list = (await (things.list ??= fetch('/studio/assets.json').then((r) => r.json())))[kit];
  if (!list) return;
  const text = paths.map((f) => { try { return m.FS.readFile(f, { encoding: 'utf8' }); } catch { return ''; } }).join('\n');
  await Promise.all(Object.entries(list.things).filter(([name]) => more.includes(name) || new RegExp(`\\b${name}\\b`).test(text)).map(([name, files]) => {
    if (!things.has(name)) things.set(name, (async () => {
      postMessage({ event: 'fetching', what: `${name} (${(files.reduce((a, f) => a + f[1], 0) / 1e6).toFixed(1)} MB, once): ${list.whose}` });
      await Promise.all(files.map(async ([f, expectedBytes, sum]) => {
        const bytes = await e.fetchChecked(list.from + f, sum, {
          expectedBytes,
          onProgress: expectedBytes > 2e6 ? progressOf(name) : null,
        });
        put(`/flow/platforms/${kit}/${f}`, bytes);
      }));
      put('/flow/Makefile', new Uint8Array());  // by which the engine knows the folder: a memory is also simulated with no flow here
      postMessage({ event: 'fetched', what: name });
    })().catch((e) => { things.delete(name); throw e; }));
    return things.get(name);
  }));
}
// Detailed routing's threads, which have to be there before the flow takes this one (web/openroad/thread.js)
const HELPERS = Math.min(8, navigator.hardwareConcurrency) - 1;
const hands = { free: [], busy: [], size: () => Math.min(HELPERS, hands.free.length), take() { hands.busy.push(hands.free.pop()); return hands.busy.at(-1); }, done() { for (const w of hands.busy.splice(0)) w.terminate(); } };
// builds: how many will route before this thread is free again (an exploration's), each with helpers of its own; from the fourth on they route on one
const readyHands = async (builds = 1) => {
  const e = await ensureEngine();
  const threadUrl = `${e.at('openroad/thread.js')}?or=${encodeURIComponent(e.at('openroad/openroad.js'))}`;
  return Promise.all(Array.from({ length: Math.max(0, HELPERS * Math.min(3, builds) - hands.free.length) }, () => new Promise((yes) => {
    const w = new Worker(threadUrl, { name: 'em-pthread' });
    w.onmessage = () => { hands.free.push(w); yes(); }; w.onerror = yes;
  })));
};
const given = (name) => { m.FS.mkdirTree('/tools'); m.FS.writeFile(`/tools/${name}`, 'in the page\n'); m.FS.chmod(`/tools/${name}`, 0o755); };
const stopper = () => { const stop = m.ccall('ov_stop', 'number'); return () => Atomics.load(new Uint8Array(m.HEAPF32.buffer), stop) === 1; };
let yosys = null;  // by itself it makes gates of a design, to count or to run
function fetchYosys() {
  return yosys ??= (async () => {
    postMessage({ event: 'fetching', what: 'Yosys, which makes gates of Verilog (9.5 MB, once)' });
    const e = await ensureEngine();
    const module = await e.wasm('openroad/yosys.wasm.gz', { onProgress: progressOf('Yosys') });  // (first: a script can be loaded but once, should this be tried again)
    await e.importScript('openroad/flow.js');
    await e.importScript('openroad/yosys.js');
    (m.tools ??= {}).yosys = toolOn(m.FS, 'yosys', { create: createYosys, module }, stopper());
    given('yosys');
    postMessage({ event: 'fetched', what: 'Yosys' });
  })().catch((e) => { yosys = null; throw new Error(`Yosys did not load: ${e.message ?? e}`); });
}
function fetchFlow(kit, builds) {
  flow ??= (async () => {
    await fetchYosys();
    postMessage({ event: 'fetching', what: 'OpenROAD, which builds chips (about 11 MB, once)' });
    const e = await ensureEngine();
    const work = Promise.all([
      e.wasm('openroad/openroad.wasm.gz', { onProgress: progressOf('OpenROAD') }),
      e.text('openroad/merge.rb'),
      e.text('openroad/macros.tcl'),
      unpack('flow', (f) => `/flow/${f}`),
      fetchKlayout(),
    ]);
    work.catch(() => {});
    await e.importScript('openroad/openroad.js');
    const [openroad, merge, macros] = await work;
    put('/tools/merge.rb', new TextEncoder().encode(merge)); put('/tools/macros.tcl', new TextEncoder().encode(macros)); put('/flow/Makefile', new Uint8Array());
    const tools = { openroad: toolOn(m.FS, 'openroad', { create: createOpenROAD, module: openroad, hands }, stopper()), yosys: m.tools.yosys, klayout: m.tools.klayout };
    Object.assign(m.tools, tools, { gmake: makeOn(m.FS, tools, (what) => postMessage({ event: 'flow', what })) });
    given('openroad'); given('gmake');
    postMessage({ event: 'fetched', what: 'OpenROAD' });
  })().catch((e) => { flow = null; throw new Error(`the tools that build chips did not load: ${e.message ?? e}`); });
  return Promise.all([flow.then(() => readyHands(builds)), fetchCells(kit)]);
}
// A run of KLayout is an instance of its own, started and gone within this call: -rd name=value sets what the script -r reads as $name
function runKlayout(program, args, dir) {
  const words = ['/run.rb'];
  let script = '', said = '';
  for (let k = 0; k < args.length; ++k) if (args[k] === '-rd') words.push('-v', args[++k]); else if (args[k] === '-r') script = args[++k];
  if (script.endsWith('.py')) return { code: 1, said: 'KLayout runs Ruby here, and this script is Python\n' };
  const print = (l) => { said += `${l}\n`; }, k = { print, printErr: print, instantiateWasm(imports, done) { const i = new WebAssembly.Instance(program, imports); done(i, program); return i.exports; } };
  createKLayout(k);
  for (const at of ['/work', '/flow', '/tools']) if (m.FS.analyzePath(at).exists) { k.FS.mkdirTree(at); k.FS.mount(k.PROXYFS, { root: at, fs: m.FS }, at); }
  if (dir) k.FS.chdir(dir);
  try { return { code: k.callMain([...words, '-v', `deck=${script}`]) ?? 0, said }; } catch (e) { return { code: 1, said: `${said}${e?.stack ?? e}\n` }; }
}

// ---- What the page asks
const asks = {
  async start() {
    const step = (what) => postMessage({ event: 'step', what });
    step('loading the engine');
    const e = await ensureEngine();
    const coreJs = e.at('openvlsi_core.js');
    await e.importScript('openvlsi_core.js');
    const coreMod = await preloadedCore;
    let failInst;
    const instFail = new Promise((_, rej) => { failInst = rej; });
    m = await Promise.race([
      createOpenVLSI({
        locateFile: (f) => e.at(f),
        mainScriptUrlOrBlob: coreJs,
        instantiateWasm(info, receive) {
          WebAssembly.instantiate(coreMod, info)
            .then((inst) => receive(inst, coreMod))
            .catch((err) => failInst(err instanceof Error ? err : new Error(String(err))));
          return {};
        },
        print: (l) => l.trim() && postMessage({ event: 'log', line: l }),
        printErr: (l) => l.trim() && !l.startsWith('QCoreApplication') && postMessage({ event: 'log', line: l }),
      }),
      instFail,
    ]);
    // Large transistor circuits run on this browser's GPU, where it has one: a worker of its own, which the engine reaches through shared memory
    if (self.navigator.gpu) {
      const gpu = new Worker('/studio/gpu-worker.js');
      gpuReady = new Promise((f) => { gpu.onmessage = ({ data }) => f(data); gpu.onerror = (e) => f({ gpu: false, why: e.message }); });
      gpu.postMessage({ memory: m.wasmMemory, at: m._ov_gpu_mailbox() });
    }
    step('finding your project');
    m.FS.mkdirTree(WORK);
    let storage = 'kept';
    // Two tabs writing one project would lose work: the second works in memory alone, and says so
    const mine = await new Promise((done) => {
      if (!navigator.locks) return done(true);
      navigator.locks.request(KEPT, { ifAvailable: true }, (lock) => { done(!!lock); return lock ? new Promise(() => {}) : null; }).catch(() => done(true));
    });
    try {
      const all = await (await navigator.storage.getDirectory()).getDirectoryHandle(KEPT, { create: true });
      folder = all;
      await restore();
      for (const f of files()) kept.set(f.path, f.stamp);
      if (!mine) { folder = null; storage = 'other-tab'; }
    } catch (e) {
      folder = null; storage = 'none';
    }
    step('opening your project');
    const r = text('ov_open', FILE);
    if (!r.ok) throw new Error(r.error);
    navigator.storage.persist?.().catch(() => {});
    fetchFor(Object.values(r.value));
    const commands = text('ov_commands').value;
    for (const c of commands) if (c.readOnly) reads.add(c.name);
    return { storage, commands, stop: { memory: m.HEAPF32.buffer, at: m.ccall('ov_stop', 'number') } };
  },
  async call({ name, args }) {
    if (name === 'lesson_start') { const l = text('ov_call', 'lesson_list', '{}').value?.find((x) => x.lesson === args.lesson); lessonChecks = !!l?.needs.some((n) => n.endsWith('-checks')); lessonBuilds = !!l?.needs.some((n) => n.endsWith('-flow')); }
    if (lessonBuilds && /^lesson_(start|do)$/.test(name)) await Promise.all([fetchIcarus(), fetchFlow('ihp-sg13g2')]);
    const checks = KLAYOUT.has(name) && (name !== 'lesson_do' || lessonChecks);
    if (name === 'kit_install' && args?.kit) fetchFor([args.kit]);
    if (checks || (name === 'lesson_start' && lessonChecks)) await Promise.all([ready, fetchKlayout()]);
    else if (!reads.has(name)) await ready;
    if (ICARUS.has(name)) await fetchIcarus();
    if (name === 'rtl_gates' || (name === 'rtl_run' && args.design)) await fetchYosys();
    if (FLOW.test(name)) await fetchFlow(args.platform ?? (args.run && text('ov_call', 'flow_status', JSON.stringify({ run: args.run })).value?.platform), Object.values(args.sweep ?? {}).reduce((n, v) => n * v.length, 1));
    if (name === 'flow_make_chip' || name === 'flow_make_macro' || name === 'flow_test_chip') {  // the memories its design has, and the pads
      const run = text('ov_call', 'flow_status', JSON.stringify({ run: args.run })).value, record = run && JSON.parse(m.FS.readFile(`/work/implementation/${args.run}/run.json`, { encoding: 'utf8' }));
      await Promise.all([fetchFor([run?.platform]), fetchCells(run?.platform), fetchThings(run?.platform, record?.verilog ?? [], name === 'flow_make_macro' ? [] : ['sg13g2_io'])]);
    }
    if (name === 'pdk_install_cells') { const kit = args.kit ?? 'ihp-sg13g2'; await Promise.all([fetchCells(kit), args.set === 'io' && fetchThings(kit, [], ['sg13g2_io'])]); put('/flow/Makefile', new Uint8Array()); }
    if (name === 'lib_characterize') await fetchCells(/^sky130/.test(args.library) ? 'sky130hd' : 'ihp-sg13g2');  // the foundry's own numbers
    if (name === 'flow_run' || name === 'test_run' || name === 'rtl_lint') await fetchThings(args.platform ?? 'ihp-sg13g2', args.verilog ?? []);
    if (args?.flow_run && /^test_/.test(name)) await fetchCells(text('ov_call', 'flow_status', JSON.stringify({ run: args.flow_run })).value?.platform);  // the chip's cells, as models and as transistors
    if (!reads.has(name) || checks || name === 'test_run' || name === 'flow_test_chip' || name === 'test_spice' || FLOW.test(name)) while (saving) await saving;  // all before it is kept, should this one be stopped (core.js)
    const r = text('ov_call', name, JSON.stringify(args ?? {}));
    if (!r.ok) throw new Error(r.error);
    return r.value;
  },
  changed() { save(); },
  window: (now) => must(text('ov_window', JSON.stringify({ plots: now.plots, tabs: now.tabs, benches: now.benches }))),
  scene: ({ library, cell, view }) => must(text('ov_scene', library, cell, view)),
  hit: ({ library, cell, view, x, y, tolerance }) => must(text('ov_hit', library, cell, view, x, y, tolerance)),
  placed: ({ library, cell, view, orient }) => must(text('ov_placed', library, cell, view, 0, 0, orient)),
  layout({ library, cell, view, levels = -1 }, give) {
    const v = must(text('ov_layout', library, cell, view, levels));
    for (const l of v.layers) {
      for (const k of ['tri', 'line']) {
        const n = l[`${k}Floats`], copy = new Float32Array(n);
        copy.set(m.HEAPF32.subarray(l[k] / 4, l[k] / 4 + n));
        l[k] = copy;
        give.push(copy.buffer);
      }
    }
    return v;
  },
  layoutHit: ({ library, cell, view, x, y, tolerance }) => must(text('ov_layout_hit', library, cell, view, x, y, tolerance)),
  read: ({ path }) => m.FS.readFile(path),
  // From how many transistors a fast simulation goes to the GPU, and whether there is one (check-gpu.mjs)
  async gpu({ from }) { const r = await gpuReady; if (from !== undefined) m._ov_gpu_from(from); return { ...r, runs: new Uint32Array(m.wasmMemory.buffer, m._ov_gpu_mailbox() + 172, 1)[0], said: m.UTF8ToString(m._ov_gpu_mailbox() + 192) }; },
  write({ path, bytes }) { put(path, bytes); save(); return path; },
  list: () => [...files()].map((f) => ({ path: f.path, size: Number(f.stamp.split(':').pop()) })),
  // The whole project replaced by these files ({name: bytes}); {} starts afresh
  async replace({ entries }) {
    if (saving) await saving;
    const names = Object.keys(entries), libs = names.find((n) => /(^|\/)[^/]+\.libs$/.test(n));
    if (names.length && !libs) throw new Error('That archive has no workspace file (.libs) in it');
    for (const f of [...files()]) m.FS.unlink(f.path);
    const root = libs ? libs.slice(0, libs.lastIndexOf('/') + 1) : '';
    for (const n of names) if (n.startsWith(root) && !n.endsWith('/')) put(n === libs ? FILE : `${WORK}/${n.slice(root.length)}`, entries[n]);
    if (libs) {  // a workspace from the desktop names its libraries by that computer's folders: here they lie beside it
      const here = new Map([...files()].map((f) => [f.path.split('/').pop(), f.path]));
      const lines = m.FS.readFile(FILE, { encoding: 'utf8' }).split('\n').map((l) => l.replace(/^(DEFINE \S+ )(.+)$/, (all, head, path) => head + (here.get(path.trim().split(/[\\/]/).pop()) ?? path)));
      put(FILE, new TextEncoder().encode(lines.join('\n')));
    }
    const r = text('ov_open', FILE);
    if (!r.ok) throw new Error(r.error);
    // its kits' models are where the desktop had them: here they are the page's
    await fetchFor(Object.values(r.value));
    for (const [library, kit] of Object.entries(r.value)) { const again = text('ov_call', 'kit_install', JSON.stringify({ kit, library })); if (!again.ok) postMessage({ event: 'log', line: again.error }); }
    save();
    return true;
  },
};
function must(r) {
  if (!r.ok) throw new Error(r.error);
  return r.value;
}

let up;
const started = new Promise((f) => { up = f; });  // what is asked before the engine is there waits for it
onmessage = async ({ data: { id, ask, ...a } }) => {
  const give = [];
  try {
    if (ask !== 'start') await started;
    const value = await asks[ask](a, give);
    if (ask === 'start') up();
    postMessage({ id, value }, give);
  } catch (e) {
    postMessage({ id, error: String(e.message ?? e) });
  }
};
