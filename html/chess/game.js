/* ================== Параметры ================== */
const gameId = new URLSearchParams(location.search).get('id');
if (!gameId) {
  location.replace('/');
  throw new Error('нет партии в адресе');
}

const boardEl   = document.getElementById('board');
const historyEl = document.getElementById('history');
const chipEl    = document.getElementById('turnChip');
const toastsEl  = document.getElementById('toasts');
const chatBtn   = document.getElementById('chatBtn');
const chatBadge = document.getElementById('chatBadge');
const chatSheet = document.getElementById('chatSheet');
const chatTitle = document.getElementById('chatTitle');
const chatLog   = document.getElementById('chatLog');

document.documentElement.dataset.theme =
  localStorage.getItem('chess.theme') || 'light-purple';

let state = null;
let shownNotices = 0;
let initialLoad = true;
let selectedSquare = null;
let legalMoves = [];
let pendingPromotion = null;
let lastHistoryKey = null;
let pollTimer = null;

let chatCloseTimer = null;
let moveTimes = [];
let spamTimer = null;
let comments = [];

/* ================== Звуки ходов ================== */
let audioCtx = null;
function ensureAudio() {
  if (!audioCtx) {
    const AC = window.AudioContext || window.webkitAudioContext;
    if (AC) audioCtx = new AC();
  }
  if (audioCtx && audioCtx.state === 'suspended') audioCtx.resume();
}
document.addEventListener('pointerdown', ensureAudio, { once: true });

function playTone(freq, dur, { type = 'sine', gain = .2, when = 0, slide = 0 } = {}) {
  if (!audioCtx || audioCtx.state !== 'running') return;
  const t0 = audioCtx.currentTime + when;
  const osc = audioCtx.createOscillator();
  const g = audioCtx.createGain();
  osc.type = type;
  osc.frequency.setValueAtTime(freq, t0);
  if (slide) osc.frequency.exponentialRampToValueAtTime(Math.max(40, freq + slide), t0 + dur);
  g.gain.setValueAtTime(gain, t0);
  g.gain.exponentialRampToValueAtTime(.0001, t0 + dur);
  osc.connect(g).connect(audioCtx.destination);
  osc.start(t0);
  osc.stop(t0 + dur + .02);
}

function playNoise(dur, gain = .25) {
  if (!audioCtx || audioCtx.state !== 'running') return;
  const t0 = audioCtx.currentTime;
  const len = Math.max(1, Math.floor(audioCtx.sampleRate * dur));
  const buf = audioCtx.createBuffer(1, len, audioCtx.sampleRate);
  const data = buf.getChannelData(0);
  for (let i = 0; i < len; i++) data[i] = (Math.random() * 2 - 1) * (1 - i / len);
  const src = audioCtx.createBufferSource();
  src.buffer = buf;
  const g = audioCtx.createGain();
  g.gain.value = gain;
  const f = audioCtx.createBiquadFilter();
  f.type = 'lowpass';
  f.frequency.value = 1200;
  src.connect(f).connect(g).connect(audioCtx.destination);
  src.start(t0);
}

