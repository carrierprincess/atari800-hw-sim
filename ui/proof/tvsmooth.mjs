// tvsmooth.mjs - measures how smoothly the television picture reaches the screen.
//   node proof/tvsmooth.mjs [url] [output directory] [display Hz ...]
//
// Headless Chromium runs its display at 60 Hz whatever it is asked, so the page's
// requestAnimationFrame is replaced, before the page loads, by a clock that fires on a fixed grid
// at the display rate under test (120 and 160 Hz by default). Everything the page does once a
// display refresh is driven by that clock; the compositor of the headless browser still composites
// at its own 60 Hz, so these figures describe what the page produces for each refresh, not light
// leaving a monitor.
//
// For every refresh it records whether a new picture was drawn and how much Atari time that
// picture represents. From that:
//   updates/s       refreshes that drew a new picture
//   repeats         refreshes that showed nothing new while the computer was running
//   dropped         emulated frames never shown (the picture jumped more than one frame at once)
//   motion error    |Atari time advanced - wall time advanced| between successive pictures
//   main thread     the page thread's busy time (CDP TaskDuration) per second
import { chromium } from "playwright";
import fs from "node:fs";

const url = process.argv[2] || "http://127.0.0.1:3188/";
const out = process.argv[3] || "/home/user/dev/temp/fuji-tv-smooth";
const rates = process.argv.slice(4).map(Number).filter(Boolean);
if (!rates.length) rates.push(120, 160);
fs.mkdirSync(out, { recursive: true });
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const SECONDS = 10;
const RECIPE = process.env.TVSMOOTH_RECIPE || "800-tv-ntsc";

function clockScript(hz) {
  return `(() => {
    const P = 1000 / ${hz};
    const q = new Map(); let next = 1;
    const vs = window.__vs = { log: [], draws: 0, lastFrame: -1, hz: ${hz} };
    window.requestAnimationFrame = (cb) => { const id = next++; q.set(id, cb); return id; };
    window.cancelAnimationFrame = (id) => { q.delete(id); };
    const put = CanvasRenderingContext2D.prototype.putImageData;
    CanvasRenderingContext2D.prototype.putImageData = function (...a) {
      if (this.canvas.classList && this.canvas.classList.contains("fb-picture")) {
        vs.draws++;
        const f = window.__fb && window.__fb.frames && window.__fb.frames.get(+this.canvas.dataset.tv);
        if (f) vs.lastFrame = f.frame;
      }
      return put.apply(this, a);
    };
    const fire = () => {
      const t = performance.now();
      const cbs = [...q.values()]; q.clear();
      const d0 = vs.draws;
      for (const cb of cbs) { try { cb(t); } catch (e) { console.error(e); } }
      if (vs.log.length < 100000) vs.log.push({ t, drew: vs.draws - d0, frame: vs.lastFrame });
      const now = performance.now();
      k = Math.max(k + 1, Math.floor(now / P) + 1);         // the next refresh on the grid, never one twice
      setTimeout(fire, Math.max(0, k * P - now));
    };
    let k = Math.floor(performance.now() / P);
    setTimeout(fire, 0);
  })();`;
}

function stats(xs) {
  if (!xs.length) return { n: 0 };
  const m = xs.reduce((a, b) => a + b, 0) / xs.length;
  const sd = Math.sqrt(xs.reduce((a, b) => a + (b - m) * (b - m), 0) / xs.length);
  const s = [...xs].sort((a, b) => a - b);
  return { n: xs.length, mean: +m.toFixed(3), sd: +sd.toFixed(3), p99: +s[Math.floor(s.length * 0.99)].toFixed(3), max: +s[s.length - 1].toFixed(3) };
}

