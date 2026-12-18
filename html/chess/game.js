/* ================== Параметры ================== */
import {
  PIECE_GLYPH, FILES,
  parseFen, squareName, squareIndex, pieceColor,
  checkSquare,
} from './chess-logic.js';
import { sfx } from './sounds.js';
import { initChat, refreshComments, syncChatFromState } from './chat.js';
import { initSeeFinale, maybeSeeFinale } from './see-finale.js';

const gameId = new URLSearchParams(location.search).get('id');
if (!gameId) {
  location.replace('/');
  throw new Error('нет партии в адресе');
}

const boardEl   = document.getElementById('board');
const historyEl = document.getElementById('history');
const chipEl    = document.getElementById('turnChip');
const toastsEl  = document.getElementById('toasts');

document.documentElement.dataset.theme =
  localStorage.getItem('chess.theme') || 'light-purple';

let state = null;
let shownNotices = 0;
let initialLoad = true;
let selectedSquare = null;
let legalMoves = [];
let pendingPromotion = null;
let lastHistoryKey = null;
let analTags = [];
let analFetching = false;

/* досье оценки живёт отдельно (/api/game/<id>/anal): тянем, когда
   история переросла известные теги */
async function fetchAnal() {
  if (analFetching) return;
  analFetching = true;
  try {
    const res = await fetch(`/api/game/${gameId}/anal`);
    if (res.ok) {
      const a = await res.json();
      const hist = (state && state.history) || [];
      const FULL = { bri:'brilliant', gre:'great', bes:'best', exc:'excellent',
                     inc:'inaccuracy', mis:'mistake', blo:'blunder', for:'forced' };
      const RESERVED = ['tag', 'sf', 'cmt'];
      analTags = (a.history_tags || []).map((e) => e.san ? e : {
        san: Object.keys(e).find(k => !RESERVED.includes(k)) || '',
        tag: FULL[e.tag] || e.tag,
        glyph: e[Object.keys(e).find(k => !RESERVED.includes(k))] || '',
        drop_wp: 0,
        sf: e.sf || '',
        fix: e.cmt,
      });
      lastHistoryKey = null;
      renderHistory();
    }
  } catch (_) { /* анализ подождёт следующего хода */ }
  analFetching = false;
}
let pollTimer = null;

let moveTimes = [];
let spamTimer = null;

/* ================== Рендер доски ================== */
/* lastMove — UCI последнего хода ("e2e4" / "e7e8q" / "e1g1") либо null.
   shouldAnimate — проигрывать ли анимацию перелёта фигуры. */