function sfx(kind) {
  ensureAudio();
  if (!audioCtx || audioCtx.state !== 'running') return;
  if (kind === 'move')    { playTone(260, .09, { type: 'triangle', gain: .3, slide: -120 }); playNoise(.04, .12); }
  else if (kind === 'capture') { playNoise(.09, .3); playTone(180, .1, { type: 'triangle', gain: .28, slide: -90 }); }
  else if (kind === 'check')   { playTone(660, .09, { gain: .18 }); playTone(880, .12, { gain: .18, when: .09 }); }
  else if (kind === 'end')     { playTone(523, .16, { type: 'triangle', gain: .2 }); playTone(392, .2, { type: 'triangle', gain: .2, when: .14 }); playTone(262, .3, { type: 'triangle', gain: .22, when: .3 }); }
}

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
function renderBoard(parsed, selected, targets, checkSq, animateMove) {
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

  if (animateMove) {
    const from = squareIndex(animateMove.slice(0, 2));
    const to = squareIndex(animateMove.slice(2, 4));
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
  if (state.commentator_title) chatTitle.textContent = state.commentator_title;
  chatSheet.dataset.icon = state.commentator_icon || 'pawn';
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
  renderBoard(parsed, selectedSquare, targets, checkSq, animate ? state.last_move : null);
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
  if (who.type === 'bot') txt += ' — бот думает…';
  else if (myColor() === state.turn) txt = `Ваш ход (${side})`;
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
const TAG_PILL = ['brilliant', 'great', 'inaccuracy', 'mistake', 'blunder'];

const gradePill = document.getElementById('gradePill');
const gradeCard = document.getElementById('gradeCard');
let gradePillTimer = null;
let gradeCardTimer = null;

function tagText(t) { return t.glyph ? t.san + t.glyph : t.san; }

function showGradePill(tag) {
  if (!gradePill) return;
  const info = TAG_INFO[tag.tag];
  if (!info) return;
  gradePill.textContent = `${tag.glyph} ${info.label}`;
  gradePill.dataset.tag = tag.tag;
  gradePill.classList.remove('is-out');
  gradePill.hidden = false;
  void gradePill.offsetWidth;
  clearTimeout(gradePillTimer);
  gradePillTimer = setTimeout(() => {
    gradePill.classList.add('is-out');
    gradePillTimer = setTimeout(() => { gradePill.hidden = true; }, 320);
  }, 2600);
}

function showGradeCard(tag, origin) {
  if (!gradeCard) return;
  clearTimeout(gradeCardTimer);
  const info = TAG_INFO[tag.tag] || { label: tag.tag };
  const drop = typeof tag.drop_wp === 'number' && tag.drop_wp !== 0
    ? (tag.drop_wp > 0 ? `−${tag.drop_wp}%` : `+${Math.abs(tag.drop_wp)}%`)
    : '';
  gradeCard.innerHTML = '';
  gradeCard.dataset.tag = tag.tag;
  gradeCard.classList.remove('is-open');
  const head = document.createElement('div');
  head.className = 'grade-card__head';
  const m = document.createElement('span');
  m.className = 'grade-card__move';
  m.textContent = tagText(tag);
  const g = document.createElement('span');
  g.className = 'grade-card__glyph';
  g.textContent = tag.glyph || '·';
  const t = document.createElement('span');
  t.className = 'grade-card__label';
  t.textContent = info.label;
  head.append(m, g, t);
  if (drop) {
    const d = document.createElement('span');
    d.className = 'grade-card__drop';
    d.textContent = drop;
    head.appendChild(d);
  }
  gradeCard.appendChild(head);
  if (tag.sf) {
    const sf = document.createElement('div');
    sf.className = 'grade-card__sf';
    sf.textContent = 'рыба: ' + tag.sf;
    gradeCard.appendChild(sf);
  }
  if (tag.fix) {
    const fx = document.createElement('div');
    fx.className = 'grade-card__fix';
    fx.textContent = tag.fix;
    gradeCard.appendChild(fx);
  }
  gradeCard.hidden = false;
  if (origin && origin.getBoundingClientRect) {
    const r = origin.getBoundingClientRect();
    const cw = Math.min(360, window.innerWidth - 24);
    const ch = gradeCard.offsetHeight;
    let x = r.left + r.width / 2 - cw / 2;
    x = Math.max(12, Math.min(window.innerWidth - cw - 12, x));
    let y = r.bottom + 8;
    if (y + ch > window.innerHeight - 12) y = Math.max(12, r.top - ch - 8);
    gradeCard.style.right = 'auto';
    gradeCard.style.bottom = 'auto';
    gradeCard.style.left = x + 'px';
    gradeCard.style.top = y + 'px';
    gradeCard.style.maxWidth = cw + 'px';
  }
  void gradeCard.offsetWidth;
  gradeCard.classList.add('is-open');
  gradeCardTimer = setTimeout(() => { gradeCard.hidden = true; }, 6000);
}

if (gradeCard) gradeCard.addEventListener('click', () => {
  clearTimeout(gradeCardTimer);
  gradeCard.hidden = true;
});

function renderHistory() {
  const list = (state && state.history) || [];
  const tags = (state && state.history_tags) || [];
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
      ply.addEventListener('click', e => showGradeCard(tag, e.currentTarget));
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

/* ================== Чат комментатора ================== */
function commentByPly() {
  const map = {};
  for (const c of comments) map[c.ply] = c;
  return map;
}

let commentsCursor = 0;
let lastCommentOk = 0;
const COMMENT_RESYNC_MS = 30000;

async function fetchComments(full) {
  const ctrl = ('AbortController' in window) ? new AbortController() : null;
  const timer = ctrl ? setTimeout(() => ctrl.abort(), COMMENT_RESYNC_MS) : null;
  try {
    const res = await fetch(`/api/game/${gameId}/comment`, full ? {
      signal: ctrl ? ctrl.signal : undefined,
    } : {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ after: commentsCursor }),
      signal: ctrl ? ctrl.signal : undefined,
    });
    if (!res.ok) throw new Error('bad status');
    const d = await res.json();
    const fresh = d.comments || [];
    if (full) {
      comments = fresh.slice();
      commentsCursor = comments.length ? comments[comments.length - 1].ply : 0;
    } else {
      for (const c of fresh) {
        if (c.ply > commentsCursor) {
          comments.push(c);
          commentsCursor = c.ply;
        }
      }
      if ((d.total || 0) < comments.length) return fetchComments(true);
    }
    lastCommentOk = Date.now();
    updateCommentUI();
  } catch (e) {
    if (!full) {
      try { await fetchComments(true); } catch (e2) { /* следующий ход повторит */ }
    }
  } finally {
    if (timer) clearTimeout(timer);
  }
}

function refreshComments() {
  const needFull = !lastCommentOk || (Date.now() - lastCommentOk > COMMENT_RESYNC_MS);
  fetchComments(needFull);
}

function updateCommentUI() {
  const totalComments = comments.length;
  if (chatSheet.hidden) {
    chatBadge.hidden = totalComments === 0;
    chatBadge.textContent = totalComments > 9 ? '9+' : String(totalComments);
    if (totalComments) {
      const last = comments[totalComments - 1];
      if (last && last.ply > lastBubblePly) {
        lastBubblePly = last.ply;
        showChatBubble(last);
      }
    }
  } else {
    chatBadge.hidden = true;
    renderChat();
  }
}

function renderChat() {
  chatLog.innerHTML = '';
  const list = (state && state.history) || [];
  const cmts = commentByPly();
  if (!list.length) {
    const p = document.createElement('p');
    p.className = 'chat-log__empty';
    p.textContent = 'Партия ещё не начата.';
    chatLog.appendChild(p);
    return;
  }
  let shown = 0;
  list.forEach((san, i) => {
    const cmt = cmts[i + 1];
    if (!cmt) return;
    const sys = document.createElement('div');
    sys.className = 'chat-log__sys';
    sys.textContent = `${i / 2 + 1}${i % 2 === 0 ? '.' : '…'} ${san}`;
    chatLog.appendChild(sys);
    const msg = document.createElement('div');
    msg.className = 'chat-log__msg';
    msg.textContent = cmt.text;
    chatLog.appendChild(msg);
    if (cmt.sticker) {
      const img = document.createElement('img');
      img.className = 'chat-log__sticker';
      img.src = cmt.sticker;
      img.alt = '';
      img.loading = 'lazy';
      chatLog.appendChild(img);
    }
    shown++;
  });
  if (!shown) {
    const p = document.createElement('p');
    p.className = 'chat-log__empty';
    p.textContent = 'Пока тихо. Комментатор ещё ничего не сказал.';
    chatLog.appendChild(p);
  }
  chatLog.scrollTop = chatLog.scrollHeight;
}

function updateChatTop() {
  const rect = boardEl.getBoundingClientRect();
  const top = Math.max(rect.bottom, Math.round(window.innerHeight * 0.3));
  chatSheet.style.setProperty('--chat-top', top + 'px');
}

let chatBubbleEl = null;
let chatBubbleTimer = null;
let lastBubblePly = -1;

function hideChatBubble() {
  if (!chatBubbleEl) return;
  const el = chatBubbleEl;
  clearTimeout(chatBubbleTimer);
  chatBubbleEl = null;
  if (el.classList.contains('is-out')) return;
  el.classList.add('is-out');
  setTimeout(() => el.remove(), 260);
}

function showChatBubble(cmt) {
  if (!cmt || !chatSheet.hidden) return;
  hideChatBubble();
  const b = document.createElement('div');
  b.className = 'chat-bubble';
  b.setAttribute('data-icon', state.commentator_icon || 'pawn');
  b.innerHTML =
    '<span class="chat-bubble__av" aria-hidden="true">' +
    '<svg class="pawn-ic" viewBox="0 0 24 24"><path d="M12 2a3.2 3.2 0 0 1 2.1 5.6A6 6 0 0 1 17.6 13h-2.4l1.8 8H7l1.8-8H6.4a6 6 0 0 1 3.5-5.4A3.2 3.2 0 0 1 12 2z"/></svg>' +
    '<svg class="queen-ic" viewBox="0 0 24 24"><path d="M12 2.2a1.7 1.7 0 0 1 .9 3.14l1.9 4.06 3.4-2.6a1.7 1.7 0 1 1 1.3 1.9l-2.1 6.5H6.6l-2.1-6.5a1.7 1.7 0 1 1 1.3-1.9l3.4 2.6 1.9-4.06A1.7 1.7 0 0 1 12 2.2z"/><path d="M6.9 16.4h10.2L16.3 21H7.7z"/></svg>' +
    '<svg class="dev-ic" viewBox="0 0 24 24"><path d="M12 1c1 6.5 4.5 10 11 11-6.5 1-10 4.5-11 11-1-6.5-4.5-10-11-11 6.5-1 10-4.5 11-11z"/></svg>' +
    '</span>';
  const body = document.createElement('div');
  body.className = 'chat-bubble__body';
  const txt = document.createElement('div');
  txt.className = 'chat-bubble__text';
  txt.textContent = cmt.text;
  body.appendChild(txt);
  if (cmt.sticker) {
    const img = document.createElement('img');
    img.className = 'chat-bubble__sticker';
    img.src = cmt.sticker;
    img.alt = '';
    img.loading = 'lazy';
    body.appendChild(img);
  }
  b.appendChild(body);
  b.addEventListener('click', () => { hideChatBubble(); setChatOpen(true); }, { once: true });
  document.body.appendChild(b);
  chatBubbleEl = b;
  chatBubbleTimer = setTimeout(hideChatBubble, 6000);
}

function setChatOpen(open) {
  clearTimeout(chatCloseTimer);
  chatBtn.classList.toggle('is-open', open);
  if (open) {
    updateChatTop();
    hideChatBubble();
    chatSheet.classList.remove('is-closing');
    chatSheet.hidden = false;
    chatBadge.hidden = true;
    renderChat();
  } else {
    chatSheet.classList.add('is-closing');
    chatCloseTimer = setTimeout(() => {
      chatSheet.classList.remove('is-closing');
      chatSheet.hidden = true;
    }, 200);
  }
}

chatBtn.addEventListener('click', () => setChatOpen(chatSheet.hidden));
window.addEventListener('resize', () => {
  if (!chatSheet.hidden) updateChatTop();
});
document.addEventListener('keydown', e => {
  if (e.key === 'Escape' && !chatSheet.hidden) setChatOpen(false);
});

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
  noteMoves(prevLen, s.history.length);
  if (firstState || s.history.length !== prevLen) refreshComments();

  if (s.history.length > prevLen && s.history_tags
      && s.history_tags.length === s.history.length) {
    const last = s.history_tags[s.history.length - 1];
    if (last && TAG_PILL.includes(last.tag) && !firstState) showGradePill(last);
  }

  if (state.status !== 'playing' || state.turn !== myColor()) {
    selectedSquare = null;
    legalMoves = [];
  }

  draw();
  maybeSeeFinale(s);
}

