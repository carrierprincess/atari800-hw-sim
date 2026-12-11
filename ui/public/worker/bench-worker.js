// bench-worker.js - runs the simulator (WebAssembly) off the page's thread.
//
// The page sends commands; this worker runs the computer in real time (or as fast as it goes),
// and sends back each set's picture as a transferable buffer, plus readouts twice a second.
// Keys are queued and played in order, each held long enough for the keyboard scan to see it,
// so none is lost however fast they arrive.
import createCore from "/core/webcore.mjs";

let M = null;
let frameMs = 1000 / 60;
let paused = false;
let fast = false;
let epoch = 0;          // wall time the pacing counts from
let done = 0;           // frames run since epoch
let late = 0;           // frames skipped because the simulator fell behind
let frameNo = 0;        // frames run in all
let lastImages = 0;
let scopeTarget = 0;
let lastScope = 0;
const tvIds = new Set();

// statistics window
let sFrames = 0, sStart = 0, sWork = 0, sEmu = 0;

const str = (p) => M.UTF8ToString(p);
function cstr(s) {
  const n = M.lengthBytesUTF8(s) + 1;
  const p = M._malloc(n);
  M.stringToUTF8(s, p, n);
  return p;
}

// ---- keyboard ----
const AK = { CTRL: 30, LSHIFT: 44 };
const HOLD = 3;                       // frames a key stays down, and up, before it may change
const keyQueue = [];                  // { akey, down }
const keyAt = new Map();              // akey -> frame of its last change
const keyDown = new Map();            // akey -> how many presses hold it

function pumpKeys() {
  while (keyQueue.length) {
    const ev = keyQueue[0];
    const at = keyAt.get(ev.akey);
    if (at !== undefined && frameNo - at < HOLD) return;
    keyQueue.shift();
    const n = keyDown.get(ev.akey) || 0;
    if (ev.down) {
      keyDown.set(ev.akey, n + 1);
      if (n === 0) { M._wc_key(ev.akey, 1); keyAt.set(ev.akey, frameNo); }
    } else if (n > 0) {
      keyDown.set(ev.akey, n - 1);
      if (n === 1) { M._wc_key(ev.akey, 0); keyAt.set(ev.akey, frameNo); }
    }
  }
}

function releaseAllKeys() {
  keyQueue.length = 0;
  for (const [akey, n] of keyDown) if (n > 0) M._wc_key(akey, 0);
  keyDown.clear();
}

// ---- pictures and readouts ----
function postImages() {
  const w = M._wc_tv_width();
  for (const id of tvIds) {
    const rows = M._wc_tv_rows(id);
    const ptr = M._wc_tv_image(id);
    if (!ptr || !rows) continue;
    const px = M.HEAPU8.slice(ptr, ptr + w * rows * 4);     // a copy the page may keep
    postMessage({ t: "frame", id, w, h: rows, buf: px.buffer, frame: frameNo }, [px.buffer]);
  }
}

function postScope() {
  if (!scopeTarget) return;
  const size = M._wc_scope_size();
  const pos = M._wc_scope_pos() >>> 0;
  const n = Math.min(8000, pos);
  if (!n) return;
  const base = M._wc_scope_samples();
  const out = new Uint8Array(n);
  for (let i = 0; i < n; i++) out[i] = M.HEAPU8[base + ((pos - n + i) & (size - 1))];
  postMessage({ t: "scope", rate: M._wc_scope_rate(), buf: out.buffer }, [out.buffer]);
}

function postBench() {
  postMessage({ t: "bench", bench: JSON.parse(str(M._wc_bench_json())) });
}

function postStatus(now) {
  const wall = now - sStart;
  if (wall < 500) return;
  const status = JSON.parse(str(M._wc_status_json()));
  postMessage({
    t: "status",
    status: hasMachine ? status : null,
    fps: (sFrames * 1000) / wall,
    pct: (sEmu / wall) * 100,                       // Atari time made per wall time
    headroom: sWork > 0 ? (sEmu / sWork) * 100 : 0, // what it could make if it never waited
    late, paused, fast, threads: M._wc_tv_threads(),
    heap: M.HEAPU8.length,
  });
  sFrames = 0; sWork = 0; sEmu = 0; sStart = now;
}

