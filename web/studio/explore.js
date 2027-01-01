// One design built several ways, clock periods and how full the core is, side by side: which is fastest, smallest, and which nothing beats in all respects.
import { ChipView } from './chip.js';
import { call, look, on } from './core.js';
import { dialog, el, si, svg } from './ui.js';

const numbers = (text, least, most, what) => { const all = [...new Set(text.split(/[\s,]+/).filter(Boolean).map(Number))]; if (!all.length || all.some((v) => !(v > least && v <= most))) throw new Error(`${what}: numbers above ${least}${most < 1e6 ? `, at most ${most}` : ''}, a space between them`); return all; };

export function explore(design, view) {
  const t = design.clock_period_ns ?? 10, u = design.core_utilization ?? 10, periods = el('input', { value: `${t / 2} ${t}`, spellcheck: false }), fills = el('input', { value: `${u} ${Math.min(60, u * 2)}`, spellcheck: false }), count = el('p', { class: 'about' });
  const sweep = () => ({ clock_period_ns: numbers(periods.value, 0, 1e9, 'Clock periods'), core_utilization: numbers(fills.value, 0, 90, 'Fills') });
  const tell = () => { try { const s = sweep(), n = s.clock_period_ns.length * s.core_utilization.length; count.textContent = `${n} builds, one after another`; } catch (e) { count.textContent = e.message; } };
  for (const i of [periods, fills]) i.addEventListener('input', tell); tell();
  const field = (label, input, note) => el('div', { class: 'field' }, el('label', {}, label), input, note && el('small', {}, note));
  dialog({ title: `Build ${design.design} several ways`, ok: 'Build them', body: el('div', { class: 'fields' }, field('Clock periods, ns', periods, 'Every one with every fill below'), field('Cells fill, % of the core', fills, 'Fuller is smaller, and harder to wire'), count), act: async () => {
    const s = sweep(), n = s.clock_period_ns.length * s.core_utilization.length; if (n > 16) throw new Error('At most 16 builds at a time here');
    (async () => {
      let done = 0; const off = on('flow', ({ what }) => { if (what === 'lvs') ++done; view.said.textContent = `Building ${n} ways: ${done} done…`; });
      try { const r = await call('flow_explore', { design: design.design, verilog: design.verilog, top: design.top, platform: design.platform ?? 'ihp-sg13g2', clock_port: design.clock_port ?? 'clk', clock_period_ns: s.clock_period_ns[0], core_utilization: s.core_utilization[0], parallel: 1, sweep: s }); view.said.textContent = ''; view.shell.show(new ExploreView(r, view.shell), 'rtl', `${design.design} ways`); } catch (e) { view.said.textContent = `✗ ${e.message}`; } finally { off(); }
    })();
  } });
}

export class ExploreView {
  constructor(report, shell) {
    this.report = report; this.shell = shell;
    const p = report.points, ok = p.filter((x) => x.passes), best = (run) => Object.entries(report.best ?? {}).filter(([, r]) => r === run).map(([k]) => ({ fastest: 'fastest', smallest: 'smallest', least_energy: 'least energy' })[k] ?? k).join(', ');
    this.verdict = el('b', { class: ok.length ? 'pass' : 'fail' }, `${ok.length} of ${p.length} came out clean`);
    this.element = el('div', { class: 'editor' }, el('div', { class: 'toolbar' }, this.verdict), el('div', { class: 'sheet' },
      ok.length > 1 && el('section', {}, el('h3', {}, 'Speed against size'), this.picture(ok), el('p', { class: 'about' }, 'Filled: no other is as good in speed, size and energy at once. A click opens the chip.')),
      el('section', {}, el('h3', {}, 'Each build'), el('table', {}, el('thead', {}, el('tr', {}, ['Clock asked', 'Fill', 'Fastest clock', 'Die', 'Power', 'Energy a cycle', '', ''].map((h) => el('th', {}, h)))), el('tbody', {}, p.map((x) => el('tr', {}, el('td', {}, `${x.values.clock_period_ns} ns`), el('td', {}, `${x.values.core_utilization} %`),
        ...(x.fmax_mhz ? [el('td', {}, `${si(x.fmax_mhz * 1e6, 3)}Hz`), el('td', {}, `${si(x.die_area_um2, 4)} µm²`), el('td', {}, `${si(x.power_w, 3)}W`), el('td', {}, `${si(x.energy_pj * 1e-12, 3)}J`)] : [el('td', { colspan: 4, class: 'fail' }, x.error ?? x.state)]),
        el('td', { class: x.passes ? 'pass' : 'fail' }, x.passes ? best(x.run) || 'clean' : (x.not_clean ?? []).join(', ') || 'failed'), el('td', {}, x.run && el('button', { class: 'quiet', onclick: () => this.open(x.run) }, 'Open')))))))));
  }
  close() {}
  shown() { this.shell.panel(null); }
  open(run) { this.shell.show(new ChipView(run, this.shell), 'rtl', `${run} chip`); }
  picture(ok) {
    const W = 460, H = 220, pad = [52, 14, 34, 12], span = (v) => { const a = Math.min(...v), b = Math.max(...v), m = (b - a || a * 0.2 || 1) * 0.15; return [a - m, b + m]; }, [x0, x1] = span(ok.map((p) => p.die_area_um2)), [y0, y1] = span(ok.map((p) => p.fmax_mhz));
    const px = (v) => pad[0] + (v - x0) / (x1 - x0) * (W - pad[0] - pad[1]), py = (v) => H - pad[2] - (v - y0) / (y1 - y0) * (H - pad[2] - pad[3]), text = (x, y, t, a = 'middle') => { const e = svg('text', { x, y, 'text-anchor': a }); e.textContent = t; return e; };
    const s = svg('svg', { viewBox: `0 0 ${W} ${H}`, width: W, height: H, class: 'ways', role: 'img', 'aria-label': 'Each build: its fastest clock against its die area' }, svg('path', { d: `M${pad[0]} ${pad[3]}V${H - pad[2]}H${W - pad[1]}` }), text(W / 2, H - 4, 'die, µm²'), text(pad[0] - 6, py(y0) - 2, si(y0 * 1e6, 3), 'end'), text(pad[0] - 6, py(y1) + 10, `${si(y1 * 1e6, 3)}Hz`, 'end'), text(px(x0), H - pad[2] + 14, si(x0, 3), 'start'), text(px(x1), H - pad[2] + 14, si(x1, 3), 'end'));
    for (const p of ok) { const c = svg('circle', { cx: px(p.die_area_um2), cy: py(p.fmax_mhz), r: 6, class: p.front ? 'front' : '', tabindex: 0 }), t = svg('title', {}); t.textContent = `${p.values.clock_period_ns} ns, ${p.values.core_utilization} %: ${si(p.fmax_mhz * 1e6, 3)}Hz, ${si(p.die_area_um2, 4)} µm²`; c.append(t); c.addEventListener('click', () => this.open(p.run)); s.append(c); }
    return s;
  }
}