/* ================== See: мат игрока -> глаз ==================
   Против See комментатор молчит (глушит сервер). Если человек поставил
   мат — дев говорит одну сломанную фразу, всё темнеет, и игрок уходит
   на доску See (/chess/see_game.html), с неё — на /chess/see.html.
   Проигрыш или ничья — карточка "Attempt N" сверху,
   и так по победного. */
const SEE_FINAL_LINE = 'В¿дишь ли ты &₽_+?';
const SEE_ATTEMPTS_KEY = 'see.attempts';
const SEE_COUNTED_KEY = 'see.counted';
let seeFinaleStarted = false;
let seeRematchBusy = false;

const seeAttemptEl = document.getElementById('seeAttempt');

function seeAttempts() {
  return parseInt(localStorage.getItem(SEE_ATTEMPTS_KEY) || '0', 10) || 0;
}

function isSeeState(s) {
  return !!(s && ((s.white && s.white.bot === 'see') || (s.black && s.black.bot === 'see')));
}

function seeEyeSVG(inStar) {
  const eye =
    '<path d="M9 24q15-12 30 0q-15 12-30 0z" fill="none" stroke="#fff" stroke-width="2.4"/>' +
    '<circle cx="24" cy="24" r="4" fill="#fff"/>';
  if (!inStar) {
    return '<svg viewBox="0 0 48 48" aria-hidden="true">' + eye + '</svg>';
  }
  return '<svg viewBox="0 0 48 48" aria-hidden="true">' +
    '<path d="M24 8c1 8 4.5 11.5 12.5 12.5-8 1-11.5 4.5-12.5 12.5-1-8-4.5-11.5-12.5-12.5C19.5 19.5 23 16 24 8z" fill="#F7B500"/>' +
    eye + '</svg>';
}