async function measure(page, cdp, hz, label) {
  const frameMs = await page.evaluate(() => window.__fbFrameMs || 0);
  const metric = async () => Object.fromEntries((await cdp.send("Performance.getMetrics")).metrics.map((m) => [m.name, m.value]));
  const presenter = await page.evaluate(() => typeof window.__fb.presentLog === "function");
  const t0 = await page.evaluate(() => performance.now());
  const a = await metric();
  await page.evaluate(() => window.__fb.presentLog && window.__fb.presentLog(true));     // start a fresh log
  await sleep(SECONDS * 1000);
  const b = await metric();
  const t1 = await page.evaluate(() => performance.now());
  const st = await page.evaluate(() => window.__fb.status.last);
  // per refresh: [page time, Atari ms shown or null when nothing new was drawn]
  let rows;
  if (presenter) {
    const log = await page.evaluate(() => window.__fb.presentLog(false));
    const ticks = await page.evaluate(([t0, t1]) => window.__vs.log.filter((r) => r.t >= t0 && r.t <= t1).length, [t0, t1]);
    const kept = log.filter((r) => r.t >= t0 && r.t <= t1);
    rows = kept.map((r) => [r.t, r.emuMs]);
    rows.ticks = ticks;
    // the set's own beam, as the worker read it at each refresh: fields (and fractions of one)
    const db = [];
    for (let i = 1; i < kept.length; i++) db.push(kept[i].beam - kept[i - 1].beam);
    rows.beam = { refreshesBeamDidNotMove: db.filter((d) => d <= 0).length, fieldsPerRefresh: stats(db) };
  } else {
    const log = await page.evaluate(([t0, t1]) => window.__vs.log.filter((r) => r.t >= t0 && r.t <= t1), [t0, t1]);
    rows = log.map((r) => [r.t, r.drew ? r.frame * frameMs : null]);
    rows.ticks = log.length;
  }
  const wall = (t1 - t0) / 1000;
  const shown = rows.filter((r) => r[1] !== null);
  let repeats = rows.ticks - shown.length, dropped = 0;
  const err = [], adv = [], gaps = [];
  for (let i = 1; i < shown.length; i++) {
    const dE = shown[i][1] - shown[i - 1][1], dW = shown[i][0] - shown[i - 1][0];
    if (dE <= 0) { repeats++; continue; }
    adv.push(dE); gaps.push(dW); err.push(Math.abs(dE - dW));
    dropped += Math.max(0, Math.round(dE / frameMs) - 1);
  }
  const taskMs = (b.TaskDuration - a.TaskDuration) * 1000;
  const r = {
    label, displayHz: hz, seconds: +wall.toFixed(2), refreshes: rows.ticks,
    refreshesPerSecond: +(rows.ticks / wall).toFixed(1),
    newPicturesPerSecond: +((adv.length + 1) / wall).toFixed(1),
    refreshesWithNothingNew: repeats, emulatedFramesNeverShown: dropped,
    atariMsPerNewPicture: stats(adv), wallMsBetweenNewPictures: stats(gaps), motionErrorMs: stats(err),
    mainThreadBusyMsPerSecond: +(taskMs / wall).toFixed(1), mainThreadBusyPercent: +(taskMs / (wall * 10)).toFixed(1),
    statusLine: st && { fps: +st.fps.toFixed(2), displayFps: st.displayFps !== undefined ? +st.displayFps.toFixed(1) : null, pct: +st.pct.toFixed(1), late: st.late, headroom: +st.headroom.toFixed(0), threads: st.threads },
    presenter: presenter ? "worker" : "page putImageData",
    tvBeam: rows.beam || null,
  };
  return r;
}

const report = [];
const browser = await chromium.launch();
for (const hz of rates) {
  const page = await browser.newPage({ viewport: { width: 1440, height: 900 } });
  page.on("console", (m) => { if (m.type() === "error") console.log("page error:", m.text()); });
  page.on("pageerror", (e) => console.log("page exception:", e.message));
  await page.addInitScript(clockScript(hz));
  // TVSMOOTH_WORKER=file serves that worker script in place of the one on disk (the page server
  // serves public/ as it is in the working tree, which another change may be half way through).
  if (process.env.TVSMOOTH_WORKER) {
    const body = fs.readFileSync(process.env.TVSMOOTH_WORKER, "utf8");
    await page.route("**/worker/bench-worker.js", (r) => r.fulfill({ body, contentType: "text/javascript",
      headers: { "Cross-Origin-Embedder-Policy": "require-corp", "Cross-Origin-Resource-Policy": "same-origin" } }));
  }
  const cdp = await page.context().newCDPSession(page);
  await cdp.send("Performance.enable");
  await page.goto(url);
  if (!(await page.locator(".fb-recipes").count())) await page.locator('[data-act="recipes"]').click();
  await page.locator(`tr[data-recipe="${RECIPE}"] [data-act="recipe-load"]`).click();
  await page.waitForFunction(() => window.__fb && window.__fb.status.last && window.__fb.status.last.status, null, { timeout: 30000 });
  await page.evaluate(async () => { window.__fbFrameMs = (await window.__fb.ready).frameMs; });
  await sleep(8000);
  await page.evaluate(async () => { window.__fbFrameMs = window.__fb.status.last.status.pal ? 1000 * 312 * 114 / 1773447 : 1000 * 262 * 114 / 1789773; });
  report.push(await measure(page, cdp, hz, "bench"));
  console.log(JSON.stringify(report[report.length - 1]));
  await page.screenshot({ path: `${out}/tv-${hz}hz-bench.png` });
  await page.locator('[data-act="tv-fill"]').first().click();
  await sleep(1500);
  report.push(await measure(page, cdp, hz, "fill window"));
  console.log(JSON.stringify(report[report.length - 1]));
  await page.screenshot({ path: `${out}/tv-${hz}hz-fill.png` });
  await page.keyboard.press("Escape");
  await page.close();
}
await browser.close();
const name = process.env.TVSMOOTH_NAME || "report";
fs.writeFileSync(`${out}/${name}.json`, JSON.stringify(report, null, 2));
console.log("saved", `${out}/${name}.json`);
