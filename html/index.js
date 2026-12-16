/* ================== Утилиты дропдаунов ================== */
const CLOSE_MS = 160;
const closeTimers = new WeakMap();

function openDropdown(el) {
  const menu = el.querySelector('.select__menu');
  const t = closeTimers.get(el);
  if (t) { clearTimeout(t); closeTimers.delete(el); }
  menu.classList.remove('is-closing');
  menu.hidden = false;
  el.setAttribute('aria-expanded', 'true');
}
function closeDropdown(el) {
  const menu = el.querySelector('.select__menu');
  if (menu.hidden) return;
  el.setAttribute('aria-expanded', 'false');
  menu.classList.add('is-closing');
  const t = setTimeout(() => {
    menu.classList.remove('is-closing');
    menu.hidden = true;
    closeTimers.delete(el);
  }, CLOSE_MS);
  closeTimers.set(el, t);
}
function closeAllDropdowns() {
  document.querySelectorAll('.select[aria-expanded="true"]').forEach(closeDropdown);
  closeThemeDrawer();
}
document.addEventListener('click', closeAllDropdowns);
document.addEventListener('keydown', e => {
  if (e.key === 'Escape') closeAllDropdowns();
});

document.querySelectorAll('.select').forEach(el => {
  el.addEventListener('click', e => {
    e.stopPropagation();
    const open = el.getAttribute('aria-expanded') === 'true';
    closeAllDropdowns();
    if (!open) openDropdown(el);
  });
});

/* ================== Тема (иконка + выезжающее меню) ================== */
const THEME_KEY = 'chess.theme';
const THEMES = {
  'light-purple': 'Light Purple',
  'dark-purple':  'Dark Purple',
  'light-green':  'Light Green',
  'dark-green':   'Dark Green',
  'see-this':     'See this',
};
const themeBtn    = document.getElementById('themeBtn');
const themeDrawer = document.getElementById('themeDrawer');
let themeCloseTimer = null;

function applyTheme(name) {
  if (!THEMES[name]) name = 'light-purple';
  document.documentElement.dataset.theme = name;
  localStorage.setItem(THEME_KEY, name);
  themeDrawer.querySelectorAll('.theme-drawer__item').forEach(item => {
    item.classList.toggle('is-active', item.dataset.value === name);
  });
}

function closeThemeDrawer() {
  if (themeDrawer.hidden) return;
  themeBtn.setAttribute('aria-expanded', 'false');
  themeDrawer.classList.add('is-closing');
  clearTimeout(themeCloseTimer);
  themeCloseTimer = setTimeout(() => {
    themeDrawer.classList.remove('is-closing');
    themeDrawer.hidden = true;
  }, 180);
}

themeBtn.addEventListener('click', e => {
  e.stopPropagation();
  const willOpen = themeDrawer.hidden;
  closeAllDropdowns();
  if (willOpen) {
    clearTimeout(themeCloseTimer);
    themeDrawer.classList.remove('is-closing');
    themeDrawer.hidden = false;
    themeBtn.setAttribute('aria-expanded', 'true');
    applyTheme(document.documentElement.dataset.theme);
  }
});

themeDrawer.querySelectorAll('.theme-drawer__item').forEach(item => {
  item.addEventListener('click', e => {
    e.stopPropagation();
    applyTheme(item.dataset.value);
    closeThemeDrawer();
  });
});

/* ================== Боты ================== */
const sideSelectEl = document.getElementById('sideSelect');
const sideChosen = { white: 'human', black: 'human' };
let activeSide = 'white';
let bots = [];

const SHOW_TEST_KEY = 'chess.showTestBots';
const showTestChip = document.getElementById('showTestBots');
const testBotsTab = document.getElementById('testBotsTab');
let showTestBots = localStorage.getItem(SHOW_TEST_KEY) === '1';

function isGuestBot(key) {
  return /^test|^reserve/.test(key);
}

function setSideLabel(side, value) {
  if (side !== activeSide) return;
  const label = sideSelectEl.querySelector('[data-label]');
  if (value === 'human') { label.textContent = 'Человек'; return; }
  const b = bots.find(x => x.key === value);
  label.textContent = b ? `${b.name} (${b.level})` : 'Человек';
}

function pageOf(value) {
  return value === 'human' || !isGuestBot(value) ? 'main' : 'extra';
}

function makeBotItem(value, text, side) {
  const li = document.createElement('li');
  li.role = 'option';
  li.dataset.value = value;
  li.textContent = text;
  if (sideChosen[side] === value) li.setAttribute('aria-selected', 'true');
  li.addEventListener('click', e => {
    e.stopPropagation();
    if (dragMoved) return;
    chooseSide(side, value);
    closeDropdown(sideSelectEl);
  });
  return li;
}