function updateSeeBanner() {
  if (!seeAttemptEl) return;
  if (!isSeeState(state)) { seeAttemptEl.hidden = true; return; }
  seeAttemptEl.hidden = false;
  seeAttemptEl.textContent = 'Attempt ' + (seeAttempts() + 1);
  const failed = state.status === 'finished' &&
    (state.result === '1/2-1/2' ||
      (state.result === '1-0' ? 'w' : state.result === '0-1' ? 'b' : null) !== myColor());
  seeAttemptEl.classList.toggle('is-rematch', !!failed);
}

async function seeRematch() {
  if (seeRematchBusy || !seeAttemptEl || !seeAttemptEl.classList.contains('is-rematch')) return;
  seeRematchBusy = true;
  try {
    const res = await fetch('/api/game', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({
        white: state.white,
        black: state.black,
        bot_delay: state.bot_delay,
        commentator: state.commentator || 'latest',
      }),
    });
    if (!res.ok) throw new Error(res.statusText);
    const g = await res.json();
    location.href = `/chess/game.html?id=${encodeURIComponent(g.id)}`;
  } catch (e) {
    seeRematchBusy = false;
  }
}

if (seeAttemptEl) seeAttemptEl.addEventListener('click', seeRematch);

function onSeeFailure() {
  if (localStorage.getItem(SEE_COUNTED_KEY) !== state.id) {
    localStorage.setItem(SEE_COUNTED_KEY, state.id);
    localStorage.setItem(SEE_ATTEMPTS_KEY, String(seeAttempts() + 1));
  }
  updateSeeBanner();
}

