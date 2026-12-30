// Interactive client-side labs: Device Physics (I-V / log10 Id / C-V),
// 2.5D/3D Metal Stackup + 2D Laplace E-Field Solver, and @yowasp/yosys RTL Synthesis.

const Q_E = 1.602176634e-19;
const K_B = 1.380649e-23;
const EPS_0 = 8.8541878128e-12;
const EPS_OX = 3.9;
const EPS_SI = 11.7;

function prepCanvas(canvas, cssHeight) {
  const dpr = window.devicePixelRatio || 1;
  const w = Math.max(260, Math.round(canvas.getBoundingClientRect().width || canvas.width || 420));
  const h = cssHeight;
  canvas.width = w * dpr;
  canvas.height = h * dpr;
  const ctx = canvas.getContext('2d');
  ctx.scale(dpr, dpr);
  ctx.clearRect(0, 0, w, h);
  return { ctx, w, h };
}

function drawAxes(ctx, w, h, pad, xLabel, yLabel, xMin, xMax, yMin, yMax, fmtX, fmtY) {
  const pw = w - pad.l - pad.r;
  const ph = h - pad.t - pad.b;
  ctx.strokeStyle = '#1f2b42';
  ctx.lineWidth = 1;
  ctx.fillStyle = '#93a4bd';
  ctx.font = '11px ui-monospace, monospace';
  for (let i = 0; i <= 4; i++) {
    const gy = pad.t + (ph * i) / 4;
    const val = yMax - ((yMax - yMin) * i) / 4;
    ctx.beginPath(); ctx.moveTo(pad.l, gy); ctx.lineTo(w - pad.r, gy); ctx.stroke();
    ctx.textAlign = 'right';
    ctx.fillText(fmtY(val), pad.l - 6, gy + 4);
  }
  for (let i = 0; i <= 4; i++) {
    const gx = pad.l + (pw * i) / 4;
    const val = xMin + ((xMax - xMin) * i) / 4;
    ctx.beginPath(); ctx.moveTo(gx, pad.t); ctx.lineTo(gx, h - pad.b); ctx.stroke();
    ctx.textAlign = 'center';
    ctx.fillText(fmtX(val), gx, h - 10);
  }
  ctx.fillStyle = '#b9c7dc';
  ctx.textAlign = 'right';
  ctx.fillText(xLabel, w - pad.r, h - 22);
  ctx.textAlign = 'left';
  ctx.fillText(yLabel, pad.l + 4, pad.t + 11);
  return {
    px: (x) => pad.l + ((x - xMin) / (xMax - xMin || 1)) * pw,
    py: (y) => pad.t + (1 - (y - yMin) / (yMax - yMin || 1)) * ph,
  };
}

// ── 1. Device Physics Lab (I-V, Subthreshold log10 Id, MOS C-V) ──────────────────────────────────────────────────

