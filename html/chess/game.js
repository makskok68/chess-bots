/* ================== Параметры ================== */
const gameId = new URLSearchParams(location.search).get('id');
if (!gameId) location.href = '/';

const boardEl   = document.getElementById('board');
const historyEl = document.getElementById('history');
const statusEl  = document.getElementById('status');
const toastsEl  = document.getElementById('toasts');
const commEl    = document.getElementById('commentator');
const bubbleEl  = document.getElementById('commentBubble');

document.documentElement.dataset.theme =
  localStorage.getItem('chess.theme') || 'light-purple';

const BUBBLE_HIDE_MS = 5000;

let state = null;
let shownNotices = 0;
let initialLoad = true;
let selectedSquare = null;
let legalMoves = [];
let pendingPromotion = null;
let lastHistoryLen = -1;
let pollTimer = null;

let lastComment = null;
let bubbleHideTimer = null;

/* ================== FEN / квадраты ================== */
const PIECE_GLYPH = { p:'♟', n:'♞', b:'♝', r:'♜', q:'♛', k:'♚' };
const FILES = 'abcdefgh';

function parseFen(fen) {
  const board = new Array(64).fill(null);
  const parts = fen.split(' ');
  let i = 0;
  for (const ch of parts[0]) {
    if (ch === '/') continue;
    if (ch >= '1' && ch <= '8') i += +ch;
    else { board[i++] = ch; }
  }
  return { board, turn: parts[1] === 'w' ? 'w' : 'b' };
}

function squareName(i) { return FILES[i % 8] + (8 - Math.floor(i / 8)); }
function squareIndex(name) {
  return (8 - parseInt(name[1], 10)) * 8 + FILES.indexOf(name[0]);
}
function pieceColor(p) { return p === p.toUpperCase() ? 'w' : 'b'; }

/* ================== Атака клетки ================== */
function isAttacked(board, sq, byColor) {
  const r = Math.floor(sq / 8), f = sq % 8;
  const up = byColor === 'w' ? 1 : -1;
  const pawn = byColor === 'w' ? 'P' : 'p';
  for (const df of [-1, 1]) {
    const rr = r + up, ff = f + df;
    if (rr >= 0 && rr < 8 && ff >= 0 && ff < 8 && board[rr*8+ff] === pawn) return true;
  }
  const knight = byColor === 'w' ? 'N' : 'n';
  for (const [dr, df] of [[-2,-1],[-2,1],[-1,-2],[-1,2],[1,-2],[1,2],[2,-1],[2,1]]) {
    const rr = r+dr, ff = f+df;
    if (rr>=0 && rr<8 && ff>=0 && ff<8 && board[rr*8+ff] === knight) return true;
  }
  const king = byColor === 'w' ? 'K' : 'k';
  for (let dr = -1; dr <= 1; dr++) for (let df = -1; df <= 1; df++) {
    if (!dr && !df) continue;
    const rr = r+dr, ff = f+df;
    if (rr>=0 && rr<8 && ff>=0 && ff<8 && board[rr*8+ff] === king) return true;
  }
  const rook  = byColor === 'w' ? 'R' : 'r';
  const bishop= byColor === 'w' ? 'B' : 'b';
  const queen = byColor === 'w' ? 'Q' : 'q';
  for (const [dr, df] of [[-1,0],[1,0],[0,-1],[0,1]]) {
    let rr = r+dr, ff = f+df;
    while (rr>=0 && rr<8 && ff>=0 && ff<8) {
      const p = board[rr*8+ff];
      if (p) { if (p === rook || p === queen) return true; break; }
      rr += dr; ff += df;
    }
  }
  for (const [dr, df] of [[-1,-1],[-1,1],[1,-1],[1,1]]) {
    let rr = r+dr, ff = f+df;
    while (rr>=0 && rr<8 && ff>=0 && ff<8) {
      const p = board[rr*8+ff];
      if (p) { if (p === bishop || p === queen) return true; break; }
      rr += dr; ff += df;
    }
  }
  return false;
}

function findKing(board, color) {
  const king = color === 'w' ? 'K' : 'k';
  for (let i = 0; i < 64; i++) if (board[i] === king) return i;
  return -1;
}

function checkSquare(parsed) {
  const k = findKing(parsed.board, parsed.turn);
  if (k < 0) return -1;
  const opp = parsed.turn === 'w' ? 'b' : 'w';
  return isAttacked(parsed.board, k, opp) ? k : -1;
}

