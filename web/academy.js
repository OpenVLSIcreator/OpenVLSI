// The app's lessons (data/lessons.json, written by web/core/build.sh), each opened in the Studio, which checks every step.

const STORE_KEY = 'openvlsi_web_academy_done_v1';

const LAB_LINK = {
  inverter: ['layout', 'Open Layout Lab'],
  amplifier: ['schematic', 'Open Schematic Lab'],
  counter: ['yosys', 'Open Verilog Lab'],
  layout: ['layout', 'Open Layout Lab'],
  layout_3d_em: ['em', 'Open 3D / EM Lab'],
  physics_mosfet: ['physics', 'Open Physics Lab'],
  si_eye_pex: ['si', 'Open SI / RF Lab'],
  treespice_grad_mna_lu: ['playground', 'Open TreeSPICE Lab'],
  treespice_grad_rf_scale: ['playground', 'Open TreeSPICE Lab'],
};

export async function initAcademyLab(switchTab) {
  const host = document.getElementById('academy-grid');
  const filter = document.getElementById('academy-track');
  const progBadge = document.getElementById('academy-progress');
  if (!host || !filter) return;

  let done = new Set();
  try { done = new Set(JSON.parse(localStorage.getItem(STORE_KEY) || '[]')); } catch {}
  const save = () => { try { localStorage.setItem(STORE_KEY, JSON.stringify([...done])); } catch {} };

  const lessons = await (await fetch('./data/lessons.json')).json();
  const tracks = [...new Set(lessons.map((l) => l.track))];
  for (const t of tracks) {
    const o = document.createElement('option');
    o.value = t;
    o.textContent = t;
    filter.appendChild(o);
  }

  const render = () => {
    const sel = filter.value;
    host.replaceChildren();
    const total = lessons.length;
    const completed = lessons.filter((l) => done.has(l.id)).length;
    progBadge.textContent = `${completed} / ${total} completed`;

    for (const l of lessons) {
      if (sel !== 'all' && l.track !== sel) continue;
      const card = document.createElement('article');
      card.className = 'lesson-card';
      const isDone = done.has(l.id);
      const link = LAB_LINK[l.id];

      card.innerHTML = `
        <div class="lesson-top">
          <span class="badge ${isDone ? 'ok' : ''}">${l.track} · ${l.level}</span>
          <span class="muted">${l.minutes} min</span>
        </div>
        <h3>${l.title}</h3>
        <p class="muted">${l.about}</p>
        <div class="lesson-actions"></div>
      `;
      const actions = card.querySelector('.lesson-actions');
      const open = document.createElement('a');
      open.className = 'btn btn-primary btn-sm';
      open.href = `/studio?lesson=${l.id}`;
      open.textContent = 'Do it in the Studio';
      actions.appendChild(open);
      const chkBtn = document.createElement('button');
      chkBtn.type = 'button';
      chkBtn.className = 'btn btn-secondary btn-sm';
      chkBtn.textContent = isDone ? 'Completed ✓' : 'Mark Complete';
      chkBtn.addEventListener('click', () => {
        if (done.has(l.id)) done.delete(l.id); else done.add(l.id);
        save(); render();
      });
      actions.appendChild(chkBtn);
      if (link && switchTab) {
        const go = document.createElement('button');
        go.type = 'button';
        go.className = 'btn btn-secondary btn-sm';
        go.textContent = link[1];
        go.addEventListener('click', () => switchTab(link[0]));
        actions.appendChild(go);
      }
      if (l.steps.length) {
        const det = document.createElement('details');
        const sum = document.createElement('summary');
        sum.textContent = `View ${l.steps.length} lesson steps`;
        det.appendChild(sum);
        const ol = document.createElement('ol');
        ol.className = 'lesson-steps';
        for (const s of l.steps.slice(0, 6)) {
          const li = document.createElement('li');
          li.textContent = s.title;
          ol.appendChild(li);
        }
        det.appendChild(ol);
        card.appendChild(det);
      }
      host.appendChild(card);
    }
  };
  filter.addEventListener('change', render);
  render();
}