function initPhysicsLab() {
  const cIv = document.getElementById('phys-iv-canvas');
  const cSub = document.getElementById('phys-sub-canvas');
  const cCv = document.getElementById('phys-cv-canvas');
  if (!cIv || !cSub || !cCv) return;

  const sL = document.getElementById('phys-l');
  const sTox = document.getElementById('phys-tox');
  const sVth = document.getElementById('phys-vth');
  const sTemp = document.getElementById('phys-temp');
  const readouts = document.getElementById('phys-metrics');

  const nmosId = (vgs, vds, L_nm, tox_nm, vth, tempK) => {
    const W = 1.0e-6;
    const L = L_nm * 1e-9;
    const tox = tox_nm * 1e-9;
    const cox = (EPS_0 * EPS_OX) / tox;
    const mu0 = 0.035 * Math.pow(300 / tempK, 1.5); // m^2/V-s (350 cm^2/V-s)
    const vt = (K_B * tempK) / Q_E;
    const nIdeality = 1.32;
    const lambda = 0.05 + 10e-9 / L;
    const theta = 1.1; // vertical-field mobility degradation (1/V)
    const vovRaw = (vgs - vth) / (nIdeality * vt);
    // Smooth log-exp overdrive (valid across subthreshold, moderate, and strong inversion)
    const logTerm = vovRaw > 30 ? vovRaw : Math.log(1 + Math.exp(vovRaw));
    const vovEff = nIdeality * vt * logTerm;
    const vdsatCap = 0.55 * (L / 130e-9) + 0.12;
    const vdsSat = Math.min(vovEff, vdsatCap);
    const muEff = mu0 / (1 + theta * Math.max(0, vovEff));
    const k = muEff * cox * (W / L);
    let id;
    if (vds <= vdsSat) {
      id = k * (vovEff * vds - 0.5 * vds * vds) * (1 + lambda * vds);
    } else {
      id = k * (vovEff * vdsSat - 0.5 * vdsSat * vdsSat) * (1 + lambda * vds);
    }
    return Math.max(id, 1e-14);
  };

  const render = () => {
    const L = Number(sL.value);
    const tox = Number(sTox.value);
    const vth = Number(sVth.value);
    const tempC = Number(sTemp.value);
    const tempK = tempC + 273.15;
    document.getElementById('phys-l-val').textContent = `${L} nm`;
    document.getElementById('phys-tox-val').textContent = `${tox.toFixed(1)} nm`;
    document.getElementById('phys-vth-val').textContent = `${vth.toFixed(2)} V`;
    document.getElementById('phys-temp-val').textContent = `${tempC} °C`;

    const coxFcm2 = ((EPS_0 * EPS_OX) / (tox * 1e-9)) * 1e-4;
    const vt = (K_B * tempK) / Q_E;
    const ssMvDec = 1.32 * vt * Math.LN10 * 1e3;
    const idSat = nmosId(1.2, 1.2, L, tox, vth, tempK) * 1e6;
    const idOff = nmosId(0.0, 1.2, L, tox, vth, tempK) * 1e9;
    readouts.innerHTML = `
      <div class="metric-card"><div class="k">Ion (W=1µm, 1.2V)</div><div class="v">${idSat.toFixed(0)} µA</div><div class="s">L=${L} nm</div></div>
      <div class="metric-card"><div class="k">Ioff (Vgs=0V)</div><div class="v">${idOff < 1 ? idOff.toFixed(3) : idOff.toFixed(1)} nA</div><div class="s">Leakage</div></div>
      <div class="metric-card"><div class="k">Subthreshold Swing</div><div class="v">${ssMvDec.toFixed(1)} mV/dec</div><div class="s">T=${tempC} °C</div></div>
      <div class="metric-card"><div class="k">Cox</div><div class="v">${(coxFcm2 * 1e6).toFixed(2)} µF/cm²</div><div class="s">tox=${tox.toFixed(1)} nm</div></div>
    `;

    // Plot 1: Id vs Vds
    {
      const { ctx, w, h } = prepCanvas(cIv, 220);
      const vgsList = [0.6, 0.8, 1.0, 1.2];
      const colors = ['#60a5fa', '#2dd4bf', '#f77f00', '#4cc9f0'];
      const yMax = Math.max(50, nmosId(1.2, 1.2, L, tox, vth, tempK) * 1e6 * 1.15);
      const { px, py } = drawAxes(ctx, w, h, { l: 50, r: 12, t: 14, b: 30 }, 'Vds (V)', 'Id (µA)', 0, 1.2, 0, yMax, (v) => v.toFixed(1), (v) => v.toFixed(0));
      vgsList.forEach((vgs, i) => {
        ctx.strokeStyle = colors[i];
        ctx.lineWidth = 2;
        ctx.beginPath();
        for (let k = 0; k <= 60; k++) {
          const vds = (1.2 * k) / 60;
          const id = nmosId(vgs, vds, L, tox, vth, tempK) * 1e6;
          if (k === 0) ctx.moveTo(px(vds), py(id));
          else ctx.lineTo(px(vds), py(id));
        }
        ctx.stroke();
        ctx.fillStyle = colors[i];
        ctx.font = '10px ui-monospace, monospace';
        ctx.fillText(`Vg=${vgs.toFixed(1)}V`, px(0.95), py(nmosId(vgs, 1.2, L, tox, vth, tempK) * 1e6) - 4);
      });
    }

    // Plot 2: log10(Id) vs Vgs
    {
      const { ctx, w, h } = prepCanvas(cSub, 220);
      const { px, py } = drawAxes(ctx, w, h, { l: 50, r: 12, t: 14, b: 30 }, 'Vgs (V)', 'log10(Id)', 0, 1.2, -12, -2, (v) => v.toFixed(1), (v) => `1e${v.toFixed(0)}`);
      [[0.1, '#f77f00'], [1.2, '#4cc9f0']].forEach(([vds, col]) => {
        ctx.strokeStyle = col;
        ctx.lineWidth = 2;
        ctx.beginPath();
        for (let k = 0; k <= 80; k++) {
          const vgs = (1.2 * k) / 80;
          const lg = Math.max(-12, Math.min(-2, Math.log10(nmosId(vgs, vds, L, tox, vth, tempK))));
          if (k === 0) ctx.moveTo(px(vgs), py(lg));
          else ctx.lineTo(px(vgs), py(lg));
        }
        ctx.stroke();
      });
    }

    // Plot 3: MOS Cgg / Cox vs Vg
    {
      const { ctx, w, h } = prepCanvas(cCv, 220);
      const { px, py } = drawAxes(ctx, w, h, { l: 50, r: 12, t: 14, b: 30 }, 'Vgs (V)', 'Cgg/Cox', -1.2, 1.2, 0, 1.1, (v) => v.toFixed(1), (v) => v.toFixed(2));
      const vfb = -0.75;
      ctx.strokeStyle = '#2dd4bf';
      ctx.lineWidth = 2.2;
      ctx.beginPath();
      for (let k = 0; k <= 96; k++) {
        const vg = -1.2 + (2.4 * k) / 96;
        // Smooth physical accumulation -> depletion -> inversion transition
        const acc = 1 / (1 + Math.exp((vg - vfb) / 0.1));
        const inv = 1 / (1 + Math.exp(-(vg - vth) / (1.8 * vt + 0.04)));
        const depFloor = 0.28 + 0.18 * (tox / 6.0);
        const cNorm = Math.min(1.0, Math.max(depFloor, acc + inv * 0.96 + (1 - acc) * (1 - inv) * depFloor));
        if (k === 0) ctx.moveTo(px(vg), py(cNorm));
        else ctx.lineTo(px(vg), py(cNorm));
      }
      ctx.stroke();
    }
  };

  [sL, sTox, sVth, sTemp].forEach((el) => el.addEventListener('input', render));
  window.addEventListener('resize', render);
  render();
}

