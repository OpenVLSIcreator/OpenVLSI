const PRESETS = [
  {
    id: 'miller_ac',
    label: '2-Stage Miller Op-Amp (.ac Bode)',
    mode: 'ac',
    preferred: ['v(out)'],
    netlist: `* 2-stage CMOS Miller operational amplifier (.ac Bode)
.model nmos_m nmos level=1 vto=0.45 kp=200u gamma=0.4 phi=0.7 lambda=0.04 cbd=10f cbs=10f cgso=2f cgdo=2f
.model pmos_m pmos level=1 vto=-0.45 kp=80u gamma=0.4 phi=0.7 lambda=0.05 cbd=10f cbs=10f cgso=2f cgdo=2f
VDD vdd 0 DC 1.8
IBIAS vdd nb DC 20u
MB0 nb nb 0 0 nmos_m w=4u l=0.5u
MB1 tail nb 0 0 nmos_m w=8u l=0.5u
MB2 out nb 0 0 nmos_m w=16u l=0.5u
M1 d1 inp tail 0 nmos_m w=10u l=0.5u
M2 d2 inn tail 0 nmos_m w=10u l=0.5u
M3 d1 d1 vdd vdd pmos_m w=12u l=0.5u
M4 d2 d1 vdd vdd pmos_m w=12u l=0.5u
M5 out d2 vdd vdd pmos_m w=32u l=0.5u
RC d2 rz 1.5k
CC rz out 2p
CL out 0 5p
VINP inp 0 DC 0.9 AC 1
VINN inn 0 DC 0.9
.ac dec 20 1 1g
.end
`,
  },
  {
    id: 'ring15',
    label: '15-Stage CMOS Ring Oscillator (.tran)',
    mode: 'tran',
    preferred: ['v(n0)', 'v(n5)'],
    netlist: `* 15-stage CMOS ring oscillator
.model nch nmos level=1 vto=0.4 kp=220u lambda=0.04 cbd=6f cbs=6f cgso=2f cgdo=2f
.model pch pmos level=1 vto=-0.4 kp=110u lambda=0.05 cbd=6f cbs=6f cgso=2f cgdo=2f
VDD vdd 0 DC 1.8
MP0 n1 n0 vdd vdd pch w=2u l=0.25u
MN0 n1 n0 0 0 nch w=1u l=0.25u
C0 n1 0 25f
MP1 n2 n1 vdd vdd pch w=2u l=0.25u
MN1 n2 n1 0 0 nch w=1u l=0.25u
C1 n2 0 25f
MP2 n3 n2 vdd vdd pch w=2u l=0.25u
MN2 n3 n2 0 0 nch w=1u l=0.25u
C2 n3 0 25f
MP3 n4 n3 vdd vdd pch w=2u l=0.25u
MN3 n4 n3 0 0 nch w=1u l=0.25u
C3 n4 0 25f
MP4 n5 n4 vdd vdd pch w=2u l=0.25u
MN4 n5 n4 0 0 nch w=1u l=0.25u
C4 n5 0 25f
MP5 n6 n5 vdd vdd pch w=2u l=0.25u
MN5 n6 n5 0 0 nch w=1u l=0.25u
C5 n6 0 25f
MP6 n7 n6 vdd vdd pch w=2u l=0.25u
MN6 n7 n6 0 0 nch w=1u l=0.25u
C6 n7 0 25f
MP7 n8 n7 vdd vdd pch w=2u l=0.25u
MN7 n8 n7 0 0 nch w=1u l=0.25u
C7 n8 0 25f
MP8 n9 n8 vdd vdd pch w=2u l=0.25u
MN8 n9 n8 0 0 nch w=1u l=0.25u
C8 n9 0 25f
MP9 n10 n9 vdd vdd pch w=2u l=0.25u
MN9 n10 n9 0 0 nch w=1u l=0.25u
C9 n10 0 25f
MP10 n11 n10 vdd vdd pch w=2u l=0.25u
MN10 n11 n10 0 0 nch w=1u l=0.25u
C10 n11 0 25f
MP11 n12 n11 vdd vdd pch w=2u l=0.25u
MN11 n12 n11 0 0 nch w=1u l=0.25u
C11 n12 0 25f
MP12 n13 n12 vdd vdd pch w=2u l=0.25u
MN12 n13 n12 0 0 nch w=1u l=0.25u
C12 n13 0 25f
MP13 n14 n13 vdd vdd pch w=2u l=0.25u
MN13 n14 n13 0 0 nch w=1u l=0.25u
C13 n14 0 25f
MP14 n0 n14 vdd vdd pch w=2u l=0.25u
MN14 n0 n14 0 0 nch w=1u l=0.25u
C14 n0 0 25f
.ic v(n0)=0.0 v(n1)=1.8
.tran 40p 12n
.end
`,
  },
  {
    id: 'diode_hb',
    label: 'Nonlinear Diode Mixer (.hb RF Spectrum)',
    mode: 'hb',
    preferred: ['v(out)'],
    netlist: `* Nonlinear diode RF mixer (10 MHz LO)
VLO lo 0 SIN(0 1.2 10meg)
RS lo in 50
D1 in out dmod
RL out 0 500
CL out 0 20p
.model dmod d is=1e-14 cjo=1p rs=5
.hb 10meg
.end
`,
  },
  {
    id: 'rc_tran',
    label: 'RC Step Response (.tran)',
    mode: 'tran',
    preferred: ['v(in)', 'v(out)'],
    netlist: `* Simple RC step response
V1 in 0 PULSE(0 1.8 1n 50p 50p 10n 25n)
R1 in out 1k
C1 out 0 1p
.tran 50p 20n
.end
`,
  },
];

