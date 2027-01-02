// Five chip analysis views matching the desktop app's Row-1 windows:
// Scan chains, Power grid pattern, Channel congestion, Timing budget, and Path compare.
// Calls the native C++ flow_* commands when present in openvlsi_core.wasm, and falls back
// transparently to existing e1 commands (flow_slacks, flow_modules, flow_status, flow_inspect,
// power_report, timing_report, and OPFS run files) so every view works immediately in the browser.
import { ask, commands, look } from './core.js';
import { el, save } from './ui.js';

const dec = new TextDecoder();

async function readOpfsText(path) {
  try {
    const bytes = await ask('read', { path });
    return bytes ? dec.decode(bytes) : '';
  } catch {
    return '';
  }
}

async function listBuiltRuns() {
  try {
    const runs = await look('flow_list');
    return Array.isArray(runs) ? runs : [];
  } catch {
    return [];
  }
}

function pickLatestRun(runs) {
  for (let i = runs.length - 1; i >= 0; --i) {
    if (runs[i].state === 'done') return runs[i].run;
  }
  return runs.length ? runs[runs.length - 1].run : '';
}

function pickFile(accept, onText) {
  const input = el('input', { type: 'file', accept, hidden: true });
  input.onchange = async () => {
    const f = input.files?.[0];
    if (!f) return;
    onText(await f.text(), f.name);
  };
  input.click();
}

// ---------- Fallback parsers & computations (for e1 wasm compatibility) ----------

export function parseScanDef(text) {
  const secStart = text.indexOf('SCANCHAINS');
  if (secStart < 0) return [];
  const secEnd = text.indexOf('END SCANCHAINS', secStart);
  const body = secEnd > secStart ? text.slice(secStart, secEnd) : text.slice(secStart);
  const chains = [];
  const chainRe = /-\s+(\S+)([^;]+);/g;
  let m;
  while ((m = chainRe.exec(body))) {
    const spec = m[2];
    const scanIn = (/\+\s*START\s+PIN\s+(\S+)/.exec(spec) || [])[1] || '';
    const scanOut = (/\+\s*STOP\s+PIN\s+(\S+)/.exec(spec) || [])[1] || '';
    const flops = [];
    const flopRe = /(?:FLOATING|ORDERED)\s+([A-Za-z0-9_[\]\\/$.]+)/g;
    let fm;
    while ((fm = flopRe.exec(spec))) flops.push(fm[1]);
    chains.push({ name: m[1], scan_in: scanIn, scan_out: scanOut, flops, length: flops.length, external_channels: 1 });
  }
  return chains;
}

async function fetchScanChains(run) {
  if (commands.has('flow_scan_chains')) {
    return look('flow_scan_chains', { run });
  }
  const st = await look('flow_status', { run });
  const base = `/work/implementation/${run}/results/${st.platform}/${st.design}/base`;
  for (const def of ['6_final.def', '5_route.def', '4_cts.def', '3_place.def', '2_floorplan.def']) {
    const txt = await readOpfsText(`${base}/${def}`);
    if (txt && txt.includes('SCANCHAINS')) {
      const chains = parseScanDef(txt);
      if (chains.length) {
        const total = chains.reduce((a, c) => a + c.flops.length, 0);
        return { run, stage: def, source: 'def', scan_chains_requested: st.scan_chains || 0, chains, total_flops: total, avg_depth: total / chains.length };
      }
    }
  }
  // Trace scan_in_* ports via flow_inspect
  const ports = await look('flow_inspect', { run, name: 'scan_in_*', kind: 'port', most: 64 }).catch(() => ({ matches: [] }));
  const starts = (ports.matches || []).map((x) => x.name).filter((n) => /^scan_in_\d+$/.test(n)).sort((a, b) => Number(a.slice(8)) - Number(b.slice(8)));
  const chains = [];
  for (const scanIn of starts) {
    const idx = scanIn.slice(8);
    let scanOut = `scan_out_${idx}`;
    const pObj = (await look('flow_inspect', { run, name: scanIn, kind: 'port' }).catch(() => ({}))).object;
    let curNet = pObj?.net || null;
    const seenInst = new Set(), seenNet = new Set(), flops = [];
    for (let hop = 0; curNet && hop < 2000; ++hop) {
      if (seenNet.has(curNet)) break;
      seenNet.add(curNet);
      const nObj = (await look('flow_inspect', { run, name: curNet, kind: 'net' }).catch(() => ({}))).object;
      if (!nObj) break;
      let nextInst = null, hitOut = false;
      for (const load of nObj.loads || []) {
        if (!load.includes('/')) {
          if (load.startsWith('scan_out')) { scanOut = load; hitOut = true; break; }
          continue;
        }
        const instName = load.slice(0, load.lastIndexOf('/'));
        if (seenInst.has(instName)) continue;
        const iObj = (await look('flow_inspect', { run, name: instName, kind: 'instance' }).catch(() => ({}))).object;
        if (!iObj) continue;
        if ((iObj.role || '').includes('sequential')) { nextInst = iObj; break; }
        if (!nextInst && ((iObj.role || '').includes('buffer') || (iObj.role || '').includes('inverter'))) nextInst = iObj;
      }
      if (hitOut || !nextInst) break;
      seenInst.add(nextInst.name);
      if ((nextInst.role || '').includes('sequential')) flops.push(nextInst.name);
      const outPin = (nextInst.pins || []).find((p) => p.direction === 'OUTPUT' && p.pin === 'Q') || (nextInst.pins || []).find((p) => p.direction === 'OUTPUT');
      curNet = outPin?.net || null;
    }
    chains.push({ name: `chain_${idx}`, scan_in: scanIn, scan_out: scanOut, flops, length: flops.length, external_channels: 1 });
  }
  const total = chains.reduce((a, c) => a + c.flops.length, 0);
  return { run, stage: 'facts', source: 'facts', scan_chains_requested: st.scan_chains || 0, chains, total_flops: total, avg_depth: chains.length ? total / chains.length : 0 };
}

