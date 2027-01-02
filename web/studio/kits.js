// Process kit manager & editor for OpenVLSI Studio (kit_list, kit_get, kit_fields, kit_check, kit_create, kit_set, kit_install).
import { ask, call, look } from './core.js';
import { dialog, el, save } from './ui.js';

function labelOf(field) {
  const units = [['_ff_um2', 'fF/µm²'], ['_ff_um', 'fF/µm'], ['_um2', 'µm²'], ['_um', 'µm'], ['_v', 'V'], ['_ohm', 'Ω']];
  if (field === 'um') return 'distance (µm)';
  if (field === 'um2') return 'area (µm²)';
  for (const [end, unit] of units) {
    if (field.endsWith(end)) return `${field.slice(0, -end.length).replace(/_/g, ' ')} (${unit})`;
  }
  return field.replace(/_/g, ' ');
}

function getPath(obj, parts) {
  let cur = obj;
  for (const p of parts) {
    if (cur == null || typeof cur !== 'object') return undefined;
    cur = cur[p];
  }
  return cur;
}

function showVal(v) {
  if (v === undefined || v === null) return '';
  if (typeof v === 'string' || typeof v === 'number' || typeof v === 'boolean') return String(v);
  if (Array.isArray(v) && v.every((x) => typeof x === 'string')) return v.join(', ');
  return JSON.stringify(v);
}

function parseVal(type, raw) {
  const s = raw.trim();
  if (!s) return null;
  if (type === 'number') {
    const n = Number(s);
    if (!Number.isFinite(n)) throw new Error(`Expected a number, got "${s}"`);
    return n;
  }
  if (type === 'flag' || type === 'boolean') {
    if (s === 'true' || s === '1') return true;
    if (s === 'false' || s === '0') return false;
    throw new Error(`Expected true or false, got "${s}"`);
  }
  if (type === 'texts') {
    return s.startsWith('[') ? JSON.parse(s) : s.split(',').map((x) => x.trim()).filter(Boolean);
  }
  if (type === 'map' || type === 'json' || type === 'object' || type === 'list') {
    return JSON.parse(s);
  }
  return s;
}

const pickAnyFile = () => new Promise((yes) => {
  const i = el('input', { type: 'file', onchange: () => yes(i.files[0] ?? null) });
  i.addEventListener('cancel', () => yes(null));
  i.click();
});

export class KitView {
  what = 'kits';
  constructor(shell, initialKit = null) {
    this.shell = shell;
    this.current = initialKit;
    this.kits = [];
    this.schema = null;
    this.showJson = false;
    this.select = el('select', { 'aria-label': 'Process kit', onchange: () => { this.current = this.select.value; this.refresh(); } });
    this.status = el('span', { class: 'said' });
    this.body = el('div', { class: 'sheet' });
    this.element = el('div', { class: 'editor' },
      el('div', { class: 'toolbar' },
        this.select,
        el('button', { class: 'primary', onclick: () => this.newKitDialog() }, 'New kit…'),
        el('button', { onclick: () => this.extendCurrent() }, 'Extend…'),
        el('button', { onclick: () => this.attachFile() }, 'Attach file…'),
        el('button', { onclick: () => this.installKit() }, 'Install devices'),
        el('button', { onclick: () => this.exportJson() }, 'Export kit.json'),
        el('button', { onclick: () => { this.showJson = !this.showJson; this.refresh(); } }, 'Raw JSON'),
        this.status,
      ),
      this.body,
    );
    this.refresh();
  }

