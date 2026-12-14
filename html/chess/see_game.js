/* ================== See: партия K+Q против K ==================
   Первая версия: вместо полноценного бота — загнанный в угол король.
   Комментатор-дев молчит всю партию. Мат игрока → реплика → глаз. */

const RICK = 'https://youtu.be/dQw4w9WgXcQ?si=wYqog8_d1VyuWGlW';
const SEE_URL = '/chess/see.html';

const boardEl = document.getElementById('board');
const chipEl = document.getElementById('chip');
const bubbleEl = document.getElementById('bubble');
const bubbleAvEl = bubbleEl.querySelector('.bubble__av');
const bubbleTextEl = document.getElementById('bubbleText');
const blackoutEl = document.getElementById('blackout');

const IS_DEV = new URLSearchParams(location.search).get('dev') === '1';
document.body.dataset.mode = IS_DEV ? 'dev' : 'norm';

/* ---------- мини-шахматы: K+Q против K ---------- */
/* индекс = row*8+col, row 0 — первая горизонталь (a1), белые снизу */
const GLYPH = { K: { w: '♔', b: '♚' }, Q: { w: '♕', b: '♛' } };

function startBoard() {
  const bd = new Array(64).fill(null);
  bd[0 * 8 + 4] = { c: 'w', t: 'K' };   // Ke1
  bd[1 * 8 + 0] = { c: 'w', t: 'Q' };   // Qa2
  bd[7 * 8 + 7] = { c: 'b', t: 'K' };   // Kh8
  return bd;
}

let bd = startBoard();
let selected = -1;
let legal = [];
let busy = false;

const DIRS = [[1,0],[-1,0],[0,1],[0,-1],[1,1],[1,-1],[-1,1],[-1,-1]];
const ok = (r, c) => r >= 0 && r < 8 && c >= 0 && c < 8;
const cheb = (a, b) => Math.max(Math.abs((a >> 3) - (b >> 3)), Math.abs((a & 7) - (b & 7)));

function findKing(b, color) {
  for (let i = 0; i < 64; i++) {
    const p = b[i];
    if (p && p.c === color && p.t === 'K') return i;
  }
  return -1;
}

function attacked(b, sq, by) {
  const r = sq >> 3, c = sq & 7;
  for (const [dr, dc] of DIRS) {                      // чужой король
    const kr = r + dr, kc = c + dc;
    if (!ok(kr, kc)) continue;
    const p = b[kr * 8 + kc];
    if (p && p.c === by && p.t === 'K') return true;
  }
  for (const [dr, dc] of DIRS) {                      // чужой ферзь по лучам
    let kr = r + dr, kc = c + dc;
    while (ok(kr, kc)) {
      const p = b[kr * 8 + kc];
      if (p) {
        if (p.c === by && p.t === 'Q') return true;
        break;
      }
      kr += dr; kc += dc;
    }
  }
  return false;
}

function applyMove(b, m) {
  const nb = b.slice();
  nb[m.to] = nb[m.from];
  nb[m.from] = null;
  return nb;
}

function legalMoves(b, side) {
  const out = [];
  for (let i = 0; i < 64; i++) {
    const p = b[i];
    if (!p || p.c !== side) continue;
    const r = i >> 3, c = i & 7;
    const steps = [];
    if (p.t === 'K') {
      for (const [dr, dc] of DIRS) {
        const nr = r + dr, nc = c + dc;
        if (ok(nr, nc)) steps.push(nr * 8 + nc);
      }
    } else {
      for (const [dr, dc] of DIRS) {
        let nr = r + dr, nc = c + dc;
        while (ok(nr, nc)) {
          steps.push(nr * 8 + nc);
          if (b[nr * 8 + nc]) break;
          nr += dr; nc += dc;
        }
      }
    }
    for (const to of steps) {
      const t = b[to];
      if (t && t.c === side) continue;
      const nb = applyMove(b, { from: i, to });
      if (!attacked(nb, findKing(nb, side), side === 'w' ? 'b' : 'w')) out.push({ from: i, to });
    }
  }
  return out;
}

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

/* ---------- рендер ---------- */
function render() {
  boardEl.innerHTML = '';
  const targets = new Set(legal.map(m => m.to));
  for (let row = 7; row >= 0; row--) {
    for (let col = 0; col < 8; col++) {
      const i = row * 8 + col;
      const sq = document.createElement('div');
      sq.className = 'sq ' + ((row + col) % 2 ? 'sq--light' : 'sq--dark');
      sq.dataset.i = i;
      const p = bd[i];
      if (p) {
        const pc = document.createElement('span');
        pc.className = 'pc pc--' + p.c;
        pc.textContent = GLYPH[p.t][p.c];
        sq.appendChild(pc);
      }
      if (i === selected) sq.classList.add('is-sel');
      if (targets.has(i)) sq.classList.add(bd[i] ? 'is-cap' : 'is-move');
      boardEl.appendChild(sq);
    }
  }
}

function chip(text) {
  if (!text) { chipEl.hidden = true; return; }
  chipEl.hidden = false;
  chipEl.textContent = text;
}