function renderSideMenu() {
  const side = activeSide;
  const pages = sideSelectEl.querySelector('[data-pages]');
  const mainUl = pages.querySelector('[data-page="main"]');
  const extraUl = pages.querySelector('[data-page="extra"]');
  mainUl.innerHTML = '';
  extraUl.innerHTML = '';

  mainUl.appendChild(makeBotItem('human', 'Человек', side));
  for (const b of bots) {
    if (isGuestBot(b.key)) continue;
    mainUl.appendChild(makeBotItem(b.key, `${b.name} (${b.level})`, side));
  }
  for (const b of bots) {
    if (!isGuestBot(b.key)) continue;
    const li = makeBotItem(b.key, `${b.name} (${b.level})`, side);
    li.classList.add('is-guest');
    extraUl.appendChild(li);
  }
  if (!extraUl.children.length) {
    const li = document.createElement('li');
    li.textContent = 'Тестовых ботов нет';
    li.style.cursor = 'default';
    extraUl.appendChild(li);
  }
  setPage(pageOf(sideChosen[side]), false);
}

let curPage = 'main';

function setPage(page, animate = true) {
  curPage = page;
  const pages = sideSelectEl.querySelector('[data-pages]');
  pages.style.transform = page === 'extra' ? 'translateX(-50%)' : 'translateX(0)';
  if (!animate) {
    pages.classList.add('is-dragging');
    void pages.offsetWidth;
    pages.classList.remove('is-dragging');
  }
  testBotsTab.classList.toggle('is-active', page === 'extra');
}

function chooseSide(side, value) {
  if (value !== 'human' && isGuestBot(value) && !showTestBots) return;
  sideChosen[side] = value;
  setPage(pageOf(value));
  setSideLabel(side, value);
  renderSideMenu();
}

/* свайп между страницами */
let dragMoved = false;
{
  const pages = sideSelectEl.querySelector('[data-pages]');
  let startX = null, curDx = 0, pressed = false, pointerId = null;

  pages.addEventListener('pointerdown', e => {
    if (sideSelectEl.getAttribute('aria-expanded') !== 'true') return;
    pressed = true;
    pointerId = e.pointerId;
    startX = null;
    curDx = 0;
    pages.classList.add('is-dragging');
    try { pages.setPointerCapture(e.pointerId); } catch (_) {}
  });
  pages.addEventListener('pointermove', e => {
    if (!pressed || e.pointerId !== pointerId) return;
    if (startX === null) { startX = e.clientX; return; }
    curDx = e.clientX - startX;
    if (Math.abs(curDx) > 8) dragMoved = true;
    const base = curPage === 'extra' ? -50 : 0;
    pages.style.transform = `translateX(calc(${base}% + ${curDx}px))`;
  });
  const endDrag = e => {
    if (!pressed || e.pointerId !== pointerId) return;
    pressed = false;
    pages.classList.remove('is-dragging');
    if (curDx < -40 && curPage === 'main' && showTestBots) setPage('extra');
    else if (curDx > 40 && curPage === 'extra') setPage('main');
    else setPage(curPage);
    startX = null;
    curDx = 0;
    setTimeout(() => { dragMoved = false; }, 0);
  };
  pages.addEventListener('pointerup', endDrag);
  pages.addEventListener('pointercancel', endDrag);
}

/* переключатель Белые | Чёрные */
document.querySelectorAll('[data-side-tab]').forEach(btn => {
  btn.addEventListener('click', e => {
    e.stopPropagation();
    if (btn.dataset.sideTab === activeSide) return;
    activeSide = btn.dataset.sideTab;
    document.querySelectorAll('[data-side-tab]').forEach(b => {
      const on = b.dataset.sideTab === activeSide;
      b.classList.toggle('is-active', on);
      b.setAttribute('aria-selected', String(on));
    });
    renderSideMenu();
    setSideLabel(activeSide, sideChosen[activeSide]);
  });
});

/* кнопка «Тестовые»: видна только при включённой плашке, кидает на страницу тестовых */
testBotsTab.addEventListener('click', e => {
  e.stopPropagation();
  if (!showTestBots) return;
  if (sideSelectEl.getAttribute('aria-expanded') !== 'true') openDropdown(sideSelectEl);
  setPage(curPage === 'extra' ? 'main' : 'extra');
});

/* плашка-переключатель тестовых ботов */
function applyShowTestBots() {
  showTestChip.classList.toggle('is-on', showTestBots);
  showTestChip.setAttribute('aria-pressed', String(showTestBots));
  testBotsTab.hidden = !showTestBots;
  testBotsTab.setAttribute('aria-pressed', String(showTestBots));
  document.getElementById('testSep').hidden = !showTestBots;
  if (!showTestBots) {
    for (const side of ['white', 'black']) {
      if (sideChosen[side] !== 'human' && isGuestBot(sideChosen[side])) {
        sideChosen[side] = 'human';
      }
    }
    renderSideMenu();
    setSideLabel(activeSide, sideChosen[activeSide]);
  }
  localStorage.setItem(SHOW_TEST_KEY, showTestBots ? '1' : '0');
}