  async refresh() {
    try {
      const [kits, fieldsData] = await Promise.all([
        look('kit_list'),
        this.schema ? Promise.resolve(this.schema) : look('kit_fields'),
      ]);
      this.kits = kits;
      this.schema = fieldsData;
      if (!this.current || !kits.some((k) => k.name === this.current)) {
        this.current = kits.find((k) => k.where !== 'built in')?.name ?? kits[0]?.name ?? null;
      }
      this.select.replaceChildren(...kits.map((k) => el('option', {
        value: k.name,
        selected: k.name === this.current,
      }, `${k.name} (${k.where})${k.ok ? '' : ' !'}`)));

      if (!this.current) {
        this.body.replaceChildren(el('p', { class: 'hint' }, 'No process kits found. Click New kit… to create one.'));
        return;
      }
      const meta = kits.find((k) => k.name === this.current);
      const [chk, data, ownData] = await Promise.all([
        look('kit_check', { kit: this.current }),
        look('kit_get', { kit: this.current }).catch(() => ({})),
        look('kit_get', { kit: this.current, own: true }).catch(() => ({})),
      ]);
      this.data = data;
      this.ownData = ownData;
      const editable = meta && meta.where !== 'built in';
      this.status.textContent = chk.ok
        ? `Sound (${(meta?.for ?? []).join(', ') || 'minimal'})`
        : `${chk.problems.length} problem(s)`;
      this.status.className = `said ${chk.ok ? 'pass' : 'fail'}`;

      const sections = [];
      // 1. Summary & health checks
      sections.push(el('section', {},
        el('h3', {}, `${meta?.title || this.current}: ${editable ? 'Editable workspace kit' : 'Built-in kit (read-only)'}`),
        el('p', { class: 'about' }, `${meta?.about || ''} ${meta?.extends ? `Extends ${meta.extends}.` : ''} Folder: ${chk.folder}`),
        !editable ? el('p', {}, el('button', { class: 'primary', onclick: () => this.newKitDialog(this.current) }, `Create editable kit extending ${this.current}…`)) : null,
        chk.problems?.length ? el('div', {},
          el('h3', { class: 'fail' }, 'Problems found by kit_check'),
          el('ul', { class: 'seen' }, chk.problems.map((p) => el('li', { class: 'fail' }, p))),
        ) : null,
        chk.without?.length ? el('details', {},
          el('summary', {}, `Parts omitted (${chk.without.length})`),
          el('ul', { class: 'seen' }, chk.without.map((w) => el('li', {}, el('code', {}, w.part), `: ${w.means}`))),
        ) : null,
      ));

      if (this.showJson) {
        sections.push(el('section', {},
          el('h3', {}, editable ? 'Own kit.json (overrides)' : 'Merged kit.json'),
          el('pre', { class: 'log' }, JSON.stringify(editable ? ownData : data, null, 2)),
        ));
      }

      // 2. Structured sections driven by kit_fields
      const parts = this.schema?.parts ?? [];
      for (const part of parts) {
        const pathParts = part.part ? part.part.split('.').filter(Boolean) : [];
        const sectionVal = pathParts.length ? getPath(data, pathParts) : data;
        if (part.rows) {
          sections.push(this.renderTablePart(part, pathParts, Array.isArray(sectionVal) ? sectionVal : [], editable));
        } else {
          sections.push(this.renderObjectPart(part, pathParts, sectionVal && typeof sectionVal === 'object' ? sectionVal : {}, editable));
        }
      }
      this.body.replaceChildren(...sections);
    } catch (e) {
      this.body.replaceChildren(el('p', { class: 'fail' }, String(e.message ?? e)));
    }
  }

  renderObjectPart(part, pathParts, obj, editable) {
    const rows = (part.fields ?? []).map((f) => {
      const name = f.name ?? f[0];
      const type = f.type ?? f[1] ?? 'text';
      const desc = f.about ?? f[2] ?? '';
      const val = obj?.[name];
      const inp = el('input', {
        value: showVal(val),
        disabled: !editable,
        title: desc,
        placeholder: desc.slice(0, 60),
        onchange: async () => {
          try {
            await call('kit_set', { kit: this.current, path: [...pathParts, name], value: parseVal(type, inp.value) });
            this.shell.say(`Updated ${this.current}: ${[...pathParts, name].join('.')}`);
            this.refresh();
          } catch (err) {
            this.shell.say(err.message);
            inp.value = showVal(val);
          }
        },
      });
      return el('tr', {}, el('th', { title: desc }, labelOf(name)), el('td', { class: 'long' }, inp), el('td', { class: 'hint' }, desc));
    });
    return el('section', {},
      el('h3', {}, part.title || part.part || 'General'),
      part.about ? el('p', { class: 'about' }, part.about) : null,
      el('table', {}, el('tbody', {}, rows)),
    );
  }

