// A layout to sketch: rectangles on nine of SkyWater 130's layers, their least widths and spacings checked, resistance and capacitance guessed from their sizes, and a GDSII file.

const LAYERS = [
  { id: 'nwell', gds: 64, dt: 20, color: 'rgba(100,116,139,0.28)', stroke: '#64748b', minW: 0.84, minS: 1.27, rs: 0, cArea: 0, cFringe: 0 },
  { id: 'diff',  gds: 65, dt: 20, color: 'rgba(34,197,94,0.38)',   stroke: '#22c55e', minW: 0.15, minS: 0.27, rs: 120, cArea: 0.8, cFringe: 0.3 },
  { id: 'poly',  gds: 66, dt: 20, color: 'rgba(244,63,94,0.55)',   stroke: '#fb7185', minW: 0.15, minS: 0.21, rs: 48,  cArea: 0.12, cFringe: 0.06 },
  { id: 'li1',   gds: 67, dt: 20, color: 'rgba(167,139,250,0.52)', stroke: '#a78bfa', minW: 0.17, minS: 0.17, rs: 12.8, cArea: 0.06, cFringe: 0.04 },
  { id: 'met1',  gds: 68, dt: 20, color: 'rgba(76,201,240,0.55)',  stroke: '#4cc9f0', minW: 0.14, minS: 0.14, rs: 0.125, cArea: 0.036, cFringe: 0.045 },
  { id: 'via1',  gds: 68, dt: 44, color: 'rgba(253,224,71,0.85)',  stroke: '#eab308', minW: 0.15, minS: 0.17, rs: 4.5, cArea: 0, cFringe: 0 },
  { id: 'met2',  gds: 69, dt: 20, color: 'rgba(45,212,191,0.55)',  stroke: '#2dd4bf', minW: 0.14, minS: 0.14, rs: 0.125, cArea: 0.025, cFringe: 0.038 },
  { id: 'met3',  gds: 70, dt: 20, color: 'rgba(96,165,250,0.52)',  stroke: '#60a5fa', minW: 0.30, minS: 0.30, rs: 0.047, cArea: 0.017, cFringe: 0.030 },
  { id: 'met5',  gds: 72, dt: 20, color: 'rgba(249,115,22,0.45)',  stroke: '#fb923c', minW: 1.60, minS: 1.60, rs: 0.029, cArea: 0.010, cFringe: 0.020, forbiddenTT: true },
];

const STARTER_SHAPES = [
  { id: 1, layer: 'nwell', x0: 0.4, y0: 2.2, x1: 4.6, y1: 4.4, net: 'vdd' },
  { id: 2, layer: 'diff',  x0: 1.1, y0: 2.7, x1: 3.9, y1: 3.9, net: 'vdd' },
  { id: 3, layer: 'diff',  x0: 1.3, y0: 0.7, x1: 3.7, y1: 1.6, net: '0' },
  { id: 4, layer: 'poly',  x0: 2.35, y0: 0.45, x1: 2.65, y1: 4.15, net: 'in' },
  { id: 5, layer: 'met1',  x0: 0.4, y0: 4.05, x1: 4.6, y1: 4.45, net: 'vdd' },
  { id: 6, layer: 'met1',  x0: 0.4, y0: 0.15, x1: 4.6, y1: 0.55, net: '0' },
  { id: 7, layer: 'li1',   x0: 1.4, y0: 3.0, x1: 1.75, y1: 4.25, net: 'vdd' },
  { id: 8, layer: 'li1',   x0: 1.5, y0: 0.35, x1: 1.85, y1: 1.3, net: '0' },
  { id: 9, layer: 'met1',  x0: 3.1, y0: 0.9, x1: 3.45, y1: 3.7, net: 'out' },
  { id: 10, layer: 'via1', x0: 3.18, y0: 2.1, x1: 3.38, y1: 2.3, net: 'out' },
  { id: 11, layer: 'met2', x0: 3.1, y0: 2.0, x1: 4.65, y1: 2.4, net: 'out' },
];

