// Small pieces every tool uses: elements, icons, dialogs, forms made from a command's own schema, and the values people type.
import { call, commands, tell } from './core.js';

export function el(tag, props = {}, ...children) {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(props)) {
    if (v === undefined || v === null || v === false) continue;
    if (k.startsWith('on')) e.addEventListener(k.slice(2), v);
    else if (k === 'class') e.className = v;
    else if (k in e && k !== 'list' && k !== 'form') e[k] = v;
    else e.setAttribute(k, v === true ? '' : v);
  }
  e.append(...children.flat().filter((c) => c !== null && c !== undefined && c !== false));
  return e;
}

export function svg(tag, props = {}, ...children) {
  const e = document.createElementNS('http://www.w3.org/2000/svg', tag);
  for (const [k, v] of Object.entries(props)) if (v !== undefined) e.setAttribute(k, v);
  e.append(...children.flat().filter((c) => c instanceof Node));
  return e;
}

// What an element shows, put in place only when it differs: a click that begins on a button has to end on the same one
export function renew(box, ...now) {
  const next = box.cloneNode(false);
  next.append(...now);
  if (next.isEqualNode(box)) return false;
  box.replaceChildren(...next.childNodes);
  return true;
}

// The desktop's own icons, on a 24 x 24 grid (app/icons.cpp)
const PATHS = {
  design: 'M4 12H10M10 7V17M13 6V18M13 8H20V3M13 16H20V21', symbol: 'M6 4L19 12L6 20ZM2 9H6M2 15H6M19 12H23', rtl: 'M8 7L3 12L8 17M16 7L21 12L16 17M14 5L10 19',
  layout: 'M12 3L21 8L12 13L3 8ZM3 12L12 17L21 12M3 16L12 21L21 16', maestro: 'M4 6H20M4 12H20M4 18H20M9 4V8M15 10V14M7 16V20', wave: 'M3 12C5 4 7 4 9 12S13 20 15 12S19 4 21 12',
  library: 'M4 4H8V20H4ZM10 4H14V20H10ZM16 5L19 4L22 19L19 20Z', cell: 'M6 6H18V18H6ZM9 3V6M15 3V6M9 18V21M15 18V21M3 9H6M3 15H6M18 9H21M18 15H21', view: 'M6 3H14L18 7V21H6ZM14 3V7H18',
  search: 'M10 4A6 6 0 1 1 9.99 4M14.5 14.5L20 20', console: 'M4 7L9 12L4 17M12 18H20', close: 'M6 6L18 18M18 6L6 18', open: 'M8 5L16 12L8 19', plus: 'M12 5V19M5 12H19', files: 'M3 6H9L11 8H21V19H3Z', learn: 'M3 8L12 4L21 8L12 12ZM7 10V15C9 17 15 17 17 15V10',
};
export const icon = (name) => {
  const s = document.createElementNS('http://www.w3.org/2000/svg', 'svg'), p = document.createElementNS(s.namespaceURI, 'path');
  s.setAttribute('viewBox', '0 0 24 24'); s.setAttribute('class', 'icon'); s.setAttribute('aria-hidden', 'true');
  p.setAttribute('d', PATHS[name] ?? PATHS.view);
  s.append(p);
  return s;
};

// A dialog that keeps what was typed until its work succeeds. act returns false to stay open
export function dialog({ title, body, ok = 'OK', act, wide }) {
  const why = el('p', { class: 'why', role: 'alert' }), yes = el('button', { class: 'primary', type: 'submit' }, ok);
  const form = el('form', { method: 'dialog' }, el('h2', {}, title), body, why, el('div', { class: 'row end' }, el('button', { type: 'button', onclick: () => d.close() }, act ? 'Cancel' : 'Close'), act && yes));
  const d = el('dialog', { class: wide ? 'wide' : '', 'aria-label': title }, form);
  form.addEventListener('submit', async (e) => {
    e.preventDefault();
    if (!act) return d.close();
    yes.disabled = true, why.textContent = '';
    try { if ((await act()) !== false) d.close(); } catch (x) { why.textContent = x.message; } finally { yes.disabled = false; }
  });
  d.addEventListener('close', () => { d.remove(); tell('closed'); });
  document.body.append(d);
  d.showModal();
  d.querySelector('input,select,textarea')?.focus();
  return d;
}

const LABELS = { library: 'Library', cell: 'Cell', view: 'View' };
export const titled = (name) => LABELS[name] ?? (name.charAt(0).toUpperCase() + name.slice(1)).replaceAll('_', ' ');

