// reads frames and finds the move. nothing leaves this worker but text
importScripts('core.js');
let C, mode = 'puzzle', cap = 0, buf = 0, busy = false;
const call = (f, types = [], args = []) => { const p = C.ccall(f, 'number', types, args); const s = C.UTF8ToString(p); C._ps_free(p); return s ? JSON.parse(s) : {}; };
const uses = m => C.ccall('ps_set_mode', null, ['string', 'number'], ['best', m === 'game' ? 0 : 1]);
const ready = Core().then(c => { C = c; C.ccall('ps_init', null, ['string'], ['']); uses(mode); });
function solve(st) {
  const t = performance.now();
  // a quick answer first, then a harder look. shorter in a rush
  for (const ms of mode === 'rush' ? [120, 400] : mode === 'game' ? [300] : [150, 900]) {
    const a = call('ps_analyze', ['number'], [ms]), m = a.lines && a.lines[a.pick];
    postMessage({ move: m ? { uci: m.uci, san: m.san, mate: m.mate, pv: a.pv } : null, over: a.over, fen: a.fen, took: Math.round(performance.now() - t), sure: ms >= 300 });
    if (!m || (m.mate > 0 && m.mate < 4)) break;
  }
}
function look(st) {
  postMessage({ state: st });
  if (st.status === 'new' && st.fen) { if (st.mine) solve(st); else postMessage({ theirs: true }); }
}
onmessage = async ({ data: d }) => {
  await ready;
  if (d.mode) { mode = d.mode; uses(mode); C._ps_lost(); }
  if (d.flip) { C._ps_flip(); const st = call('ps_state'); st.status = 'new'; look(st); }
  if (d.turn) { C._ps_swap_turn(); const st = call('ps_state'); st.status = 'new'; look(st); }
  if (d.lost) C._ps_lost();
  if (d.rgba) {
    const n = d.w * d.h * 4; if (n > cap) { if (buf) C._free(buf); buf = C._malloc(cap = n); }
    C.HEAPU8.set(new Uint8Array(d.rgba), buf);
    C._ps_set_desktop(d.w > d.h ? 1 : 0);
    let st; const t = performance.now();
    for (let i = 0; i < (d.still ? 3 : 1); i++) { st = call('ps_frame', ['number', 'number', 'number', 'number'], [buf, d.w, d.h, d.w * 4]); if (st.status === 'new') break; }
    st.ms = Math.round(performance.now() - t); look(st); postMessage({ next: true });
  }
};
ready.then(() => postMessage({ ready: true }), e => postMessage({ error: String(e) }));