let hasMachine = false;
let machineName = "";                     // the computer's name on the bench
const COMPUTERS = new Set(["atari800", "atari800xl", "atari130xe"]);

function runOne() {
  pumpKeys();
  const t = performance.now();
  M._wc_run(1);
  sWork += performance.now() - t;
  sEmu += frameMs;
  sFrames++;
  frameNo++;
}

function tick() {
  const now = performance.now();
  let ran = 0;
  if (!paused && hasMachine) {
    if (fast) {
      do { runOne(); ran++; } while (performance.now() - now < 12);
      epoch = performance.now(); done = 0;
    } else {
      const due = Math.floor((now - epoch) / frameMs);
      if (due - done > 6) { late += due - done - 1; done = due - 1; }
      while (done < due && ran < 2) { runOne(); done++; ran++; }
    }
  }
  if (ran || now - lastImages > 200) { postImages(); lastImages = now; }
  if (now - lastScope > 100) { postScope(); lastScope = now; }
  postStatus(now);
  setTimeout(tick, fast ? 0 : 2);
}

function resync() { epoch = performance.now(); done = 0; }

async function insertCart(url, name) {
  const res = await fetch(url);
  if (!res.ok) return "no cartridge image at " + url;
  const bytes = new Uint8Array(await res.arrayBuffer());
  const p = M._malloc(bytes.length);
  M.HEAPU8.set(bytes, p);
  const n = cstr(name);
  const why = str(M._wc_cart_insert(p, bytes.length, n));
  M._free(n);
  M._free(p);
  releaseAllKeys();
  return why;
}

