/* ================== See: глаз, знаки, ритуал ================== */
const RICK = 'https://youtu.be/dQw4w9WgXcQ?si=wYqog8_d1VyuWGlW';
const TOTAL = 5;           // фигур столько же, сколько глаз — цикл плечом к плечу
const QCOUNT = 26;         // знаков вопроса на фоне
const KEY = 'see.progress';

const world = document.getElementById('world');
const qmarksEl = document.getElementById('qmarks');
const ringEl = document.getElementById('ring');
const bigEyeEl = document.getElementById('bigEye');
const countEl = document.getElementById('seeCount');
const beSeenBtn = document.getElementById('beSeen');
const forgetBtn = document.getElementById('forget');
const ritualEl = document.getElementById('ritual');
const rBoardEl = document.getElementById('rBoard');
const rHintEl = document.getElementById('rHint');
const blackoutEl = document.getElementById('blackout');

let progress = loadProgress();
let busy = false;
let ritual = null;

/* ---------- state ---------- */
function loadProgress() {
  try {
    const p = JSON.parse(localStorage.getItem(KEY));
    if (p && typeof p.eaten === 'number' && Array.isArray(p.flipped)) {
      if (!Array.isArray(p.reaped)) p.reaped = [];
      if (p.eaten > p.reaped.length) p.eaten = p.reaped.length;   // старый счёт 15-глазья не переживает новый цикл
      return p;
    }
  } catch (e) { /* забытый мусор — начинаем чисто */ }
  return { eaten: 0, flipped: [], reaped: [] };
}
function saveProgress() {
  localStorage.setItem(KEY, JSON.stringify(progress));
}

/* ---------- утилиты ---------- */
function mulberry32(a) {
  return function () {
    a |= 0; a = a + 0x6D2B79F5 | 0;
    let t = Math.imul(a ^ a >>> 15, 1 | a);
    t = t + Math.imul(t ^ t >>> 7, 61 | t) ^ t;
    return ((t ^ t >>> 14) >>> 0) / 4294967296;
  };
}