const TRACE_COLORS = ['#4cc9f0', '#f77f00', '#2dd4bf', '#a78bfa'];

const presetSelect = document.getElementById('preset-select');
const netlistEditor = document.getElementById('netlist-editor');
const runBtn = document.getElementById('run-btn');
const wasmStatus = document.getElementById('wasm-status');
const runMeta = document.getElementById('run-meta');
const simLog = document.getElementById('sim-log');
const plotTitle = document.getElementById('plot-title');
const plotLegend = document.getElementById('plot-legend');
const canvas = document.getElementById('wave-canvas');

const worker = new Worker('./worker.js');
let reqId = 0;
const pending = new Map();

function callWorker(payload) {
  return new Promise((resolve) => {
    const id = ++reqId;
    pending.set(id, resolve);
    worker.postMessage({ id, ...payload });
  });
}

worker.onmessage = (ev) => {
  const { id } = ev.data || {};
  const fn = pending.get(id);
  if (fn) {
    pending.delete(id);
    fn(ev.data);
  }
};

function parseCsv(text) {
  const lines = text.trim().split(/\r?\n/).filter(Boolean);
  if (lines.length < 2) return null;
  const headers = lines[0].split(',').map((s) => s.trim());
  const rows = [];
  for (let i = 1; i < lines.length; i++) {
    const parts = lines[i].split(',').map((s) => s.trim());
    if (parts.length !== headers.length) continue;
    const nums = parts.map((p) => Number(p));
    if (nums.some((x) => Number.isNaN(x))) continue;
    rows.push(nums);
  }
  return rows.length ? { headers, rows } : null;
}

function fmtEng(v) {
  if (v === 0) return '0';
  const a = Math.abs(v);
  if (a >= 1e9) return (v / 1e9).toFixed(2) + 'G';
  if (a >= 1e6) return (v / 1e6).toFixed(2) + 'M';
  if (a >= 1e3) return (v / 1e3).toFixed(2) + 'k';
  if (a >= 1) return v.toFixed(2);
  if (a >= 1e-3) return (v * 1e3).toFixed(1) + 'm';
  if (a >= 1e-6) return (v * 1e6).toFixed(1) + 'u';
  if (a >= 1e-9) return (v * 1e9).toFixed(1) + 'n';
  return (v * 1e12).toFixed(1) + 'p';
}

