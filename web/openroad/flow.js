// The digital flow for a page: OpenROAD (build.sh), and what stands in for the make that OpenROAD-flow-scripts starts its steps with. For whoever has the
// programs and the flow's own scripts and platforms: the engine's worker (core-worker.js) or node (check.mjs). fs: the files they read and write, an Emscripten FS.
/* exported toolOn, makeOn */

// One program that Tcl scripts drive (OpenROAD, Yosys). Gives run(args, dir, env), which returns {code, said}
// Ends the program that called into JavaScript: a trap, as an error thrown here would be caught by the program's own catch (...), which goes on
const halt = new WebAssembly.Instance(new WebAssembly.Module(new Uint8Array([0, 97, 115, 109, 1, 0, 0, 0, 1, 4, 1, 96, 0, 0, 3, 2, 1, 0, 7, 5, 1, 1, 116, 0, 0, 10, 5, 1, 3, 0, 0, 11]))).exports.t;
// Reuse one shared WebAssembly.Memory across sequential Yosys and OpenROAD invocations.
// Without reuse, a 17-step makeOn() run creates 17 separate 4 GB-max SharedArrayBuffer reservations
// synchronously before GC can reclaim earlier ones, causing RangeError: Out of memory mid-flow.
const freeMem = [];
let memIdleTimer = null;
function acquireMemory() {
  if (memIdleTimer) { clearTimeout(memIdleTimer); memIdleTimer = null; }
  if (freeMem.length) {
    const mem = freeMem.pop();
    new BigUint64Array(mem.buffer).fill(0n);
    return mem;
  }
  let lastErr;
  for (const maximum of [65536, 32768, 16384, 8192]) {
    try { return new WebAssembly.Memory({ initial: 2048, maximum, shared: true }); } catch (e) { lastErr = e; }
  }
  throw lastErr;
}
function releaseMemory(mem, keep) {
  if (!mem || !keep) return;
  freeMem.push(mem);
  if (memIdleTimer) clearTimeout(memIdleTimer);
  memIdleTimer = setTimeout(() => { freeMem.length = 0; memIdleTimer = null; }, 15000);
  memIdleTimer.unref?.();
}
function flushMemory() {
  if (memIdleTimer) { clearTimeout(memIdleTimer); memIdleTimer = null; }
  freeMem.length = 0;
}
// hands: workers that wait to be a program's threads (thread.js), which take() gives one of
function toolOn(fs, name, { create, module, hands }, stopped = () => false) {
  // What the flow's scripts ask of the system, by name
  const asked = {
    cp([from, to]) { fs.writeFile(to, fs.readFile(from)); return ''; },
    touch(files) { const f = files.at(-1); if (!fs.analyzePath(f).exists) fs.writeFile(f, ''); return ''; },
    // The settings that are other stages' (scripts/non_stage_variables.py)
    'non_stage_variables.py'([stage], self) {
      const all = JSON.parse(fs.readFile(self.replace(/[^/]*$/, 'variables.json'), { encoding: 'utf8' }));
      return Object.entries(all).filter(([, v]) => v.stages && !v.stages.includes('All stages') && !v.stages.includes(stage)).map(([k]) => k).join('\n');
    },
    // The design's memories, and that none is bigger than the flow makes of registers (scripts/mem_dump.py)
    'mem_dump.py'(args) {
      const at = args.indexOf('--max-bits'), most = at < 0 ? Infinity : Number(args[at + 1]), file = args.find((a, k) => k !== at + 1 && !a.startsWith('-')), found = [];
      for (const [m, { cells }] of Object.entries(JSON.parse(fs.readFile(file, { encoding: 'utf8' })).modules)) for (const c of Object.values(cells)) if (c.type.startsWith('$mem')) found.push({ m, size: parseInt(c.parameters.SIZE, 2), width: parseInt(c.parameters.WIDTH, 2) });
      const said = ['Memories found in the design:', ...found.map(({ m, size, width }) => `${m}: ${size} words of ${width} bits`)].join('\n');
      if (found.some(({ size, width }) => size * width > most)) throw new Error(`${said}\nERROR: a memory of more than ${most} bits would be made of registers: use one of the process's own (rtl_memories), or raise SYNTH_MEMORY_MAX_BITS`);
      return said;
    },
  };
  return (args, dir, env = {}) => {
    const said = [], out = (c) => { if (c !== null) said.push(c & 255);}, text = () => new TextDecoder().decode(new Uint8Array(said));
    const m = {
      thisProgram: name, stdout: out, stderr: out, stopped, preRun: [(x) => Object.assign(x.ENV, env)],
      instantiateWasm(imports, done) {
        // Stop ends a tool at the next thing it asks of the system: to read, to write, the time
        for (const from of Object.values(imports)) for (const [k, f] of Object.entries(from)) if (typeof f === 'function') from[k] = (...x) => { const r = f(...x); if (stopped()) halt(); return r; };
        const i = new WebAssembly.Instance(module, imports); done(i, module); return i.exports;
      },
      exec(words) {
        while (words[0]?.startsWith('-')) words.shift();
        if (/(^|\/)python3?$/.test(words[0])) words.shift();
        const f = asked[words[0].split('/').pop()];
        if (!f) return { code: 1, said: `${words[0]} does not run in the browser` };
        try { return { code: 0, said: f(words.slice(1), words[0]) }; } catch (e) { return { code: 1, said: String(e.message ?? e) }; }
      },
    };
    const at = args.indexOf('-threads') + 1, many = hands && args.some((a) => a.endsWith('/detail_route.tcl')) ? hands.size() + 1 : 1, real = globalThis.Worker;
    if (at) args = args.with(at, String(many));
    let mem = null, ok = false;
    try {
      m.wasmMemory = mem = acquireMemory();
      if (hands?.take) globalThis.Worker = function () { return hands.take(); };
      create(m);
      // (Yosys keeps a /tmp of its own: ABC inside it sends its output to a file there by dup2, which a mounted folder does not do)
      for (const d of fs.readdir('/')) if (!['.', '..', 'dev', 'proc', 'home', 'share', name === 'yosys' && 'tmp'].includes(d) && fs.isDir(fs.stat(`/${d}`).mode)) { m.FS.mkdirTree(`/${d}`); m.FS.mount(m.PROXYFS, { root: `/${d}`, fs }, `/${d}`); }
      m.FS.chdir(dir || '/tmp');
      const code = m.callMain(args) ?? 0;
      ok = true;
      return { code, said: text() };
    } catch (e) {
      return { code: 134, said: `${text()}${name}: ${stopped() ? 'stopped' : e?.stack ?? e}\n` };
    } finally {
      if (hands?.take) { globalThis.Worker = real; hands.done(); }
      releaseMemory(mem, !stopped() && (ok || many <= 1));
    }
  };
}