function toggleShowTestBots(e) {
  e.stopPropagation();
  showTestBots = !showTestBots;
  applyShowTestBots();
}

showTestChip.addEventListener('click', toggleShowTestBots);

async function loadBots() {
  try {
    const res = await fetch('/api/bots');
    bots = await res.json();
  } catch (e) {
    console.error('bots:', e);
    bots = [];
  }
  renderSideMenu();
  setSideLabel(activeSide, sideChosen[activeSide]);
}

/* ================== Задержка ================== */
const delaySelect     = document.getElementById('delaySelect');
const delayMenu       = delaySelect.querySelector('.select__menu');
const delayValueLabel = delaySelect.querySelector('[data-label]');
const DELAY_KEY = 'chess.botDelay';
let botDelay = parseFloat(localStorage.getItem(DELAY_KEY));
if (!Number.isFinite(botDelay) || botDelay < 0) botDelay = 1;

function applyDelay(val) {
  botDelay = val;
  localStorage.setItem(DELAY_KEY, String(val));
  const li = delayMenu.querySelector(`li[data-value="${val}"]`);
  delayValueLabel.textContent = li ? li.textContent : `${val} с`;
  delayMenu.querySelectorAll('li').forEach(x => {
    x.setAttribute('aria-selected', parseFloat(x.dataset.value) === val ? 'true' : 'false');
  });
}

delayMenu.querySelectorAll('li').forEach(li => {
  li.addEventListener('click', e => {
    e.stopPropagation();
    applyDelay(parseFloat(li.dataset.value));
    closeDropdown(delaySelect);
  });
});

/* ================== Комментатор ================== */
const commSelect      = document.getElementById('commentatorSelect');
const commMenu        = commSelect.querySelector('.select__menu');
const commValueLabel  = commSelect.querySelector('[data-label]');
const commSamples     = document.getElementById('commSamples');
const COMM_KEY = 'chess.commentator';
let commentators = [];
let commChosen = localStorage.getItem(COMM_KEY) || 'latest';

function setCommLabel(value) {
  if (value === 'none') { commValueLabel.textContent = 'Без комментатора'; return; }
  if (value === 'latest') { commValueLabel.textContent = 'Последний'; return; }
  const c = commentators.find(x => x.key === value);
  commValueLabel.textContent = c ? c.name : 'Последний';
}

let commSamplesQuote = null;
function renderCommSamples() {
  const c = commentators.find(x => x.key === commChosen);
  const samples = (c && Array.isArray(c.samples)) ? c.samples : [];
  if (!samples.length) {
    commSamples.innerHTML = '';
    commSamples.hidden = true;
    commSamplesQuote = null;
    return;
  }
  if (!samples.includes(commSamplesQuote)) {
    commSamplesQuote = samples[Math.floor(Math.random() * samples.length)];
  }
  const avatar = (c && c.icon === 'queen') ? '/assets/qw_chess.png'
    : (c && c.icon === 'dev') ? '/assets/dev_star.svg' : '/assets/c_white.png';
  commSamples.innerHTML = `
    <div class="comm-samples__row">
      <img class="comm-samples__avatar" src="${avatar}" alt="">
      <div class="comm-samples__bubble"></div>
    </div>`;
  commSamples.querySelector('.comm-samples__bubble').textContent = commSamplesQuote;
  commSamples.hidden = false;
  commSamples.onclick = () => {
    commSamplesQuote = samples[(samples.indexOf(commSamplesQuote) + 1 + Math.floor(Math.random() * (samples.length - 1))) % samples.length];
    renderCommSamples();
  };
}

function renderCommMenu() {
  const items = [
    { value: 'latest', text: 'Последний' },
    ...commentators.map(c => ({ value: c.key, text: `${c.name}${c.rating ? ` · ${c.rating}` : ''}` })),
    { value: 'none', text: 'Без комментатора' },
  ];
  commMenu.innerHTML = '';
  for (const it of items) {
    const li = document.createElement('li');
    li.role = 'option';
    li.dataset.value = it.value;
    li.textContent = it.text;
    if (commChosen === it.value) li.setAttribute('aria-selected', 'true');
    li.addEventListener('click', e => {
      e.stopPropagation();
      commChosen = it.value;
      localStorage.setItem(COMM_KEY, commChosen);
      setCommLabel(commChosen);
      renderCommMenu();
      renderCommSamples();
      closeDropdown(commSelect);
    });
    commMenu.appendChild(li);
  }
}