// Minimal spec-compliant binary GDSII streamout writer (1 nm DBU, 1 um user unit).
function exportGdsBinary(shapes, cellName = 'OPENVLSI_WEB') {
  const recs = [];
  const pushRec = (recType, dataType, payloadBytes = []) => {
    const len = 4 + payloadBytes.length;
    const buf = new Uint8Array(len);
    const dv = new DataView(buf.buffer);
    dv.setUint16(0, len, false);
    buf[2] = recType;
    buf[3] = dataType;
    buf.set(payloadBytes, 4);
    recs.push(buf);
  };
  const i16Bytes = (arr) => {
    const b = new Uint8Array(arr.length * 2);
    const dv = new DataView(b.buffer);
    arr.forEach((v, i) => dv.setInt16(i * 2, v, false));
    return b;
  };
  const i32Bytes = (arr) => {
    const b = new Uint8Array(arr.length * 4);
    const dv = new DataView(b.buffer);
    arr.forEach((v, i) => dv.setInt32(i * 4, v, false));
    return b;
  };
  const strBytes = (s) => {
    const pad = s.length % 2 === 1 ? s + '\0' : s;
    return Uint8Array.from(pad, (ch) => ch.charCodeAt(0));
  };
  // Excess-64 IBM floating point for UNITS (1e-3, 1e-9)
  const real8 = (val) => {
    const b = new Uint8Array(8);
    if (val === 0) return b;
    let sign = 0;
    if (val < 0) { sign = 0x80; val = -val; }
    let exp = 64;
    while (val >= 1) { val /= 16; exp++; }
    while (val < 1 / 16) { val *= 16; exp--; }
    b[0] = sign | (exp & 0x7f);
    for (let i = 1; i < 8; i++) {
      val *= 256;
      const d = Math.floor(val);
      b[i] = d & 0xff;
      val -= d;
    }
    return b;
  };

  pushRec(0x00, 0x02, i16Bytes([600])); // HEADER v6.0
  pushRec(0x01, 0x02, i16Bytes([2026, 12, 30, 0, 0, 0, 2026, 12, 30, 0, 0, 0])); // BGNLIB
  pushRec(0x02, 0x06, strBytes('OPENVLSI_LIB')); // LIBNAME
  const units = new Uint8Array(16);
  units.set(real8(1e-3), 0);
  units.set(real8(1e-9), 8);
  pushRec(0x03, 0x05, units); // UNITS
  pushRec(0x05, 0x02, i16Bytes([2026, 12, 30, 0, 0, 0, 2026, 12, 30, 0, 0, 0])); // BGNSTR
  pushRec(0x06, 0x06, strBytes(cellName.toUpperCase())); // STRNAME

  for (const s of shapes) {
    const meta = LAYERS.find((l) => l.id === s.layer);
    if (!meta) continue;
    const x0 = Math.round(Math.min(s.x0, s.x1) * 1000);
    const y0 = Math.round(Math.min(s.y0, s.y1) * 1000);
    const x1 = Math.round(Math.max(s.x0, s.x1) * 1000);
    const y1 = Math.round(Math.max(s.y0, s.y1) * 1000);
    pushRec(0x08, 0x00); // BOUNDARY
    pushRec(0x0d, 0x02, i16Bytes([meta.gds])); // LAYER
    pushRec(0x0e, 0x02, i16Bytes([meta.dt]));  // DATATYPE
    pushRec(0x10, 0x03, i32Bytes([x0, y0, x1, y0, x1, y1, x0, y1, x0, y0])); // XY
    pushRec(0x11, 0x00); // ENDEL
  }
  pushRec(0x07, 0x00); // ENDSTR
  pushRec(0x04, 0x00); // ENDLIB

  const total = recs.reduce((a, b) => a + b.length, 0);
  const out = new Uint8Array(total);
  let off = 0;
  for (const r of recs) { out.set(r, off); off += r.length; }
  return out;
}