// ── 2. 2.5D/3D Metal Stackup & 2D Laplace E-Field Solver ─────────────────────────────────────────────────────────

function initEmLab() {
  const c3d = document.getElementById('em-3d-canvas');
  const cField = document.getElementById('em-field-canvas');
  if (!c3d || !cField) return;

  const sW = document.getElementById('em-width');
  const sS = document.getElementById('em-space');
  const sEr = document.getElementById('em-er');
  const metrics = document.getElementById('em-metrics');

  let yaw = 0.62;
  let pitch = 0.42;
  let dragging = false;
  let lx = 0, ly = 0;

  c3d.style.cursor = 'grab';
  c3d.addEventListener('pointerdown', (e) => { dragging = true; lx = e.clientX; ly = e.clientY; c3d.setPointerCapture(e.pointerId); c3d.style.cursor = 'grabbing'; });
  c3d.addEventListener('pointermove', (e) => {
    if (!dragging) return;
    yaw += (e.clientX - lx) * 0.01;
    pitch = Math.max(0.12, Math.min(1.25, pitch + (e.clientY - ly) * 0.008));
    lx = e.clientX; ly = e.clientY;
    render3d();
  });
  c3d.addEventListener('pointerup', () => { dragging = false; c3d.style.cursor = 'grab'; });

  const render3d = () => {
    const wUm = Number(sW.value);
    const sUm = Number(sS.value);
    const { ctx, w, h } = prepCanvas(c3d, 270);
    const cx = w * 0.5;
    const cy = h * 0.66;
    const scale = Math.min(w, h) * 0.145;
    const project = (x, y, z) => {
      const xr = x * Math.cos(yaw) - y * Math.sin(yaw);
      const yr = x * Math.sin(yaw) + y * Math.cos(yaw);
      return [cx + xr * scale, cy + (yr * Math.sin(pitch) - z * Math.cos(pitch)) * scale];
    };
    const drawBox = (x0, y0, z0, x1, y1, z1, topCol, sideCol, frontCol) => {
      const pts = [
        project(x0, y0, z0), project(x1, y0, z0), project(x1, y1, z0), project(x0, y1, z0),
        project(x0, y0, z1), project(x1, y0, z1), project(x1, y1, z1), project(x0, y1, z1),
      ];
      const face = (idxs, fill) => {
        ctx.beginPath();
        idxs.forEach((i, k) => (k ? ctx.lineTo(pts[i][0], pts[i][1]) : ctx.moveTo(pts[i][0], pts[i][1])));
        ctx.closePath();
        ctx.fillStyle = fill;
        ctx.fill();
        ctx.strokeStyle = 'rgba(255,255,255,0.14)';
        ctx.lineWidth = 0.8;
        ctx.stroke();
      };
      face([0, 1, 5, 4], frontCol);
      face([1, 2, 6, 5], sideCol);
      face([3, 2, 6, 7], sideCol);
      face([0, 3, 7, 4], frontCol);
      face([4, 5, 6, 7], topCol);
    };

    // Sky130-inspired stackup: substrate, poly, li1, coupled met1 pair, met2 cross, met3 bus
    drawBox(-3.2, -2.0, -0.45, 3.2, 2.0, 0.0, '#1f2937', '#111827', '#182132');
    drawBox(-2.6, -0.35, 0.05, 2.6, 0.35, 0.25, '#fb7185', '#9f1239', '#be123c');
    drawBox(-0.6, -1.6, 0.45, 0.6, 1.6, 0.72, '#a78bfa', '#5b21b6', '#6d28d9');
    const gap = Math.max(0.18, sUm * 0.45);
    const mw = Math.max(0.28, wUm * 0.55);
    drawBox(-gap / 2 - mw, -1.7, 1.05, -gap / 2, 1.7, 1.38, '#4cc9f0', '#0369a1', '#0284c7');
    drawBox(gap / 2, -1.7, 1.05, gap / 2 + mw, 1.7, 1.38, '#f77f00', '#9a3412', '#c2410c');
    drawBox(-2.2, -0.45, 1.78, 2.2, 0.45, 2.1, '#2dd4bf', '#0f766e', '#0d9488');
    drawBox(-2.4, -1.55, 2.55, 2.4, -1.05, 2.95, '#60a5fa', '#1e3a8a', '#1d4ed8');
    // Via connecting met1 (aggressor) to met2
    drawBox(-gap / 2 - mw * 0.65, -0.15, 1.38, -gap / 2 - mw * 0.35, 0.15, 1.78, '#fde047', '#ca8a04', '#eab308');

    ctx.fillStyle = '#93a4bd';
    ctx.font = '11px ui-monospace, monospace';
    ctx.fillText('Drag to rotate · sky130A-style stack (poly / li1 / met1 pair / met2 / met3)', 12, 18);
  };

  // Real 2D Laplace Gauss-Seidel/SOR electrostatic solver for coupled traces above GND
  const renderField = () => {
    const wUm = Number(sW.value);
    const sUm = Number(sS.value);
    const er = Number(sEr.value);
    document.getElementById('em-width-val').textContent = `${wUm.toFixed(2)} µm`;
    document.getElementById('em-space-val').textContent = `${sUm.toFixed(2)} µm`;
    document.getElementById('em-er-val').textContent = er.toFixed(1);

    const nx = 84;
    const ny = 48;
    const dx = 0.08; // um per grid cell
    const V = new Float64Array(nx * ny);
    const fixed = new Uint8Array(nx * ny);
    const idx = (x, y) => y * nx + x;

    // Ground plane at bottom (y=0) and far top/sides
    for (let x = 0; x < nx; x++) { fixed[idx(x, 0)] = 1; V[idx(x, 0)] = 0; fixed[idx(x, ny - 1)] = 1; V[idx(x, ny - 1)] = 0; }
    for (let y = 0; y < ny; y++) { fixed[idx(0, y)] = 1; V[idx(0, y)] = 0; fixed[idx(nx - 1, y)] = 1; V[idx(nx - 1, y)] = 0; }

    const y0 = 15, y1 = 22;
    const wCells = Math.max(3, Math.round(wUm / dx));
    const sCells = Math.max(2, Math.round(sUm / dx));
    const mid = Math.floor(nx / 2);
    const l1 = Math.max(4, mid - Math.floor(sCells / 2) - wCells);
    const l2 = Math.min(nx - 5, l1 + wCells);
    const r1 = Math.min(nx - 5, mid + Math.ceil(sCells / 2));
    const r2 = Math.min(nx - 4, r1 + wCells);

    for (let y = y0; y <= y1; y++) {
      for (let x = l1; x <= l2; x++) { fixed[idx(x, y)] = 1; V[idx(x, y)] = 1.0; }
      for (let x = r1; x <= r2; x++) { fixed[idx(x, y)] = 1; V[idx(x, y)] = 0.0; }
    }

    const omega = 1.72;
    for (let it = 0; it < 160; it++) {
      for (let y = 1; y < ny - 1; y++) {
        for (let x = 1; x < nx - 1; x++) {
          const i = idx(x, y);
          if (fixed[i]) continue;
          const avg = 0.25 * (V[i - 1] + V[i + 1] + V[i - nx] + V[i + nx]);
          V[i] += omega * (avg - V[i]);
        }
      }
    }

    // Gauss's law flux around victim conductor (right trace) for coupling cap Cc (fF/mm)
    // and around left trace for total capacitance Ctotal (fF/mm)
    const fluxAround = (xA, xB, yA, yB) => {
      let flux = 0;
      for (let x = xA; x <= xB; x++) {
        flux += (V[idx(x, yB + 1)] - V[idx(x, yB)]);
        flux += (V[idx(x, yA - 1)] - V[idx(x, yA)]);
      }
      for (let y = yA; y <= yB; y++) {
        flux += (V[idx(xA - 1, y)] - V[idx(xA, y)]);
        flux += (V[idx(xB + 1, y)] - V[idx(xB, y)]);
      }
      return Math.abs(flux); // dimensionless Q/(eps) per unit length
    };
    const eps = EPS_0 * er;
    const cCouplingFfPerMm = fluxAround(Math.max(2, r1 - 1), Math.min(nx - 3, r2 + 1), y0 - 1, y1 + 1) * eps * 1e12;
    const cTotalFfPerMm = fluxAround(Math.max(2, l1 - 1), Math.min(nx - 3, l2 + 1), y0 - 1, y1 + 1) * eps * 1e12;
    const peakE = (() => {
      let m = 0;
      for (let y = 1; y < ny - 1; y++) {
        for (let x = 1; x < nx - 1; x++) {
          const ex = (V[idx(x + 1, y)] - V[idx(x - 1, y)]) / (2 * dx * 1e-6);
          const ey = (V[idx(x, y + 1)] - V[idx(x, y - 1)]) / (2 * dx * 1e-6);
          const e = Math.hypot(ex, ey);
          if (e > m) m = e;
        }
      }
      return m;
    })();

    metrics.innerHTML = `
      <div class="metric-card"><div class="k">Coupling Cap (Cc)</div><div class="v">${cCouplingFfPerMm.toFixed(1)} fF/mm</div><div class="s">Gauss flux integral</div></div>
      <div class="metric-card"><div class="k">Total Cap (Ctot)</div><div class="v">${cTotalFfPerMm.toFixed(1)} fF/mm</div><div class="s">εr = ${er.toFixed(1)}</div></div>
      <div class="metric-card"><div class="k">Coupling Ratio</div><div class="v">${((cCouplingFfPerMm / Math.max(cTotalFfPerMm, 1e-9)) * 100).toFixed(1)}%</div><div class="s">Cc / Ctot</div></div>
      <div class="metric-card"><div class="k">Peak |E| (1 V)</div><div class="v">${(peakE / 1e6).toFixed(2)} MV/m</div><div class="s">84×48 SOR grid</div></div>
    `;

    // Draw |E| heatmap + conductors
    const { ctx, w, h } = prepCanvas(cField, 270);
    const cw = w / nx;
    const ch = h / ny;
    for (let y = 0; y < ny; y++) {
      for (let x = 0; x < nx; x++) {
        const sy = ny - 1 - y;
        let eMag = 0;
        if (x > 0 && x < nx - 1 && y > 0 && y < ny - 1) {
          const ex = (V[idx(x + 1, y)] - V[idx(x - 1, y)]) / (2 * dx * 1e-6);
          const ey = (V[idx(x, y + 1)] - V[idx(x, y - 1)]) / (2 * dx * 1e-6);
          eMag = Math.min(1, Math.hypot(ex, ey) / Math.max(peakE * 0.72, 1));
        }
        // Dark-blue -> cyan -> orange heatmap
        const r = Math.round(12 + 235 * Math.pow(eMag, 1.35));
        const g = Math.round(18 + 195 * Math.sin(Math.min(1, eMag * 1.15) * Math.PI * 0.75));
        const b = Math.round(35 + 210 * (1 - Math.abs(eMag - 0.35) * 1.7));
        ctx.fillStyle = `rgb(${r},${Math.max(18, g)},${Math.max(28, Math.min(255, b))})`;
        ctx.fillRect(x * cw, sy * ch, Math.ceil(cw), Math.ceil(ch));
      }
    }
    ctx.fillStyle = '#4cc9f0';
    ctx.fillRect(l1 * cw, (ny - 1 - y1) * ch, (l2 - l1 + 1) * cw, (y1 - y0 + 1) * ch);
    ctx.fillStyle = '#f77f00';
    ctx.fillRect(r1 * cw, (ny - 1 - y1) * ch, (r2 - r1 + 1) * cw, (y1 - y0 + 1) * ch);
    ctx.fillStyle = '#e6edf7';
    ctx.font = '11px ui-monospace, monospace';
    ctx.fillText('1V', l1 * cw + 4, (ny - 1 - y1) * ch - 5);
    ctx.fillText('0V', r1 * cw + 4, (ny - 1 - y1) * ch - 5);
    ctx.fillText('GND', 10, h - 10);
  };

  const updateAll = () => { render3d(); renderField(); };
  [sW, sS, sEr].forEach((el) => el.addEventListener('input', updateAll));
  window.addEventListener('resize', updateAll);
  updateAll();
}

