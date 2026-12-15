/* ================== See: её доска ==================
   Армия мертва, ферзь — последняя. Пешка вылезает из-под доски
   и догоняет. Глаз смотрит с одной клетки, вокруг него красное,
   и красное не двигается за пешкой. Попытаться остановить пешку
   может только ферзь — и это выбор игрока: за это выкидывает
   в начальное меню. Доска показывается один раз. */

const SEE_URL = '/chess/see.html';
const MENU_URL = '/';
const CHASE_KEY = 'see.chase.done';

const IS_DEV = new URLSearchParams(location.search).get('dev') === '1';
document.body.dataset.mode = IS_DEV ? 'dev' : 'norm';
if (!IS_DEV && localStorage.getItem(CHASE_KEY)) {
  location.replace(SEE_URL);
}

const boardEl = document.getElementById('board');
const chipEl = document.getElementById('chip');
const blackoutEl = document.getElementById('blackout');

/* индекс = row*8+col, row 0 — первая горизонталь (a1), вперёд = к 8-й */
const GLYPH = {
  Q: { w: '♕' }, R: { w: '♖' }, B: { w: '♗' },
  N: { w: '♘' }, P: { w: '♙' }
};

const EYE_SQ = 35;                                   // d5
const RED_SQS = new Set([26, 27, 28, 34, 36, 42, 43, 44]);
const CORPSES = { 8: 'R', 15: 'B', 10: 'N', 13: 'N', 16: 'B', 23: 'R', 25: 'P', 30: 'P' };
const Q_START = 4;                                   // e1

let queenIdx = Q_START;
let pawn = null;          // { r, c }
let ply = 0;
let selected = -1;
let legal = [];
let busy = false;
let ended = false;

const ok = (r, c) => r >= 0 && r < 8 && c >= 0 && c < 8;

/* ---------- звук ---------- */
let audioCtx = null;
function ensureAudio() {
  if (!audioCtx) {
    const AC = window.AudioContext || window.webkitAudioContext;
    if (AC) audioCtx = new AC();
  }
  if (audioCtx && audioCtx.state === 'suspended') audioCtx.resume();
}
document.addEventListener('pointerdown', ensureAudio, { once: true });

