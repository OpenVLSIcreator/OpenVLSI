// Owns the engine (openvlsi_core.wasm) and the project. The project is the folder /work in the module's memory; each change is written through to the
// browser's private storage (OPFS), so nothing leaves this computer and a reload finds it again.
/* global importScripts, createOpenVLSI, createKLayout, createOpenROAD, createYosys, icarusOn, toolOn, makeOn */
const WORK = '/work', FILE = `${WORK}/openvlsi.libs`, KEPT = 'openvlsi-project';
let m = null, folder = null, kept = new Map(), saving = null, again = false;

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
async function writeThrough() {
  const now = new Map([...files()].map((f) => [f.path, f.stamp]));
  for (const [path, stamp] of now) {
    if (kept.get(path) === stamp) continue;
    const bytes = m.FS.readFile(path), [d, name] = await place(path, true);
    const h = await (await d.getFileHandle(name, { create: true })).createSyncAccessHandle();
    try { h.truncate(0); h.write(bytes, { at: 0 }); h.flush(); } finally { h.close(); }
    kept.set(path, stamp);
  }
  for (const path of [...kept.keys()]) {
    if (now.has(path)) continue;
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

// ---- The processes' own model files (web/core/models/build.sh), fetched when a project first simulates in that process
const PACKS = ['sky130hd', 'ihp-sg13g2'], packs = new Map();
let ready = Promise.resolve();  // what a command that writes or simulates waits for; reading and drawing go on
const reads = new Set();
function pack(kit) {
  if (!PACKS.includes(kit)) return null;
  if (!packs.has(kit)) {
    packs.set(kit, (async () => {
      postMessage({ event: 'fetching', what: `the models and rules of ${kit}` });
      const r = await fetch(`/engine/packs/${kit}.zip`), { unzip } = await import('/studio/zip.js');
      if (!r.ok) throw new Error(`the models of ${kit} did not load (${r.status})`);
      for (const [f, bytes] of Object.entries(await unzip(await r.arrayBuffer()))) put(f.startsWith('flow/') ? `/flow/platforms/${kit}/${f.slice(5)}` : `/packs/${kit}/${f}`, bytes);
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
let klayout = null, lessonChecks = false;  // the lesson being done checks a layout
function fetchKlayout() {
  return klayout ??= (async () => {
    postMessage({ event: 'fetching', what: 'KLayout, which checks layouts' });
    importScripts('/engine/klayout.js');
    const program = await WebAssembly.compileStreaming(fetch('/engine/klayout.wasm'));
    (m.tools ??= {}).klayout = (args, dir) => runKlayout(program, args, dir);
    m.FS.mkdirTree('/tools'); m.FS.writeFile('/tools/klayout', 'in the page\n'); m.FS.chmod('/tools/klayout', 0o755);
    postMessage({ event: 'fetched', what: 'KLayout' });
  })().catch((e) => { klayout = null; throw new Error(`KLayout did not load: ${e.message ?? e}`); });
}
// ---- Icarus Verilog, which runs testbenches (web/icarus): four small programs, fetched with the first test, that start one another as on a desktop
const ICARUS = new Set(['rtl_lint', 'test_run']);
let icarus = null;
function fetchIcarus() {
  return icarus ??= (async () => {
    postMessage({ event: 'fetching', what: 'Icarus Verilog' });
    const names = ['iverilog', 'ivlpp', 'ivl', 'vvp'], get = async (f) => { const r = await fetch(`/engine/icarus/${f}`); if (!r.ok) throw new Error(`${f}: ${r.status}`); return r; };
    importScripts('/engine/icarus/icarus.js', ...names.map((n) => `/engine/icarus/${n}.js`));
    const programs = Object.fromEntries(await Promise.all(names.map(async (n) => [n, { create: self[`create_${n}`], module: await WebAssembly.compileStreaming(get(`${n}.wasm`)) }])));
    const includes = Object.fromEntries(await Promise.all(['constants.vams', 'disciplines.vams'].map(async (f) => [f, await (await get(f)).text()])));
    const stop = m.ccall('ov_stop', 'number'), run = icarusOn(m.FS, programs, includes, () => Atomics.load(new Uint8Array(m.HEAPF32.buffer), stop) === 1);
    for (const n of ['iverilog', 'vvp']) { (m.tools ??= {})[n] = (args, dir) => run(n, args, dir); m.FS.writeFile(`/tools/${n}`, 'in the page\n'); m.FS.chmod(`/tools/${n}`, 0o755); }
    postMessage({ event: 'fetched', what: 'Icarus Verilog' });
  })().catch((e) => { icarus = null; throw new Error(`Icarus Verilog did not load: ${e.message ?? e}`); });
}
// ---- From Verilog to a layout (web/openroad): Yosys and OpenROAD, by OpenROAD-flow-scripts' own scripts, and what stands in for the make that starts them.
// Fetched with the first run, and with it the process's cells.
const FLOW = /^(flow_(run|continue|stage|eco|explore|slacks|clock_tree|heat_map|inspect|modules|stage_layout|cell_alternatives|floorplan)|timing_analyze|power_analyze)$/, cells = new Map();
let flow = null;
const unpack = async (name, to) => { const { unzip } = await import('/studio/zip.js'), r = await fetch(`/engine/packs/${name}.zip`); if (!r.ok) throw new Error(`${name} did not load (${r.status})`); for (const [f, bytes] of Object.entries(await unzip(await r.arrayBuffer()))) if (!f.endsWith('/')) put(to(f), bytes); };
function fetchFlow(kit) {
  if (PACKS.includes(kit) && !cells.has(kit)) { cells.set(kit, unpack(`${kit}-flow`, (f) => `/flow/platforms/${kit}/${f.replace(/^flow\//, '')}`)); cells.get(kit).catch(() => cells.delete(kit)); }
  flow ??= (async () => {
    postMessage({ event: 'fetching', what: 'Yosys and OpenROAD, which build chips (about 25 MB, once)' });
    importScripts('/engine/openroad/flow.js', '/engine/openroad/openroad.js', '/engine/openroad/yosys.js');
    const get = async (f) => { const r = await fetch(`/engine/openroad/${f}`); if (!r.ok) throw new Error(`${f}: ${r.status}`); return r; };
    const program = async (name) => WebAssembly.compile(await new Response((await get(`${name}.wasm.gz`)).body.pipeThrough(new DecompressionStream('gzip'))).arrayBuffer());
    const [openroad, yosys, merge] = await Promise.all([program('openroad'), program('yosys'), get('merge.rb').then((r) => r.text()), unpack('flow', (f) => `/flow/${f}`), fetchKlayout()]);
    put('/tools/merge.rb', new TextEncoder().encode(merge)); put('/flow/Makefile', new Uint8Array());
    const tools = { openroad: toolOn(m.FS, 'openroad', { create: createOpenROAD, module: openroad }), yosys: toolOn(m.FS, 'yosys', { create: createYosys, module: yosys }), klayout: m.tools.klayout };
    Object.assign(m.tools, tools, { gmake: makeOn(m.FS, tools, (what) => postMessage({ event: 'flow', what })) });
    for (const n of ['openroad', 'yosys', 'gmake']) { m.FS.writeFile(`/tools/${n}`, 'in the page\n'); m.FS.chmod(`/tools/${n}`, 0o755); }
    postMessage({ event: 'fetched', what: 'Yosys and OpenROAD' });
  })().catch((e) => { flow = null; throw new Error(`the tools that build chips did not load: ${e.message ?? e}`); });
  return Promise.all([flow, cells.get(kit), pack(kit)]);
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
    importScripts('/engine/openvlsi_core.js');
    m = await createOpenVLSI({
      locateFile: (f) => `/engine/${f}`, mainScriptUrlOrBlob: '/engine/openvlsi_core.js',
      print: (l) => l.trim() && postMessage({ event: 'log', line: l }), printErr: (l) => l.trim() && !l.startsWith('QCoreApplication') && postMessage({ event: 'log', line: l }),
    });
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
    if (name === 'lesson_start') { const l = text('ov_call', 'lesson_list', '{}').value?.find((x) => x.lesson === args.lesson); lessonChecks = !!l?.needs.some((n) => n.endsWith('-checks')); }
    const checks = KLAYOUT.has(name) && (name !== 'lesson_do' || lessonChecks);
    if (name === 'kit_install' && args?.kit) fetchFor([args.kit]);
    if (checks || (name === 'lesson_start' && lessonChecks)) await Promise.all([ready, fetchKlayout()]);
    else if (!reads.has(name)) await ready;
    if (ICARUS.has(name)) await fetchIcarus();
    if (FLOW.test(name)) await fetchFlow(args.platform ?? (args.run && text('ov_call', 'flow_status', JSON.stringify({ run: args.run })).value?.platform));
    if (!reads.has(name) || checks || name === 'test_run' || FLOW.test(name)) while (saving) await saving;  // all before it is kept, should this one be stopped (core.js)
    const r = text('ov_call', name, JSON.stringify(args ?? {}));
    if (!r.ok) throw new Error(r.error);
    return r.value;
  },
  changed() { save(); },
  plots: ({ plots }) => must(text('ov_plots', JSON.stringify(plots))),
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