// ── 3. Verilog RTL-to-Gates Synthesis Lab (@yowasp/yosys WASM) ───────────────────────────────────────────────────

const RTL_PRESETS = [
  {
    id: 'mac_tap',
    top: 'tt_um_mac_tap',
    label: 'Tiny Tapeout 8-bit MAC Accumulator',
    code: `module tt_um_mac_tap (
  input  wire       clk,
  input  wire       rst_n,
  input  wire [7:0] ui_in,
  input  wire [7:0] uio_in,
  output reg  [7:0] uo_out
);
  wire [7:0] prod = ui_in[3:0] * uio_in[3:0];
  always @(posedge clk or negedge rst_n) begin
    if (!rst_n) uo_out <= 8'd0;
    else        uo_out <= uo_out + prod;
  end
endmodule
`,
  },
  {
    id: 'counter',
    top: 'tt_um_counter',
    label: '8-bit Up-Counter with Enable',
    code: `module tt_um_counter (
  input  wire       clk,
  input  wire       rst_n,
  input  wire       en,
  output reg  [7:0] count
);
  always @(posedge clk) begin
    if (!rst_n)  count <= 8'd0;
    else if (en) count <= count + 8'd1;
  end
endmodule
`,
  },
];

function simulateGateNetlist(mod, cycles = 16) {
  const ports = mod.ports || {};
  const cells = Object.values(mod.cells || {});

  const toBit = (v) => (v === 1 || v === '1' ? 1 : 0);
  const parseParam = (p) => {
    if (typeof p === 'number') return p & 1;
    if (typeof p === 'string') return p.endsWith('1') ? 1 : 0;
    return 0;
  };
  const evalComb = (type, g) => {
    const a = g('A'), b = g('B'), c = g('C'), d = g('D'), s = g('S');
    switch (type) {
      case '$_BUF_': return a;
      case '$_NOT_': return a ^ 1;
      case '$_AND_': return a & b;
      case '$_NAND_': return (a & b) ^ 1;
      case '$_OR_': return a | b;
      case '$_NOR_': return (a | b) ^ 1;
      case '$_XOR_': return a ^ b;
      case '$_XNOR_': return (a ^ b) ^ 1;
      case '$_ANDNOT_': return a & (b ^ 1);
      case '$_ORNOT_': return a | (b ^ 1);
      case '$_MUX_': return s ? b : a;
      case '$_NMUX_': return (s ? b : a) ^ 1;
      case '$_AOI3_': return ((a & b) | c) ^ 1;
      case '$_OAI3_': return ((a | b) & c) ^ 1;
      case '$_AOI4_': return ((a & b) | (c & d)) ^ 1;
      case '$_OAI4_': return ((a | b) & (c | d)) ^ 1;
      default: return null;
    }
  };
  const isSeq = (t) => /DFF|SDFF/i.test(t);

  const ffState = new Map();
  cells.forEach((cell, i) => {
    if (isSeq(cell.type)) ffState.set(i, 0);
  });

  const val = (netMap, bitRef) => {
    if (bitRef === '0' || bitRef === 0) return 0;
    if (bitRef === '1' || bitRef === 1) return 1;
    if (bitRef === 'x' || bitRef === 'z') return 0;
    return netMap.get(bitRef) ?? 0;
  };

  const settle = (inputs) => {
    const nets = new Map();
    for (const [bit, bval] of inputs) nets.set(bit, toBit(bval));
    cells.forEach((cell, i) => {
      if (!isSeq(cell.type)) return;
      const qBit = cell.connections?.Q?.[0];
      if (typeof qBit === 'number') nets.set(qBit, ffState.get(i) ?? 0);
    });
    for (let iter = 0; iter < 48; iter++) {
      let changed = false;
      for (const cell of cells) {
        if (isSeq(cell.type)) continue;
        const conns = cell.connections || {};
        const yBit = conns.Y?.[0] ?? conns.O?.[0];
        if (typeof yBit !== 'number') continue;
        const out = evalComb(cell.type, (p) => val(nets, conns[p]?.[0]));
        if (out == null) continue;
        if (nets.get(yBit) !== out) {
          nets.set(yBit, out);
          changed = true;
        }
      }
      if (!changed) break;
    }
    return nets;
  };

  const driveInputs = (cyc, clkVal) => {
    const m = new Map();
    const uiVals = [3, 5, 2, 4, 7, 1, 6, 3, 2, 5, 4, 1, 3, 6, 2, 1];
    const uioVals = [2, 4, 3, 5, 1, 6, 2, 4, 3, 2, 5, 4, 1, 3, 2, 7];
    for (const [name, p] of Object.entries(ports)) {
      if (p.direction !== 'input') continue;
      const low = name.toLowerCase();
      p.bits.forEach((bit, idx) => {
        if (typeof bit !== 'number') return;
        let v = 0;
        if (low === 'clk' || low === 'clock') v = clkVal;
        else if (low === 'rst_n' || low === 'reset_n') v = cyc === 0 ? 0 : 1;
        else if (low === 'rst' || low === 'reset') v = cyc === 0 ? 1 : 0;
        else if (low === 'en' || low === 'ena' || low === 'enable') v = 1;
        else if (low === 'ui_in') v = (uiVals[cyc % uiVals.length] >> idx) & 1;
        else if (low === 'uio_in') v = (uioVals[cyc % uioVals.length] >> idx) & 1;
        else v = ((cyc + idx) & 1);
        m.set(bit, v);
      });
    }
    return m;
  };

  const samples = [];
  const readPort = (nets, p) => {
    let n = 0;
    p.bits.forEach((bit, idx) => {
      if (val(nets, bit)) n |= (1 << idx);
    });
    return n;
  };

  const clockEdge = (nets) => {
    const nextFf = new Map(ffState);
    cells.forEach((cell, i) => {
      if (!isSeq(cell.type)) return;
      const t = cell.type;
      const c = cell.connections || {};
      const d = val(nets, c.D?.[0]);
      const en = c.E ? val(nets, c.E[0]) : 1;
      const eMatch = t.match(/DFFE_[PN]([PN])|SDFFC?E_[PN][PN][01]([PN])/);
      const enPol = eMatch ? ((eMatch[1] || eMatch[2]) === 'P' ? 1 : 0) : 1;
      const enabled = !c.E || en === enPol;
      let nextQ = ffState.get(i) ?? 0;

      // Async reset/set handling for $_DFF_[PN][PN][01]_
      const asyncMatch = t.match(/DFF_([PN])([PN])([01])/);
      if (asyncMatch && c.R) {
        const rPol = asyncMatch[2] === 'P' ? 1 : 0;
        const rVal = Number(asyncMatch[3]);
        if (val(nets, c.R[0]) === rPol) {
          nextFf.set(i, rVal);
          return;
        }
      }
      // Sync reset handling for $_SDFF_* and $_SDFFE_*
      const syncMatch = t.match(/SDFF(?:C?E)?_([PN])([PN])([01])/);
      if (syncMatch && c.R) {
        const rPol = syncMatch[2] === 'P' ? 1 : 0;
        const rVal = Number(syncMatch[3]);
        if (val(nets, c.R[0]) === rPol) {
          nextFf.set(i, rVal);
          return;
        }
      }
      if (c.S && t.includes('S') && !t.includes('SDFF')) {
        if (val(nets, c.S[0]) === parseParam(cell.parameters?.SRST_POLARITY ?? 1)) {
          nextFf.set(i, parseParam(cell.parameters?.SRST_VALUE ?? 0));
          return;
        }
      }
      if (enabled) nextQ = d;
      nextFf.set(i, nextQ);
    });
    for (const [k, v] of nextFf) ffState.set(k, v);
  };

  for (let cyc = 0; cyc < cycles; cyc++) {
    // Low half-cycle -> rising edge latch -> high half-cycle
    const lowNets = settle(driveInputs(cyc, 0));
    samples.push({ cyc, clk: 0, vals: Object.fromEntries(Object.entries(ports).map(([k, p]) => [k, readPort(lowNets, p)])) });
    clockEdge(lowNets);
    const highNets = settle(driveInputs(cyc, 1));
    samples.push({ cyc, clk: 1, vals: Object.fromEntries(Object.entries(ports).map(([k, p]) => [k, readPort(highNets, p)])) });
  }
  return { ports, samples };
}