/* ================== Рендер доски ================== */
function renderBoard(parsed, selected, targets, checkSq) {
  boardEl.innerHTML = '';
  for (let i = 0; i < 64; i++) {
    const file = i % 8, rank = Math.floor(i / 8);
    const cell = document.createElement('div');
    cell.className = 'cell';
    cell.dataset.color = (file + rank) % 2 === 0 ? 'light' : 'dark';
    cell.dataset.idx = i;

    if (i === selected) cell.classList.add('is-selected');
    if (checkSq === i) cell.classList.add('is-check');
    if (targets.has(i)) {
      cell.classList.add('is-target');
      if (parsed.board[i]) cell.classList.add('is-capture');
    }

    if (file === 7) {
      const c = document.createElement('span');
      c.className = 'cell__coord cell__coord--rank';
      c.textContent = 8 - rank;
      cell.appendChild(c);
    }
    if (rank === 7) {
      const c = document.createElement('span');
      c.className = 'cell__coord cell__coord--file';
      c.textContent = FILES[file];
      cell.appendChild(c);
    }

    const piece = parsed.board[i];
    if (piece) {
      const span = document.createElement('span');
      span.className = 'piece';
      span.dataset.side = pieceColor(piece);
      span.textContent = PIECE_GLYPH[piece.toLowerCase()];
      cell.appendChild(span);
    }

    cell.addEventListener('click', () => onCellClick(i));
    boardEl.appendChild(cell);
  }
}

function draw() {
  if (!state) return;
  const parsed = parseFen(state.fen);
  const targets = new Set();
  for (const uci of legalMoves) targets.add(squareIndex(uci.slice(2, 4)));
  renderBoard(parsed, selectedSquare, targets, checkSquare(parsed));
  updateStatus();
  renderHistory();
}

/* ================== Статус ================== */
function myColor() {
  if (!state) return null;
  const isHuman = s => s && s.type === 'human';
  if (isHuman(state.white) && isHuman(state.black)) return state.turn;
  if (isHuman(state.white) && !isHuman(state.black)) return 'w';
  if (!isHuman(state.white) && isHuman(state.black)) return 'b';
  return null;
}

function updateStatus() {
  statusEl.classList.remove('is-over');
  if (state.status === 'finished') {
    let txt = 'Партия окончена';
    if (state.result === '1-0') txt += ' — победа белых';
    else if (state.result === '0-1') txt += ' — победа чёрных';
    else if (state.result === '1/2-1/2') txt += ' — ничья';
    statusEl.textContent = txt;
    statusEl.classList.add('is-over');
    return;
  }
  const side = state.turn === 'w' ? 'белых' : 'чёрных';
  const who = state.turn === 'w' ? state.white : state.black;
  if (who.type === 'bot') statusEl.textContent = `Ход ${side} — бот думает…`;
  else if (myColor() === state.turn) statusEl.textContent = `Ваш ход (${side})`;
  else statusEl.textContent = `Ход ${side}`;
}

/* ================== История ================== */
function renderHistory() {
  const list = (state && state.history) || [];
  if (list.length === lastHistoryLen) return;
  lastHistoryLen = list.length;

  historyEl.innerHTML = '';
  list.forEach((san, i) => {
    if (i % 2 === 0) {
      const n = document.createElement('span');
      n.className = 'history__num';
      n.textContent = (i / 2 + 1) + '.';
      historyEl.appendChild(n);
    }
    const ply = document.createElement('span');
    ply.className = 'history__ply';
    if (i === list.length - 1) ply.classList.add('is-last');
    ply.textContent = san;
    historyEl.appendChild(ply);
  });
  historyEl.scrollLeft = historyEl.scrollWidth;
}

/* ================== Тосты ================== */
function addToast(text) {
  const t = document.createElement('div');
  t.className = 'toast';
  t.textContent = text;
  toastsEl.appendChild(t);
  setTimeout(() => {
    t.classList.add('is-out');
    setTimeout(() => t.remove(), 350);
  }, 3500);
}

/* ================== Комментатор ================== */
function scheduleBubbleHide() {
  if (bubbleHideTimer) clearTimeout(bubbleHideTimer);
  bubbleHideTimer = setTimeout(() => {
    bubbleEl.classList.remove('is-visible');
    bubbleHideTimer = null;
  }, BUBBLE_HIDE_MS);
}

function showComment(text) {
  if (!commEl) return;
  if (commEl.hidden) return;

  if (!text) {
    // нет нового текста — просто перезапускаем таймер (пузырь ещё виден)
    if (bubbleEl.classList.contains('is-visible')) scheduleBubbleHide();
    return;
  }

  bubbleEl.textContent = text;
  bubbleEl.classList.add('is-visible');
  scheduleBubbleHide();
}

