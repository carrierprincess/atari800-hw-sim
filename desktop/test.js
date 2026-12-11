// test.js - start-up check, run only when FUJIBENCH_TEST=FILE is set (see main.js). Loads the
// "130XE + TV" in NTSC recipe, waits for BASIC's READY on the set, takes pictures through the
// window's own capture, measures, writes the figures to FILE as JSON and quits.
"use strict";

const { app } = require("electron");
const fs = require("node:fs");
const path = require("node:path");

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

module.exports = async function run(win, outFile) {
  const wc = win.webContents;
  const dir = path.dirname(path.resolve(outFile));
  const js = (code) => wc.executeJavaScript(code, true);
  const until = async (code, ms) => {
    const t0 = Date.now();
    while (Date.now() - t0 < ms) { try { if (await js(code)) return Date.now() - t0; } catch { /* page loading */ } await sleep(100); }
    return null;
  };
  const shot = async (name) => { const img = await wc.capturePage(); const f = path.join(dir, name); fs.writeFileSync(f, img.toPNG()); return f; };
  const memoryMb = () => +(app.getAppMetrics().reduce((s, m) => s + m.memory.workingSetSize, 0) / 1024).toFixed(0);
  const r = { shots: [] };
  try {
    await new Promise((ok) => wc.once("did-finish-load", ok));
    r.loadedAtEpochMs = Date.now();
    r.uptimeAtLoadS = +process.uptime().toFixed(2);
    const row = 'document.querySelector(\'tr[data-recipe="130xe-tv-ntsc"] [data-act="recipe-load"]\')';
    if ((await until(`!!${row}`, 30000)) === null) throw new Error("the recipe table did not appear");
    r.startupToRecipeTableS = +process.uptime().toFixed(2);
    r.recipeTableAtEpochMs = Date.now();
    r.shots.push(await shot("01-recipes.png"));
    // the simulator reports its first status once its worker is up; a Load before that is not taken
    r.simReadyAfterTableMs = await until("!!(window.__fb && window.__fb.status.last)", 30000);
    const t0 = Date.now();
    await js(`${row}.click()`);
    const ready = await until("window.__fb && window.__fb.screenText().then((t) => /READY/i.test(t))", 30000);
    r.loadToReadyMs = ready === null ? null : Date.now() - t0;
    r.screenText = (await js("window.__fb.screenText()")).trim();
    await sleep(1500);
    r.shots.push(await shot("02-130xe-ready.png"));
    r.page = await js(`({ crossOriginIsolated: self.crossOriginIsolated, sharedArrayBuffer: typeof SharedArrayBuffer,
      userAgent: navigator.userAgent })`);
    const a = await js("window.__fb.status.last");
    await sleep(10000);
    const b = await js("window.__fb.status.last");
    r.pacing = { seconds: 10, frames: b.status.frames - a.status.frames, fps: +b.fps.toFixed(2),
      percentOfRealTime: +b.pct.toFixed(1), headroomPercent: +b.headroom.toFixed(0), tvThreads: b.threads, late: b.late - a.late,
      statusLine: await js("document.querySelector('.fb-status').innerText") };
    r.memoryMb = memoryMb();
    r.processes = app.getAppMetrics().map((m) => ({ type: m.type, mb: +(m.memory.workingSetSize / 1024).toFixed(0), cpu: +m.cpu.percentCPUUsage.toFixed(1) }));
    // F11: the page fills the window with the set, and the window goes full screen
    await js("document.querySelector('.react-flow__node-tv')?.click()");
    wc.sendInputEvent({ type: "keyDown", keyCode: "F11" }); wc.sendInputEvent({ type: "keyUp", keyCode: "F11" });
    await sleep(1500);
    r.f11 = { fill: await js("!!document.querySelector('.fb-fill')"), fullScreen: win.isFullScreen() };
    r.shots.push(await shot("03-f11-fill.png"));
    wc.sendInputEvent({ type: "keyDown", keyCode: "Escape" }); wc.sendInputEvent({ type: "keyUp", keyCode: "Escape" });
    await sleep(1500);
    r.escape = { fill: await js("!!document.querySelector('.fb-fill')"), fullScreen: win.isFullScreen() };
    r.window = { title: win.getTitle(), bounds: win.getBounds() };
    // a bench file dropped on the window, as from the file manager (FUJIBENCH_TEST_DROP=FILE.json)
    const drop = process.env.FUJIBENCH_TEST_DROP;
    if (drop) {
      const text = fs.readFileSync(drop, "utf8");
      await js(`(() => { const dt = new DataTransfer();
        dt.items.add(new File([${JSON.stringify(text)}], ${JSON.stringify(path.basename(drop))}, { type: "application/json" }));
        document.querySelector(".fb-desk").dispatchEvent(new DragEvent("drop", { dataTransfer: dt, bubbles: true, cancelable: true })); })()`);
      const back = await until("window.__fb.screenText().then((t) => /READY/i.test(t)) && window.__fb.status.last.status && window.__fb.status.last.status.pal", 30000);
      const s = await js("window.__fb.status.last.status");
      r.droppedBench = { file: path.basename(drop), readyAfterMs: back, machine: s.machine, pal: s.pal };
      await sleep(1000);
      r.shots.push(await shot("04-dropped-bench.png"));
    }
    r.fujiCartServed = await js("fetch('/sim/fuji.car', { method: 'HEAD' }).then((x) => x.ok)");
  } catch (e) {
    r.error = String(e && e.stack || e);
  }
  fs.writeFileSync(outFile, JSON.stringify(r, null, 2) + "\n");
  app.quit();
};
