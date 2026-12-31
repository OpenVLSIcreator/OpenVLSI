// Owns the engine (openvlsi_core.wasm) and the project. The project is the folder /work in the module's memory; each change is written through to the
// browser's private storage (OPFS), so nothing leaves this computer and a reload finds it again.
/* global importScripts, createOpenVLSI */
const WORK = '/work', FILE = `${WORK}/openvlsi.libs`, KEPT = 'openvlsi-project';
let m = null, folder = null, kept = new Map(), saving = null, again = false;

const text = (f, ...a) => JSON.parse(m.ccall(f, 'string', a.map((x) => (typeof x === 'number' ? 'number' : 'string')), a));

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
    return { storage, commands: text('ov_commands').value };
  },
  call({ name, args }) {
    const r = text('ov_call', name, JSON.stringify(args ?? {}));
    if (!r.ok) throw new Error(r.error);
    return r.value;
  },
  changed() { save(); },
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
    save();
    return true;
  },
};
function must(r) {
  if (!r.ok) throw new Error(r.error);
  return r.value;
}

onmessage = async ({ data: { id, ask, ...a } }) => {
  const give = [];
  try {
    const value = await asks[ask](a, give);
    postMessage({ id, value }, give);
  } catch (e) {
    postMessage({ id, error: String(e.message ?? e) });
  }
};