function updateCommentator() {
  if (!commEl) return;
  const hasCommentator = !!(state && state.commentator);
  commEl.hidden = !hasCommentator;
  if (!hasCommentator) {
    bubbleEl.classList.remove('is-visible');
    return;
  }
  if (state.comment && state.comment !== lastComment) {
    lastComment = state.comment;
    showComment(state.comment);
  }
}

/* ================== Клики / ходы ================== */
function movesFrom(idx) {
  const from = squareName(idx);
  return state.legal_moves.filter(u => u.startsWith(from));
}

async function sendMove(uci) {
  selectedSquare = null;
  legalMoves = [];
  try {
    const res = await fetch(`/api/game/${gameId}/move`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ uci }),
    });
    if (!res.ok) {
      const err = await res.json().catch(() => ({}));
      addToast('Ошибка: ' + (err.error || res.statusText));
      draw();
      return;
    }
    applyState(await res.json());
  } catch (e) {
    addToast('Сетевая ошибка: ' + e.message);
    draw();
  }
}

function onCellClick(idx) {
  if (!state || state.status !== 'playing') return;
  if (state.turn !== myColor()) return;

  const parsed = parseFen(state.fen);
  const piece = parsed.board[idx];

  if (selectedSquare === null) {
    if (piece && pieceColor(piece) === parsed.turn) {
      const mv = movesFrom(idx);
      if (mv.length) { selectedSquare = idx; legalMoves = mv; draw(); }
    }
    return;
  }

  if (idx === selectedSquare) {
    selectedSquare = null; legalMoves = []; draw(); return;
  }
  if (piece && pieceColor(piece) === parsed.turn) {
    const mv = movesFrom(idx);
    if (mv.length) { selectedSquare = idx; legalMoves = mv; draw(); return; }
  }

  const from = squareName(selectedSquare);
  const to = squareName(idx);
  const candidates = legalMoves.filter(u => u.slice(0, 2) === from && u.slice(2, 4) === to);
  if (!candidates.length) {
    selectedSquare = null; legalMoves = []; draw(); return;
  }
  if (candidates.length > 1 || candidates[0].length > 4) {
    pendingPromotion = { from, to, candidates };
    showPromotionDialog();
    return;
  }
  sendMove(candidates[0]);
}

/* ================== Промоушен ================== */
function showPromotionDialog() {
  const overlay = document.createElement('div');
  overlay.style.cssText =
    'position:fixed;inset:0;background:rgba(0,0,0,.4);display:grid;place-items:center;z-index:100';
  const box = document.createElement('div');
  box.style.cssText =
    'background:var(--surface-container);padding:16px;border-radius:16px;display:flex;gap:8px;box-shadow:var(--elev-3)';
  const me = state.turn;
  const glyph = me === 'w'
    ? { q:'♕', r:'♖', b:'♗', n:'♘' }
    : { q:'♛', r:'♜', b:'♝', n:'♞' };
  for (const p of ['q', 'r', 'b', 'n']) {
    const candidate = pendingPromotion.candidates.find(u => u.endsWith(p));
    if (!candidate) continue;
    const btn = document.createElement('button');
    btn.textContent = glyph[p];
    btn.style.cssText =
      'font-size:2rem;width:56px;height:56px;background:var(--surface);' +
      'border:1.5px solid var(--outline);border-radius:12px;cursor:pointer;color:var(--on-surface)';
    btn.addEventListener('click', () => {
      overlay.remove();
      pendingPromotion = null;
      sendMove(candidate);
    });
    box.appendChild(btn);
  }
  overlay.appendChild(box);
  document.body.appendChild(overlay);
}

/* ================== State / polling ================== */
function applyState(s) {
  if (s.turn === 'white') s.turn = 'w';
  else if (s.turn === 'black') s.turn = 'b';

  const notices = s.notices || [];
  if (initialLoad) {
    shownNotices = notices.length;
    initialLoad = false;
  } else {
    while (shownNotices < notices.length) addToast(notices[shownNotices++]);
  }
  state = s;

  if (state.status !== 'playing' || state.turn !== myColor()) {
    selectedSquare = null;
    legalMoves = [];
  }

  updateCommentator();
  draw();
}

async function poll() {
  try {
    const res = await fetch(`/api/game/${gameId}`);
    if (res.status === 404) {
      clearInterval(pollTimer);
      statusEl.textContent = 'Партия не найдена';
      statusEl.classList.add('is-over');
      return;
    }
    if (!res.ok) return;
    applyState(await res.json());
  } catch (_) { /* сеть моргнула */ }
}

/* ================== Init ================== */
(async () => {
  await poll();
  pollTimer = setInterval(poll, 600);
})();