function drawDigitalWaves(canvas, simResult) {
  if (!canvas || !simResult) return;
  const { ports, samples } = simResult;
  const portNames = Object.keys(ports);
  const rowH = 34;
  const topPad = 24;
  const cssH = Math.max(180, topPad + portNames.length * rowH + 16);
  const { ctx, w, h } = prepCanvas(canvas, cssH);
  ctx.fillStyle = '#080c15';
  ctx.fillRect(0, 0, w, h);

  const labelW = 104;
  const plotW = w - labelW - 14;
  const stepW = plotW / Math.max(samples.length, 1);

  // Vertical cycle grid
  ctx.strokeStyle = '#162033';
  ctx.fillStyle = '#93a4bd';
  ctx.font = '10px ui-monospace, monospace';
  ctx.textAlign = 'center';
  for (let i = 0; i < samples.length; i += 2) {
    const x = labelW + i * stepW;
    ctx.beginPath(); ctx.moveTo(x, topPad); ctx.lineTo(x, h - 10); ctx.stroke();
    ctx.fillText(`c${samples[i].cyc}`, x + stepW, 14);
  }

  portNames.forEach((name, rIdx) => {
    const p = ports[name];
    const width = p.bits.length;
    const yTop = topPad + rIdx * rowH + 6;
    const yBot = yTop + rowH - 12;
    const isOut = p.direction === 'output';
    const col = name === 'clk' ? '#4cc9f0' : (isOut ? '#2dd4bf' : (name.includes('rst') ? '#fb7185' : '#f77f00'));

    ctx.fillStyle = '#cbd5e1';
    ctx.textAlign = 'right';
    ctx.font = '11px ui-monospace, monospace';
    ctx.fillText(width > 1 ? `${name}[${width - 1}:0]` : name, labelW - 10, (yTop + yBot) / 2 + 4);

    if (width === 1) {
      ctx.strokeStyle = col;
      ctx.lineWidth = 2;
      ctx.beginPath();
      samples.forEach((s, i) => {
        const v = s.vals[name] ? 1 : 0;
        const x0 = labelW + i * stepW;
        const x1 = x0 + stepW;
        const y = v ? yTop : yBot;
        if (i === 0) ctx.moveTo(x0, y);
        else ctx.lineTo(x0, y);
        ctx.lineTo(x1, y);
      });
      ctx.stroke();
    } else {
      // Bus waveform boxes merged over constant intervals (by cycle pair)
      ctx.textAlign = 'center';
      ctx.font = '10px ui-monospace, monospace';
      let i = 0;
      while (i < samples.length) {
        const v = samples[i].vals[name];
        let j = i + 1;
        while (j < samples.length && samples[j].vals[name] === v) j++;
        const x0 = labelW + i * stepW;
        const x1 = labelW + j * stepW;
        ctx.fillStyle = isOut ? 'rgba(45,212,191,0.12)' : 'rgba(247,127,0,0.12)';
        ctx.strokeStyle = col;
        ctx.lineWidth = 1.4;
        ctx.fillRect(x0 + 1, yTop, Math.max(2, x1 - x0 - 2), yBot - yTop);
        ctx.strokeRect(x0 + 1, yTop, Math.max(2, x1 - x0 - 2), yBot - yTop);
        if (x1 - x0 > 24) {
          ctx.fillStyle = '#e6edf7';
          ctx.fillText(`0x${v.toString(16).padStart(Math.ceil(width / 4), '0')}`, (x0 + x1) / 2, (yTop + yBot) / 2 + 3.5);
        }
        i = j;
      }
    }
  });
}