// Fields for a JSON schema's properties. read() gives the arguments, leaving out what was left blank
export function fields(schema, given = {}) {
  const props = schema.properties ?? {}, need = new Set(schema.required ?? []), made = [];
  const names = Object.keys(props).sort((a, b) => need.has(b) - need.has(a));
  const box = el('div', { class: 'fields' }, names.map((name) => {
    const p = props[name], now = given[name], id = `f-${name}-${Math.random().toString(36).slice(2, 7)}`;
    const structured = !['string', 'number', 'integer', 'boolean'].includes(p.type);
    let input;
    if (p.enum || p.type === 'boolean') {
      const options = p.enum ?? ['true', 'false'];
      input = el('select', { id }, !need.has(name) && el('option', { value: '' }, 'default'), options.map((o) => el('option', { value: String(o), selected: now !== undefined && String(now) === String(o) }, String(o))));
    } else if (structured) {
      input = el('textarea', { id, rows: 2, spellcheck: false, placeholder: p.type === 'array' ? '[ ]' : '{ }', value: now === undefined ? '' : JSON.stringify(now) });
    } else {
      input = el('input', { id, value: now ?? '', spellcheck: false, autocomplete: 'off', placeholder: need.has(name) ? '' : 'optional' });
    }
    made.push([name, p, input, structured]);
    return el('div', { class: 'field' }, el('label', { for: id }, titled(name)), input, p.description && el('small', {}, p.description));
  }));
  const read = () => {
    const out = {};
    for (const [name, p, input, structured] of made) {
      const v = input.value.trim();
      if (v === '') { if (need.has(name)) throw new Error(`${titled(name)} is needed`); continue; }
      if (structured) { try { out[name] = JSON.parse(v); } catch { throw new Error(`${titled(name)} is not valid JSON`); } }
      else if (p.type === 'number' || p.type === 'integer') { out[name] = Number(v); if (Number.isNaN(out[name])) throw new Error(`${titled(name)} has to be a number`); }
      else out[name] = p.type === 'boolean' ? v === 'true' : v;
    }
    return out;
  };
  return { box, read };
}

// Any command as a form, from its own schema
export function commandDialog(name, given = {}, { title, ok = 'Run', done } = {}) {
  const c = commands.get(name), f = fields(c.params, given);
  return dialog({ title: title ?? titled(name), ok, body: el('div', {}, el('p', { class: 'about' }, c.description), f.box), act: async () => { const v = await call(name, f.read()); return done?.(v); } });
}

// A number as engineers write it: 1.5k, 20n
export function si(v, digits = 4) {
  if (typeof v !== 'number' || !Number.isFinite(v)) return String(v);
  if (v === 0) return '0';
  v = Number(v.toPrecision(digits));  // first, so that 0.99999 is 1 and not 1000m
  const e = Math.max(-18, Math.min(12, Math.floor(Math.log10(Math.abs(v)) / 3 + 1e-12) * 3)), u = { '-18': 'a', '-15': 'f', '-12': 'p', '-9': 'n', '-6': 'u', '-3': 'm', 0: '', 3: 'k', 6: 'M', 9: 'G', 12: 'T' };
  return `${Number((v / 10 ** e).toPrecision(digits))}${u[e]}`;
}

export function menu(x, y, items) {
  document.querySelector('.menu')?.remove();
  const m = el('div', { class: 'menu', role: 'menu' }, items.map((i) => i === '-' ? el('hr') : el('button', { role: 'menuitem', disabled: i.off, onclick: () => { m.remove(); i.run(); } }, el('span', {}, i.text), i.key && el('kbd', {}, i.key))));
  document.body.append(m);
  const r = m.getBoundingClientRect();
  m.style.left = `${Math.min(x, innerWidth - r.width - 8)}px`; m.style.top = `${Math.min(y, innerHeight - r.height - 8)}px`;
  m.querySelector('button:not(:disabled)')?.focus();
  const away = (e) => { if (e.type === 'keydown' ? e.key === 'Escape' : !m.contains(e.target)) { m.remove(); removeEventListener('pointerdown', away, true); removeEventListener('keydown', away, true); } };
  addEventListener('pointerdown', away, true); addEventListener('keydown', away, true);
  m.addEventListener('keydown', (e) => {
    if (!['ArrowDown', 'ArrowUp'].includes(e.key)) return;
    e.preventDefault();
    const all = [...m.querySelectorAll('button:not(:disabled)')], k = all.indexOf(document.activeElement);
    all[(k + (e.key === 'ArrowDown' ? 1 : -1) + all.length) % all.length]?.focus();
  });
}
export const save = (name, blob) => { const a = el('a', { href: URL.createObjectURL(blob), download: name }); a.click(); setTimeout(() => URL.revokeObjectURL(a.href), 1000); };