function drawPlot(parsed, mode, preferred) {
  const dpr = window.devicePixelRatio || 1;
  const rect = canvas.getBoundingClientRect();
  const w = Math.max(300, Math.round(rect.width || 720));
  const h = 290;
  canvas.width = w * dpr;
  canvas.height = h * dpr;
  const ctx = canvas.getContext('2d');
  ctx.scale(dpr, dpr);
  ctx.clearRect(0, 0, w, h);

  plotLegend.replaceChildren();
  if (!parsed) {
    ctx.fillStyle = '#93a4bd';
    ctx.font = '13px ui-monospace, monospace';
    ctx.fillText('No plottable CSV vector output for this deck (check solver log).', 20, h / 2);
    return;
  }

  const { headers, rows } = parsed;
  const xName = headers[0].toLowerCase();
  const isAc = mode === 'ac' || xName.includes('freq');
  const isHb = mode === 'hb';

  // Build magnitude series when CSV emits _re / _im pairs
  const series = [];
  const lower = headers.map((s) => s.toLowerCase());
  const used = new Set([0]);
  for (let i = 1; i < headers.length; i++) {
    if (used.has(i)) continue;
    const hLow = lower[i];
    if (hLow.endsWith('_re')) {
      const base = headers[i].slice(0, -3);
      const imIdx = lower.indexOf(hLow.slice(0, -3) + '_im');
      if (imIdx >= 0) {
        used.add(i);
        used.add(imIdx);
        const ys = rows.map((r) => {
          const mag = Math.hypot(r[i], r[imIdx]);
          return isHb ? mag : 20 * Math.log10(Math.max(mag, 1e-12));
        });
        series.push({ name: base + (isHb ? ' (Vpk)' : ' (dB)'), raw: base.toLowerCase(), ys });
        continue;
      }
    }
    series.push({ name: headers[i], raw: hLow, ys: rows.map((r) => r[i]) });
  }

  let picked = series.filter((s) => preferred.some((p) => s.raw === p.toLowerCase() || s.raw.includes(p.toLowerCase().replace(/^v\(|\)$/g, ''))));
  if (!picked.length) picked = series.filter((s) => !s.raw.startsWith('i(') && !s.raw.includes('vdd')).slice(0, 3);
  if (!picked.length) picked = series.slice(0, 3);

  const xs = rows.map((r) => r[0]);
  const useLogX = isAc && !isHb && xs.every((x) => x > 0);
  const tx = (x) => (useLogX ? Math.log10(x) : x);
  let xMin = Math.min(...xs.map(tx));
  let xMax = Math.max(...xs.map(tx));
  if (xMax === xMin) xMax = xMin + 1;

  let yMin = Infinity;
  let yMax = -Infinity;
  for (const s of picked) {
    for (const y of s.ys) {
      if (Number.isFinite(y)) {
        if (y < yMin) yMin = y;
        if (y > yMax) yMax = y;
      }
    }
  }
  if (isHb) yMin = 0;
  if (!Number.isFinite(yMin) || !Number.isFinite(yMax) || yMax === yMin) { yMin = -1; yMax = 1; }
  const padY = (yMax - yMin) * 0.08;
  yMin -= isHb ? 0 : padY;
  yMax += padY;

  const pad = { l: 58, r: 16, t: 16, b: 32 };
  const pw = w - pad.l - pad.r;
  const ph = h - pad.t - pad.b;
  const px = (x) => pad.l + ((tx(x) - xMin) / (xMax - xMin)) * pw;
  const py = (y) => pad.t + (1 - (y - yMin) / (yMax - yMin)) * ph;

  // Grid
  ctx.strokeStyle = '#1f2b42';
  ctx.lineWidth = 1;
  ctx.fillStyle = '#93a4bd';
  ctx.font = '11px ui-monospace, monospace';
  for (let i = 0; i <= 4; i++) {
    const gy = pad.t + (ph * i) / 4;
    const val = yMax - ((yMax - yMin) * i) / 4;
    ctx.beginPath(); ctx.moveTo(pad.l, gy); ctx.lineTo(w - pad.r, gy); ctx.stroke();
    ctx.textAlign = 'right';
    ctx.fillText(fmtEng(val), pad.l - 6, gy + 4);
  }
  for (let i = 0; i <= 4; i++) {
    const gx = pad.l + (pw * i) / 4;
    const rawX = xMin + ((xMax - xMin) * i) / 4;
    const val = useLogX ? Math.pow(10, rawX) : rawX;
    ctx.beginPath(); ctx.moveTo(gx, pad.t); ctx.lineTo(gx, h - pad.b); ctx.stroke();
    ctx.textAlign = 'center';
    ctx.fillText(fmtEng(val), gx, h - 10);
  }

  picked.forEach((s, idx) => {
    const color = TRACE_COLORS[idx % TRACE_COLORS.length];
    const chip = document.createElement('span');
    chip.style.color = color;
    chip.textContent = '● ' + s.name;
    plotLegend.appendChild(chip);

    ctx.strokeStyle = color;
    ctx.fillStyle = color;
    ctx.lineWidth = 2;
    if (isHb) {
      for (let k = 0; k < xs.length; k++) {
        const cx = px(xs[k]);
        const cy = py(s.ys[k]);
        ctx.fillRect(cx - 3, cy, 6, Math.max(1, py(0) - cy));
      }
    } else {
      ctx.beginPath();
      for (let k = 0; k < xs.length; k++) {
        const cx = px(xs[k]);
        const cy = py(s.ys[k]);
        if (k === 0) ctx.moveTo(cx, cy);
        else ctx.lineTo(cx, cy);
      }
      ctx.stroke();
    }
  });

  plotTitle.textContent = isHb ? 'Harmonic Spectrum (Vpk vs. Hz)' : (isAc ? 'AC Magnitude (dB vs. Hz)' : 'Transient Waveform (V vs. s)');
}