function playTone(freq, dur, { type = 'sine', gain = .1, when = 0, slide = 0 } = {}) {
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

function playCapture() {
  if (!audioCtx || audioCtx.state !== 'running') return;
  const t0 = audioCtx.currentTime;
  const len = Math.floor(audioCtx.sampleRate * .07);
  const buf = audioCtx.createBuffer(1, len, audioCtx.sampleRate);
  const d = buf.getChannelData(0);
  for (let i = 0; i < len; i++) d[i] = (Math.random() * 2 - 1) * (1 - i / len);
  const src = audioCtx.createBufferSource();
  const g = audioCtx.createGain();
  g.gain.value = .45;
  src.buffer = buf;
  src.connect(g).connect(audioCtx.destination);
  src.start(t0);
  playTone(170, .16, { type: 'triangle', gain: .28, slide: -90 });
}

/* ---------- ходы ферзя: обычная механика + две клетки вперёд ---------- */
function queenTargets(from) {
  const r = from >> 3, c = from & 7;
  const steps = [
    [1, 0], [1, 1], [1, -1],           // вперёд (на 1 и на 2 прямо — ниже)
    [0, 1], [0, -1],
    [-1, 0], [-1, 1], [-1, -1],
    [2, 0]                             // хоррор: две клетки вперёд
  ];
  const out = [];
  for (const [dr, dc] of steps) {
    const nr = r + dr, nc = c + dc;
    if (!ok(nr, nc)) continue;
    const i = nr * 8 + nc;
    if (i === EYE_SQ || RED_SQS.has(i)) continue;
    if (pawn && i === pawn.r * 8 + pawn.c) continue;
    out.push(i);
  }
  return out;
}

/* ---------- пешка ---------- */
function spawnPawn(fromSq) {
  let r = fromSq >> 3, c = fromSq & 7;
  const qr = queenIdx >> 3, qc = queenIdx & 7;
  if (Math.abs(r - qr) === 1 && Math.abs(c - qc) === 1) r -= 1;   // не впритык по диагонали
  pawn = { r, c };
  chip('не оглядывайся');
}

function pawnStep() {
  if (!pawn || ended) return;
  const qr = queenIdx >> 3, qc = queenIdx & 7;
  if (pawn.c !== qc) pawn.c += Math.sign(qc - pawn.c);
  pawn.r = Math.min(7, pawn.r + (qr === 7 ? 2 : 1));              // у стены — рывок
  playTone(96, .22, { type: 'triangle', gain: .06, slide: -30 });
  if (pawn.r === qr && pawn.c === qc) { render(); caught(); return; }
  render();
  if (Math.abs(pawn.r - qr) === 1 && Math.abs(pawn.c - qc) === 1) chip('она рядом');
}

/* ---------- конец ---------- */
async function caught() {
  if (ended) return;
  ended = true;
  busy = true;
  chip('');
  await blackout(true, 420);
  playCapture();
  await new Promise(res => setTimeout(res, 1900));
  localStorage.setItem(CHASE_KEY, '1');
  location.href = SEE_URL;
}

function attack() {
  if (ended) return;
  ended = true;
  busy = true;
  location.href = MENU_URL;
}

function blackout(on, ms) {
  blackoutEl.classList.toggle('is-on', on);
  return new Promise(res => setTimeout(res, ms));
}

/* ---------- рендер ---------- */
const EYE_SVG = '<svg viewBox="0 0 48 48" aria-hidden="true">' +
  '<path d="M6 24q18-14 36 0q-18 14-36 0z" fill="none" stroke="#fff" stroke-width="2.6"/>' +
  '<circle cx="24" cy="24" r="4.2" fill="#fff"/></svg>';

function render() {
  boardEl.innerHTML = '';
  const targets = new Set(legal);
  const pawnSq = pawn ? pawn.r * 8 + pawn.c : -1;
  for (let row = 7; row >= 0; row--) {
    for (let col = 0; col < 8; col++) {
      const i = row * 8 + col;
      const sq = document.createElement('div');
      sq.className = 'sq ' + ((row + col) % 2 ? 'sq--light' : 'sq--dark');
      sq.dataset.i = i;
      if (RED_SQS.has(i)) sq.classList.add('sq--red');
      if (i === EYE_SQ) {
        sq.classList.add('sq--eye');
        sq.insertAdjacentHTML('beforeend', EYE_SVG);
      }
      const corpse = CORPSES[i];
      if (corpse) {
        const dc = document.createElement('span');
        dc.className = 'pc pc--w pc--dead';
        dc.textContent = GLYPH[corpse].w;
        sq.appendChild(dc);
      }
      if (i === queenIdx) {
        const pc = document.createElement('span');
        pc.className = 'pc pc--w';
        pc.textContent = GLYPH.Q.w;
        sq.appendChild(pc);
      }
      if (i === pawnSq) {
        const pc = document.createElement('span');
        pc.className = 'pc pc--b';
        pc.textContent = '♟';
        sq.appendChild(pc);
      }
      if (i === selected) sq.classList.add('is-sel');
      if (targets.has(i)) sq.classList.add('is-move');
      boardEl.appendChild(sq);
    }
  }
}

function chip(text) {
  if (!text) { chipEl.hidden = true; return; }
  chipEl.hidden = false;
  chipEl.textContent = text;
}

/* ---------- глюк глаза ---------- */
function scheduleEyeGlitch() {
  setTimeout(() => {
    const eye = boardEl.querySelector('.sq--eye');
    if (eye && !ended) {
      eye.classList.add('is-glitch');
      setTimeout(() => eye.classList.remove('is-glitch'), 380);
    }
    scheduleEyeGlitch();
  }, 3500 + Math.random() * 5500);
}

/* ---------- клики ---------- */
boardEl.addEventListener('click', e => {
  if (busy || ended) return;
  const sq = e.target.closest('.sq');
  if (!sq) return;
  const i = +sq.dataset.i;
  const pawnSq = pawn ? pawn.r * 8 + pawn.c : -1;

  if (i === pawnSq) { attack(); return; }                 // попытка остановить — вон из меню

  if (pawn && Math.abs((pawn.r) - (queenIdx >> 3)) === 1 &&
      Math.abs(pawn.c - (queenIdx & 7)) === 1) { caught(); return; }   // она уже здесь

  if (i === EYE_SQ || RED_SQS.has(i)) {
    if (selected !== -1) { caught(); return; }            // шаг в красное — увидена
    return;
  }

  if (selected !== -1 && legal.includes(i)) {
    const fromSq = queenIdx;
    queenIdx = i;
    selected = -1; legal = [];
    render();
    playTone(300, .05, { gain: .08 });
    ply += 1;
    busy = true;
    chip('· · ·');
    setTimeout(() => {
      if (ply === 1) spawnPawn(fromSq);
      else pawnStep();
      if (!ended) {
        busy = false;
        legal = queenTargets(queenIdx);
        if (!legal.length) { caught(); return; }          // бежать некуда
        if (!pawn) chip('беги');
        else if (!chipEl.hidden && chipEl.textContent === '· · ·') chip('беги');
        render();
      }
    }, 480);
    return;
  }

  if (i === queenIdx) {
    selected = i;
    legal = queenTargets(i);
    if (!legal.length) { caught(); return; }
    render();
    return;
  }

  selected = -1; legal = [];
  render();
});

/* ---------- знаки вопроса на фоне ---------- */
const qmarksEl = document.getElementById('qmarks');
const QCOUNT = 26;
function mulberry32(a) {
  return function () {
    a |= 0; a = a + 0x6D2B79F5 | 0;
    let t = Math.imul(a ^ a >>> 15, 1 | a);
    t = Math.imul(a ^ a >>> 7, 61 | a) | 0;
    t = t + 0x6D2B79F5 | 0;
    let x = Math.imul(t ^ t >>> 13, 127);
    x = x + 0x6D2B79F5 | 0;
    return ((x ^ x >>> 14) >>> 0) / 4294967296;
  };
}
(function renderQMarks() {
  for (let i = 0; i < QCOUNT; i++) {
    const rnd = mulberry32(i * 7919 + 29);
    const s = document.createElement('span');
    s.textContent = '?';
    s.style.left = (4 + rnd() * 88) + '%';
    s.style.top = (4 + rnd() * 86) + '%';
    s.style.fontSize = (16 + rnd() * 30) + 'px';
    s.style.setProperty('--o', (.04 + rnd() * .08).toFixed(2));
    s.style.setProperty('--r', Math.round((rnd() - .5) * 50) + 'deg');
    s.style.setProperty('--dx', Math.round((rnd() - .5) * 30) + 'px');
    s.style.setProperty('--dy', Math.round((rnd() - .5) * 36) + 'px');
    s.style.setProperty('--d', (7 + rnd() * 8).toFixed(1) + 's');
    qmarksEl.appendChild(s);
  }
})();

/* ---------- метка на доске ---------- */
const mark = document.querySelector('.board-mark');
mark.innerHTML =
  '<svg class="mark-eye" viewBox="0 0 48 48" aria-hidden="true">' +
  '<path d="M6 24q18-14 36 0q-18 14-36 0z" fill="none" stroke="#fff" stroke-width="2.6"/>' +
  '<circle cx="24" cy="24" r="4.2" fill="#fff"/></svg>';

/* ---------- старт ---------- */
render();
chip('беги');
scheduleEyeGlitch();