export function parsePdnTcl(text, pwrNet = 'VDD', gndNet = 'VSS', overrides = {}) {
  const stripes = [];
  const seen = new Set();
  const re = /add_pdn_stripe\b(?:[^\n\\]|\\\n|\\.)*/g;
  let m;
  while ((m = re.exec(text))) {
    const line = m[0];
    const layer = (/-layer\s+\{?\s*([A-Za-z0-9_]+)/.exec(line) || [])[1];
    if (!layer) continue;
    const followpins = line.includes('-followpins');
    let width = Number((/-width\s+\{?\s*([0-9.eE+-]+)/.exec(line) || [])[1] || 0);
    let pitch = Number((/-pitch\s+\{?\s*([0-9.eE+-]+)/.exec(line) || [])[1] || 0);
    let offset = Number((/-offset\s+\{?\s*([0-9.eE+-]+)/.exec(line) || [])[1] || 0);
    if (!followpins && overrides && overrides[layer]) {
      if (overrides[layer].width_um > 0) width = overrides[layer].width_um;
      if (overrides[layer].pitch_um > 0) pitch = overrides[layer].pitch_um;
      if (overrides[layer].offset_um > 0) offset = overrides[layer].offset_um;
    }
    seen.add(layer);
    const netsM = /-nets\s+\{([^}]+)\}/.exec(line);
    const nets = netsM ? netsM[1].trim().split(/\s+/) : [pwrNet, gndNet];
    for (const net of nets) {
      const isPower = !/(ss|gnd)/i.test(net);
      stripes.push({ net, layer, width_um: width, pitch_um: pitch, offset_um: offset, followpins, is_power: isPower });
    }
  }
  for (const [layer, ov] of Object.entries(overrides || {})) {
    if (seen.has(layer)) continue;
    stripes.push({ net: pwrNet, layer, width_um: ov.width_um || 0, pitch_um: ov.pitch_um || 0, offset_um: ov.offset_um || 0, followpins: false, is_power: true });
    stripes.push({ net: gndNet, layer, width_um: ov.width_um || 0, pitch_um: ov.pitch_um || 0, offset_um: ov.offset_um || 0, followpins: false, is_power: false });
  }
  return stripes;
}

async function fetchPowerGrid(run) {
  if (commands.has('flow_power_grid')) {
    return look('flow_power_grid', { run });
  }
  const st = await look('flow_status', { run });
  const plat = st.platform || '';
  let pwrNet = /sky130/i.test(plat) ? 'VPWR' : 'VDD';
  let gndNet = /sky130/i.test(plat) ? 'VGND' : 'VSS';
  let supplyV = null;
  const rep = await look('power_report', { run }).catch(() => null);
  if (rep) {
    if (typeof rep.supply_v === 'number') supplyV = rep.supply_v;
    for (const n of rep.nets || []) {
      if (/(ss|gnd)/i.test(n.net)) gndNet = n.net;
      else if (n.net) pwrNet = n.net;
    }
  }
  const runBase = `/work/implementation/${run}`;
  let tcl = (await readOpfsText(`${runBase}/src/straps.tcl`)) || (await readOpfsText(`${runBase}/src/grid.tcl`));
  const stripes = parsePdnTcl(tcl, pwrNet, gndNet, st.power_grid || {});
  const domains = stripes.length || supplyV != null ? [{ name: 'CORE', supply_net: pwrNet, ground_net: gndNet, ...(supplyV != null ? { supply_v: supplyV } : {}) }] : [];
  return { run, platform: plat, source: tcl ? 'run_tcl' : 'run_config', stripes, domains };
}

export function estimateChannelCongestion(blocks, nets, capacity = 2) {
  const cap = Math.max(1e-6, Number(capacity) || 2);
  const centers = new Map();
  const xs = [], ys = [];
  for (const b of blocks) {
    const cx = b.x + b.w * 0.5, cy = b.y + b.h * 0.5;
    centers.set(b.name, [cx, cy]);
    xs.push(cx); ys.push(cy);
  }
  const midX = xs.length ? (Math.min(...xs) + Math.max(...xs)) * 0.5 : 0;
  const midY = ys.length ? (Math.min(...ys) + Math.max(...ys)) * 0.5 : 0;
  let hpwlUm = 0, vCross = 0, hCross = 0;
  for (const n of nets) {
    let minX = Infinity, maxX = -Infinity, minY = Infinity, maxY = -Infinity, hits = 0;
    for (const bn of n.blocks || []) {
      const p = centers.get(bn);
      if (!p) continue;
      minX = Math.min(minX, p[0]); maxX = Math.max(maxX, p[0]);
      minY = Math.min(minY, p[1]); maxY = Math.max(maxY, p[1]);
      ++hits;
    }
    if (hits < 2) continue;
    hpwlUm += (maxX - minX) + (maxY - minY);
    if (minX <= midX && maxX >= midX) ++vCross;
    if (minY <= midY && maxY >= midY) ++hCross;
  }
  const uV = vCross / cap, uH = hCross / cap;
  return { hpwl_um: hpwlUm, max_channel_util: Math.max(uV, uH), congested_channels: (uV > 1 ? 1 : 0) + (uH > 1 ? 1 : 0) };
}

async function fetchChannelCongestion(run) {
  if (commands.has('flow_channel_congestion')) {
    return look('flow_channel_congestion', { run });
  }
  const [fp, mods] = await Promise.all([
    look('flow_floorplan', { run }).catch(() => null),
    look('flow_modules', { run, module: '' }).catch(() => null),
  ]);
  const cells = mods?.cells || [];
  const acc = new Map();
  const addBox = (name, box) => {
    const cur = acc.get(name) || { x0: Infinity, y0: Infinity, x1: -Infinity, y1: -Infinity, cells: 0 };
    cur.x0 = Math.min(cur.x0, box[0]); cur.y0 = Math.min(cur.y0, box[1]);
    cur.x1 = Math.max(cur.x1, box[2]); cur.y1 = Math.max(cur.y1, box[3]);
    ++cur.cells;
    acc.set(name, cur);
  };
  for (const m of fp?.macros || []) {
    addBox(m.instance, [m.x_um, m.y_um, m.x_um + m.w_um, m.y_um + m.h_um]);
  }
  for (const c of cells) {
    const slash = c.name.indexOf('/');
    const grp = slash > 0 ? c.name.slice(0, slash) : 'top';
    addBox(grp, c.box_um);
  }
  if (acc.size < 2 && cells.length) {
    acc.clear();
    const core = fp?.core_um || fp?.die_um || [0, 0, 100, 100];
    const [x0, y0, x1, y1] = core.length === 4 ? core : [0, 0, core[0] || 100, core[1] || 100];
    const aw = Math.max(1e-3, x1 - x0), ah = Math.max(1e-3, y1 - y0);
    const g = cells.length > 400 ? 3 : 2;
    for (const c of cells) {
      const cx = 0.5 * (c.box_um[0] + c.box_um[2]), cy = 0.5 * (c.box_um[1] + c.box_um[3]);
      const gx = Math.max(0, Math.min(g - 1, Math.floor(((cx - x0) / aw) * g)));
      const gy = Math.max(0, Math.min(g - 1, Math.floor(((cy - y0) / ah) * g)));
      addBox(`R${gy}_${gx}`, c.box_um);
    }
  }
  const blocks = [...acc.entries()].map(([name, u]) => ({ name, x: u.x0, y: u.y0, w: Math.max(0.1, u.x1 - u.x0), h: Math.max(0.1, u.y1 - u.y0), cells: u.cells }));
  const rudy = await look('flow_heat_map', { run, kind: 'rudy' }).catch(() => null);
  const nets = [];
  // Build approximate cross-block connectivity from critical path steps if full netlist command isn't in e1
  const sl = await look('flow_slacks', { run, most: 40 }).catch(() => ({ paths: [] }));
  const seenNet = new Set();
  for (const p of sl.paths || []) {
    const touched = new Set();
    for (const s of p.steps || []) {
      const b = blocks.find((bl) => s.x_um >= bl.x && s.x_um <= bl.x + bl.w && s.y_um >= bl.y && s.y_um <= bl.y + bl.h);
      if (b) touched.add(b.name);
    }
    const key = `${p.startpoint}->${p.endpoint}`;
    if (touched.size >= 2 && !seenNet.has(key)) {
      seenNet.add(key);
      nets.push({ name: key, blocks: [...touched] });
    }
  }
  const capacity = Math.max(4, Math.round(blocks.length * 4));
  const sum = estimateChannelCongestion(blocks, nets, capacity);
  return { run, stage: mods?.stage || 'finish', capacity, ...sum, rudy_peak: rudy?.max, blocks, nets };
}

async function fetchTimingBudget(run, check = 'setup') {
  if (commands.has('flow_timing_budget')) {
    return look('flow_timing_budget', { run, check });
  }
  const [sl, st] = await Promise.all([
    look('flow_slacks', { run, check, most: 200 }),
    look('flow_status', { run }).catch(() => ({})),
  ]);
  const period = st.clock_period_ns || 0;
  const group = (byEp) => {
    const map = new Map();
    for (const p of sl.paths || []) {
      const ep = p.endpoint || '';
      const inst = ep.includes('/') ? ep.slice(0, ep.lastIndexOf('/')) : ep;
      const slash = inst.indexOf('/');
      const key = byEp ? ep : (slash > 0 ? inst.slice(0, slash) : 'top');
      const budget = p.required_ns > 0 ? p.required_ns : (period > 0 ? period : Math.max(0, (p.arrival_ns || 0) + (p.slack_ns || 0)));
      const cur = map.get(key) || { block: key, budget_ns: budget, actual_ns: budget - p.slack_ns, margin_ns: p.slack_ns, paths: 0, worst_endpoint: ep, model: sl.stage || 'finish' };
      ++cur.paths;
      if (p.slack_ns < cur.margin_ns) {
        cur.budget_ns = budget;
        cur.actual_ns = budget - p.slack_ns;
        cur.margin_ns = p.slack_ns;
        cur.worst_endpoint = ep;
      }
      map.set(key, cur);
    }
    return [...map.values()];
  };
  let blocks = group(false);
  if (blocks.length < 2) blocks = group(true);
  blocks.sort((a, b) => a.margin_ns - b.margin_ns);
  blocks = blocks.slice(0, 64);
  const over = blocks.filter((b) => b.margin_ns < 0).length;
  return { run, stage: sl.stage || 'finish', check, clock_period_ns: period, over_budget: over, blocks };
}

function stepDelays(steps) {
  return (steps || []).map((st, k) => {
    const prev = k === 0 ? 0 : (steps[k - 1].arrival_ns || 0);
    const pin = st.instance ? `${st.instance}/${st.pin}` : (st.pin || `step_${k}`);
    return { pin, delay: (st.arrival_ns || 0) - prev };
  });
}

async function fetchPathCompare(run, opts = {}) {
  if (commands.has('flow_path_compare')) {
    return look('flow_path_compare', { run, ...opts });
  }
  const check = opts.check || 'setup';
  const trySlacks = (r, stage) => look('flow_slacks', { run: r, check, most: 40, ...(stage ? { stage } : {}) }).catch(() => null);
  let a = null, b = null, labelA = '', labelB = '';
  if (opts.stage_a && opts.stage_b) {
    [a, b] = await Promise.all([trySlacks(run, opts.stage_a), trySlacks(opts.run_b || run, opts.stage_b)]);
    labelA = opts.stage_a; labelB = opts.stage_b;
  } else {
    b = await trySlacks(run, 'finish') || await trySlacks(run, 'route');
    labelB = b?.stage || 'finish';
    for (const cand of ['place', 'cts', 'route']) {
      if (cand === labelB) continue;
      a = await trySlacks(run, cand);
      if (a?.paths?.length) { labelA = cand; break; }
    }
    if (!a?.paths?.length) {
      const runs = (await listBuiltRuns()).filter((r) => r.run.split('/')[0] === run.split('/')[0] && r.run !== run && r.state === 'done');
      if (runs.length) {
        const prev = runs[runs.length - 1].run;
        a = await trySlacks(prev);
        labelA = `${prev} (${a?.stage || 'finish'})`;
        labelB = `${run} (${labelB})`;
      }
    }
  }
  if (!a?.paths?.length || !b?.paths?.length) {
    const tr = await look('timing_report', { run }).catch(() => null);
    if (tr?.corners?.length >= 2) {
      const sk = check === 'hold' ? 'hold_slack_ns' : 'setup_slack_ns';
      const sorted = [...tr.corners].sort((x, y) => y[sk] - x[sk]);
      const best = sorted[0], worst = sorted[sorted.length - 1];
      return {
        run, path: `${run} corner comparison`, label_a: best.corner, label_b: worst.corner,
        normal_slack_ns: best[sk], recalc_slack_ns: worst[sk], slack_delta_ns: worst[sk] - best[sk],
        worst_delta_row: 0,
        stages: [{ pin: `corner slack (${best.corner} vs ${worst.corner})`, normal_delay_ns: best[sk], recalc_delay_ns: worst[sk], delta_ns: worst[sk] - best[sk] }],
      };
    }
    throw new Error('Need at least two stages (e.g. place and finish), two runs, or two timing corners to compare.');
  }
  const pB = b.paths[0];
  const pA = a.paths.find((p) => p.endpoint === pB.endpoint) || a.paths[0];
  const dA = stepDelays(pA.steps), dB = stepDelays(pB.steps);
  const mapA = new Map(dA.map((s) => [s.pin, s.delay]));
  let worstRow = -1, maxAbs = -1;
  const stages = dB.map((s, k) => {
    const norm = mapA.has(s.pin) ? mapA.get(s.pin) : (dA[k]?.delay ?? 0);
    const delta = s.delay - norm;
    if (Math.abs(delta) > maxAbs) { maxAbs = Math.abs(delta); worstRow = k; }
    return { pin: s.pin, normal_delay_ns: norm, recalc_delay_ns: s.delay, delta_ns: delta };
  });
  return {
    run, path: `${pB.startpoint} -> ${pB.endpoint}`, label_a: labelA, label_b: labelB,
    normal_slack_ns: pA.slack_ns, recalc_slack_ns: pB.slack_ns, slack_delta_ns: pB.slack_ns - pA.slack_ns,
    worst_delta_row: worstRow, stages,
  };
}

// ---------- Shared toolbar helper ----------

function makeRunPicker(initialRun, onChange) {
  const sel = el('select', { 'aria-label': 'Chip run' });
  sel.onchange = () => onChange(sel.value);
  const populate = async () => {
    const runs = await listBuiltRuns();
    const cur = sel.value || initialRun || pickLatestRun(runs);
    sel.replaceChildren(
      ...(runs.length
        ? runs.map((r) => el('option', { value: r.run, selected: r.run === cur }, `${r.run} (${r.platform}, ${r.state})`))
        : [el('option', { value: '' }, 'No built chip runs yet')]),
    );
    return sel.value;
  };
  return { sel, populate };
}

// ---------- 1. Scan Chains View ----------

export class ScanChainsView {
  constructor(shell, run = '') {
    this.shell = shell; this.run = run;
    this.said = el('span', { class: 'said', role: 'status' });
    this.body = el('div', { class: 'sheet' });
    this.picker = makeRunPicker(run, (r) => { this.run = r; this.load(); });
    this.element = el('div', { class: 'editor' },
      el('div', { class: 'toolbar' },
        el('b', {}, 'Scan chains'),
        this.picker.sel,
        el('button', { class: 'plain', onclick: () => this.load() }, 'Refresh'),
        el('button', { class: 'plain', onclick: () => this.loadFile() }, 'Load DEF…'),
        this.said,
      ),
      this.body,
    );
    this.ready = this.init();
  }
  close() {}
  shown() { this.shell.panel(null); }
  async init() { this.run = await this.picker.populate(); await this.load(); }
  async load() {
    if (!this.run) {
      this.renderEmpty('No built chip run yet. Build a chip with scan_chains > 0, or click Load DEF… to inspect a DEF file with SCANCHAINS.');
      return;
    }
    this.said.textContent = 'Reading scan chains…';
    try {
      const data = await fetchScanChains(this.run);
      this.said.textContent = '';
      if (!data.chains?.length) {
        this.renderEmpty(`No scan chains found in ${this.run} (scan_chains=${data.scan_chains_requested || 0}). Rebuild with scan_chains > 0 or load a DEF file with SCANCHAINS.`);
        return;
      }
      this.render(data);
    } catch (e) {
      this.said.textContent = '';
      this.renderEmpty(e.message);
    }
  }
  loadFile() {
    pickFile('.def,.txt', (text, name) => {
      const chains = parseScanDef(text);
      if (!chains.length) { this.said.textContent = `✗ No SCANCHAINS section in ${name}`; return; }
      const total = chains.reduce((a, c) => a + c.flops.length, 0);
      this.said.textContent = `Loaded ${name}`;
      this.render({ run: name, source: 'file', chains, total_flops: total, avg_depth: total / chains.length });
    });
  }
  renderEmpty(msg) { this.body.replaceChildren(el('section', {}, el('p', { class: 'about' }, msg))); }
  render(data) {
    this.data = data;
    const rows = data.chains.map((c) => el('tr', {},
      el('td', {}, c.name),
      el('td', {}, c.scan_in || '-'),
      el('td', {}, c.scan_out || '-'),
      el('td', {}, String(c.flops.length)),
      el('td', {}, `${c.scan_in} -> ${c.flops.slice(0, 8).join(' -> ')}${c.flops.length > 8 ? ` -> … (${c.flops.length})` : ''} -> ${c.scan_out}`),
    ));
    this.body.replaceChildren(
      el('section', {},
        el('h3', {}, `${data.run}: ${data.chains.length} chain(s), ${data.total_flops} flop(s), avg depth ${data.avg_depth.toFixed(2)} flops/ch`),
        el('table', {},
          el('thead', {}, el('tr', {}, ['Chain', 'Scan In', 'Scan Out', 'Flops', 'Path'].map((h) => el('th', {}, h)))),
          el('tbody', {}, rows),
        ),
      ),
    );
  }
}

// ---------- 2. Power Grid Pattern View ----------

export class PowerGridView {
  constructor(shell, run = '') {
    this.shell = shell; this.run = run;
    this.said = el('span', { class: 'said', role: 'status' });
    this.body = el('div', { class: 'sheet' });
    this.picker = makeRunPicker(run, (r) => { this.run = r; this.load(); });
    this.element = el('div', { class: 'editor' },
      el('div', { class: 'toolbar' },
        el('b', {}, 'Power grid pattern'),
        this.picker.sel,
        el('button', { class: 'plain', onclick: () => this.load() }, 'Refresh'),
        el('button', { class: 'plain', onclick: () => this.loadFile() }, 'Load JSON / Tcl…'),
        el('button', { class: 'plain', onclick: () => this.exportTcl() }, 'Export pdngen.tcl'),
        this.said,
      ),
      this.body,
    );
    this.ready = this.init();
  }
  close() {}
  shown() { this.shell.panel(null); }
  async init() { this.run = await this.picker.populate(); await this.load(); }
  async load() {
    if (!this.run) {
      this.renderEmpty('No built chip run yet. Build a chip or load a PDN JSON / Tcl file.');
      return;
    }
    this.said.textContent = 'Reading power grid…';
    try {
      const data = await fetchPowerGrid(this.run);
      this.said.textContent = '';
      if (!data.stripes?.length && !data.domains?.length) {
        this.renderEmpty(`No PDN stripes recorded for ${this.run}. Pass custom power_grid straps or load a PDN Tcl / JSON file.`);
        return;
      }
      this.render(data);
    } catch (e) {
      this.said.textContent = '';
      this.renderEmpty(e.message);
    }
  }
  loadFile() {
    pickFile('.json,.tcl,.txt', (text, name) => {
      try {
        if (name.endsWith('.json')) {
          const j = JSON.parse(text);
          const stripes = (j.stripes || []).map((s) => ({ net: s.net, layer: s.layer, width_um: s.widthUm ?? s.width_um ?? 0, pitch_um: s.pitchUm ?? s.pitch_um ?? 0, is_power: s.isPower ?? s.is_power ?? true }));
          const domains = (j.domains || []).map((d) => ({ name: d.name, supply_net: d.supplyNet ?? d.supply_net, ground_net: d.groundNet ?? d.ground_net }));
          this.said.textContent = `Loaded ${name}`;
          this.render({ run: name, stripes, domains });
        } else {
          const stripes = parsePdnTcl(text);
          if (!stripes.length) throw new Error('No add_pdn_stripe statements found');
          this.said.textContent = `Loaded ${name}`;
          this.render({ run: name, stripes, domains: [{ name: 'CORE', supply_net: 'VDD', ground_net: 'VSS' }] });
        }
      } catch (e) {
        this.said.textContent = `✗ ${e.message}`;
      }
    });
  }
  exportTcl() {
    if (!this.data?.stripes?.length) { this.said.textContent = 'Nothing to export yet'; return; }
    const lines = ['# OpenVLSI OpenROAD PDN grid stripes'];
    for (const s of this.data.stripes) {
      lines.push(`add_pdn_stripe -grid stdcell_grid -layer {${s.layer}} -width ${s.width_um} -pitch ${s.pitch_um} -nets {${s.net}}`);
    }
    save('pdngen.tcl', new Blob([lines.join('\n') + '\n'], { type: 'text/plain' }));
  }
  renderEmpty(msg) { this.body.replaceChildren(el('section', {}, el('p', { class: 'about' }, msg))); }
  render(data) {
    this.data = data;
    const svg = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
    svg.setAttribute('viewBox', '0 0 420 140');
    svg.style.cssText = 'width:100%;max-width:560px;height:140px;background:#0d1421;border-radius:8px;margin-bottom:10px;display:block;';
    const layers = [...new Set((data.stripes || []).map((s) => s.layer))];
    layers.forEach((ly, li) => {
      const horiz = li % 2 === 0;
      const group = data.stripes.filter((s) => s.layer === ly);
      const count = 6;
      for (let k = 0; k < count; ++k) {
        const st = group[k % group.length];
        const rect = document.createElementNS('http://www.w3.org/2000/svg', 'rect');
        const pos = 18 + k * (horiz ? 20 : 66);
        if (horiz) { rect.setAttribute('x', '10'); rect.setAttribute('y', String(pos)); rect.setAttribute('width', '400'); rect.setAttribute('height', String(Math.max(2, Math.min(8, (st.width_um || 1) * 2)))); }
        else { rect.setAttribute('x', String(pos)); rect.setAttribute('y', '10'); rect.setAttribute('width', String(Math.max(3, Math.min(12, (st.width_um || 2) * 2)))); rect.setAttribute('height', '120'); }
        rect.setAttribute('fill', st.is_power ? '#e03c2f' : '#0b7fa3');
        rect.setAttribute('opacity', horiz ? '0.65' : '0.8');
        svg.appendChild(rect);
      }
    });
    const stripeRows = (data.stripes || []).map((s) => el('tr', {},
      el('td', { class: s.is_power ? 'fail' : 'pass' }, s.net),
      el('td', {}, s.layer),
      el('td', {}, Number(s.width_um || 0).toFixed(2)),
      el('td', {}, Number(s.pitch_um || 0).toFixed(2)),
      el('td', {}, s.followpins ? 'followpins' : 'strap'),
    ));
    const domRows = (data.domains || []).map((d) => el('tr', {},
      el('td', {}, d.name),
      el('td', {}, d.supply_net),
      el('td', {}, d.ground_net),
      el('td', {}, d.supply_v != null ? `${d.supply_v} V` : '-'),
    ));
    this.body.replaceChildren(
      el('section', {},
        el('h3', {}, `${data.run}: ${data.stripes.length} PG stripe(s), ${data.domains.length} domain(s)`),
        svg,
        el('table', {},
          el('thead', {}, el('tr', {}, ['Net', 'Layer', 'Width (µm)', 'Pitch (µm)', 'Kind'].map((h) => el('th', {}, h)))),
          el('tbody', {}, stripeRows),
        ),
      ),
      domRows.length ? el('section', {},
        el('h3', {}, 'Power domains'),
        el('table', {},
          el('thead', {}, el('tr', {}, ['Domain', 'Power', 'Ground', 'Supply'].map((h) => el('th', {}, h)))),
          el('tbody', {}, domRows),
        ),
      ) : '',
    );
  }
}

// ---------- 3. Channel Congestion View ----------

export class ChannelCongestionView {
  constructor(shell, run = '') {
    this.shell = shell; this.run = run;
    this.hier = ['top'];
    this.blocks = []; this.nets = []; this.capacity = 2;
    this.said = el('span', { class: 'said', role: 'status' });
    this.scopeEl = el('span', { class: 'about' }, 'Scope: top');
    this.body = el('div', { class: 'sheet' });
    this.picker = makeRunPicker(run, (r) => { this.run = r; this.load(); });
    this.element = el('div', { class: 'editor' },
      el('div', { class: 'toolbar' },
        el('b', {}, 'Channel congestion'),
        this.picker.sel,
        el('button', { class: 'plain', onclick: () => this.load() }, 'Refresh'),
        el('button', { class: 'plain', onclick: () => this.pop() }, 'Pop'),
        el('button', { class: 'plain', onclick: () => this.loadFile() }, 'Load JSON…'),
        el('button', { class: 'plain', onclick: () => this.exportJson() }, 'Export JSON'),
        this.scopeEl,
        this.said,
      ),
      this.body,
    );
    this.ready = this.init();
  }
  close() {}
  shown() { this.shell.panel(null); }
  async init() { this.run = await this.picker.populate(); await this.load(); }
  push(name) { if (!name) return; this.hier.push(name); this.scopeEl.textContent = `Scope: ${this.hier.join('/')}`; }
  pop() { if (this.hier.length > 1) { this.hier.pop(); this.scopeEl.textContent = `Scope: ${this.hier.join('/')}`; } }
  move(name, dx, dy) {
    const b = this.blocks.find((x) => x.name === name);
    if (!b) return;
    b.x += dx; b.y += dy;
    this.render();
  }
  async load() {
    if (!this.run) {
      this.renderEmpty('No built chip run yet. Build a chip or load a floorplan scene JSON.');
      return;
    }
    this.said.textContent = 'Computing channel congestion…';
    try {
      const data = await fetchChannelCongestion(this.run);
      this.said.textContent = '';
      this.blocks = (data.blocks || []).map((b) => ({ ...b }));
      this.nets = data.nets || [];
      this.capacity = data.capacity || 2;
      if (!this.blocks.length) { this.renderEmpty(`No floorplan blocks in ${this.run}.`); return; }
      this.render();
    } catch (e) {
      this.said.textContent = '';
      this.renderEmpty(e.message);
    }
  }
  loadFile() {
    pickFile('.json', (text, name) => {
      try {
        const j = JSON.parse(text);
        if (!j.blocks?.length) throw new Error('JSON must contain blocks: [{name, x, y, w, h}]');
        this.blocks = j.blocks.map((b) => ({ name: b.name, x: Number(b.x), y: Number(b.y), w: Number(b.w), h: Number(b.h), cells: b.cells || 0 }));
        this.nets = j.nets || [];
        this.capacity = Number(j.capacity) || 2;
        this.said.textContent = `Loaded ${name}`;
        this.render();
      } catch (e) {
        this.said.textContent = `✗ ${e.message}`;
      }
    });
  }
  exportJson() {
    save('channel_congestion.json', new Blob([JSON.stringify({ capacity: this.capacity, blocks: this.blocks, nets: this.nets }, null, 2)], { type: 'application/json' }));
  }
  renderEmpty(msg) { this.body.replaceChildren(el('section', {}, el('p', { class: 'about' }, msg))); }
  render() {
    const sum = estimateChannelCongestion(this.blocks, this.nets, this.capacity);
    this.summary = sum;
    const minX = Math.min(...this.blocks.map((b) => b.x));
    const minY = Math.min(...this.blocks.map((b) => b.y));
    const maxX = Math.max(...this.blocks.map((b) => b.x + b.w));
    const maxY = Math.max(...this.blocks.map((b) => b.y + b.h));
    const spanX = Math.max(1, maxX - minX), spanY = Math.max(1, maxY - minY);
    const svg = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
    svg.setAttribute('viewBox', '0 0 420 180');
    svg.style.cssText = 'width:100%;max-width:560px;height:180px;background:#0d1421;border-radius:8px;margin-bottom:10px;display:block;';
    const sx = (x) => 16 + ((x - minX) / spanX) * 388;
    const sy = (y) => 16 + ((y - minY) / spanY) * 148;
    const centers = new Map(this.blocks.map((b) => [b.name, [sx(b.x + b.w * 0.5), sy(b.y + b.h * 0.5)]]));
    for (const n of this.nets.slice(0, 120)) {
      const pts = (n.blocks || []).map((bn) => centers.get(bn)).filter(Boolean);
      for (let i = 1; i < pts.length; ++i) {
        const ln = document.createElementNS('http://www.w3.org/2000/svg', 'line');
        ln.setAttribute('x1', String(pts[0][0])); ln.setAttribute('y1', String(pts[0][1]));
        ln.setAttribute('x2', String(pts[i][0])); ln.setAttribute('y2', String(pts[i][1]));
        ln.setAttribute('stroke', '#38bdf8'); ln.setAttribute('stroke-opacity', '0.35');
        svg.appendChild(ln);
      }
    }
    for (const b of this.blocks) {
      const r = document.createElementNS('http://www.w3.org/2000/svg', 'rect');
      r.setAttribute('x', String(sx(b.x))); r.setAttribute('y', String(sy(b.y)));
      r.setAttribute('width', String(Math.max(8, (b.w / spanX) * 388)));
      r.setAttribute('height', String(Math.max(8, (b.h / spanY) * 148)));
      r.setAttribute('fill', '#1e293b'); r.setAttribute('stroke', '#0b7fa3'); r.setAttribute('rx', '3');
      svg.appendChild(r);
      const t = document.createElementNS('http://www.w3.org/2000/svg', 'text');
      t.setAttribute('x', String(sx(b.x + b.w * 0.5))); t.setAttribute('y', String(sy(b.y + b.h * 0.5) + 4));
      t.setAttribute('fill', '#f8fafc'); t.setAttribute('font-size', '10'); t.setAttribute('text-anchor', 'middle');
      t.textContent = b.name;
      svg.appendChild(t);
    }
    const rows = this.blocks.map((b) => el('tr', {},
      el('td', {}, el('button', { class: 'quiet', title: 'Push into hierarchy', onclick: () => this.push(b.name) }, b.name)),
      el('td', {}, b.x.toFixed(1)),
      el('td', {}, b.y.toFixed(1)),
      el('td', {}, b.w.toFixed(1)),
      el('td', {}, b.h.toFixed(1)),
      el('td', {},
        el('button', { class: 'quiet', onclick: () => this.move(b.name, -5, 0) }, '-X'),
        el('button', { class: 'quiet', onclick: () => this.move(b.name, 5, 0) }, '+X'),
        el('button', { class: 'quiet', onclick: () => this.move(b.name, 0, -5) }, '-Y'),
        el('button', { class: 'quiet', onclick: () => this.move(b.name, 0, 5) }, '+Y'),
      ),
    ));
    this.body.replaceChildren(
      el('section', {},
        el('h3', { class: sum.congested_channels > 0 ? 'fail' : 'pass' },
          `HPWL: ${sum.hpwl_um.toFixed(1)} µm | Max channel util: ${sum.max_channel_util.toFixed(2)}x | Congested: ${sum.congested_channels} (cap ${this.capacity.toFixed(1)}, ${this.nets.length} nets)`),
        svg,
        el('table', {},
          el('thead', {}, el('tr', {}, ['Block', 'X (µm)', 'Y (µm)', 'W (µm)', 'H (µm)', 'What-if move'].map((h) => el('th', {}, h)))),
          el('tbody', {}, rows),
        ),
      ),
    );
  }
}

// ---------- 4. Timing Budget View ----------

export class TimingBudgetView {
  constructor(shell, run = '') {
    this.shell = shell; this.run = run; this.check = 'setup';
    this.said = el('span', { class: 'said', role: 'status' });
    this.body = el('div', { class: 'sheet' });
    this.picker = makeRunPicker(run, (r) => { this.run = r; this.load(); });
    this.checkSel = el('select', { 'aria-label': 'Timing check', onchange: () => { this.check = this.checkSel.value; this.load(); } },
      el('option', { value: 'setup' }, 'Setup'), el('option', { value: 'hold' }, 'Hold'));
    this.element = el('div', { class: 'editor' },
      el('div', { class: 'toolbar' },
        el('b', {}, 'Timing budget'),
        this.picker.sel,
        this.checkSel,
        el('button', { class: 'plain', onclick: () => this.load() }, 'Refresh'),
        el('button', { class: 'plain', onclick: () => this.loadFile() }, 'Load OpenSTA log…'),
        this.said,
      ),
      this.body,
    );
    this.ready = this.init();
  }
  close() {}
  shown() { this.shell.panel(null); }
  async init() { this.run = await this.picker.populate(); await this.load(); }
  async load() {
    if (!this.run) { this.renderEmpty('No built chip run yet. Build a chip or load an OpenSTA timing report.'); return; }
    this.said.textContent = 'Reading timing budgets…';
    try {
      const data = await fetchTimingBudget(this.run, this.check);
      this.said.textContent = '';
      if (!data.blocks?.length) { this.renderEmpty(`No timed paths in ${this.run}.`); return; }
      this.render(data);
    } catch (e) {
      this.said.textContent = '';
      this.renderEmpty(e.message);
    }
  }
  loadFile() {
    pickFile('.rpt,.log,.txt', (text, name) => {
      const blocks = [];
      let ep = 'path';
      for (const raw of text.split('\n')) {
        const me = /^Endpoint:\s*(\S+)/.exec(raw.trim());
        if (me) { ep = me[1]; continue; }
        const ms = /^\s*(-?\d+(?:\.\d+)?)\s+slack\s+\((MET|VIOLATED)\)/.exec(raw) || /slack\s+\((MET|VIOLATED)\)\s+(-?\d+(?:\.\d+)?)/.exec(raw);
        if (ms) {
          const slack = Number(ms[1] === 'MET' || ms[1] === 'VIOLATED' ? ms[2] : ms[1]);
          blocks.push({ block: ep, budget_ns: 1.0, actual_ns: 1.0 - slack, margin_ns: slack, model: 'sta' });
        }
      }
      if (!blocks.length) { this.said.textContent = `✗ No slack lines found in ${name}`; return; }
      this.said.textContent = `Loaded ${name}`;
      this.render({ run: name, check: 'sta', over_budget: blocks.filter((b) => b.margin_ns < 0).length, blocks });
    });
  }
  renderEmpty(msg) { this.body.replaceChildren(el('section', {}, el('p', { class: 'about' }, msg))); }
  render(data) {
    this.data = data;
    const rows = data.blocks.map((b) => {
      const margin = b.margin_ns ?? (b.budget_ns - b.actual_ns);
      return el('tr', {},
        el('td', {}, b.block),
        el('td', {}, Number(b.budget_ns).toFixed(3)),
        el('td', {}, Number(b.actual_ns).toFixed(3)),
        el('td', { class: margin < 0 ? 'fail' : 'pass' }, Number(margin).toFixed(3)),
        el('td', {}, b.model || '-'),
      );
    });
    this.body.replaceChildren(
      el('section', {},
        el('h3', {}, `${data.run} (${data.check}): ${data.blocks.length} block(s), ${data.over_budget} over budget`),
        el('table', {},
          el('thead', {}, el('tr', {}, ['Block / Endpoint', 'Budget (ns)', 'Actual (ns)', 'Margin (ns)', 'Model'].map((h) => el('th', {}, h)))),
          el('tbody', {}, rows),
        ),
      ),
    );
  }
}

// ---------- 5. Path Compare View ----------

export class PathCompareView {
  constructor(shell, run = '') {
    this.shell = shell; this.run = run; this.check = 'setup';
    this.said = el('span', { class: 'said', role: 'status' });
    this.body = el('div', { class: 'sheet' });
    this.picker = makeRunPicker(run, (r) => { this.run = r; this.load(); });
    this.checkSel = el('select', { 'aria-label': 'Timing check', onchange: () => { this.check = this.checkSel.value; this.load(); } },
      el('option', { value: 'setup' }, 'Setup'), el('option', { value: 'hold' }, 'Hold'));
    this.element = el('div', { class: 'editor' },
      el('div', { class: 'toolbar' },
        el('b', {}, 'Path compare'),
        this.picker.sel,
        this.checkSel,
        el('button', { class: 'plain', onclick: () => this.load() }, 'Refresh'),
        el('button', { class: 'plain', onclick: () => this.loadFile() }, 'Load CSV / JSON…'),
        el('button', { class: 'plain', onclick: () => this.exportCsv() }, 'Export CSV'),
        this.said,
      ),
      this.body,
    );
    this.ready = this.init();
  }
  close() {}
  shown() { this.shell.panel(null); }
  async init() { this.run = await this.picker.populate(); await this.load(); }
  async load() {
    if (!this.run) { this.renderEmpty('No built chip run yet. Build a chip or load a CSV/JSON path comparison file.'); return; }
    this.said.textContent = 'Comparing critical path…';
    try {
      const data = await fetchPathCompare(this.run, { check: this.check });
      this.said.textContent = '';
      this.render(data);
    } catch (e) {
      this.said.textContent = '';
      this.renderEmpty(e.message);
    }
  }
  loadFile() {
    pickFile('.csv,.json,.txt', (text, name) => {
      try {
        if (name.endsWith('.json')) {
          const j = JSON.parse(text);
          const stages = (j.stages || []).map((s) => ({
            pin: s.pin, normal_delay_ns: s.normalDelayNs ?? s.normal_delay_ns ?? 0,
            recalc_delay_ns: s.recalcDelayNs ?? s.recalc_delay_ns ?? 0,
            delta_ns: (s.recalcDelayNs ?? s.recalc_delay_ns ?? 0) - (s.normalDelayNs ?? s.normal_delay_ns ?? 0),
          }));
          let worst = -1, mx = -1;
          stages.forEach((s, i) => { if (Math.abs(s.delta_ns) > mx) { mx = Math.abs(s.delta_ns); worst = i; } });
          this.said.textContent = `Loaded ${name}`;
          this.render({ path: j.path || name, label_a: 'Normal', label_b: 'Recalc', normal_slack_ns: j.normalSlackNs ?? 0, recalc_slack_ns: j.recalcSlackNs ?? 0, slack_delta_ns: (j.recalcSlackNs ?? 0) - (j.normalSlackNs ?? 0), worst_delta_row: worst, stages });
        } else {
          const stages = [];
          let ns = 0, rs = 0;
          for (const ln of text.split('\n')) {
            const t = ln.trim();
            if (!t || t.startsWith('#') || t.startsWith('pin,')) continue;
            const c = t.split(',');
            if (c.length < 3) continue;
            const nv = Number(c[1]), rv = Number(c[2]);
            if (!Number.isFinite(nv) || !Number.isFinite(rv)) continue;
            stages.push({ pin: c[0].trim(), normal_delay_ns: nv, recalc_delay_ns: rv, delta_ns: rv - nv });
            ns -= nv; rs -= rv;
          }
          if (!stages.length) throw new Error('No pin,normal,recalc rows found');
          let worst = -1, mx = -1;
          stages.forEach((s, i) => { if (Math.abs(s.delta_ns) > mx) { mx = Math.abs(s.delta_ns); worst = i; } });
          this.said.textContent = `Loaded ${name}`;
          this.render({ path: name, label_a: 'Normal', label_b: 'Recalc', normal_slack_ns: ns, recalc_slack_ns: rs, slack_delta_ns: rs - ns, worst_delta_row: worst, stages });
        }
      } catch (e) {
        this.said.textContent = `✗ ${e.message}`;
      }
    });
  }
  exportCsv() {
    if (!this.data?.stages?.length) { this.said.textContent = 'Nothing to export yet'; return; }
    const lines = ['pin,normalDelayNs,recalcDelayNs,deltaNs'];
    for (const s of this.data.stages) lines.push(`${s.pin},${s.normal_delay_ns.toFixed(6)},${s.recalc_delay_ns.toFixed(6)},${s.delta_ns.toFixed(6)}`);
    save('path_compare.csv', new Blob([lines.join('\n') + '\n'], { type: 'text/csv' }));
  }
  renderEmpty(msg) { this.body.replaceChildren(el('section', {}, el('p', { class: 'about' }, msg))); }
  render(data) {
    this.data = data;
    const rows = (data.stages || []).map((s, i) => el('tr', {},
      el('td', {}, s.pin),
      el('td', {}, Number(s.normal_delay_ns).toFixed(4)),
      el('td', {}, Number(s.recalc_delay_ns).toFixed(4)),
      el('td', { class: i === data.worst_delta_row ? 'warn' : '' }, `${s.delta_ns >= 0 ? '+' : ''}${Number(s.delta_ns).toFixed(4)}`),
    ));
    this.body.replaceChildren(
      el('section', {},
        el('h3', {}, `${data.path} (${data.label_a} vs ${data.label_b})`),
        el('p', { class: 'about' }, `Normal slack: ${Number(data.normal_slack_ns).toFixed(3)} ns | Recalc slack: ${Number(data.recalc_slack_ns).toFixed(3)} ns | Delta: ${data.slack_delta_ns >= 0 ? '+' : ''}${Number(data.slack_delta_ns).toFixed(3)} ns`),
        el('table', {},
          el('thead', {}, el('tr', {}, ['Pin / Stage', `${data.label_a || 'Normal'} (ns)`, `${data.label_b || 'Recalc'} (ns)`, 'Delta (ns)'].map((h) => el('th', {}, h)))),
          el('tbody', {}, rows),
        ),
      ),
    );
  }
}

export const ANALYSIS_VIEWS = {
  scan: { Ctor: ScanChainsView, title: 'Scan chains', stage: 'rtl' },
  pg: { Ctor: PowerGridView, title: 'Power grid pattern', stage: 'layout' },
  congestion: { Ctor: ChannelCongestionView, title: 'Channel congestion', stage: 'layout' },
  budget: { Ctor: TimingBudgetView, title: 'Timing budget', stage: 'wave' },
  compare: { Ctor: PathCompareView, title: 'Path compare', stage: 'wave' },
};
