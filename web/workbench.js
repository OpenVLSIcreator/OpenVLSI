// IDE workbench tab router and module bootstrapper for OpenVLSI Web.
import { initSchematicLab } from './schematic.js';
import { initLayoutLab } from './layout.js';
import { initSiRfLab } from './si_rf.js';
import { initAcademyLab } from './academy.js';

const TAB_ORDER = [
  'overview',
  'schematic',
  'playground',
  'layout',
  'physics',
  'em',
  'yosys',
  'si',
  'academy',
  'benchmarks',
];

const HASH_ALIASES = {
  top: 'overview',
  desktop: 'overview',
  tinytapeout: 'benchmarks',
};

const tabs = [...document.querySelectorAll('[role="tab"][data-tab]')];
const panels = [...document.querySelectorAll('[data-tab-panel]')];
const tabBar = document.querySelector('.workbench-tabs');
const tabInk = document.querySelector('.tab-ink');

function moveInk() {
  if (!tabInk || !tabBar) return;
  const active = tabBar.querySelector('.tab-btn.active');
  if (!active) return;
  const x = active.offsetLeft;
  const w = active.offsetWidth;
  tabInk.style.width = `${w}px`;
  tabInk.style.transform = `translateX(${x}px)`;
}

function switchTab(tabId, updateHash = true) {
  const resolved = HASH_ALIASES[tabId] || (TAB_ORDER.includes(tabId) ? tabId : 'overview');
  for (const btn of tabs) {
    const active = btn.dataset.tab === resolved;
    btn.setAttribute('aria-selected', String(active));
    btn.tabIndex = active ? 0 : -1;
    btn.classList.toggle('active', active);
  }
  for (const p of panels) {
    const isMatch = p.dataset.tabPanel === resolved;
    p.hidden = !isMatch;
    if (isMatch) {
      p.classList.remove('entering');
      void p.offsetWidth;
      p.classList.add('entering');
    }
  }
  moveInk();
  if (updateHash) {
    const nextHash = resolved === 'overview' ? '' : `#${tabId}`;
    if (window.location.hash !== nextHash) {
      history.replaceState(null, '', nextHash || window.location.pathname + window.location.search);
    }
  }
  // Trigger canvas resize/redraw after un-hiding previously hidden panels
  requestAnimationFrame(() => {
    window.dispatchEvent(new Event('resize'));
    if (tabId === 'tinytapeout') {
      document.getElementById('tinytapeout')?.scrollIntoView({ behavior: 'smooth', block: 'start' });
    }
  });
}

// Copy-command rubber stamp animation
document.querySelectorAll('[data-copy-target]').forEach((btn) => {
  btn.addEventListener('click', async () => {
    const target = document.getElementById(btn.getAttribute('data-copy-target'));
    const stamp = document.getElementById('copy-stamp');
    if (!target) return;
    try { await navigator.clipboard.writeText(target.textContent.trim()); } catch {}
    if (stamp) {
      stamp.classList.remove('show');
      void stamp.offsetWidth;
      stamp.classList.add('show');
    }
  });
});

// Playful die-spin on brand logo click
const brandMark = document.querySelector('.brand-mark');
document.querySelector('.brand')?.addEventListener('click', () => {
  if (!brandMark) return;
  brandMark.classList.remove('spin');
  void brandMark.offsetWidth;
  brandMark.classList.add('spin');
});

const siteHeader = document.querySelector('.site-header');
function syncChrome() {
  if (siteHeader) {
    document.documentElement.style.setProperty('--header-h', `${siteHeader.getBoundingClientRect().height}px`);
  }
  moveInk();
}
window.addEventListener('resize', syncChrome);
window.addEventListener('load', syncChrome);
requestAnimationFrame(syncChrome);

window.switchOpenVlsiTab = switchTab;

for (const btn of tabs) {
  btn.addEventListener('click', () => switchTab(btn.dataset.tab));
}
document.querySelectorAll('[data-jump-tab]').forEach((el) => {
  el.addEventListener('click', (e) => {
    e.preventDefault();
    switchTab(el.getAttribute('data-jump-tab'));
    window.scrollTo({ top: 0, behavior: 'smooth' });
  });
});

// Keyboard shortcuts: Alt+1..9 and Alt+0 jump directly to workbench tabs
window.addEventListener('keydown', (e) => {
  if (!e.altKey || e.metaKey || e.ctrlKey || e.shiftKey) return;
  const digit = e.key >= '1' && e.key <= '9' ? Number(e.key) - 1 : (e.key === '0' ? 9 : -1);
  if (digit >= 0 && TAB_ORDER[digit]) {
    e.preventDefault();
    switchTab(TAB_ORDER[digit]);
  }
});

window.addEventListener('hashchange', () => {
  const h = window.location.hash.replace(/^#/, '');
  if (h) switchTab(h, false);
});

// Boot interactive workbench modules
initSchematicLab();
initLayoutLab();
initSiRfLab();
initAcademyLab(switchTab);

const initialHash = window.location.hash.replace(/^#/, '');
switchTab(initialHash || 'overview', false);

if ('serviceWorker' in navigator && location.protocol === 'https:') {
  navigator.serviceWorker.register('/sw.js').catch(() => {});
}