function maybeSeeFinale(s) {
  if (!isSeeState(s)) return;
  updateSeeBanner();
  if (seeFinaleStarted || s.status !== 'finished') return;
  if (s.result !== '1-0' && s.result !== '0-1') { onSeeFailure(); return; }
  const winner = s.result === '1-0' ? 'w' : 'b';
  if (winner !== myColor()) { onSeeFailure(); return; }
  seeFinaleStarted = true;
  startSeeFinale();
}

function startSeeFinale() {
  boardEl.classList.add('see-dim');
  chipEl.hidden = true;
  if (seeAttemptEl) seeAttemptEl.hidden = true;

  const isDev = state.commentator === 'dev';
  const bubble = document.createElement('div');
  bubble.className = 'see-bubble';
  bubble.innerHTML =
    '<span class="see-bubble__av" aria-hidden="true">' + seeEyeSVG(isDev) + '</span>' +
    '<span class="see-bubble__text" id="seeText"></span>';
  document.body.appendChild(bubble);

  const txtEl = bubble.querySelector('#seeText');
  let i = 0;
  const tick = setInterval(() => {
    txtEl.textContent = SEE_FINAL_LINE.slice(0, ++i);
    if (i >= SEE_FINAL_LINE.length) {
      clearInterval(tick);
      setTimeout(() => {
        const dark = document.createElement('div');
        dark.className = 'see-blackout';
        document.body.appendChild(dark);
        requestAnimationFrame(() => dark.classList.add('is-on'));
        setTimeout(() => { location.href = '/chess/see_game.html'; }, 1200);
      }, 2400);
    }
  }, 55);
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
  await poll();
  startStream();
})();
