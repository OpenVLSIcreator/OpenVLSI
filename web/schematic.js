// A schematic drawn, checked as it is drawn, and turned into the netlist TreeSPICE runs. A pin is on a net by name; net 0 is ground.

const SCH_PRESETS = {
  rc_lpf: {
    label: 'RC Low-Pass Filter (.ac)',
    analysis: '.ac dec 20 1k 100meg',
    mode: 'ac',
    comps: [
      { id: 'V1', type: 'V', x: 120, y: 200, val: 'DC 0 AC 1', pins: { p: 'in', n: '0' } },
      { id: 'R1', type: 'R', x: 270, y: 120, val: '1k', pins: { a: 'in', b: 'out' } },
      { id: 'C1', type: 'C', x: 420, y: 200, val: '100p', pins: { a: 'out', b: '0' } },
    ],
  },
  rectifier: {
    label: 'Diode Half-Wave Rectifier (.tran)',
    analysis: '.tran 10n 5u',
    mode: 'tran',
    comps: [
      { id: 'V1', type: 'V', x: 100, y: 200, val: 'SIN(0 2 1meg)', pins: { p: 'in', n: '0' } },
      { id: 'D1', type: 'D', x: 230, y: 120, val: 'dmod', pins: { a: 'in', k: 'out' } },
      { id: 'R1', type: 'R', x: 360, y: 200, val: '1k', pins: { a: 'out', b: '0' } },
      { id: 'C1', type: 'C', x: 480, y: 200, val: '5n', pins: { a: 'out', b: '0' } },
    ],
  },
  cmos_inv: {
    label: 'CMOS Inverter (.tran)',
    analysis: '.tran 20p 6n',
    mode: 'tran',
    comps: [
      { id: 'VDD', type: 'V', x: 80, y: 200, val: 'DC 1.8', pins: { p: 'vdd', n: '0' } },
      { id: 'VIN', type: 'V', x: 190, y: 230, val: 'PULSE(0 1.8 0.5n 80p 80p 2n 4n)', pins: { p: 'in', n: '0' } },
      { id: 'MP1', type: 'PMOS', x: 330, y: 110, val: 'w=2u l=0.25u', pins: { d: 'out', g: 'in', s: 'vdd', b: 'vdd' } },
      { id: 'MN1', type: 'NMOS', x: 330, y: 220, val: 'w=1u l=0.25u', pins: { d: 'out', g: 'in', s: '0', b: '0' } },
      { id: 'CL', type: 'C', x: 470, y: 210, val: '30f', pins: { a: 'out', b: '0' } },
    ],
  },
  cs_amp: {
    label: 'NMOS Common-Source Amp (.ac)',
    analysis: '.ac dec 20 1k 10g',
    mode: 'ac',
    comps: [
      { id: 'VDD', type: 'V', x: 80, y: 200, val: 'DC 1.8', pins: { p: 'vdd', n: '0' } },
      { id: 'VG', type: 'V', x: 190, y: 250, val: 'DC 0.75 AC 1', pins: { p: 'in', n: '0' } },
      { id: 'RD', type: 'R', x: 340, y: 90, val: '2k', pins: { a: 'vdd', b: 'out' } },
      { id: 'M1', type: 'NMOS', x: 330, y: 200, val: 'w=8u l=0.5u', pins: { d: 'out', g: 'in', s: '0', b: '0' } },
      { id: 'CL', type: 'C', x: 460, y: 200, val: '100f', pins: { a: 'out', b: '0' } },
    ],
  },
};

