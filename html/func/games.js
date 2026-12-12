/* ================== Тема ================== */
document.documentElement.dataset.theme =
  localStorage.getItem('chess.theme') || 'light-purple';

/* ================== Фильтр ================== */
const filterBtn    = document.getElementById('filterBtn');
const filterDrawer = document.getElementById('filterDrawer');
let filterCloseTimer = null;

function closeFilterDrawer() {
  if (filterDrawer.hidden) return;
  filterBtn.setAttribute('aria-expanded', 'false');
  filterDrawer.classList.add('is-closing');
  clearTimeout(filterCloseTimer);
  filterCloseTimer = setTimeout(() => {
    filterDrawer.classList.remove('is-closing');
    filterDrawer.hidden = true;
  }, 180);
}

filterBtn.addEventListener('click', e => {
  e.stopPropagation();
  const willOpen = filterDrawer.hidden;
  if (!willOpen) closeFilterDrawer();
  else {
    clearTimeout(filterCloseTimer);
    filterDrawer.classList.remove('is-closing');
    filterDrawer.hidden = false;
    filterBtn.setAttribute('aria-expanded', 'true');
  }
});
document.addEventListener('click', e => {
  if (!filterDrawer.hidden && !filterDrawer.contains(e.target)) closeFilterDrawer();
});
document.addEventListener('keydown', e => {
  if (e.key === 'Escape') closeFilterDrawer();
});

const filterState = { white: 'any', black: 'any', moves: 'any' };

document.querySelectorAll('.filter-opts').forEach(group => {
  const key = group.dataset.filter;
  group.querySelectorAll('button').forEach(btn => {
    btn.addEventListener('click', e => {
      e.stopPropagation();
      filterState[key] = btn.dataset.value;
      group.querySelectorAll('button').forEach(b =>
        b.classList.toggle('is-active', b === btn));
      render();
    });
  });
});

document.getElementById('filterReset').addEventListener('click', e => {
  e.stopPropagation();
  filterState.white = 'any';
  filterState.black = 'any';
  filterState.moves = 'any';
  document.querySelectorAll('.filter-opts').forEach(group => {
    group.querySelectorAll('button').forEach(b =>
      b.classList.toggle('is-active', b.dataset.value === 'any'));
  });
  render();
});

/* ================== Партии ================== */
const listEl     = document.getElementById('gamesList');
const emptyEl    = document.getElementById('gamesEmpty');
const noMatchEl  = document.getElementById('gamesNoMatch');
let games = {};

function fullMoves(ply, winner) {
  const p = winner === 'white' ? Math.max(0, ply - 1) : ply;
  return Math.floor(p / 2);
}

function sideText(s) {
  return s && s.type === 'bot' ? `${s.bot} (бот)` : 'Человек';
}

function resultText(g) {
  if (g.status !== 'finished') return 'Идёт партия';
  if (g.winner === 'white') return 'Победа белых';
  if (g.winner === 'black') return 'Победа чёрных';
  return 'Ничья';
}

function passesFilters(id, g) {
  if (filterState.white !== 'any' && (g.white?.type || 'human') !== filterState.white) return false;
  if (filterState.black !== 'any' && (g.black?.type || 'human') !== filterState.black) return false;
  if (filterState.moves !== 'any') {
    const limit = parseInt(filterState.moves, 10);
    if (fullMoves(g.ply, g.winner) > limit) return false;
  }
  return true;
}

function render() {
  const ids = Object.keys(games).filter(id => passesFilters(id, games[id]));
  ids.sort((a, b) => (games[b].updated_at || 0) - (games[a].updated_at || 0));

  listEl.innerHTML = '';
  emptyEl.hidden = Object.keys(games).length > 0;
  noMatchEl.hidden = !(emptyEl.hidden && ids.length === 0);

  for (const id of ids) {
    const g = games[id];
    const card = document.createElement('div');
    card.className = 'game-card';
    card.setAttribute('role', 'button');
    card.tabIndex = 0;

    const head = document.createElement('div');
    head.className = 'game-card__head';
    const idEl = document.createElement('span');
    idEl.className = 'game-card__id';
    idEl.textContent = id;
    const resEl = document.createElement('span');
    resEl.className = 'game-card__result' + (g.status !== 'finished' ? ' is-playing' : '');
    resEl.textContent = resultText(g);
    head.append(idEl, resEl);

    const whiteRow = document.createElement('div');
    whiteRow.className = 'game-card__row';
    whiteRow.innerHTML = '<span>Белые</span>';
    const whiteVal = document.createElement('b');
    whiteVal.textContent = sideText(g.white);
    whiteRow.append(whiteVal);

    const blackRow = document.createElement('div');
    blackRow.className = 'game-card__row';
    blackRow.innerHTML = '<span>Чёрные</span>';
    const blackVal = document.createElement('b');
    blackVal.textContent = sideText(g.black);
    blackRow.append(blackVal);

    const movesRow = document.createElement('div');
    movesRow.className = 'game-card__row';
    movesRow.innerHTML = '<span>Полных ходов</span>';
    const movesVal = document.createElement('b');
    movesVal.textContent = String(fullMoves(g.ply, g.winner));
    movesRow.append(movesVal);

    card.append(head, whiteRow, blackRow, movesRow);
    const open = () => { location.href = `/chess/game.html?id=${encodeURIComponent(id)}`; };
    card.addEventListener('click', open);
    card.addEventListener('keydown', e => {
      if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); open(); }
    });
    listEl.appendChild(card);
  }
}

async function loadGames() {
  try {
    const res = await fetch('/api/games');
    games = await res.json();
  } catch (e) {
    console.error('games:', e);
    games = {};
  }
  render();
}

loadGames();
