const $ = id => document.getElementById(id), W = new Worker('worker.js');
const cv = document.createElement('canvas'), g = cv.getContext('2d', { willReadFrequently: true });
const card = document.createElement('canvas'), k = card.getContext('2d'); card.width = 640; card.height = 300;
let stream = null, screen = null, idle = false, seen = 0, away = 0, big = '-', small = 'loading', timer = 0, sent = 0;

function show(a, b) {
  if (a !== null) big = a; if (b !== null) small = b;
  $('move').textContent = big; $('sub').textContent = small; paint();
}
// the floating window has words only, so the reader can't take it for a board
function paint() {
  k.fillStyle = '#000'; k.fillRect(0, 0, 640, 300); k.textAlign = 'center'; k.fillStyle = '#fff';
  k.font = '700 130px system-ui'; k.fillText(big, 320, 165, 600); k.font = '44px system-ui'; k.fillStyle = '#bbb'; k.fillText(small, 320, 250, 600);
}
function say(t) { if ($('say').checked) { speechSynthesis.cancel(); speechSynthesis.speak(new SpeechSynthesisUtterance(t)); } }
const spoken = m => { const n = { N: 'knight', B: 'bishop', R: 'rook', Q: 'queen', K: 'king' }[m.san[0]] || (m.san[0] === 'O' ? 'castle' : 'pawn'); return n === 'castle' ? n : `${n} ${m.uci.slice(0, 2)} to ${m.uci.slice(2, 4)}`; };

const words = { noboard: "can't see a board", unknown: "can't read the pieces", moving: 'reading', held: null, same: null, new: 'thinking' };
let lastSaid = '';
W.onmessage = ({ data: d }) => {
  if (d.error) show('-', d.error);
  if (d.ready) { idle = true; show('-', 'ready'); }
  if (d.state) {
    const w = words[d.state.status];
    if (d.state.status === 'new') { show('...', w); lastSaid = ''; }
    else if (w && big === '-') show(null, w);
    else if (d.state.status === 'noboard' || d.state.status === 'unknown') show('-', w);
    $('log').textContent = `${seen} looks, ${away} while away, ${d.state.ms ?? 0} ms each`;
  }
  if (d.theirs) show('-', 'their turn');
  if ('move' in d) {
    if (!d.move) show('-', d.over || 'no move');
    else {
      const m = d.move; show(m.san, `${m.uci.slice(0, 2)} to ${m.uci.slice(2, 4)}${m.uci[4] ? ' = ' + m.uci[4].toUpperCase() : ''}${m.mate > 0 ? ', mate in ' + m.mate : ''}${d.sure ? '' : ' ...'}`);
      if (lastSaid !== m.uci) say(spoken(m)); lastSaid = m.uci;
    }
  }
  if (d.next) { idle = true; tick(); }
};
W.onerror = e => show('-', e.message || 'the reader stopped');

function send(src, w, h, still) {
  const s = Math.min(1, 1300 / Math.min(w, h)); cv.width = Math.round(w * s); cv.height = Math.round(h * s);
  g.drawImage(src, 0, 0, cv.width, cv.height); const p = g.getImageData(0, 0, cv.width, cv.height).data.buffer;
  idle = false; seen++; if (document.hidden) away++; sent = Date.now();
  W.postMessage({ rgba: p, w: cv.width, h: cv.height, still }, [p]);
}
function tick() {
  clearTimeout(timer); if (!screen) return;
  timer = setTimeout(() => { if (screen && idle && screen.videoWidth) send(screen, screen.videoWidth, screen.videoHeight); else tick(); }, $('mode').value === 'rush' ? 30 : 100);
}
function stop(why) {
  if (stream) stream.getTracks().forEach(t => t.stop());
  stream = screen = null; clearTimeout(timer); $('go').textContent = 'watch my screen'; show('-', why);
}
function float() {
  const v = $('pip');
  if (v.requestPictureInPicture) return v.requestPictureInPicture();
  if (v.webkitSetPresentationMode) return v.webkitSetPresentationMode('picture-in-picture');
  throw new Error('no floating window in this browser');
}
$('go').onclick = async () => {
  if (stream) return stop('stopped');
  if (!navigator.mediaDevices?.getDisplayMedia) return show('-', 'this needs ios 27. use a screenshot');
  try {
    stream = await navigator.mediaDevices.getDisplayMedia({ video: { frameRate: 15 }, audio: false });
    screen = document.createElement('video'); screen.muted = screen.playsInline = true; screen.srcObject = stream; await screen.play();
    const t = stream.getVideoTracks()[0]; t.onended = () => stop('sharing ended'); t.onmute = () => show(null, 'paused by the phone'); t.onunmute = () => show(null, 'reading');
    seen = away = 0; $('go').textContent = 'stop'; W.postMessage({ lost: true }); show('-', 'reading'); tick();
  } catch (e) { stop(e.name === 'NotAllowedError' ? 'sharing not allowed' : e.message); }
};
$('float').onclick = async () => { try { await float(); } catch (e) { show(null, 'floating: ' + e.message); } };
$('pic').onchange = async e => {
  const f = e.target.files[0]; e.target.value = ''; if (!f) return;
  try { const b = await createImageBitmap(f); W.postMessage({ lost: true }); show('...', 'reading'); send(b, b.width, b.height, true); b.close(); } catch (x) { show('-', "can't open that picture"); }
};
$('mode').onchange = e => { W.postMessage({ mode: e.target.value }); show('-', stream ? 'reading' : 'ready'); };
$('flip').onclick = () => W.postMessage({ flip: true });
$('turn').onclick = () => W.postMessage({ turn: true });
document.addEventListener('visibilitychange', () => { if (!document.hidden && screen) screen.play().catch(() => {}); });
paint(); const v = $('pip'); v.srcObject = card.captureStream(5); v.play().catch(() => {}); setInterval(paint, 1000);