// Each part lying down, its first pin at the left; the transistors standing, drain or source up
const SYMBOLS = {
  R: 'M-30 0H-18l3-8 6 16 6-16 6 16 6-16 6 16 3-8H30',
  C: 'M-30 0H-4M-4-11V11M4-11V11M4 0H30',
  L: 'M-30 0H-20a5 5 0 0 1 10 0a5 5 0 0 1 10 0a5 5 0 0 1 10 0a5 5 0 0 1 10 0H30',
  V: 'M-30 0H-15a15 15 0 0 1 30 0a15 15 0 0 1-30 0M15 0H30M-11 0h6M-8-3v6M8-3v6',
  D: 'M-30 0H-8M-8-9V9L8 0ZM8-9V9M8 0H30',
  NMOS: 'M-30 0H-8M-8-12V12M-3-14V14M-3-10H10V-30M-3 10H10V30M3 6l6 4-6 4',
  PMOS: 'M-30 0H-14a3 3 0 0 1 6 0a3 3 0 0 1-6 0M-8-12V12M-3-14V14M-3-10H10V-30M-3 10H10V30M5-14l-6 4 6 4',
};
const PIN_NAMES = { NMOS: { d: 'drain', g: 'gate', s: 'source', b: 'body' }, D: { a: 'anode', k: 'cathode' }, V: { p: '+ end', n: '- end' }, R: { a: 'one end', b: 'other end' } };
const isMos = (c) => c.type === 'NMOS' || c.type === 'PMOS';
const isSupply = (net) => /^v(dd|cc)/i.test(net);
// A part with an end on a supply or on ground stands up, and so does a source
const stands = (c) => !isMos(c) && (c.type === 'V' || Object.values(c.pins).some((n) => n === '0' || isSupply(n)));
// Where its pins are: [pin, net, x, y]
function pinsOf(c) {
  const [n1, n2] = Object.keys(c.pins);
  const places = !isMos(c) ? (stands(c) ? [[n1, 0, -30], [n2, 0, 30]] : [[n1, -30, 0], [n2, 30, 0]])
    : [['d', 10, c.type === 'NMOS' ? -30 : 30], ['g', -30, 0], ['s', 10, c.type === 'NMOS' ? 30 : -30], ...(c.pins.b !== c.pins.s ? [['b', 30, 0]] : [])];
  return places.map(([pin, x, y]) => [pin, String(c.pins[pin] || '').trim(), c.x + x, c.y + y]);
}

