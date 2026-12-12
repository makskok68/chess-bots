/* ================== Тема ================== */
const THEME_KEY = 'chess.theme';
const THEMES = {
  'light-purple': 'Light Purple',
  'dark-purple':  'Dark Purple',
  'light-green':  'Light Green',
  'dark-green':   'Dark Green',
};

const themeSelect      = document.getElementById('themeSelect');
const themeValueLabel  = themeSelect.querySelector('[data-label]');
const themeValueSwatch = themeSelect.querySelector('.select__value .swatch');
const themeMenu        = themeSelect.querySelector('.select__menu');

function applyTheme(name) {
  if (!THEMES[name]) name = 'light-purple';
  document.documentElement.dataset.theme = name;
  localStorage.setItem(THEME_KEY, name);
  themeValueSwatch.dataset.swatch = name;
  themeValueLabel.textContent = THEMES[name];
  themeMenu.querySelectorAll('li').forEach(li => {
    li.setAttribute('aria-selected', li.dataset.value === name ? 'true' : 'false');
  });
}

themeMenu.querySelectorAll('li').forEach(li => {
  li.addEventListener('click', e => {
    e.stopPropagation();
    applyTheme(li.dataset.value);
    closeDropdown(themeSelect);
  });
});

/* ================== Дропдауны ================== */
function openDropdown(el) {
  el.setAttribute('aria-expanded', 'true');
  el.querySelector('.select__menu').hidden = false;
}
function closeDropdown(el) {
  el.setAttribute('aria-expanded', 'false');
  el.querySelector('.select__menu').hidden = true;
}
function closeAllDropdowns() {
  document.querySelectorAll('.select[aria-expanded="true"]').forEach(closeDropdown);
}
function toggleDropdown(el) {
  const open = el.getAttribute('aria-expanded') === 'true';
  closeAllDropdowns();
  if (!open) openDropdown(el);
}

document.querySelectorAll('.select').forEach(el => {
  el.addEventListener('click', e => {
    e.stopPropagation();
    toggleDropdown(el);
  });
});
document.addEventListener('click', closeAllDropdowns);
document.addEventListener('keydown', e => {
  if (e.key === 'Escape') closeAllDropdowns();
});

/* ================== Боты ================== */
const sideSelects = {
  white: document.querySelector('.select[data-side="white"]'),
  black: document.querySelector('.select[data-side="black"]'),
};
const sideChosen = { white: 'human', black: 'human' };
let bots = [];

function setSideLabel(side, value) {
  const label = sideSelects[side].querySelector('[data-label]');
  if (value === 'human') { label.textContent = 'Человек'; return; }
  const b = bots.find(x => x.key === value);
  label.textContent = b ? `${b.name} (${b.level})` : 'Человек';
}

function renderSideMenu(side) {
  const menu = sideSelects[side].querySelector('.select__menu');
  menu.innerHTML = '';

  const human = document.createElement('li');
  human.role = 'option';
  human.dataset.value = 'human';
  human.textContent = 'Человек';
  if (sideChosen[side] === 'human') human.setAttribute('aria-selected', 'true');
  human.addEventListener('click', e => {
    e.stopPropagation();
    chooseSide(side, 'human');
    closeDropdown(sideSelects[side]);
  });
  menu.appendChild(human);

  for (const b of bots) {
    const li = document.createElement('li');
    li.role = 'option';
    li.dataset.value = b.key;
    li.textContent = `${b.name} (${b.level})`;
    if (sideChosen[side] === b.key) li.setAttribute('aria-selected', 'true');
    li.addEventListener('click', e => {
      e.stopPropagation();
      chooseSide(side, b.key);
      closeDropdown(sideSelects[side]);
    });
    menu.appendChild(li);
  }
}

function chooseSide(side, value) {
  sideChosen[side] = value;
  setSideLabel(side, value);
  renderSideMenu(side);
}

async function loadBots() {
  try {
    const res = await fetch('/api/bots');
    bots = await res.json();
  } catch (e) {
    console.error('bots:', e);
    bots = [];
  }
  renderSideMenu('white');
  renderSideMenu('black');
  setSideLabel('white', sideChosen.white);
  setSideLabel('black', sideChosen.black);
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
const COMM_KEY = 'chess.commentator';
let commentators = [];
let commChosen = localStorage.getItem(COMM_KEY) || 'latest';

function setCommLabel(value) {
  if (value === 'none') { commValueLabel.textContent = 'Без комментатора'; return; }
  if (value === 'latest') { commValueLabel.textContent = 'Последний'; return; }
  const c = commentators.find(x => x.key === value);
  commValueLabel.textContent = c ? c.name : 'Последний';
}

function renderCommMenu() {
  // оставляем первые два (latest, none), пересобираем середину
  commMenu.innerHTML = '';

  const latest = document.createElement('li');
  latest.role = 'option';
  latest.dataset.value = 'latest';
  latest.textContent = 'Последний';
  if (commChosen === 'latest') latest.setAttribute('aria-selected', 'true');
  latest.addEventListener('click', e => {
    e.stopPropagation();
    chooseComm('latest');
    closeDropdown(commSelect);
  });
  commMenu.appendChild(latest);

  for (const c of commentators) {
    const li = document.createElement('li');
    li.role = 'option';
    li.dataset.value = c.key;
    const rating = c.rating ? ` · ${c.rating}` : '';
    li.textContent = `${c.name}${rating}`;
    if (commChosen === c.key) li.setAttribute('aria-selected', 'true');
    li.addEventListener('click', e => {
      e.stopPropagation();
      chooseComm(c.key);
      closeDropdown(commSelect);
    });
    commMenu.appendChild(li);
  }

  const none = document.createElement('li');
  none.role = 'option';
  none.dataset.value = 'none';
  none.textContent = 'Без комментатора';
  if (commChosen === 'none') none.setAttribute('aria-selected', 'true');
  none.addEventListener('click', e => {
    e.stopPropagation();
    chooseComm('none');
    closeDropdown(commSelect);
  });
  commMenu.appendChild(none);
}

function chooseComm(value) {
  commChosen = value;
  localStorage.setItem(COMM_KEY, value);
  setCommLabel(value);
  renderCommMenu();
}

async function loadCommentators() {
  try {
    const res = await fetch('/api/bots/commentators/');
    commentators = await res.json();
  } catch (e) {
    console.error('commentators:', e);
    commentators = [];
  }
  // если сохранённый выбор больше не существует — сбрасываем на latest
  if (commChosen !== 'latest' && commChosen !== 'none'
      && !commentators.find(c => c.key === commChosen)) {
    commChosen = 'latest';
  }
  setCommLabel(commChosen);
  renderCommMenu();
}

/* ================== Старт ================== */
const startBtn = document.getElementById('startBtn');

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
    alert('Не удалось создать партию: ' + e.message);
    startBtn.disabled = false;
  }
});

/* ================== Init ================== */
(async () => {
  applyTheme(localStorage.getItem(THEME_KEY) || 'light-purple');
  applyDelay(botDelay);
  await loadBots();
  await loadCommentators();
})();