/* ---------- See ходит ---------- */
function seeTurn() {
  const moves = legalMoves(bd, 'b');
  if (!moves.length) {
    const k = findKing(bd, 'b');
    if (attacked(bd, k, 'w')) { onPlayerMate(); }
    else { softReset(); }
    return;
  }
  let best = null, bestScore = -Infinity;
  const wq = bd.findIndex(p => p && p.c === 'w' && p.t === 'Q');
  const wk = findKing(bd, 'w');
  for (const m of moves) {
    const nb = applyMove(bd, m);
    const bk = findKing(nb, 'b');
    const dQ = wq === -1 ? 9 : cheb(bk, wq);
    const dK = cheb(bk, wk);
    const corner = (bk === 0 || bk === 7 || bk === 56 || bk === 63) ? -1.5 : 0;
    const score = dQ * 3 + dK + corner + Math.random() * .6;
    if (score > bestScore) { bestScore = score; best = m; }
  }
  const captured = bd[best.to];
  bd = applyMove(bd, best);
  selected = -1; legal = [];
  render();
  if (captured) playCapture(); else playTone(220, .06, { gain: .07 });
  if (!bd.some(p => p && p.c === 'w' && p.t === 'Q')) { softReset(); return; }
  chip('твой ход');
  busy = false;
}

/* мягкий сброс: пат или съеденный ферзь — доска молча исправляется */
async function softReset() {
  busy = true;
  chip('');
  await new Promise(res => setTimeout(res, 700));
  boardEl.classList.add('is-dim');
  await new Promise(res => setTimeout(res, 500));
  bd = startBoard();
  selected = -1; legal = [];
  render();
  boardEl.classList.remove('is-dim');
  chip('твой ход');
  busy = false;
}

/* ---------- мат: реплика и переход ---------- */
const FINAL_LINE = 'В¿дишь ли ты &₽_+?';

function devStarEye() {
  return '<svg viewBox="0 0 48 48" aria-hidden="true">' +
    '<path d="M24 8c1 8 4.5 11.5 12.5 12.5-8 1-11.5 4.5-12.5 12.5-1-8-4.5-11.5-12.5-12.5C19.5 19.5 23 16 24 8z" fill="#F7B500"/>' +
    '<path d="M17.5 24.5q6.5-5.5 13 0q-6.5 5.5-13 0z" fill="none" stroke="#fff" stroke-width="1.8"/>' +
    '<circle cx="24" cy="24.5" r="2" fill="#fff"/></svg>';
}

function plainEye() {
  return '<svg viewBox="0 0 48 48" aria-hidden="true">' +
    '<path d="M6 24q18-14 36 0q-18 14-36 0z" fill="none" stroke="#fff" stroke-width="2.6"/>' +
    '<circle cx="24" cy="24" r="4.2" fill="#fff"/></svg>';
}

function onPlayerMate() {
  busy = true;
  chip('');
  boardEl.classList.add('is-dim');
  setTimeout(() => {
    bubbleAvEl.innerHTML = IS_DEV ? devStarEye() : plainEye();
    bubbleEl.hidden = false;
    let i = 0;
    const tick = setInterval(() => {
      bubbleTextEl.textContent = FINAL_LINE.slice(0, ++i);
      if (i >= FINAL_LINE.length) {
        clearInterval(tick);
        setTimeout(async () => {
          blackoutEl.classList.add('is-on');
          await new Promise(res => setTimeout(res, 1100));
          location.href = SEE_URL;
        }, 2400);
      }
    }, 55);
  }, 700);
}

/* ---------- клики ---------- */
boardEl.addEventListener('click', e => {
  if (busy) return;
  const sq = e.target.closest('.sq');
  if (!sq) return;
  const i = +sq.dataset.i;
  const move = legal.find(m => m.to === i);
  if (move) {
    const captured = bd[move.to];
    bd = applyMove(bd, move);
    selected = -1; legal = [];
    render();
    if (captured) playCapture(); else playTone(300, .05, { gain: .08 });
    busy = true;
    chip('· · ·');
    setTimeout(seeTurn, 480);
    return;
  }
  const p = bd[i];
  if (p && p.c === 'w') {
    selected = i;
    legal = legalMoves(bd, 'w').filter(m => m.from === i);
    render();
  } else {
    selected = -1; legal = [];
    render();
  }
});

/* ---------- метка на доске ---------- */
const mark = document.querySelector('.board-mark');
mark.innerHTML =
  '<svg class="mark-star" viewBox="0 0 48 48" aria-hidden="true">' +
  '<path d="M24 8c1 8 4.5 11.5 12.5 12.5-8 1-11.5 4.5-12.5 12.5-1-8-4.5-11.5-12.5-12.5C19.5 19.5 23 16 24 8z" fill="#F7B500"/>' +
  '<path d="M17.5 24.5q6.5-5.5 13 0q-6.5 5.5-13 0z" fill="none" stroke="#fff" stroke-width="1.8"/>' +
  '<circle cx="24" cy="24.5" r="2" fill="#fff"/></svg>' +
  '<svg class="mark-eye" viewBox="0 0 48 48" aria-hidden="true">' +
  '<path d="M6 24q18-14 36 0q-18 14-36 0z" fill="none" stroke="#fff" stroke-width="2.6"/>' +
  '<circle cx="24" cy="24" r="4.2" fill="#fff"/></svg>';

/* ---------- старт ---------- */
render();
chip('твой ход');