function initYosysLab() {
  const editor = document.getElementById('rtl-editor');
  const sel = document.getElementById('rtl-preset');
  const btn = document.getElementById('rtl-synth-btn');
  const simBtn = document.getElementById('rtl-sim-btn');
  const waveCanvas = document.getElementById('rtl-wave-canvas');
  const status = document.getElementById('rtl-status');
  const statsBox = document.getElementById('rtl-stats');
  const logBox = document.getElementById('rtl-log');
  if (!editor || !sel || !btn) return;

  for (const p of RTL_PRESETS) {
    const o = document.createElement('option');
    o.value = p.id;
    o.textContent = p.label;
    sel.appendChild(o);
  }
  editor.value = RTL_PRESETS[0].code;
  sel.addEventListener('change', () => {
    const p = RTL_PRESETS.find((x) => x.id === sel.value);
    if (p) editor.value = p.code;
  });

  let worker = null;
  let reqId = 0;
  let lastNetlist = null;
  let lastSim = null;

  const runDigitalSim = () => {
    if (!lastNetlist || !waveCanvas) return;
    lastSim = simulateGateNetlist(lastNetlist, 16);
    drawDigitalWaves(waveCanvas, lastSim);
  };

  if (simBtn) {
    simBtn.disabled = true;
    simBtn.addEventListener('click', () => {
      runDigitalSim();
      status.textContent = `Simulated 16 cycles on ${lastNetlist.name} gates`;
      status.className = 'badge ok';
    });
  }
  window.addEventListener('resize', () => {
    if (lastSim && waveCanvas) drawDigitalWaves(waveCanvas, lastSim);
  });

  btn.addEventListener('click', () => {
    if (!worker) worker = new Worker('./yosys-worker.js', { type: 'module' });
    const topMatch = editor.value.match(/module\s+([A-Za-z0-9_]+)/);
    const top = topMatch ? topMatch[1] : 'top';
    btn.disabled = true;
    if (simBtn) simBtn.disabled = true;
    status.textContent = 'Synthesizing with @yowasp/yosys WASM…';
    status.className = 'badge';
    const id = ++reqId;
    worker.onmessage = (ev) => {
      if (ev.data.id !== id) return;
      btn.disabled = false;
      logBox.textContent = ev.data.log || '';
      if (ev.data.ok && ev.data.stats) {
        const s = ev.data.stats;
        lastNetlist = ev.data.netlist || null;
        if (simBtn) simBtn.disabled = !lastNetlist;
        status.textContent = `Synthesized in ${(ev.data.elapsedMs / 1000).toFixed(2)} s`;
        status.className = 'badge ok';
        const topCells = Object.entries(s.cellCounts).sort((a, b) => b[1] - a[1]).slice(0, 6);
        statsBox.innerHTML = `
          <div class="metric-card"><div class="k">Total Gates/Cells</div><div class="v">${s.totalCells}</div><div class="s">${s.module}</div></div>
          <div class="metric-card"><div class="k">Flip-Flops</div><div class="v">${s.flipFlops}</div><div class="s">Sequential</div></div>
          <div class="metric-card"><div class="k">Nets</div><div class="v">${s.nets}</div><div class="s">${s.ports} ports</div></div>
          <div class="metric-card"><div class="k">Top Cell Types</div><div class="v" style="font-size:0.86rem;font-family:var(--mono);font-weight:600;">${topCells.map(([k, v]) => `${k}: ${v}`).join(' · ')}</div></div>
        `;
        if (lastNetlist) runDigitalSim();
      } else {
        lastNetlist = null;
        status.textContent = `Failed (${(ev.data.elapsedMs / 1000).toFixed(2)} s)`;
        status.className = 'badge err';
      }
    };
    worker.postMessage({ id, type: 'synth', verilog: editor.value, top });
  });
}

initPhysicsLab();
initEmLab();
initYosysLab();