const handlers = {
  async init() {
    M = await createCore();
    M._wc_init();
    frameMs = M._wc_frame_seconds() * 1000;
    // The bench starts as an empty desk: the page puts the computer and everything else down.
    resync();
    sStart = performance.now();
    // Which key types each character, asked of the simulator's own keyboard table.
    const chars = {};
    for (let c = 32; c < 127; c++) chars[String.fromCharCode(c)] = M._wc_char_key(c);
    postMessage({ t: "ready", threads: 0, frameMs, chars });
    postBench();
    tick();
  },
  // Clears the desk: every set off the bench, the computer (with its cables, cartridge and drive) off it.
  clear(m) {
    releaseAllKeys();
    for (const id of tvIds) M._wc_tv_remove(id);
    tvIds.clear();
    // every block the page put down by kind (the computer, joysticks), cables and all
    for (const b of JSON.parse(str(M._wc_bench_json())).blocks) {
      if (b.type === "tv") continue;
      const p = cstr(b.name); M._wc_block_remove(p); M._free(p);
    }
    hasMachine = false;
    machineName = "";
    scopeTarget = 0;
    postMessage({ t: "reply", rid: m.rid });
    postBench();
  },
  powerCycle() { releaseAllKeys(); M._wc_power_cycle(); resync(); },
  cartBuiltin(m) {
    releaseAllKeys();
    const why = str(M._wc_cart_builtin(m.which));
    postMessage({ t: "reply", rid: m.rid, why });
    postBench();
  },
  drivePlug(m) { M._wc_drive_plug(m.on ? 1 : 0); postBench(); },
  diskInsert(m) {
    const bytes = new Uint8Array(m.buf);
    const p = M._malloc(bytes.length);
    M.HEAPU8.set(bytes, p);
    const n = cstr(m.name);
    const why = str(M._wc_disk_insert(p, bytes.length, n));
    M._free(n);
    M._free(p);
    postMessage({ t: "reply", rid: m.rid, why });
  },
  diskEject() { M._wc_disk_eject(); },
  pause(m) { paused = m.on; M._wc_set_paused(paused ? 1 : 0); resync(); },
  speed(m) { fast = m.fast; resync(); },
  power(m) { releaseAllKeys(); M._wc_power(m.on ? 1 : 0); },
  reset() { M._wc_reset(); },
  console(m) { M._wc_console(m.sw, m.down ? 1 : 0); },
  key(m) { keyQueue.push({ akey: m.akey, down: m.down }); },
  keysUp() { releaseAllKeys(); },
  paste(m) { const p = cstr(m.text); M._wc_paste(p); M._free(p); },
  tvAdd(m) {
    const id = M._wc_tv_add(m.standard === "PAL" ? 1 : 0);
    if (id >= 0) tvIds.add(id);
    postMessage({ t: "reply", rid: m.rid, id });
    postBench();
  },
  tvRemove(m) { tvIds.delete(m.id); M._wc_tv_remove(m.id); postBench(); },
  tvPower(m) { M._wc_tv_power(m.id, m.on ? 1 : 0); },
  tvInput(m) { M._wc_tv_input(m.id, m.input); },
  plug(m) {
    const why = str(M._wc_tv_plug(m.id, m.jack, m.input));
    postMessage({ t: "reply", rid: m.rid, why });
    postBench();
  },
  unplug(m) { M._wc_tv_unplug(m.id, m.input); postBench(); },
  async cart(m) {
    const why = await insertCart(m.url, m.name);
    postMessage({ t: "reply", rid: m.rid, why });
    postBench();
  },
  cartRemove() { releaseAllKeys(); M._wc_cart_remove(); postBench(); },
  scope(m) {
    scopeTarget = M._wc_scope_probe(m.target) ? m.target : 0;
    postMessage({ t: "reply", rid: m.rid, ok: scopeTarget === m.target });
  },
  blockAdd(m) {
    const p = cstr(m.type);
    const name = str(M._wc_block_add(p));
    M._free(p);
    const why = name ? "" : str(M._wc_block_refusal());
    if (name && COMPUTERS.has(m.type)) {               // the computer: the bench now has one to run
      machineName = name;
      releaseAllKeys();
      hasMachine = true;
      frameMs = M._wc_frame_seconds() * 1000;
      resync();
    }
    postMessage({ t: "reply", rid: m.rid, name, why });
    postBench();
  },
  blockRemove(m) {
    if (m.name === machineName) { releaseAllKeys(); hasMachine = false; machineName = ""; }
    const p = cstr(m.name); M._wc_block_remove(p); M._free(p);
    postBench();
  },
  blockSet(m) {
    const ps = [m.name, m.key, m.value].map(cstr);
    const why = str(M._wc_block_set(...ps));
    ps.forEach((p) => M._free(p));
    frameMs = M._wc_frame_seconds() * 1000;
    resync();
    postMessage({ t: "reply", rid: m.rid, why });
    postBench();
  },
  link(m) {
    const ps = [m.a, m.pa, m.b, m.pb].map(cstr);
    const why = str(M._wc_link(...ps));
    ps.forEach((p) => M._free(p));
    postMessage({ t: "reply", rid: m.rid, why });
    postBench();
  },
  unlink(m) { const b = cstr(m.block), p = cstr(m.port); M._wc_unlink(b, p); M._free(b); M._free(p); postBench(); },
  joystick(m) { const p = cstr(m.name); M._wc_joystick_set(p, m.bits); M._free(p); },
  audit(m) { postMessage({ t: "reply", rid: m.rid, why: str(M._wc_audit()) }); },
  threads(m) { postMessage({ t: "reply", rid: m.rid, threads: M._wc_tv_threads() }); },
  text(m) { postMessage({ t: "reply", rid: m.rid, text: str(M._wc_screen_text()) }); },
};

// Commands are handled one at a time, in the order they were sent.
let chain = Promise.resolve();
onmessage = (e) => {
  const h = handlers[e.data.t];
  if (h) chain = chain.then(() => h(e.data)).catch((err) => postMessage({ t: "error", message: String(err) }));
};