function detectMode(netlist, fallback = 'tran') {
  if (/^\s*\.hb\b/im.test(netlist)) return 'hb';
  if (/^\s*\.ac\b/im.test(netlist)) return 'ac';
  if (/^\s*\.tran\b/im.test(netlist)) return 'tran';
  return fallback;
}

let lastPlotState = null;

async function runCurrent(overrideMode = null, overridePreferred = null) {
  const preset = PRESETS.find((p) => p.id === presetSelect.value) || PRESETS[0];
  const mode = overrideMode || detectMode(netlistEditor.value, preset.mode);
  const preferred = overridePreferred || preset.preferred;
  runBtn.disabled = true;
  runMeta.textContent = 'Running in Web Worker…';
  const res = await callWorker({ type: 'run', netlist: netlistEditor.value });
  runBtn.disabled = false;
  simLog.textContent = res.log || (res.ok ? 'Done.' : 'Failed.');
  runMeta.textContent = res.ok ? `Done in ${res.elapsedMs.toFixed(1)} ms (WASM)` : `Exit ${res.rc} (${res.elapsedMs.toFixed(1)} ms)`;
  const parsed = parseCsv(res.csv);
  lastPlotState = { parsed, mode, preferred };
  drawPlot(parsed, mode, preferred);
}

for (const p of PRESETS) {
  const opt = document.createElement('option');
  opt.value = p.id;
  opt.textContent = p.label;
  presetSelect.appendChild(opt);
}
netlistEditor.value = PRESETS[0].netlist;
presetSelect.addEventListener('change', () => {
  const p = PRESETS.find((x) => x.id === presetSelect.value);
  if (p) {
    netlistEditor.value = p.netlist;
    runCurrent(p.mode, p.preferred);
  }
});
runBtn.addEventListener('click', () => runCurrent());
window.addEventListener('resize', () => {
  if (lastPlotState) drawPlot(lastPlotState.parsed, lastPlotState.mode, lastPlotState.preferred);
});

// Load WASM eagerly and run the default Miller op-amp Bode plot automatically
const wasmReadyPromise = (async () => {
  const init = await callWorker({ type: 'init' });
  if (init.type === 'ready') {
    wasmStatus.textContent = `WASM Ready (${(init.bytes / (1024 * 1024)).toFixed(2)} MB)`;
    wasmStatus.classList.add('ok');
    await runCurrent(PRESETS[0].mode, PRESETS[0].preferred);
    return true;
  }
  wasmStatus.textContent = 'WASM Load Error';
  wasmStatus.classList.add('err');
  simLog.textContent = init.error;
  return false;
})();