function renderBoard(parsed, selected, targets, checkSq, lastMove, shouldAnimate) {
  boardEl.innerHTML = '';
  const lastFrom = lastMove ? squareIndex(lastMove.slice(0, 2)) : -1;
  const lastTo   = lastMove ? squareIndex(lastMove.slice(2, 4)) : -1;
  for (let i = 0; i < 64; i++) {
    const file = i % 8, rank = Math.floor(i / 8);
    const cell = document.createElement('div');
    cell.className = 'cell';
    cell.dataset.color = (file + rank) % 2 === 0 ? 'light' : 'dark';
    cell.dataset.idx = i;

    if (i === selected) cell.classList.add('is-selected');
    if (checkSq === i) cell.classList.add('is-check');
    if (i === lastFrom || i === lastTo) cell.classList.add('is-last');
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

  if (shouldAnimate && lastMove) {
    const from = squareIndex(lastMove.slice(0, 2));
    const to = squareIndex(lastMove.slice(2, 4));
    const toCell = boardEl.querySelector(`[data-idx="${to}"]`);
    const span = toCell && toCell.querySelector('.piece');
    if (span) {
      const dx = ((from % 8) - (to % 8)) * toCell.offsetWidth;
      const dy = (Math.floor(from / 8) - Math.floor(to / 8)) * toCell.offsetHeight;
      span.style.willChange = 'transform';
      span.style.transition = 'none';
      span.style.transform = `translate3d(${dx}px, ${dy}px, 0)`;
      void span.offsetWidth;
      span.style.transition = 'transform .16s ease';
      span.style.transform = '';
      setTimeout(() => { span.style.willChange = ''; }, 220);
    }
  }
}

let lastFen = null;

function draw() {
  if (!state) return;
  syncChatFromState();
  const parsed = parseFen(state.fen);
  const targets = new Set();
  for (const uci of legalMoves) targets.add(squareIndex(uci.slice(2, 4)));
  const checkSq = checkSquare(parsed);
  const animate = state.fen !== lastFen && lastFen !== null && state.last_move;
  if (animate) {
    const prev = parseFen(lastFen);
    const toSq = squareIndex(state.last_move.slice(2, 4));
    const wasCapture = !!prev.board[toSq];
    const mate = state.status === 'finished' && state.result !== '1/2-1/2';
    let kind = 'move';
    if (mate) kind = 'end';
    else if (checkSq >= 0) kind = 'check';
    else if (wasCapture) kind = 'capture';
    sfx(kind);
  }
  renderBoard(parsed, selectedSquare, targets, checkSq, state.last_move, !!animate);
  lastFen = state.fen;
  updateChip();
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

function updateChip() {
  chipEl.hidden = false;
  chipEl.classList.remove('is-over');
  if (state.status === 'finished') {
    let txt = 'Ничья';
    if (state.result === '1-0') txt = 'Победа белых';
    else if (state.result === '0-1') txt = 'Победа чёрных';
    chipEl.textContent = txt;
    chipEl.classList.add('is-over');
    return;
  }
  const side = state.turn === 'w' ? 'белых' : 'чёрных';
  const who = state.turn === 'w' ? state.white : state.black;
  let txt = `Ход ${side}`;
  chipEl.textContent = txt;
  chipEl.dataset.turn = state.turn;
}

/* ================== История ================== */
/* Метки ходов: цена хода от серверного анализа. Плашка после хода,
   тап по ходу в истории — объяснение (версия рыбы, правка вторички). */
const TAG_INFO = {
  brilliant:  { label: 'Блестящий ход' },
  great:      { label: 'Единственный ход' },
  best:       { label: 'Лучший ход' },
  excellent:  { label: 'Хороший ход' },
  inaccuracy: { label: 'Неточность' },
  mistake:    { label: 'Ошибка' },
  blunder:    { label: 'Зевок' },
  forced:     { label: 'Вынужденный' },
};
const gradeBubble = document.getElementById('gradeBubble');
let gradeBubbleTimer = null;
let gradeCloseTimer = null;

function tagText(t) { return t.glyph ? t.san + t.glyph : t.san; }

function hideGradeBubble() {
  clearTimeout(gradeBubbleTimer);
  if (!gradeBubble || gradeBubble.hidden) return;
  clearTimeout(gradeCloseTimer);
  gradeBubble.classList.remove('is-open');
  gradeBubble.classList.add('is-closing');
  gradeCloseTimer = setTimeout(() => {
    gradeBubble.classList.remove('is-closing', 'is-above');
    gradeBubble.hidden = true;
  }, 200);
}

function showGradeBubble(tag, origin) {
  if (!gradeBubble) return;
  clearTimeout(gradeBubbleTimer);
  clearTimeout(gradeCloseTimer);
  gradeBubble.classList.remove('is-closing');
  const jelly = gradeBubble.querySelector('.grade-bubble__inner');
  if (jelly) {
    jelly.classList.remove('is-jelly');
    void jelly.offsetWidth;
    jelly.classList.add('is-jelly');
    jelly.addEventListener('animationend', () => jelly.classList.remove('is-jelly'), { once: true });
  }
  const info = TAG_INFO[tag.tag] || { label: tag.tag };
  const drop = typeof tag.drop_wp === 'number' && tag.drop_wp !== 0
    ? (tag.drop_wp > 0 ? ` −${tag.drop_wp}%` : ` +${Math.abs(tag.drop_wp)}%`)
    : '';
  gradeBubble.innerHTML = '';
  gradeBubble.dataset.tag = tag.tag;
  const head = document.createElement('div');
  head.className = 'grade-bubble__head';
  const m = document.createElement('span');
  m.className = 'grade-bubble__move';
  m.textContent = tag.san;
  const g = document.createElement('span');
  g.className = 'grade-bubble__glyph';
  g.textContent = tag.glyph || '·';
  const t = document.createElement('span');
  t.textContent = info.label;
  if (drop) {
    const d = document.createElement('span');
    d.className = 'grade-bubble__drop';
    d.textContent = drop;
    t.appendChild(d);
  }
  head.append(m, g, t);
  const inner = document.createElement('div');
  inner.className = 'grade-bubble__inner';
  inner.appendChild(head);
  if (tag.sf) {
    const sf = document.createElement('div');
    sf.className = 'grade-bubble__sf';
    sf.textContent = 'рыбка: ' + tag.sf;
    inner.appendChild(sf);
  }
  if (tag.fix) {
    const fx = document.createElement('div');
    fx.className = 'grade-bubble__fix';
    fx.textContent = tag.fix;
    inner.appendChild(fx);
  }
  gradeBubble.appendChild(inner);

  gradeBubble.hidden = false;
  gradeBubble.classList.remove('is-above');
  const bw = gradeBubble.offsetWidth;
  const bh = gradeBubble.offsetHeight;
  const r = origin ? origin.getBoundingClientRect()
                   : historyEl.getBoundingClientRect();
  let x = r.left + r.width / 2 - bw / 2;
  x = Math.max(12, Math.min(window.innerWidth - bw - 12, x));
  let y = r.bottom + 18;
  const above = y + bh > window.innerHeight - 12;
  if (above) {
    y = Math.max(12, r.top - bh - 18);
    gradeBubble.classList.add('is-above');
  }
  gradeBubble.style.left = x + 'px';
  gradeBubble.style.top = y + 'px';
  const anchorX = Math.max(14, Math.min(bw - 14, r.left + r.width / 2 - x));
  gradeBubble.style.setProperty('--caret-x', anchorX + 'px');
  void gradeBubble.offsetWidth;
  gradeBubble.classList.add('is-open');
  gradeBubbleTimer = setTimeout(hideGradeBubble, 4200);
}

/* Тап по баблу: свечение + желейка. CSS :active даёт отклик на нажатие,
   но на быстром тапе (мобила ~100мс, десктоп ~50мс) 420-мс анимация
   не успевает доиграть — :active снимается вместе с пальцем. Доигрываем
   через WAAPI (gradeBubble.animate): перекрывает уже-закончившуюся
   CSS-анимацию и играет полные 420мс после отпускания.
   hideGradeBubble — с задержкой 480мс (420 + запас), чтобы is-closing
   не оборвал анимацию. */
gradeBubble.addEventListener('click', () => {
  try {
    gradeBubble.animate([
      { transform: 'scale(1)' },
      { transform: 'scale(1.08, .92)', offset: .18 },
      { transform: 'scale(.94, 1.06)', offset: .38 },
      { transform: 'scale(1.03, .97)', offset: .58 },
      { transform: 'scale(.99, 1.01)', offset: .78 },
      { transform: 'scale(1)', offset: 1 },
    ], { duration: 420, easing: 'cubic-bezier(.34, 1.56, .64, 1)' });
  } catch (_) { /* без WAAPI — остаётся :active */ }
  clearTimeout(gradeBubbleTimer);
  gradeBubbleTimer = setTimeout(hideGradeBubble, 480);
});
historyEl.addEventListener('scroll', hideGradeBubble, { passive: true });

function renderHistory() {
  const list = (state && state.history) || [];
  const tags = analTags;
  const usable = tags.length === list.length;
  const key = list.length + ':' + (usable ? 't' : 'r');
  if (key === lastHistoryKey) return;
  lastHistoryKey = key;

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
    const tag = usable ? tags[i] : null;
    if (tag && tag.tag && tag.tag !== 'forced' && tag.tag !== 'excellent') {
      ply.classList.add('is-tag--' + tag.tag);
    }
    if (tag && tag.tag) {
      ply.classList.add('is-clickable');
      ply.addEventListener('click', () => showGradeBubble(tag, ply));
    }
    if (i === list.length - 1) ply.classList.add('is-last');
    ply.textContent = tag ? tagText(tag) : san;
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

/* спам-детектор: 5+ ходов за 5 секунд — чип сереет на 10 секунд */
function noteMoves(prevLen, newLen) {
  if (newLen <= prevLen) return;
  const now = Date.now();
  for (let i = prevLen; i < newLen; i++) moveTimes.push(now);
  moveTimes = moveTimes.filter(t => now - t <= 5000);
  if (moveTimes.length >= 5) {
    chipEl.classList.add('is-spam');
    clearTimeout(spamTimer);
    spamTimer = setTimeout(() => chipEl.classList.remove('is-spam'), 10000);
  }
}

/* ================== Клики / ходы ================== */
function movesFrom(idx) {
  const from = squareName(idx);
  return state.legal_moves.filter(u => u.startsWith(from));
}

async function sendMove(uci) {
  const prevSelected = selectedSquare;
  const prevLegal = legalMoves;
  selectedSquare = null;
  legalMoves = [];
  const restore = () => {
    selectedSquare = prevSelected;
    legalMoves = prevLegal;
    draw();
  };
  try {
    const res = await fetch(`/api/game/${gameId}/move`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ uci }),
    });
    if (!res.ok) {
      const err = await res.json().catch(() => ({}));
      addToast('Ошибка: ' + (err.error || res.statusText));
      restore();
      return;
    }
    applyState(await res.json());
  } catch (e) {
    addToast('Сетевая ошибка: ' + e.message);
    restore();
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

/* ================== State: SSE + запасной поллинг ================== */
function applyState(s) {
  if (s.turn === 'white') s.turn = 'w';
  else if (s.turn === 'black') s.turn = 'b';

  const notices = s.notices || [];
  const prevLen = state ? state.history.length : 0;
  const firstState = !state;
  if (initialLoad) {
    shownNotices = notices.length;
    initialLoad = false;
  } else {
    while (shownNotices < notices.length) addToast(notices[shownNotices++]);
  }
  state = s;
  if (s.history.length > analTags.length) fetchAnal();
  noteMoves(prevLen, s.history.length);
  if (firstState || s.history.length !== prevLen) refreshComments();

  draw();

  if (state.status !== 'playing' || state.turn !== myColor()) {
    selectedSquare = null;
    legalMoves = [];
  }
  maybeSeeFinale(s);
}

let es = null;
let slowTimer = null;

function startSlowPoll() {
  if (slowTimer) return;
  slowTimer = setInterval(poll, 60000);
}

function stopSlowPoll() {
  if (slowTimer) { clearInterval(slowTimer); slowTimer = null; }
}

async function poll() {
  try {
    const res = await fetch(`/api/game/${gameId}`);
    if (res.status === 404) {
      stopSlowPoll();
      if (es) { es.close(); es = null; }
      chipEl.hidden = false;
      chipEl.textContent = 'Партия не найдена';
      chipEl.classList.add('is-over');
      return;
    }
    if (!res.ok) return;
    applyState(await res.json());
  } catch (_) { /* сеть моргнула */ }
}

function startStream() {
  if (es) es.close();
  es = new EventSource(`/api/game/${gameId}/stream`);
  es.onmessage = e => {
    stopSlowPoll();
    applyState(JSON.parse(e.data));
  };
  es.addEventListener('missing', () => {
    stopSlowPoll();
    es.close();
    es = null;
    chipEl.hidden = false;
    chipEl.textContent = 'Партия не найдена';
    chipEl.classList.add('is-over');
  });
  es.onerror = () => startSlowPoll();
}

/* ================== Init ================== */
(async () => {
  initChat({ gameId, boardEl, getState: () => state });
  initSeeFinale({ getState: () => state, myColor, boardEl, chipEl });
  await poll();
  startStream();
})();