// The settings a design's config.mk, its platform's and the flow's own defaults come to: what make gives the scripts as their environment.
// ponytail: assignments, include and ifeq/ifneq, with the few functions the platforms use; a config.mk that computes more says what it does not know
function settingsOf(fs, given) {
  const vars = new Map(), fixed = new Set(Object.keys(given)), read = (f) => fs.readFile(f, { encoding: 'utf8' }), here = (p) => fs.analyzePath(p).exists;
  const get = (k) => { const v = vars.get(k); return v ? v.now ?? value(v.later) : ''; };
  const set = (k, how, v) => {  // now: worked out already; later: each time it is asked for
    const had = vars.get(k);
    if (fixed.has(k) || (how === '?=' && had)) return;
    if (how === '+=') vars.set(k, had?.now !== undefined ? { now: `${had.now} ${value(v)}` } : { later: had ? `${had.later} ${v}` : v });
    else vars.set(k, /^::?=$/.test(how) ? { now: value(v) } : { later: v });
  };
  const words = (a) => value(a).split(/\s+/).filter(Boolean);
  const call = {
    wildcard: (a) => words(a).flatMap((p) => {
      if (!p.includes('*')) return here(p) ? [p] : [];
      const d = p.slice(0, p.lastIndexOf('/')), like = new RegExp(`^${p.slice(d.length + 1).replace(/[.+?^${}()|[\]\\]/g, '\\$&').replaceAll('*', '.*')}$`);
      return here(d) ? fs.readdir(d).filter((f) => like.test(f)).sort().map((f) => `${d}/${f}`) : [];
    }).join(' '),
    if: (a) => { let deep = 0; const parts = ['']; for (const c of a) { deep += /[({]/.test(c) ? 1 : /[)}]/.test(c) ? -1 : 0; if (c === ',' && !deep && parts.length < 3) parts.push(''); else parts[parts.length - 1] += c; } return value(value(parts[0]).trim() ? parts[1] ?? '' : parts[2] ?? ''); },
    strip: (a) => words(a).join(' '), abspath: (a) => value(a), sort: (a) => [...new Set(words(a))].sort().join(' '),
    notdir: (a) => words(a).map((f) => f.split('/').pop()).join(' '), dir: (a) => words(a).map((f) => f.slice(0, f.lastIndexOf('/') + 1) || './').join(' '),
  };
  // $(NAME), ${NAME} and $(function words), the brackets matched
  function value(t) {
    let out = '';
    for (let k = 0; k < t.length; ++k) {
      if (t[k] !== '$') { out += t[k]; continue; }
      if (t[k + 1] === '$') { out += '$'; ++k; continue; }
      const open = t[k + 1], close = { '(': ')', '{': '}' }[open];
      if (!close) { out += get(t[++k] ?? ''); continue; }
      let deep = 1, e = k + 2;
      for (; e < t.length && deep; ++e) deep += t[e] === open ? 1 : t[e] === close ? -1 : 0;
      const inside = t.slice(k + 2, e - 1), [, f, a] = /^([a-z-]+)\s+(.*)$/s.exec(inside) ?? [];
      if (f && !call[f]) throw new Error(`config.mk asks make for ${f}, which the browser's flow does not know`);
      out += f ? call[f](a) : get(value(inside)); k = e - 1;
    }
    return out;
  }
  function take(file) {
    const on = [];  // for each if around a line, whether it counts
    for (const raw of read(file).replace(/\s*\\\r?\n\s*/g, ' ').split('\n')) {
      const line = raw.replace(/(^|[^\\])#.*$/, '$1').trim(), going = on.every((x) => x.now);
      let m;
      if (!line) continue;
      if ((m = /^(ifn?eq)\s*\((.*),([^,]*)\)$/.exec(line))) { const now = going && (value(m[2]).trim() === value(m[3]).trim()) === (m[1] === 'ifeq'); on.push({ now, had: now }); }
      else if ((m = /^(ifn?def)\s+(\S+)$/.exec(line))) { const now = going && !!get(m[2]) === (m[1] === 'ifdef'); on.push({ now, had: now }); }
      else if (line === 'else') { const x = on.at(-1); x.now = !x.had; x.had = true; }
      else if (line === 'endif') on.pop();
      else if (!going) continue;
      else if ((m = /^-?include\s+(.*)$/.exec(line))) { for (const f of words(m[1])) if (here(f)) take(f); }
      else if ((m = /^((?:(?:export|override)\s+)*)([A-Za-z_][\w.]*)\s*(\?=|\+=|::?=|=)\s*(.*)$/.exec(line))) { set(m[2], m[3], m[4]); if (m[1].includes('override')) fixed.add(m[2]); }  // (an override stands)
    }
  }
  const all = (how, o) => { for (const [k, v] of Object.entries(o)) set(k, how, v); };
  for (const [k, v] of Object.entries(given)) vars.set(k, { now: v });
  take(get('DESIGN_CONFIG'));
  all('?=', { DESIGN_DIR: get('DESIGN_CONFIG').replace(/\/[^/]*$/, ''), FLOW_VARIANT: 'base', DESIGN_NICKNAME: '$(DESIGN_NAME)', DESIGN_HOME: '$(FLOW_HOME)/designs', PLATFORM_HOME: '$(FLOW_HOME)/platforms', UTILS_DIR: '$(FLOW_HOME)/util', SCRIPTS_DIR: '$(FLOW_HOME)/scripts', PLATFORM_DIR: '$(PLATFORM_HOME)/$(PLATFORM)' });
  take(`${get('PLATFORM_DIR')}/config.mk`);
  for (const [k, v] of Object.entries(JSON.parse(read(`${get('SCRIPTS_DIR')}/variables.json`), (_, v, was) => (typeof v === 'number' ? was.source : v)))) if (v.default !== undefined && v.default !== null) set(k, '?=', String(v.default));
  all('=', Object.fromEntries([['LOG', 'logs'], ['OBJECTS', 'objects'], ['REPORTS', 'reports'], ['RESULTS', 'results']].map(([k, d]) => [`${k}_DIR`, `$(WORK_HOME)/${d}/$(PLATFORM)/$(DESIGN_NICKNAME)/$(FLOW_VARIANT)`])));
  all('=', { OPENROAD_ARGS: '-no_init -threads $(NUM_CORES)', STREAM_SYSTEM_EXT: 'gds', GDS_FINAL_FILE: '$(RESULTS_DIR)/6_final.gds', GDS_MERGED_FILE: '$(RESULTS_DIR)/6_1_merged.gds', PYTHON_EXE: 'python3' });
  all('?=', { SYNTH_SCRIPT: '$(SCRIPTS_DIR)/synth.tcl' }); all('+=', { ADDITIONAL_LEFS: '' });
  return Object.fromEntries([...vars.keys()].map((k) => [k, get(k).trim()]));
}

// The steps from Verilog to a layout, as the flow's Makefile has them: the target it is of, what it makes, its script, whose it is, and what is copied after it
const STEPS = [
  ['synth', '1_1_yosys_canonicalize.rtlil', 'synth_canonicalize', 'yosys'], ['synth', '1_2_yosys.v', '', 'yosys', ['', '1_2_yosys.sdc']], ['synth', '1_synth.odb', 'synth_odb', 'openroad'],
  ['floorplan', '2_1_floorplan.odb', 'floorplan', 'openroad', ['2_1_floorplan.sdc', '2_floorplan.sdc']], ['floorplan', '2_2_floorplan_macro.odb', 'macro_place', 'openroad'],
  ['floorplan', '2_3_floorplan_tapcell.odb', 'tapcell', 'openroad'], ['floorplan', '2_4_floorplan_pdn.odb', 'pdn', 'openroad', ['2_4_floorplan_pdn.odb', '2_floorplan.odb']],
  ['place', '3_1_place_gp_skip_io.odb', 'global_place_skip_io', 'openroad'], ['place', '3_2_place_iop.odb', 'io_placement', 'openroad'], ['place', '3_3_place_gp.odb', 'global_place', 'openroad'],
  ['place', '3_4_place_resized.odb', 'resize', 'openroad'], ['place', '3_5_place_dp.odb', 'detail_place', 'openroad', ['3_5_place_dp.odb', '3_place.odb']],
  ['cts', '4_1_cts.odb', 'cts', 'openroad', ['4_1_cts.odb', '4_cts.odb']],
  ['route', '5_1_grt.odb', 'global_route', 'openroad'], ['route', '5_2_route.odb', 'detail_route', 'openroad'], ['route', '5_3_fillcell.odb', 'fillcell', 'openroad', ['5_3_fillcell.odb', '5_route.odb'], ['5_1_grt.sdc', '5_route.sdc']],
  ['finish', '6_1_fill.odb', 'density_fill', 'openroad', ['5_route.sdc', '6_1_fill.sdc']], ['finish', '6_final.def', 'final_report', 'openroad'], ['finish', '6_final.gds', 'merge', 'klayout', ['6_1_merged.gds', '6_final.gds']],
];
// Gives make(args), as the engine starts it: -C <flow> NAME=value... target. tools: {openroad, yosys, klayout}, each run(args, dir, env); tell hears of each step
function makeOn(fs, tools, tell = () => {}) {
  return (args) => {
    const given = {}, targets = [], here = (p) => fs.analyzePath(p).exists;
    let flow = '', said = '';
    for (let k = 0; k < args.length; ++k) { const [, n, v] = /^(\w+)=(.*)$/s.exec(args[k]) ?? []; if (args[k] === '-C') flow = args[++k]; else if (n) given[n] = v; else targets.push(args[k]); }
    const ended = (code, l) => ({ code, said: l ? `${said}${l}\n` : said });
    try {
      const env = settingsOf(fs, { FLOW_HOME: flow, ...given }), results = env.RESULTS_DIR, logs = env.LOG_DIR;
      for (const d of [results, logs, env.REPORTS_DIR, env.OBJECTS_DIR]) fs.mkdirTree(d);
      const last = STEPS.findLastIndex(([t]) => t === targets[0]);
      if (last < 0) return ended(2, `ERROR: ${targets[0]} is not a step of the browser's flow`);
      let again = false;  // what follows a step that ran is made anew
      for (const [, makes, script, tool, ...copies] of STEPS.slice(0, last + 1)) {
        if (here(`${results}/${makes}`) && !again) continue;
        again = true;
        const step = { '6_final.def': '6_report', '6_final.gds': '6_1_merge' }[makes] ?? makes.replace(/\.\w+$/, ''), from = performance.now();
        said += `${env.SCRIPTS_DIR}/flow.sh ${step} ${script}\n`; tell(step);
        let what = `${env.SCRIPTS_DIR}/${script}.tcl`;
        if (script === 'macro_place') { what = `${env.OBJECTS_DIR}/macro_place.tcl`; fs.writeFile(what, `source /tools/macros.tcl\nsource ${env.SCRIPTS_DIR}/macro_place.tcl\n`); }  // (macros.tcl: in the place of a macro placer)
        if (tool === 'klayout') flushMemory();
        const r = tool === 'klayout' ? merge(fs, tools, env, flow)
          : tool === 'yosys' ? tools.yosys([...env.YOSYS_FLAGS.split(/\s+/), '-c', script ? `${env.SCRIPTS_DIR}/${script}.tcl` : env.SYNTH_SCRIPT], flow, env)
            : tools.openroad(['-exit', ...env.OPENROAD_ARGS.split(/\s+/), '-no_splash', what, '-metrics', `${logs}/${step}.json`], flow, env);
        const s = (performance.now() - from) / 1000, log = `${r.said}Elapsed time: ${Math.floor(s / 60)}:${(s % 60).toFixed(2).padStart(5, '0')}[h:]min:sec.\n`;
        said += log; fs.writeFile(`${logs}/${step}.log`, log);
        if (r.code) return ended(2, `make: ${step} ended with ${r.code}`);
        for (const [a, b] of copies) fs.writeFile(`${results}/${b}`, fs.readFile(a ? `${results}/${a}` : env.SDC_FILE));
        if (!here(`${results}/${makes}`)) return ended(2, `ERROR: ${step} did not make ${makes}`);
      }
      return ended(0);
    } catch (e) { return ended(2, `ERROR: ${e.message ?? e}`); }
  };
}
// The routed layout and the cells' own shapes as one GDS: KLayout reads the first with the process's LEFs (util/generate_klayout_tech.py, util/def2stream.py)
function merge(fs, tools, env, flow) {
  const objects = env.OBJECTS_DIR, words = (t) => (t ?? '').split(/\s+/).filter(Boolean), abs = (f) => (f.startsWith('/') ? f : `${flow}/${f}`), tags = (t, all) => all.map((f) => `<${t}>${f}</${t}>`).join('');
  fs.writeFile(`${objects}/klayout_tech.lef`, fs.readFile(abs(env.TECH_LEF)));
  const maps = tags('map-file', fs.readdir(env.PLATFORM_DIR).filter((f) => f.endsWith('map')).map((f) => `${env.PLATFORM_DIR}/${f}`)), lefs = tags('lef-files', [`${objects}/klayout_tech.lef`, ...words(env.SC_LEF), ...words(env.ADDITIONAL_LEFS)].map(abs));
  fs.writeFile(`${objects}/klayout.lyt`, fs.readFile(abs(env.KLAYOUT_TECH_FILE), { encoding: 'utf8' }).replace(/<map-file>.*?<\/map-file>/g, () => maps).replace(/(<lef-files>.*?<\/lef-files>|<lef-files\/>)+/, () => lefs));
  const rd = { design_name: env.DESIGN_NAME, in_def: `${env.RESULTS_DIR}/6_final.def`, in_files: words(env.GDS_FILES).map(abs).join(' '), out_file: env.GDS_MERGED_FILE, tech_file: `${objects}/klayout.lyt`, layer_map: env.GDS_LAYER_MAP ?? '', allow_empty: env.GDS_ALLOW_EMPTY ?? '' };
  return tools.klayout(['-zz', ...Object.entries(rd).flatMap(([k, v]) => ['-rd', `${k}=${v}`]), '-r', '/tools/merge.rb'], flow);
}
if (typeof module !== 'undefined') module.exports = { toolOn, makeOn, settingsOf };