export function initLayoutLab() {
  const canvas = document.getElementById('lay-canvas');
  const layerList = document.getElementById('lay-layers');
  const drcList = document.getElementById('lay-drc-list');
  const drcBadge = document.getElementById('lay-drc-badge');
  const pexPre = document.getElementById('lay-pex');
  const gdsBtn = document.getElementById('lay-gds-btn');
  const resetBtn = document.getElementById('lay-reset-btn');
  const badBtn = document.getElementById('lay-inject-drc');
  const delBtn = document.getElementById('lay-del-btn');
  if (!canvas || !layerList) return;

  let shapes = STARTER_SHAPES.map((s) => ({ ...s }));
  let nextId = 20;
  let activeLayer = 'met1';
  let visible = new Set(LAYERS.map((l) => l.id));
  let selectedId = null;
  let highlightBox = null;
  let drawStart = null;
  let drawCur = null;

  const WORLD_W = 5.4;
  const WORLD_H = 4.8;

  const toWorld = (e) => {
    const r = canvas.getBoundingClientRect();
    const x = ((e.clientX - r.left) / r.width) * WORLD_W;
    const y = (1 - (e.clientY - r.top) / r.height) * WORLD_H;
    return [Math.round(x / 0.05) * 0.05, Math.round(y / 0.05) * 0.05];
  };

  const runDrc = () => {
    const viols = [];
    for (const s of shapes) {
      const m = LAYERS.find((l) => l.id === s.layer);
      if (!m) continue;
      if (m.forbiddenTT) {
        viols.push({ rule: 'TT_NO_MET5', msg: `${s.layer} is forbidden on Tiny Tapeout sky130 1x1`, box: s, sid: s.id });
      }
      const w = Math.abs(s.x1 - s.x0);
      const h = Math.abs(s.y1 - s.y0);
      if (Math.min(w, h) + 1e-6 < m.minW) {
        viols.push({ rule: `${s.layer.toUpperCase()}.W.1`, msg: `Min width ${m.minW} µm (got ${Math.min(w, h).toFixed(2)} µm)`, box: s, sid: s.id });
      }
    }
    for (let i = 0; i < shapes.length; i++) {
      for (let j = i + 1; j < shapes.length; j++) {
        const a = shapes[i], b = shapes[j];
        if (a.layer !== b.layer || a.net === b.net) continue;
        const m = LAYERS.find((l) => l.id === a.layer);
        if (!m) continue;
        const dx = Math.max(0, Math.max(a.x0, b.x0) - Math.min(a.x1, b.x1));
        const dy = Math.max(0, Math.max(a.y0, b.y0) - Math.min(a.y1, b.y1));
        const dist = Math.hypot(dx, dy);
        if (dist > 0 && dist + 1e-6 < m.minS) {
          viols.push({
            rule: `${a.layer.toUpperCase()}.S.1`,
            msg: `Spacing ${dist.toFixed(2)} µm < min ${m.minS} µm (${a.net} vs ${b.net})`,
            box: { x0: Math.min(a.x0, b.x0), y0: Math.min(a.y0, b.y0), x1: Math.max(a.x1, b.x1), y1: Math.max(a.y1, b.y1) },
            sid: a.id,
          });
        }
      }
    }
    return viols;
  };

  const runPex = () => {
    const nets = {};
    for (const s of shapes) {
      if (!s.net || s.net === '0') continue;
      const m = LAYERS.find((l) => l.id === s.layer);
      if (!m || (m.cArea === 0 && m.rs === 0)) continue;
      const w = Math.abs(s.x1 - s.x0);
      const h = Math.abs(s.y1 - s.y0);
      const area = w * h;
      const perim = 2 * (w + h);
      const cur = (nets[s.net] ||= { rOhm: 0, cFf: 0 });
      cur.cFf += area * m.cArea + perim * m.cFringe;
      cur.rOhm += m.rs * (Math.max(w, h) / Math.max(Math.min(w, h), 0.05));
    }
    const lines = ['* A guess of R and C from the shapes\' sizes (not an extraction)'];
    for (const [net, v] of Object.entries(nets)) {
      lines.push(`R_pex_${net} ${net} ${net}_p ${v.rOhm.toFixed(2)}`);
      lines.push(`C_pex_${net} ${net}_p 0 ${v.cFf.toFixed(2)}f`);
    }
    return lines.join('\n');
  };

  const renderLayers = () => {
    layerList.replaceChildren();
    for (const l of LAYERS) {
      const row = document.createElement('button');
      row.type = 'button';
      row.className = 'layer-chip' + (activeLayer === l.id ? ' active' : '');
      row.innerHTML = `<span class="swatch" style="background:${l.stroke}"></span><span>${l.id}</span><small>${l.gds}/${l.dt}</small>`;
      row.addEventListener('click', () => { activeLayer = l.id; visible.add(l.id); renderLayers(); renderCanvas(); });
      layerList.appendChild(row);
    }
  };

  const renderCanvas = (viols = null) => {
    const dpr = window.devicePixelRatio || 1;
    const rect = canvas.getBoundingClientRect();
    const w = Math.max(300, Math.round(rect.width || 620));
    const h = 340;
    canvas.width = w * dpr;
    canvas.height = h * dpr;
    const ctx = canvas.getContext('2d');
    ctx.scale(dpr, dpr);
    ctx.fillStyle = '#080c15';
    ctx.fillRect(0, 0, w, h);

    const sx = (x) => (x / WORLD_W) * w;
    const sy = (y) => (1 - y / WORLD_H) * h;

    // 0.2 um grid
    ctx.strokeStyle = '#141d2e';
    ctx.lineWidth = 1;
    for (let x = 0; x <= WORLD_W; x += 0.2) { ctx.beginPath(); ctx.moveTo(sx(x), 0); ctx.lineTo(sx(x), h); ctx.stroke(); }
    for (let y = 0; y <= WORLD_H; y += 0.2) { ctx.beginPath(); ctx.moveTo(0, sy(y)); ctx.lineTo(w, sy(y)); ctx.stroke(); }

    for (const l of LAYERS) {
      if (!visible.has(l.id)) continue;
      for (const s of shapes) {
        if (s.layer !== l.id) continue;
        const x = sx(Math.min(s.x0, s.x1));
        const y = sy(Math.max(s.y0, s.y1));
        const rw = sx(Math.max(s.x0, s.x1)) - x;
        const rh = sy(Math.min(s.y0, s.y1)) - y;
        ctx.fillStyle = l.color;
        ctx.fillRect(x, y, rw, rh);
        ctx.strokeStyle = s.id === selectedId ? '#ffffff' : l.stroke;
        ctx.lineWidth = s.id === selectedId ? 2.2 : 1.1;
        ctx.strokeRect(x, y, rw, rh);
      }
    }

    if (drawStart && drawCur) {
      const m = LAYERS.find((l) => l.id === activeLayer);
      ctx.fillStyle = m ? m.color : 'rgba(255,255,255,0.2)';
      ctx.strokeStyle = '#fff';
      ctx.setLineDash([4, 3]);
      const x = sx(Math.min(drawStart[0], drawCur[0]));
      const y = sy(Math.max(drawStart[1], drawCur[1]));
      const rw = Math.abs(sx(drawCur[0]) - sx(drawStart[0]));
      const rh = Math.abs(sy(drawCur[1]) - sy(drawStart[1]));
      ctx.fillRect(x, y, rw, rh);
      ctx.strokeRect(x, y, rw, rh);
      ctx.setLineDash([]);
    }

    const vList = viols || runDrc();
    for (const v of vList) {
      const b = v.box;
      ctx.strokeStyle = '#fb7185';
      ctx.lineWidth = 2.4;
      ctx.strokeRect(sx(Math.min(b.x0, b.x1)) - 2, sy(Math.max(b.y0, b.y1)) - 2,
        Math.max(6, Math.abs(sx(b.x1) - sx(b.x0)) + 4), Math.max(6, Math.abs(sy(b.y1) - sy(b.y0)) + 4));
    }
    if (highlightBox) {
      ctx.strokeStyle = '#fde047';
      ctx.lineWidth = 3;
      ctx.strokeRect(sx(highlightBox.x0) - 4, sy(highlightBox.y1) - 4,
        Math.abs(sx(highlightBox.x1) - sx(highlightBox.x0)) + 8, Math.abs(sy(highlightBox.y1) - sy(highlightBox.y0)) + 8);
    }
  };

  const renderAll = () => {
    const viols = runDrc();
    renderCanvas(viols);
    drcBadge.textContent = viols.length === 0 ? 'Widths and spacings fine' : `${viols.length} ${viols.length === 1 ? 'rule' : 'rules'} broken`;
    drcBadge.className = viols.length === 0 ? 'badge ok' : 'badge err';
    drcList.replaceChildren();
    if (viols.length === 0) {
      const li = document.createElement('li');
      li.className = 'muted';
      li.textContent = 'No width or spacing is too small, and met5 is empty. These are two kinds of SkyWater\'s rules, of some hundreds: the Studio runs the foundry\'s whole deck.';
      drcList.appendChild(li);
    } else {
      for (const v of viols) {
        const li = document.createElement('li');
        const b = document.createElement('button');
        b.type = 'button';
        b.className = 'drc-item';
        b.textContent = `${v.rule}: ${v.msg}`;
        b.addEventListener('click', () => { selectedId = v.sid; highlightBox = v.box; renderCanvas(viols); });
        li.appendChild(b);
        drcList.appendChild(li);
      }
    }
    pexPre.textContent = runPex();
  };

  canvas.addEventListener('pointerdown', (e) => {
    const [wx, wy] = toWorld(e);
    drawStart = [wx, wy];
    drawCur = [wx, wy];
    canvas.setPointerCapture(e.pointerId);
  });
  canvas.addEventListener('pointermove', (e) => {
    if (!drawStart) return;
    drawCur = toWorld(e);
    renderCanvas();
  });
  canvas.addEventListener('pointerup', (e) => {
    if (!drawStart) return;
    const [wx, wy] = toWorld(e);
    const w = Math.abs(wx - drawStart[0]);
    const h = Math.abs(wy - drawStart[1]);
    if (w < 0.04 && h < 0.04) {
      // Click to select topmost matching shape
      const hit = [...shapes].reverse().find((s) => wx >= Math.min(s.x0, s.x1) && wx <= Math.max(s.x0, s.x1) && wy >= Math.min(s.y0, s.y1) && wy <= Math.max(s.y0, s.y1));
      selectedId = hit ? hit.id : null;
      highlightBox = null;
    } else {
      shapes.push({
        id: nextId++, layer: activeLayer,
        x0: Math.min(drawStart[0], wx), y0: Math.min(drawStart[1], wy),
        x1: Math.max(drawStart[0], wx), y1: Math.max(drawStart[1], wy),
        net: `n${nextId}`,
      });
      selectedId = nextId - 1;
    }
    drawStart = null; drawCur = null;
    renderAll();
  });

  delBtn.addEventListener('click', () => {
    if (selectedId == null) return;
    shapes = shapes.filter((s) => s.id !== selectedId);
    selectedId = null; highlightBox = null;
    renderAll();
  });
  resetBtn.addEventListener('click', () => {
    shapes = STARTER_SHAPES.map((s) => ({ ...s }));
    selectedId = null; highlightBox = null;
    renderAll();
  });
  badBtn.addEventListener('click', () => {
    shapes.push({ id: nextId++, layer: 'met1', x0: 3.5, y0: 1.5, x1: 3.55, y1: 2.3, net: 'bad_net' });
    shapes.push({ id: nextId++, layer: 'met5', x0: 0.6, y0: 1.8, x1: 2.2, y1: 3.4, net: 'illegal_m5' });
    renderAll();
  });
  gdsBtn.addEventListener('click', () => {
    const bytes = exportGdsBinary(shapes, 'OPENVLSI_INV');
    const blob = new Blob([bytes], { type: 'application/octet-stream' });
    const a = document.createElement('a');
    a.href = URL.createObjectURL(blob);
    a.download = 'openvlsi_inv.gds';
    a.click();
    setTimeout(() => URL.revokeObjectURL(a.href), 5000);
  });

  renderLayers();
  renderAll();
  window.addEventListener('resize', () => renderCanvas());
}
