/* ================== Звуки ходов ==================
   Web Audio: тоны и шум для move / capture / check / end.
   Полностью автономны. Единственный внешний вход — sfx(kind). */

let audioCtx = null;

function ensureAudio() {
  if (!audioCtx) {
    const AC = window.AudioContext || window.webkitAudioContext;
    if (AC) audioCtx = new AC();
  }
  if (audioCtx && audioCtx.state === 'suspended') audioCtx.resume();
}

/* Браузерная политика автозапуска: AudioContext просыпается
   по первому pointerdown. Один раз — дальше просто resume(). */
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

export function sfx(kind) {
  ensureAudio();
  if (!audioCtx || audioCtx.state !== 'running') return;
  if (kind === 'move')    { playTone(260, .09, { type: 'triangle', gain: .3, slide: -120 }); playNoise(.04, .12); }
  else if (kind === 'capture') { playNoise(.09, .3); playTone(180, .1, { type: 'triangle', gain: .28, slide: -90 }); }
  else if (kind === 'check')   { playTone(660, .09, { gain: .18 }); playTone(880, .12, { gain: .18, when: .09 }); }
  else if (kind === 'end')     { playTone(523, .16, { type: 'triangle', gain: .2 }); playTone(392, .2, { type: 'triangle', gain: .2, when: .14 }); playTone(262, .3, { type: 'triangle', gain: .22, when: .3 }); }
}