export function initSchematicLab() {
  const svg = document.getElementById('sch-canvas');
  const presetSel = document.getElementById('sch-preset');
  const analysisInput = document.getElementById('sch-analysis');
  const inspector = document.getElementById('sch-inspector');
  const netlistPre = document.getElementById('sch-netlist');
  const ercBox = document.getElementById('sch-erc');
  const simBtn = document.getElementById('sch-sim-btn');
  const delBtn = document.getElementById('sch-del-btn');
  if (!svg || !presetSel) return;

  let comps = [];
  let selectedId = null;
  let mode = 'ac';
  let dragging = null;

  for (const [k, p] of Object.entries(SCH_PRESETS)) {
    const o = document.createElement('option');
    o.value = k;
    o.textContent = p.label;
    presetSel.appendChild(o);
  }

  const loadPreset = (key) => {
    const p = SCH_PRESETS[key] || SCH_PRESETS.rc_lpf;
    comps = p.comps.map((c) => ({ ...c, pins: { ...c.pins } }));
    analysisInput.value = p.analysis;
    mode = p.mode;
    selectedId = comps[0]?.id || null;
    renderAll();
  };

  const generateNetlist = () => {
    const lines = ['* Generated by OpenVLSI Web Schematic Capture'];
    const hasD = comps.some((c) => c.type === 'D');
    const hasN = comps.some((c) => c.type === 'NMOS');
    const hasP = comps.some((c) => c.type === 'PMOS');
    if (hasD) lines.push('.model dmod d is=1e-14 cjo=2p rs=2');
    if (hasN) lines.push('.model nch nmos level=1 vto=0.45 kp=200u lambda=0.04 cbd=8f cbs=8f cgso=2f cgdo=2f');
    if (hasP) lines.push('.model pch pmos level=1 vto=-0.45 kp=90u lambda=0.05 cbd=8f cbs=8f cgso=2f cgdo=2f');
    for (const c of comps) {
      if (c.type === 'R' || c.type === 'C' || c.type === 'L') lines.push(`${c.id} ${c.pins.a} ${c.pins.b} ${c.val}`);
      else if (c.type === 'V') lines.push(`${c.id} ${c.pins.p} ${c.pins.n} ${c.val}`);
      else if (c.type === 'D') lines.push(`${c.id} ${c.pins.a} ${c.pins.k} ${c.val}`);
      else if (c.type === 'NMOS') lines.push(`${c.id} ${c.pins.d} ${c.pins.g} ${c.pins.s} ${c.pins.b} nch ${c.val}`);
      else if (c.type === 'PMOS') lines.push(`${c.id} ${c.pins.d} ${c.pins.g} ${c.pins.s} ${c.pins.b} pch ${c.val}`);
    }
    const an = (analysisInput.value || '.op').trim();
    lines.push(an);
    lines.push('.end');
    return lines.join('\n') + '\n';
  };

  const problems = () => {
    const errs = [], on = {}, names = {};
    for (const c of comps) {
      const first = isMos(c) ? 'M' : c.type;
      if (c.id[0].toUpperCase() !== first || /\s/.test(c.id)) errs.push(`${c.id}: a name of this part starts with ${first} and has no blanks`);
      if (names[c.id.toUpperCase()]) errs.push(`two parts are called ${c.id}`);
      names[c.id.toUpperCase()] = true;
      if (!c.val.trim()) errs.push(`${c.id} has no value`);
      for (const [pin, n] of Object.entries(c.pins)) {
        if (!n) errs.push(`${c.id}: pin ${pin} is not connected`);
        else if (/\s/.test(n)) errs.push(`net "${n}" has a blank in its name`);
        else (on[n] ||= []).push(c.id);
      }
      if (c.type === 'V' && c.pins.p === c.pins.n) errs.push(`${c.id} is shorted: both its ends are on ${c.pins.p}`);
    }
    if (!on['0']) errs.push('nothing is on ground (net 0)');
    for (const [net, parts] of Object.entries(on)) if (net !== '0' && parts.length < 2) errs.push(`net ${net} ends at ${parts[0]}`);
    return errs;
  };

  const svgEl = (tag, attrs = {}) => {
    const el = document.createElementNS('http://www.w3.org/2000/svg', tag);
    for (const [k, v] of Object.entries(attrs)) el.setAttribute(k, String(v));
    return el;
  };

  const write = (to, x, y, text, attrs = {}) => {
    const el = svgEl('text', { x, y, fill: '#93a4bd', 'font-size': 11, 'font-family': 'ui-monospace, monospace', ...attrs });
    el.textContent = text;
    to.appendChild(el);
  };
  const line = (to, d, stroke, width = 1.8) => to.appendChild(svgEl('path', { d, fill: 'none', stroke, 'stroke-width': width, 'stroke-linejoin': 'round', 'stroke-linecap': 'round' }));

  const renderCanvas = () => {
    svg.replaceChildren();
    const defs = svgEl('defs');
    const pat = svgEl('pattern', { id: 'schGrid', width: 20, height: 20, patternUnits: 'userSpaceOnUse' });
    pat.appendChild(svgEl('circle', { cx: 10, cy: 10, r: 1, fill: '#1f2b42' }));
    defs.appendChild(pat);
    svg.appendChild(defs);
    svg.appendChild(svgEl('rect', { x: 0, y: 0, width: 640, height: 340, fill: 'url(#schGrid)' }));

    // Every net's pins joined, each to the nearest one that is joined already; ground and the supplies have their sign at each pin
    const wire = '#2dd4bf', nets = {};
    for (const c of comps) for (const [, net, x, y] of pinsOf(c)) {
      if (net === '0') line(svg, `M${x} ${y}v8M${x - 9} ${y + 8}h18M${x - 5} ${y + 12}h10M${x - 2} ${y + 16}h4`, wire);
      else if (isSupply(net)) { line(svg, `M${x} ${y}v-8M${x - 9} ${y - 8}h18`, wire); write(svg, x, y - 12, net, { fill: wire, 'text-anchor': 'middle' }); }
      else if (net) (nets[net] ||= []).push([x, y]);
      else svg.appendChild(svgEl('circle', { cx: x, cy: y, r: 4, fill: 'none', stroke: '#fb7185', 'stroke-width': 1.6 }));
    }
    for (const [net, pins] of Object.entries(nets)) {
      const joined = [pins[0]], left = pins.slice(1), ends = pins.map(() => 0);
      while (left.length) {
        let best = [Infinity];
        for (const a of joined) for (const b of left) { const d = Math.abs(a[0] - b[0]) + Math.abs(a[1] - b[1]); if (d < best[0]) best = [d, a, b]; }
        const [, a, b] = best, [up, low] = a[1] <= b[1] ? [a, b] : [b, a];
        line(svg, `M${low[0]} ${low[1]}V${up[1]}H${up[0]}`, wire);
        ends[pins.indexOf(a)]++; ends[pins.indexOf(b)]++;
        left.splice(left.indexOf(b), 1); joined.push(b);
      }
      pins.forEach(([x, y], k) => { if (ends[k] > 1) svg.appendChild(svgEl('circle', { cx: x, cy: y, r: 3, fill: wire })); });
      const [x, y] = pins.reduce((a, b) => (b[1] < a[1] ? b : a));  // named at its highest pin
      write(svg, x + 5, y - 6, net, { fill: pins.length > 1 ? wire : '#fb7185' });
    }

    for (const c of comps) {
      const g = svgEl('g', { transform: `translate(${c.x}, ${c.y})`, style: 'cursor:grab', 'data-part': c.id });
      const sel = c.id === selectedId, up = stands(c);
      g.appendChild(svgEl('rect', { x: up ? -19 : -32, y: up || isMos(c) ? -32 : -14, width: up ? 38 : isMos(c) ? 48 : 64, height: up || isMos(c) ? 64 : 28, rx: 6, fill: sel ? 'rgba(76,201,240,0.09)' : 'transparent', stroke: sel ? '#4cc9f0' : 'none', 'stroke-dasharray': '4 3' }));
      const sym = svgEl('g', up ? { transform: 'rotate(90)' } : {});
      line(sym, SYMBOLS[c.type], sel ? '#4cc9f0' : '#e6edf7');
      g.appendChild(sym);
      if (isMos(c) && c.pins.b !== c.pins.s) line(g, 'M-3 0H30', '#e6edf7');
      const beside = up || isMos(c), value = c.val.length > 18 ? c.val.slice(0, 17) + '…' : c.val;
      write(g, beside ? 23 : 0, beside ? -2 : -18, c.id, { fill: '#e6edf7', 'font-weight': 600, 'text-anchor': beside ? 'start' : 'middle' });
      write(g, beside ? 23 : 0, beside ? 12 : 26, value, { 'font-size': 10, 'text-anchor': beside ? 'start' : 'middle' });
      g.addEventListener('pointerdown', (e) => {
        selectedId = c.id;
        const pt = svg.getBoundingClientRect();
        dragging = { id: c.id, dx: ((e.clientX - pt.left) / pt.width) * 640 - c.x, dy: ((e.clientY - pt.top) / pt.height) * 340 - c.y };
        svg.setPointerCapture(e.pointerId);
        renderAll();
      });
      svg.appendChild(g);
    }
  };

  svg.addEventListener('pointermove', (e) => {
    if (!dragging) return;
    const c = comps.find((x) => x.id === dragging.id);
    if (!c) return;
    const pt = svg.getBoundingClientRect();
    c.x = Math.max(45, Math.min(595, Math.round((((e.clientX - pt.left) / pt.width) * 640 - dragging.dx) / 10) * 10));
    c.y = Math.max(40, Math.min(300, Math.round((((e.clientY - pt.top) / pt.height) * 340 - dragging.dy) / 10) * 10));
    renderCanvas();
  });
  svg.addEventListener('pointerup', () => { dragging = null; });

  const renderInspector = () => {
    inspector.replaceChildren();
    const c = comps.find((x) => x.id === selectedId);
    if (!c) {
      const p = document.createElement('p');
      p.className = 'muted';
      p.textContent = 'The sheet is empty. Add a part, or choose an example.';
      inspector.appendChild(p);
      return;
    }
    const which = document.createElement('label');
    which.className = 'insp-field';
    which.innerHTML = '<span>Part</span><select></select>';
    for (const x of comps) which.lastChild.append(new Option(x.id, x.id, false, x === c));
    which.lastChild.addEventListener('change', (e) => { selectedId = e.target.value; renderAll(); });
    inspector.appendChild(which);
    const addField = (label, value, onChange) => {
      const wrap = document.createElement('label');
      wrap.className = 'insp-field';
      const sp = document.createElement('span');
      sp.textContent = label;
      const inp = document.createElement('input');
      inp.value = value;
      inp.addEventListener('input', () => { onChange(inp.value); renderAll(false); });
      wrap.append(sp, inp);
      inspector.appendChild(wrap);
    };
    addField('Name', c.id, (v) => { c.id = v.trim() || c.id; selectedId = c.id; });
    addField(isMos(c) ? 'Size' : c.type === 'D' ? 'Model' : 'Value', c.val, (v) => { c.val = v; });
    for (const pin of Object.keys(c.pins)) {
      addField(`Net at ${(PIN_NAMES[isMos(c) ? 'NMOS' : c.type] || PIN_NAMES.R)[pin]}`, c.pins[pin], (v) => { c.pins[pin] = v.trim(); });
    }
  };

  const renderAll = (refreshInsp = true) => {
    renderCanvas();
    if (refreshInsp) renderInspector();
    netlistPre.textContent = generateNetlist();
    const errs = problems();
    ercBox.textContent = errs.length ? `${errs[0]}${errs.length > 1 ? `, and ${errs.length - 1} more` : ''}` : 'Every pin connected';
    ercBox.title = errs.join('\n');
    ercBox.className = errs.length ? 'badge err' : 'badge ok';
  };

  document.querySelectorAll('[data-add-comp]').forEach((btn) => {
    btn.addEventListener('click', () => {
      const t = btn.getAttribute('data-add-comp');
      const first = { NMOS: 'MN', PMOS: 'MP' }[t] || t;
      let n = 1;
      while (comps.some((c) => c.id.toUpperCase() === `${first}${n}`)) ++n;
      const defaults = {
        R: { id: `R${n}`, val: '1k', pins: { a: 'in', b: 'out' } },
        C: { id: `C${n}`, val: '10p', pins: { a: 'out', b: '0' } },
        L: { id: `L${n}`, val: '10n', pins: { a: 'in', b: 'out' } },
        V: { id: `V${n}`, val: 'DC 1.8', pins: { p: 'vdd', n: '0' } },
        D: { id: `D${n}`, val: 'dmod', pins: { a: 'in', k: 'out' } },
        NMOS: { id: `MN${n}`, val: 'w=2u l=0.5u', pins: { d: 'out', g: 'in', s: '0', b: '0' } },
        PMOS: { id: `MP${n}`, val: 'w=4u l=0.5u', pins: { d: 'out', g: 'in', s: 'vdd', b: 'vdd' } },
      }[t];
      if (!defaults) return;
      comps.push({ ...defaults, type: t, x: 100 + ((comps.length * 90) % 450), y: 70 + ((comps.length * 50) % 210) });
      selectedId = defaults.id;
      renderAll();
    });
  });

  delBtn.addEventListener('click', () => {
    if (!selectedId) return;
    comps = comps.filter((c) => c.id !== selectedId);
    selectedId = comps[0]?.id || null;
    renderAll();
  });
  presetSel.addEventListener('change', () => loadPreset(presetSel.value));
  analysisInput.addEventListener('input', () => { netlistPre.textContent = generateNetlist(); });

  simBtn.addEventListener('click', () => {
    const netlist = generateNetlist();
    window.dispatchEvent(new CustomEvent('openvlsi:run-spice', { detail: { netlist, mode } }));
  });

  loadPreset('rc_lpf');
}
