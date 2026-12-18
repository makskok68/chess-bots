/* ================== Чат комментатора ==================
   Шторка чата, бейдж, входящий пузырь, поллинг комментариев.
   Полностью автономен: DOM, состояние (comments, курсор),
   обработчики (клик по кнопке, Escape, resize) — внутри.
   Снаружи только три точки входа:
     - initChat({ gameId, boardEl, getState }) — один раз при старте;
     - refreshComments() — при смене истории (зовёт applyState);
     - syncChatFromState() — при смене state (зовёт draw). */

let config = {
  gameId: '',
  boardEl: null,
  getState: () => null,
};

const chatBtn   = document.getElementById('chatBtn');
const chatBadge = document.getElementById('chatBadge');
const chatSheet = document.getElementById('chatSheet');
const chatTitle = document.getElementById('chatTitle');
const chatLog   = document.getElementById('chatLog');

let comments = [];
let commentsCursor = 0;
let lastCommentOk = 0;
const COMMENT_RESYNC_MS = 30000;

let chatBubbleEl = null;
let chatBubbleTimer = null;
let lastBubblePly = -1;
let chatCloseTimer = null;

/* ================== Init ================== */
export function initChat(cfg) {
  config = { ...config, ...cfg };
  chatBtn.addEventListener('click', () => setChatOpen(chatSheet.hidden));
  window.addEventListener('resize', () => {
    if (!chatSheet.hidden) updateChatTop();
  });
  document.addEventListener('keydown', e => {
    if (e.key === 'Escape' && !chatSheet.hidden) setChatOpen(false);
  });
}

/* Заголовок и иконка комментатора — из state. Зовётся из draw(). */
export function syncChatFromState() {
  const state = config.getState();
  if (!state) return;
  if (state.commentator_title) chatTitle.textContent = state.commentator_title;
  chatSheet.dataset.icon = state.commentator_icon || 'pawn';
}

/* ================== Поллинг комментариев ================== */
export function refreshComments() {
  const needFull = !lastCommentOk || (Date.now() - lastCommentOk > COMMENT_RESYNC_MS);
  fetchComments(needFull);
}

async function fetchComments(full) {
  const ctrl = ('AbortController' in window) ? new AbortController() : null;
  const timer = ctrl ? setTimeout(() => ctrl.abort(), COMMENT_RESYNC_MS) : null;
  try {
    const res = await fetch(`/api/game/${config.gameId}/comment`, full ? {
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

function commentByPly() {
  const map = {};
  for (const c of comments) map[c.ply] = c;
  return map;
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
  const state = config.getState();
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
  const rect = config.boardEl.getBoundingClientRect();
  const top = Math.max(rect.bottom, Math.round(window.innerHeight * 0.3));
  chatSheet.style.setProperty('--chat-top', top + 'px');
}

/* ================== Входящий пузырь ================== */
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
  const state = config.getState();
  const b = document.createElement('div');
  b.className = 'chat-bubble';
  b.setAttribute('data-icon', (state && state.commentator_icon) || 'pawn');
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

/* ================== Шторка ================== */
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