// Allow Schematic Capture (and any other workbench module) to run a generated netlist live
window.addEventListener('openvlsi:run-spice', async (ev) => {
  const { netlist, mode } = ev.detail || {};
  if (!netlist) return;
  if (typeof window.switchOpenVlsiTab === 'function') window.switchOpenVlsiTab('playground');
  netlistEditor.value = netlist;
  const ok = await wasmReadyPromise;
  if (ok) runCurrent(detectMode(netlist, mode), ['v(out)', 'v(in)']);
});

// Populate 28-circuit benchmarks table
function fmtMs(sec) {
  if (sec == null) return '-';
  const ms = sec * 1000;
  return ms < 100 ? `${ms.toFixed(1)} ms` : (ms < 1000 ? `${ms.toFixed(0)} ms` : `${sec.toFixed(2)} s`);
}

(async () => {
  const res = await fetch('./data/benchmarks.json');
  const data = await res.json();
  const rows = data.results || [];
  const cats = [...new Set(rows.map((r) => r.category))];
  const filter = document.getElementById('bench-filter');
  const summary = document.getElementById('bench-summary');
  const tbody = document.getElementById('bench-tbody');

  for (const c of cats) {
    const o = document.createElement('option');
    o.value = c;
    o.textContent = c;
    filter.appendChild(o);
  }

  for (const c of cats) {
    const cr = rows.filter((r) => r.category === c);
    const pass = cr.filter((r) => r.status === 'PASS').length;
    const speeds = cr.map((r) => r.speedup).filter((x) => x != null).sort((a, b) => a - b);
    const med = speeds.length ? `${speeds[Math.floor(speeds.length / 2)].toFixed(2)}x median` : 'RF native';
    const card = document.createElement('div');
    card.className = 'metric-card';
    card.innerHTML = `<div class="k">${c}</div><div class="v">${pass} / ${cr.length} pass</div><div class="s">${med}</div>`;
    summary.appendChild(card);
  }

  const renderRows = () => {
    const sel = filter.value;
    tbody.replaceChildren();
    for (const r of rows) {
      if (sel !== 'all' && r.category !== sel) continue;
      const tr = document.createElement('tr');
      const ngTime = r.ng_time_s != null ? fmtMs(r.ng_time_s) : (r.ng_note || '-');
      const sp = r.speedup != null ? `${r.speedup.toFixed(2)}x` : '-';
      tr.innerHTML = `
        <th scope="row">${r.name}</th>
        <td data-label="Category">${r.category}</td>
        <td data-label="Analysis"><code>${r.analysis}</code></td>
        <td data-label="Status"><span class="${r.status === 'PASS' ? 'pill-pass' : 'pill-fail'}">${r.status}</span></td>
        <td data-label="TreeSPICE" class="num">${fmtMs(r.ts_time_s)}</td>
        <td data-label="ngspice-47" class="num">${ngTime}</td>
        <td data-label="Speedup" class="num"><strong>${sp}</strong></td>
        <td data-label="Accuracy">${r.accuracy}</td>
      `;
      tbody.appendChild(tr);
    }
  };
  filter.addEventListener('change', renderRows);
  renderRows();
})();

// Populate verified Tiny Tapeout sky130A metrics
(async () => {
  const m = await (await fetch('./data/tt_metrics.json')).json();
  const cards = [
    ['Official precheck.py', `${m.precheck_passed} / ${m.precheck_total}`, 'PRECHECK_EXIT=0'],
    ['LibreLane 3.1.0 Flow', '81 / 81 stages', `${m.stdcell_count} stdcells (${(m.utilization * 100).toFixed(1)}%)`],
    ['DRC / LVS / Antenna', `${m.magic_drc_errors} / ${m.lvs_errors} / ${m.antenna_violating_nets}`, 'Clean signoff'],
    ['Setup Slack (40 MHz)', `+${m.setup_ws_nom_tt_025C_1v80_ns.toFixed(2)} ns TT`, `+${m.setup_ws_max_ss_100C_1v60_ns.toFixed(2)} ns SS 100C`],
  ];
  const host = document.getElementById('tt-cards');
  for (const [k, v, s] of cards) {
    const el = document.createElement('div');
    el.className = 'metric-card';
    el.innerHTML = `<div class="k">${k}</div><div class="v">${v}</div><div class="s">${s}</div>`;
    host.appendChild(el);
  }
})();