  renderTablePart(part, pathParts, list, editable) {
    const keyField = part.rows;
    const flds = (part.fields ?? []).map((f) => ({ name: f.name ?? f[0], type: f.type ?? f[1] ?? 'text', desc: f.about ?? f[2] ?? '' }));
    const head = el('tr', {}, ...flds.map((f) => el('th', { title: f.desc }, labelOf(f.name))), editable ? el('th', {}, '') : null);
    const bodyRows = list.map((row) => {
      const rowKey = String(row?.[keyField] ?? '');
      return el('tr', {},
        ...flds.map((f) => {
          const inp = el('input', {
            value: showVal(row?.[f.name]),
            disabled: !editable || f.name === keyField,
            onchange: async () => {
              try {
                await call('kit_set', { kit: this.current, path: [...pathParts, rowKey, f.name], value: parseVal(f.type, inp.value) });
                this.shell.say(`Updated ${this.current} ${rowKey}.${f.name}`);
                this.refresh();
              } catch (err) {
                this.shell.say(err.message);
                inp.value = showVal(row?.[f.name]);
              }
            },
          });
          return el('td', {}, inp);
        }),
        editable ? el('td', {}, el('button', {
          class: 'quiet', title: `Remove ${rowKey}`,
          onclick: async () => {
            try {
              await call('kit_set', { kit: this.current, path: [...pathParts, rowKey], value: null });
              this.refresh();
            } catch (err) { this.shell.say(err.message); }
          },
        }, '×')) : null,
      );
    });
    const addBtn = editable ? el('button', {
      onclick: () => {
        const keyInp = el('input', { placeholder: `New ${keyField}`, spellcheck: false });
        dialog({
          title: `Add row to ${part.title || part.part}`,
          ok: 'Add',
          body: el('div', { class: 'fields' }, el('div', { class: 'field' }, el('label', {}, labelOf(keyField)), keyInp)),
          act: async () => {
            const k = keyInp.value.trim();
            if (!k) throw new Error(`Enter a ${keyField}`);
            await call('kit_set', { kit: this.current, path: [...pathParts, k], value: { [keyField]: k } });
            this.refresh();
          },
        });
      },
    }, `+ Add ${keyField}`) : null;
    return el('section', {},
      el('h3', {}, `${part.title || part.part} (${list.length})`),
      part.about ? el('p', { class: 'about' }, part.about) : null,
      el('table', {}, el('thead', {}, head), el('tbody', {}, bodyRows)),
      addBtn,
    );
  }

  newKitDialog(extendsDefault = '') {
    const name = el('input', { placeholder: 'my_process', spellcheck: false });
    const title = el('input', { placeholder: 'My Custom 180 nm Process' });
    const about = el('input', { placeholder: 'Short description of the process' });
    const ext = el('select', {},
      el('option', { value: '' }, 'Start from scratch (2 metals + via)'),
      ...this.kits.map((k) => el('option', { value: k.name, selected: k.name === extendsDefault }, `Extend ${k.name} (${k.title})`)),
    );
    dialog({
      title: 'New process kit',
      ok: 'Create kit',
      body: el('div', { class: 'fields' },
        el('div', { class: 'field' }, el('label', {}, 'Kit name'), name, el('small', {}, 'Letters, digits, _ and -, starting with a letter.')),
        el('div', { class: 'field' }, el('label', {}, 'Title'), title),
        el('div', { class: 'field' }, el('label', {}, 'About'), about),
        el('div', { class: 'field' }, el('label', {}, 'Base kit'), ext, el('small', {}, 'Saved inside this workspace (/work/kits) so it exports with your project.')),
      ),
      act: async () => {
        const k = name.value.trim();
        await call('kit_create', {
          kit: k,
          workspace: true,
          ...(title.value.trim() && { title: title.value.trim() }),
          ...(about.value.trim() && { about: about.value.trim() }),
          ...(ext.value && { extends: ext.value }),
        });
        this.current = k;
        this.shell.say(`Created process kit ${k}`);
        this.refresh();
      },
    });
  }

  extendCurrent() {
    this.newKitDialog(this.current || '');
  }

  async attachFile() {
    const meta = this.kits.find((k) => k.name === this.current);
    if (!meta || meta.where === 'built in') {
      this.shell.say('Extend this built-in kit first before attaching files to it.');
      return;
    }
    const f = await pickAnyFile();
    if (!f) return;
    const safe = f.name.replace(/[^\w.-]/g, '_');
    const dest = `/work/kits/${this.current}/${safe}`;
    await ask('write', { path: dest, bytes: new Uint8Array(await f.arrayBuffer()) });
    this.shell.say(`Attached ${safe} to ${this.current} (reference as "${safe}" in kit fields)`);
    this.refresh();
  }

  async installKit() {
    if (!this.current) return;
    try {
      const r = await call('kit_install', { kit: this.current });
      this.shell.say(`Installed devices for ${this.current} into library ${r.library || this.current}`);
      this.shell.navigator();
    } catch (e) {
      this.shell.say(e.message);
    }
  }

  exportJson() {
    if (!this.current) return;
    const payload = this.ownData && Object.keys(this.ownData).length ? this.ownData : (this.data || {});
    save(`${this.current}.kit.json`, new Blob([JSON.stringify(payload, null, 2) + '\n'], { type: 'application/json' }));
  }
}