async function loadCommentators() {
  try {
    const res = await fetch('/api/bots/commentators/');
    commentators = await res.json();
  } catch (e) {
    console.error('commentators:', e);
    commentators = [];
  }
  if (commChosen !== 'latest' && commChosen !== 'none'
      && !commentators.find(c => c.key === commChosen)) {
    commChosen = 'latest';
  }
  setCommLabel(commChosen);
  renderCommMenu();
  renderCommSamples();
}

/* ================== Старт ================== */
const startBtn = document.getElementById('startBtn');
const startError = document.getElementById('startError');

function sideSpec(value) {
  return value === 'human'
    ? { type: 'human' }
    : { type: 'bot', bot: value };
}

startBtn.addEventListener('click', async () => {
  const body = {
    white: sideSpec(sideChosen.white),
    black: sideSpec(sideChosen.black),
    bot_delay: botDelay,
    commentator: commChosen,
  };

  startBtn.disabled = true;
  startError.hidden = true;
  try {
    const res = await fetch('/api/game', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(body),
    });
    if (!res.ok) {
      const t = await res.text().catch(() => '');
      throw new Error(t || res.statusText);
    }
    const g = await res.json();
    location.href = `/chess/game.html?id=${encodeURIComponent(g.id)}`;
  } catch (e) {
    startError.textContent = 'Не удалось создать партию: ' + e.message;
    startError.hidden = false;
    startBtn.disabled = false;
  }
});

/* ================== Фон темы See this: «?», «!» и глазки ================== */
(function renderMenuQMarks() {
  const host = document.getElementById('menuQmarks');
  if (!host) return;
  let a = 987654321;
  const rnd = () => {
    a |= 0; a = a + 0x6D2B79F5 | 0;
    let t = Math.imul(a ^ a >>> 15, 1 | a);
    t = t + Math.imul(t ^ t >>> 7, 61 | a) | 0;
    return ((t ^ t >>> 14) >>> 0) / 4294967296;
  };
  const eyeSVG = closed =>
    '<svg viewBox="0 0 120 64" aria-hidden="true">' +
    (closed
      ? '<path d="M10 34 Q60 52 110 34" fill="none" stroke="#fff" stroke-width="4" stroke-linecap="round"/>'
      : '<path d="M8 32 Q60 -6 112 32 Q60 70 8 32 Z" fill="none" stroke="#fff" stroke-width="4"/>' +
        '<circle cx="60" cy="32" r="15" fill="#fff"/>' +
        '<circle cx="60" cy="32" r="6.5" fill="#050506"/>') +
    '</svg>';
  for (let i = 0; i < 22; i++) {
    const s = document.createElement('span');
    const t = rnd();
    if (t < .5) {
      s.textContent = '?';
      s.style.fontSize = (16 + rnd() * 28) + 'px';
    } else if (t < .75) {
      s.textContent = '!';
      s.style.fontSize = (18 + rnd() * 26) + 'px';
    } else {
      s.classList.add('q-eye');
      s.style.width = (20 + rnd() * 26) + 'px';
      s.innerHTML = eyeSVG(rnd() < .3);
    }
    s.style.left = (4 + rnd() * 90) + '%';
    s.style.top = (4 + rnd() * 88) + '%';
    s.style.setProperty('--o', (.04 + rnd() * .07).toFixed(2));
    s.style.setProperty('--r', Math.round((rnd() - .5) * 50) + 'deg');
    s.style.setProperty('--dx', Math.round((rnd() - .5) * 26) + 'px');
    s.style.setProperty('--dy', Math.round((rnd() - .5) * 32) + 'px');
    s.style.setProperty('--d', (7 + rnd() * 8).toFixed(1) + 's');
    host.appendChild(s);
  }
})();

/* ================== Фраза See: заикания и фризы ================== */
(function scheduleSeeGlitch() {
  const phrase = document.querySelector('.see-entry__phrase');
  if (!phrase) return;
  setTimeout(() => {
    if (document.documentElement.dataset.theme === 'see-this') {
      phrase.classList.add('glitching');
      setTimeout(() => phrase.classList.remove('glitching'), 340);
      if (Math.random() < .3) {
        setTimeout(() => {
          phrase.classList.add('glitching');
          setTimeout(() => phrase.classList.remove('glitching'), 340);
        }, 550);
      }
    }
    scheduleSeeGlitch();
  }, 4000 + Math.random() * 5000);
})();

/* ================== Init ================== */
(async () => {
  applyTheme(localStorage.getItem(THEME_KEY) || 'light-purple');
  applyDelay(botDelay);
  applyShowTestBots();
  await Promise.all([loadBots(), loadCommentators()]);
})();
