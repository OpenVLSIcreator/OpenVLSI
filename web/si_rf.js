// Interactive Signal Integrity Lab: 2-UI Eye Diagram, TDR Step Reflection, and Clickable Smith Chart.

export function initSiRfLab() {
  const cEye = document.getElementById('si-eye-canvas');
  const cTdr = document.getElementById('si-tdr-canvas');
  const cSmith = document.getElementById('si-smith-canvas');
  if (!cEye || !cTdr || !cSmith) return;

  const sRate = document.getElementById('si-rate');
  const sTau = document.getElementById('si-tau');
  const sXtalk = document.getElementById('si-xtalk');
  const sZl = document.getElementById('si-zl');
  const sXl = document.getElementById('si-xl');
  const metrics = document.getElementById('si-metrics');

  const prep = (c, h) => {
    const dpr = window.devicePixelRatio || 1;
    const w = Math.max(260, Math.round(c.getBoundingClientRect().width || 360));
    c.width = w * dpr; c.height = h * dpr;
    const ctx = c.getContext('2d'); ctx.scale(dpr, dpr); ctx.clearRect(0, 0, w, h);
    return { ctx, w, h };
  };

  const render = () => {
    const rateGbps = Number(sRate.value);
    const tauPs = Number(sTau.value);
    const xtalk = Number(sXtalk.value);
    const zl = Number(sZl.value);
    const xl = Number(sXl.value);
    document.getElementById('si-rate-val').textContent = `${rateGbps.toFixed(1)} Gbps`;
    document.getElementById('si-tau-val').textContent = `${tauPs} ps`;
    document.getElementById('si-xtalk-val').textContent = `${(xtalk * 100).toFixed(0)}%`;
    document.getElementById('si-zl-val').textContent = `${zl} Ω`;
    document.getElementById('si-xl-val').textContent = `${xl >= 0 ? '+' : ''}${xl} Ω`;

    const uiPs = 1000 / rateGbps;
    // PRBS-63 style bit sequence filtered through first-order RC channel
    const bits = [];
    let lfsr = 0x2b;
    for (let i = 0; i < 63; i++) {
      bits.push(lfsr & 1);
      const fb = ((lfsr >> 5) ^ (lfsr >> 4)) & 1;
      lfsr = ((lfsr << 1) | fb) & 0x3f;
    }
    const sPerUi = 20;
    const dt = uiPs / sPerUi;
    const alpha = Math.exp(-dt / Math.max(tauPs, 1));
    // The neighbour sends bits of its own, three tenths of a bit later: what it couples is how steeply they change
    const wave = [], spread = 1 - alpha;
    let y = 0, z = 0;
    for (let i = 0; i < bits.length * sPerUi; i++) {
      const beside = bits[(Math.floor((i - 6) / sPerUi) + 29 + 63) % 63], was = z;
      y += spread * (bits[Math.floor(i / sPerUi)] - y);
      z += spread * (beside - z);
      wave.push(y + xtalk * (z - was) / spread);
    }

    // The receiver's clock is in the wave's edges: it looks half a bit after their mean
    let c = 0, s = 0;
    for (let i = 4 * sPerUi; i < wave.length; i++) if ((wave[i - 1] < 0.5) !== (wave[i] < 0.5)) { const at = 2 * Math.PI * (i - 1 + (0.5 - wave[i - 1]) / (wave[i] - wave[i - 1])) / sPerUi; c += Math.cos(at); s += Math.sin(at); }
    const clock = Math.round((Math.atan2(s, c) / (2 * Math.PI) + 1) % 1 * sPerUi);
    let low = -Infinity, high = Infinity;
    for (let i = 4 * sPerUi + clock + sPerUi / 2; i < wave.length; i += sPerUi) if (wave[i] >= 0.5) high = Math.min(high, wave[i]); else low = Math.max(low, wave[i]);
    const eyeH = Number.isFinite(high - low) ? high - low : 0;

    // Smith / Gamma math (Z0 = 50 ohm)
    const z0 = 50;
    const zr = zl / z0, zi = xl / z0;
    const dr = zr + 1, di = zi;
    const denom = dr * dr + di * di;
    const gr = ((zr - 1) * dr + zi * di) / denom;
    const gi = (zi * dr - (zr - 1) * di) / denom;
    const gMag = Math.min(0.9999, Math.hypot(gr, gi));
    const vswr = (1 + gMag) / (1 - gMag);
    const s11Db = 20 * Math.log10(Math.max(gMag, 1e-4));

    metrics.innerHTML = `
      <div class="metric-card"><div class="k">Eye Opening</div><div class="v">${(eyeH * 100).toFixed(0)}%</div><div class="s">UI = ${uiPs.toFixed(0)} ps</div></div>
      <div class="metric-card"><div class="k">Reflection |Γ|</div><div class="v">${gMag.toFixed(3)}</div><div class="s">VSWR = ${vswr.toFixed(2)}:1</div></div>
      <div class="metric-card"><div class="k">Return Loss (S11)</div><div class="v">${s11Db.toFixed(1)} dB</div><div class="s">Z0 = 50 Ω</div></div>
      <div class="metric-card"><div class="k">Normalized z</div><div class="v">${zr.toFixed(2)}${zi >= 0 ? '+' : ''}${zi.toFixed(2)}j</div><div class="s">Load impedance</div></div>
    `;

    // 1. Eye Diagram (2 UI)
    {
      const { ctx, w, h } = prep(cEye, 220);
      ctx.fillStyle = '#080c15'; ctx.fillRect(0, 0, w, h);
      ctx.strokeStyle = '#1f2b42';
      ctx.beginPath(); ctx.moveTo(0, h / 2); ctx.lineTo(w, h / 2); ctx.moveTo(w / 2, 0); ctx.lineTo(w / 2, h); ctx.stroke();
      ctx.strokeStyle = 'rgba(76,201,240,0.42)';
      ctx.lineWidth = 1.5;
      for (let b = 3; b < bits.length - 3; b++) {
        ctx.beginPath();
        for (let k = 0; k <= 2 * sPerUi; k++) {
          const x = (k / (2 * sPerUi)) * (w - 20) + 10;
          const v = wave[b * sPerUi + clock + k];
          const py = h - 22 - v * (h - 44);
          if (k === 0) ctx.moveTo(x, py); else ctx.lineTo(x, py);
        }
        ctx.stroke();
      }
      ctx.fillStyle = '#93a4bd'; ctx.font = '10px ui-monospace, monospace';
      ctx.fillText('0 UI', 10, h - 6); ctx.fillText('1 UI', w / 2 - 12, h - 6); ctx.fillText('2 UI', w - 34, h - 6);
    }

    // 2. TDR Step Reflection
    {
      const { ctx, w, h } = prep(cTdr, 220);
      ctx.fillStyle = '#080c15'; ctx.fillRect(0, 0, w, h);
      ctx.strokeStyle = '#1f2b42';
      for (let i = 1; i < 4; i++) { const gy = (h * i) / 4; ctx.beginPath(); ctx.moveTo(0, gy); ctx.lineTo(w, gy); ctx.stroke(); }
      ctx.strokeStyle = '#2dd4bf'; ctx.lineWidth = 2.2;
      ctx.beginPath();
      for (let k = 0; k <= 120; k++) {
        const tNs = (k / 120) * 6;
        const inc = 0.5 * (1 + Math.tanh((tNs - 0.6) / 0.12));
        const refl = 0.5 * gr * (1 + Math.tanh((tNs - 3.2) / 0.15));
        const v = inc + refl;
        const x = (k / 120) * (w - 24) + 12;
        const py = h - 22 - (v / 1.25) * (h - 44);
        if (k === 0) ctx.moveTo(x, py); else ctx.lineTo(x, py);
      }
      ctx.stroke();
      ctx.fillStyle = '#93a4bd'; ctx.font = '10px ui-monospace, monospace';
      ctx.fillText('Incident (0.5V)', 14, 16);
      ctx.fillText(`Reflected Γ=${gr.toFixed(2)}`, w * 0.52, 16);
    }

    // 3. Smith Chart
    {
      const { ctx, w, h } = prep(cSmith, 220);
      const cx = w / 2, cy = h / 2, R = Math.min(w, h) * 0.42;
      ctx.fillStyle = '#080c15'; ctx.fillRect(0, 0, w, h);
      ctx.strokeStyle = '#2a3954'; ctx.lineWidth = 1.2;
      ctx.beginPath(); ctx.arc(cx, cy, R, 0, Math.PI * 2); ctx.stroke();
      // Constant resistance circles (r = 0.5, 1, 2)
      [0.5, 1, 2].forEach((rc) => {
        const cr = R / (1 + rc);
        ctx.beginPath(); ctx.arc(cx + (rc / (1 + rc)) * R, cy, cr, 0, Math.PI * 2); ctx.stroke();
      });
      // Horizontal real axis + reactance arcs
      ctx.beginPath(); ctx.moveTo(cx - R, cy); ctx.lineTo(cx + R, cy); ctx.stroke();
      // VSWR circle
      ctx.strokeStyle = 'rgba(247,127,0,0.45)'; ctx.setLineDash([4, 3]);
      ctx.beginPath(); ctx.arc(cx, cy, gMag * R, 0, Math.PI * 2); ctx.stroke();
      ctx.setLineDash([]);
      // Load dot
      const px = cx + gr * R, py = cy - gi * R;
      ctx.fillStyle = '#f77f00';
      ctx.beginPath(); ctx.arc(px, py, 6, 0, Math.PI * 2); ctx.fill();
      ctx.fillStyle = '#e6edf7'; ctx.font = '10px ui-monospace, monospace';
      ctx.fillText('Click to set ZL', 10, 16);
    }
  };

  cSmith.style.cursor = 'crosshair';
  cSmith.addEventListener('click', (e) => {
    const r = cSmith.getBoundingClientRect();
    const R = Math.min(r.width, r.height) * 0.42;
    const gr = ((e.clientX - r.left) - r.width / 2) / R;
    const gi = -((e.clientY - r.top) - r.height / 2) / R;
    if (Math.hypot(gr, gi) >= 0.96) return;
    const d = (1 - gr) * (1 - gr) + gi * gi;
    const zr = (1 - gr * gr - gi * gi) / d;
    const zi = (2 * gi) / d;
    sZl.value = Math.max(5, Math.min(250, Math.round(zr * 50)));
    sXl.value = Math.max(-150, Math.min(150, Math.round(zi * 50)));
    render();
  });

  [sRate, sTau, sXtalk, sZl, sXl].forEach((el) => el.addEventListener('input', render));
  window.addEventListener('resize', render);
  render();
}