function eyeSVG(kind) {
  if (kind === 'closed') {
    return '<svg viewBox="0 0 120 64" aria-hidden="true">' +
      '<path class="eye-closed" d="M10 34 Q60 52 110 34" fill="none" stroke="#fff" stroke-width="4" stroke-linecap="round"/></svg>';
  }
  const open =
    '<g class="eye-open">' +
    '<path d="M8 32 Q60 -6 112 32 Q60 70 8 32 Z" fill="none" stroke="#fff" stroke-width="4"/>' +
    '<circle cx="60" cy="32" r="15" fill="#fff"/>' +
    '<circle cx="60" cy="32" r="6.5" fill="#050506"/>' +
    '</g>';
  const closed = '<path class="eye-closed" d="M10 34 Q60 52 110 34" fill="none" stroke="#fff" stroke-width="4" stroke-linecap="round"/>';
  return '<svg viewBox="0 0 120 64" aria-hidden="true">' + open + closed + '</svg>';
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

function playTone(freq, dur, { type = 'sine', gain = .12, when = 0, slide = 0 } = {}) {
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
  g.gain.value = .5;
  src.buffer = buf;
  src.connect(g).connect(audioCtx.destination);
  src.start(t0);
  playTone(170, .16, { type: 'triangle', gain: .3, slide: -90 });
}

function playCheek() {
  playTone(523, .16, { gain: .1 });
  playTone(659, .22, { gain: .1, when: .14 });
}

/* ---------- фон: знаки вопроса, восклицания и глаза ---------- */
function renderQMarks() {
  qmarksEl.innerHTML = '';
  for (let i = 0; i < QCOUNT; i++) {
    const rnd = mulberry32(i * 7919 + 13);
    const s = document.createElement('span');
    const t = rnd();
    const flipped = progress.flipped.includes(i);
    if (t < .5) {
      s.textContent = flipped ? '¿' : '?';
      s.style.fontSize = (16 + rnd() * 30) + 'px';
    } else if (t < .75) {
      s.textContent = flipped ? '¡' : '!';
      s.style.fontSize = (18 + rnd() * 28) + 'px';
    } else {
      s.className = 'eye eye--bg' + (flipped ? ' closed' : '');
      s.style.width = (20 + rnd() * 26) + 'px';
      s.innerHTML = eyeSVG('open') + eyeSVG('closed');
    }
    s.style.left = (4 + rnd() * 88) + '%';
    s.style.top = (4 + rnd() * 86) + '%';
    s.style.setProperty('--o', (.07 + rnd() * .13).toFixed(2));
    s.style.setProperty('--r', Math.round((rnd() - .5) * 50) + 'deg');
    s.style.setProperty('--dx', Math.round((rnd() - .5) * 34) + 'px');
    s.style.setProperty('--dy', Math.round((rnd() - .5) * 40) + 'px');
    s.style.setProperty('--d', (7 + rnd() * 8).toFixed(1) + 's');
    if (flipped) s.classList.add('flipped');
    qmarksEl.appendChild(s);
  }
}

function flipSome() {
  const pool = [];
  for (let i = 0; i < QCOUNT; i++) if (!progress.flipped.includes(i)) pool.push(i);
  const n = Math.min(2 + Math.floor(Math.random() * 2), pool.length);
  for (let k = 0; k < n; k++) {
    const idx = pool.splice(Math.floor(Math.random() * pool.length), 1)[0];
    progress.flipped.push(idx);
    const s = qmarksEl.children[idx];
    if (s) {
      if (s.classList.contains('eye--bg')) s.classList.add('closed');
      else s.textContent = s.textContent === '!' ? '¡' : '¿';
      s.classList.add('flipped');
    }
  }
  saveProgress();
}

/* ---------- глаза: рассыпаны по экрану, передний план ---------- */
function renderRing(animateLast) {
  ringEl.innerHTML = '';
  for (let i = 0; i < TOTAL; i++) {
    const rnd = mulberry32(i * 104729 + 7);
    let x, y;
    do {
      x = 8 + rnd() * 84;
      y = 10 + rnd() * 76;
    } while (Math.abs(x - 50) < 24 && Math.abs(y - 44) < 24);   // не налезаем на большой глаз
    const w = 11 + rnd() * 5;                // vmin — крупнее, они на переднем плане
    const eye = document.createElement('div');
    eye.className = 'eye' + (i < progress.eaten ? ' closed' : '');
    if (animateLast && i === progress.eaten - 1) eye.classList.add('closing-now');
    eye.innerHTML = eyeSVG('open');
    eye.style.left = x + '%';
    eye.style.top = y + '%';
    eye.style.width = w + 'vmin';
    eye.style.transform = 'translate(-50%,-50%)';
    eye.style.setProperty('--d', (9 + rnd() * 7).toFixed(1) + 's');
    eye.style.setProperty('--dx', Math.round((rnd() - .5) * 30) + 'px');
    eye.style.setProperty('--dy', Math.round((rnd() - .5) * 36) + 'px');
    eye.insertAdjacentHTML('beforeend', eyeSVG('closed'));
    ringEl.appendChild(eye);
  }
  countEl.textContent = progress.eaten + ' / ' + TOTAL;
}

/* закрыть один глаз с анимацией */
function closeNextEye() {
  const eye = ringEl.children[progress.eaten - 1];
  if (eye) eye.classList.add('closed');
  playTone(196, .3, { gain: .07, slide: -60 });
  countEl.textContent = progress.eaten + ' / ' + TOTAL;
}

/* ---------- ритуал: мрачная доска ---------- */
const R_COLS = 3, R_ROWS = 8;
const REAP_ORDER = ['P', 'N', 'B', 'R', 'K'];
const REAP_GLYPH = { P: '♙', N: '♘', B: '♗', R: '♖', K: '♔' };

function nextReapType() {
  if (progress.reaped.length >= REAP_ORDER.length) progress.reaped = [];
  return REAP_ORDER[progress.reaped.length];
}

function renderRitualBoard() {
  rBoardEl.innerHTML = '';
  rBoardEl.style.setProperty('--sq', 'min(11vmin, 46px)');
  const occ = {};
  if (ritual) {
    if (ritual.phase !== 'taken-away') occ[ritual.me.r * R_COLS + ritual.me.c] = 'me';
    if (ritual.hunter && ritual.phase === 'run') occ[ritual.hunter.r * R_COLS + ritual.hunter.c] = 'it';
  }
  for (let r = 0; r < R_ROWS; r++) {
    for (let c = 0; c < R_COLS; c++) {
      const cell = document.createElement('div');
      cell.className = 'r-cell';
      cell.style.background = (r + c) % 2 ? '#141417' : '#0e0e11';
      cell.dataset.r = r;
      cell.dataset.c = c;
      const k = r * R_COLS + c;
      if (occ[k] === 'me') {
        const p = document.createElement('div');
        p.className = 'r-piece r-piece--me';
        p.textContent = ritual.piece && REAP_GLYPH[ritual.piece] ? REAP_GLYPH[ritual.piece] : '♟';
        cell.appendChild(p);
        if (ritual.sel) cell.classList.add('is-sel');
        if (ritual.phase === 'censored') {
          const cz = document.createElement('div');
          cz.className = 'censor';
          cz.innerHTML = '<svg viewBox="0 0 120 64" aria-hidden="true">' +
            '<path d="M8 32 Q60 -6 112 32 Q60 70 8 32 Z" fill="none" stroke="#fff" stroke-width="4"/>' +
            '<circle cx="60" cy="32" r="15" fill="#fff"/>' +
            '<circle cx="60" cy="32" r="6.5" fill="#050506"/></svg>';
          cell.appendChild(cz);
        }
      }
      if (occ[k] === 'it') {
        const p = document.createElement('div');
        p.className = 'r-piece r-piece--it';
        p.textContent = '♟';
        cell.appendChild(p);
      }
      if (ritual && ritual.phase === 'censored' && ritual.seenRed && occ[k] !== 'me') {
        const dr = Math.abs(r - ritual.me.r), dc = Math.abs(c - ritual.me.c);
        if (dr <= 1 && dc <= 1 && (dr || dc)) {
          const red = document.createElement('div');
          red.className = 'r-red';
          cell.appendChild(red);
        }
      }
      cell.dataset.r = r;
      cell.dataset.c = c;
      rBoardEl.appendChild(cell);
    }
  }
  if (ritual && ritual.phase === 'run' && ritual.sel) {
    const cells = rBoardEl.children;
    for (const m of ritualMoves()) {
      const el = cells[m.r * R_COLS + m.c];
      if (el) el.classList.add('is-target');
    }
  }
}

function startRitual() {
  if (busy) return;
  busy = true;
  ritual = {
    phase: 'run',
    me: { r: 7, c: 1 },
    hunter: null,
    sel: null,
    seenRed: false,
    piece: nextReapType()
  };
  beSeenBtn.classList.add('is-gone');
  world.classList.add('is-hidden');
  rHintEl.textContent = 'беги';
  renderRitualBoard();
  ritualEl.hidden = false;
  ritualEl.classList.remove('is-hidden');
  setTimeout(() => { busy = false; }, 700);
}

function blackout(on, ms) {
  blackoutEl.classList.toggle('is-on', on);
  return new Promise(res => setTimeout(res, ms));
}

async function captureSequence() {
  busy = true;
  ritual.phase = 'taken';
  await blackout(true, 420);
  playCapture();
  await new Promise(res => setTimeout(res, 1900));
  blackoutEl.classList.remove('is-on');
  await new Promise(res => setTimeout(res, 450));
  ritual.phase = 'censored';
  ritual.hunter = null;
  ritual.sel = null;
  ritual.seenRed = false;
  rHintEl.textContent = 'шагни';
  renderRitualBoard();
  await new Promise(res => setTimeout(res, 300));
  busy = false;
}

async function finishRitual() {
  busy = true;
  ritual.phase = 'taken-away';
  rBoardEl.style.opacity = '0';
  await new Promise(res => setTimeout(res, 650));
  blackoutEl.classList.add('is-on');
  await new Promise(res => setTimeout(res, 900));
  rBoardEl.style.opacity = '';
  ritualEl.classList.add('is-hidden');
  setTimeout(() => { ritualEl.hidden = true; }, 650);
  progress.eaten++;
  progress.reaped.push(ritual.piece);
  saveProgress();
  await blackout(false, 500);
  world.classList.remove('is-hidden');
  renderQMarks();
  closeNextEye();
  if (progress.eaten >= TOTAL) {
    beSeenBtn.classList.add('is-gone');
    setTimeout(finale, 1100);
  } else {
    setTimeout(() => { beSeenBtn.classList.remove('is-gone'); }, 700);
    setTimeout(() => { busy = false; }, 800);
  }
}

async function finale() {
  bigEyeEl.classList.add('squint');
  playCheek();
  await new Promise(res => setTimeout(res, 1700));
  await blackout(true, 700);
  location.href = RICK;
}

function ritualMoves() {
  if (!ritual || ritual.phase !== 'run') return [];
  const { r, c } = ritual.me;
  const occupied = m => ritual.hunter && ritual.hunter.r === m.r && ritual.hunter.c === m.c;
  const out = [];
  const push = (rr, cc) => {
    if (rr >= 0 && rr < R_ROWS && cc >= 0 && cc < R_COLS) {
      const m = { r: rr, c: cc };
      if (!occupied(m)) out.push(m);
    }
  };
  if (ritual.piece === 'N') {
    for (const [dr, dc] of [[1,2],[1,-2],[-1,2],[-1,-2],[2,1],[2,-1],[-2,1],[-2,-1]]) push(r + dr, c + dc);
  } else if (ritual.piece === 'B') {
    for (const [dr, dc] of [[1,1],[1,-1],[-1,1],[-1,-1]]) push(r + dr, c + dc);
    push(r - 2, c - 2);
    push(r - 2, c + 2);
  } else if (ritual.piece === 'R') {
    for (const [dr, dc] of [[1,0],[-1,0],[0,1],[0,-1]]) push(r + dr, c + dc);
    push(r - 2, c);
  } else if (ritual.piece === 'K') {
    for (let dr = -1; dr <= 1; dr++) {
      for (let dc = -1; dc <= 1; dc++) {
        if (dr || dc) push(r + dr, c + dc);
      }
    }
  } else {
    for (const dc of [-1, 0, 1]) push(r - 1, c + dc);
    push(r - 2, c);
  }
  return out;
}

function spawnHunter(from) {
  let { r, c } = from;
  if (Math.abs(r - ritual.me.r) === 1 && Math.abs(c - ritual.me.c) === 1) {
    r = Math.min(R_ROWS - 1, r + 1);
  }
  ritual.hunter = { r, c };
  rHintEl.textContent = 'не оглядывайся';
}

function hunterStep() {
  const mr = ritual.me.r, mc = ritual.me.c;
  const hr = ritual.hunter.r, hc = ritual.hunter.c;
  if (Math.abs(mr - hr) === 1 && Math.abs(mc - hc) === 1) {   // диагональ — бьёт
    ritual.hunter = { r: mr, c: mc };
    captureSequence();
    return true;
  }
  const dr = Math.sign(mr - hr);                              // к игроке
  let moved = false;
  if (dr !== 0) {
    const fwd = { r: hr + dr, c: hc };
    if (fwd.r === mr && fwd.c === mc) {                       // догнала по вертикали
      ritual.hunter = fwd;
      captureSequence();
      return true;
    }
    ritual.hunter = fwd;
    moved = true;
  } else if (hc !== mc) {                                     // поджим по горизонтали
    const nc = hc + Math.sign(mc - hc);
    if (nc === mc) { ritual.hunter = { r: mr, c: mc }; captureSequence(); return true; }
    ritual.hunter = { r: hr, c: nc };
    moved = true;
  }
  if (moved) playTone(96, .22, { type: 'triangle', gain: .06, slide: -30 });
  else rHintEl.textContent = 'она ждёт';
  return false;
}

function ritualClick(e) {
  if (busy || !ritual) return;
  if (ritual.phase === 'censored') {
    if (!ritual.seenRed) {                       // нажатие — и вокруг расцветает красное
      ritual.seenRed = true;
      rHintEl.textContent = 'она смотрит';
      renderRitualBoard();
      return;
    }
    ritual.me.r -= 1;
    renderRitualBoard();
    finishRitual();
    return;
  }
  if (ritual.phase !== 'run' || !e) return;
  const cell = e.target.closest('.r-cell');
  if (!cell) return;
  const r = +cell.dataset.r, c = +cell.dataset.c;
  if (r === ritual.me.r && c === ritual.me.c) {  // выбор/снятие своей фигуры
    ritual.sel = ritual.sel ? null : { r, c };
    rHintEl.textContent = ritual.sel ? 'выбирай' : 'беги';
    renderRitualBoard();
    return;
  }
  if (!ritual.sel) return;                       // цели видны только после нажатия
  if (!ritualMoves().some(m => m.r === r && m.c === c)) return;
  const from = { ...ritual.me };
  ritual.me = { r, c };
  ritual.sel = null;
  renderRitualBoard();
  busy = true;
  setTimeout(() => {
    if (!ritual.hunter) {
      spawnHunter(from);
      renderRitualBoard();
      busy = false;
      return;
    }
    if (hunterStep()) return;
    renderRitualBoard();
    if (!ritualMoves().length) { captureSequence(); return; }   // бежать некуда
    busy = false;
  }, 380);
}

/* ---------- глюки кнопки ---------- */
const beSeenTxt = document.querySelector('.be-seen__txt');
function scheduleGlitch() {
  setTimeout(() => {
    if (beSeenTxt && !busy && !beSeenBtn.classList.contains('is-gone')) {
      beSeenTxt.classList.add('glitching');
      setTimeout(() => beSeenTxt.classList.remove('glitching'), 380);
      if (Math.random() < .3) {
        setTimeout(() => {
          beSeenTxt.classList.add('glitching');
          setTimeout(() => beSeenTxt.classList.remove('glitching'), 380);
        }, 550);
      }
    }
    scheduleGlitch();
  }, 3500 + Math.random() * 6000);
}
scheduleGlitch();

/* ---------- события ---------- */
beSeenBtn.addEventListener('click', startRitual);
rBoardEl.addEventListener('click', ritualClick);
document.addEventListener('keydown', e => {
  if (e.key === 'Enter' || e.key === ' ') ritualClick();
});
forgetBtn.addEventListener('click', () => {
  progress = { eaten: 0, flipped: [], reaped: [] };
  saveProgress();
  renderQMarks();
  renderRing(false);
  bigEyeEl.classList.remove('squint');
  beSeenBtn.classList.remove('is-gone');
});

/* ---------- старт ---------- */
bigEyeEl.innerHTML = eyeSVG('open');
renderQMarks();
renderRing(false);
if (progress.eaten >= TOTAL) beSeenBtn.classList.add('is-gone');
