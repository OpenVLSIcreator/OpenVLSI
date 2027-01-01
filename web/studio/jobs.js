// The project's jobs, running and over: simulations, measurements, builds, checks.
import { call, look } from './core.js';
import { dialog, el } from './ui.js';

const time = (s) => (s < 60 ? `${Math.round(s)} s` : `${Math.floor(s / 60)} min ${Math.round(s % 60)} s`);

export function jobs() {
  const list = el('tbody', {}), log = el('pre', { class: 'log', hidden: true, tabindex: '0' });
  const d = dialog({ title: 'Jobs', wide: true, body: el('div', {}, el('div', { class: 'jobs' }, el('table', {}, el('thead', {}, el('tr', {}, ['Job', 'On', '', 'Took', ''].map((h) => el('th', {}, h)))), list)), log) });
  const show = async (job) => { log.hidden = false; log.textContent = (await look('job_log', { job }).catch((e) => ({ text: e.message }))).text || 'It has printed nothing'; log.scrollTop = log.scrollHeight; };
  const draw = async () => {
    const all = await look('jobs_list', { limit: 100 }).catch(() => null);
    if (!d.open || !all) return;
    const kept = document.activeElement?.dataset?.job;
    list.replaceChildren(...(all.length ? all.map((j) => el('tr', {}, el('td', {}, j.kind), el('td', {}, j.name ?? j.job), el('td', { class: { failed: 'fail', interrupted: 'fail', done: 'pass' }[j.state] ?? '' }, j.state === 'running' ? j.stage ?? 'running' : [j.state, j.result].filter(Boolean).join(', ')), el('td', {}, time(j.elapsed_s ?? 0)),
      el('td', {}, j.state === 'running' ? el('button', { type: 'button', class: 'quiet', 'data-job': j.job, onclick: () => call('job_stop', { job: j.job }).then(draw, () => {}) }, 'Stop') : j.log && el('button', { type: 'button', class: 'quiet', 'data-job': j.job, onclick: () => show(j.job) }, 'Log')))) : [el('tr', {}, el('td', { colspan: 5 }, 'Nothing has run yet'))]));
    if (kept) list.querySelector(`[data-job="${CSS.escape(kept)}"]`)?.focus();
  };
  const again = setInterval(draw, 700); d.addEventListener('close', () => clearInterval(again)); draw();
}
