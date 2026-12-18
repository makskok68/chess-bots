/* ================== See: мат игрока -> глаз ==================
   Против See комментатор молчит (глушит сервер). Если человек поставил
   мат — дев говорит одну сломанную фразу, всё темнеет, и игрок уходит
   на доску See (/chess/see_game.html), с неё — на /chess/see.html.
   Проигрыш или ничья — карточка "Attempt N" сверху,
   и так по победного.

   Внешние зависимости передаются через initSeeFinale:
     - getState() — текущий state партии;
     - myColor() — сторона игрока ('w' | 'b' | null);
     - boardEl, chipEl — для затемнения доски и скрытия чипа хода. */

const SEE_FINAL_LINE = 'В¿дишь ли ты &₽_+?';
const SEE_ATTEMPTS_KEY = 'see.attempts';
const SEE_COUNTED_KEY = 'see.counted';

let seeFinaleStarted = false;
let seeRematchBusy = false;

let config = {
  getState: () => null,
  myColor: () => null,
  boardEl: null,
  chipEl: null,
};

const seeAttemptEl = document.getElementById('seeAttempt');

/* ================== Init ================== */
export function initSeeFinale(cfg) {
  config = { ...config, ...cfg };
  if (seeAttemptEl) seeAttemptEl.addEventListener('click', seeRematch);
}

/* ================== Вспомогательное ================== */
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

/* ================== Баннер попыток ================== */
function updateSeeBanner() {
  if (!seeAttemptEl) return;
  const state = config.getState();
  if (!isSeeState(state)) { seeAttemptEl.hidden = true; return; }
  seeAttemptEl.hidden = false;
  seeAttemptEl.textContent = 'Attempt ' + (seeAttempts() + 1);
  const failed = state.status === 'finished' &&
    (state.result === '1/2-1/2' ||
      (state.result === '1-0' ? 'w' : state.result === '0-1' ? 'b' : null) !== config.myColor());
  seeAttemptEl.classList.toggle('is-rematch', !!failed);
}

/* ================== Рематч ================== */
async function seeRematch() {
  if (seeRematchBusy || !seeAttemptEl || !seeAttemptEl.classList.contains('is-rematch')) return;
  seeRematchBusy = true;
  const state = config.getState();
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

function onSeeFailure() {
  const state = config.getState();
  if (localStorage.getItem(SEE_COUNTED_KEY) !== state.id) {
    localStorage.setItem(SEE_COUNTED_KEY, state.id);
    localStorage.setItem(SEE_ATTEMPTS_KEY, String(seeAttempts() + 1));
  }
  updateSeeBanner();
}

/* ================== Финалка: мат -> глаз -> тьма ================== */
function startSeeFinale() {
  const state = config.getState();
  config.boardEl.classList.add('see-dim');
  config.chipEl.hidden = true;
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

/* ================== Точка входа ================== */
export function maybeSeeFinale(s) {
  if (!isSeeState(s)) return;
  updateSeeBanner();
  if (seeFinaleStarted || s.status !== 'finished') return;
  if (s.result !== '1-0' && s.result !== '0-1') { onSeeFailure(); return; }
  const winner = s.result === '1-0' ? 'w' : 'b';
  if (winner !== config.myColor()) { onSeeFailure(); return; }
  seeFinaleStarted = true;
  startSeeFinale();
}
