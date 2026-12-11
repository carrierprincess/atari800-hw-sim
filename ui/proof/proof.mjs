// proof.mjs - drives the page in headless Chromium and saves pictures and figures.
//   node proof/proof.mjs [url] [output directory]
import { chromium } from "playwright";
import fs from "node:fs";

const url = process.argv[2] || "http://127.0.0.1:3188/";
const out = process.argv[3] || "/home/user/dev/temp/fuji-nextui";
fs.mkdirSync(out, { recursive: true });
const report = {};
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

const browser = await chromium.launch();
const page = await browser.newPage({ viewport: { width: 1440, height: 900 } });
page.on("console", (m) => { if (m.type() === "error") console.log("page error:", m.text()); });
page.on("pageerror", (e) => console.log("page exception:", e.message));
const shot = async (name) => { await page.screenshot({ path: `${out}/${name}.png` }); console.log("saved", name); };
const text = () => page.evaluate(() => window.__fb.screenText());
const status = () => page.evaluate(() => ({ ...window.__fb.status.last, m: { ...window.__fb.metrics } }));
const tvBox = async (i = 0) => (await page.locator(".fb-tv").nth(i).boundingBox());
// what is on the set's screen, as a few figures: mean level and how much it varies
const picture = (tv = 0) => page.evaluate(async (tv) => {
  const f = await window.__fb.picture(tv); if (!f) return null;
  const d = f.image.data; let sum = 0, sq = 0, n = 0;
  for (let i = 0; i < d.length; i += 4 * 37) { const v = (d[i] + d[i + 1] + d[i + 2]) / 3; sum += v; sq += v * v; n++; }
  const mean = sum / n; return { mean: +mean.toFixed(1), sd: +Math.sqrt(sq / n - mean * mean).toFixed(1) };
}, tv);

await page.goto(url);
await page.waitForFunction(() => window.__fb && window.__fb.metrics.firstFrameMs > 0, null, { timeout: 30000 });
report.firstPictureMs = await page.evaluate(() => Math.round(window.__fb.metrics.firstFrameMs));
report.crossOriginIsolated = await page.evaluate(() => crossOriginIsolated);

// 1. the hub
await sleep(9000);
await page.locator(".fb-tv .fb-picture").first().click();       // select the set: keys go to the Atari
await shot("01-hub");
report.hub = await picture();

// 2. move the selection, open the Fuji BASIC tile, type and run a line
await page.keyboard.press("ArrowRight"); await sleep(500);
await page.keyboard.press("ArrowLeft"); await sleep(500);
await shot("02-hub-moved");
await page.keyboard.press("Enter"); await sleep(4000);
await shot("03-tile-open");
report.afterOpen = await text();
await page.keyboard.type("Print 6 * 7", { delay: 90 });
await sleep(1500);
await shot("04-typed");
await page.keyboard.press("Control+r");
await sleep(3000);
await shot("05-run-result");
report.afterRun = await text();

// 3. ten seconds of pacing
const a = await status();
await sleep(10000);
const b = await status();
const fs_ = 262 * 114 / 1789773;
report.pacing = {
  seconds: 10, framesRun: b.status.frames - a.status.frames, framesExpected: +(10 / fs_).toFixed(1),
  simulatorFramesSkipped: b.late - a.late, picturesReachedPage: b.m.framesSeen - a.m.framesSeen,
  tvFieldsDecoded: b.status.tvs[0].fields - a.status.tvs[0].fields,
  longestGapBetweenPicturesMs: +b.m.maxGapMs.toFixed(1), fps: +b.fps.toFixed(2), percentOfRealTime: +b.pct.toFixed(1),
  headroomPercent: +b.headroom.toFixed(0), fastPath: b.status.fast, tvThreads: b.threads, wasmHeapMB: b.heap / 1048576,
};

// 4. pull the video cable
await page.locator(".react-flow__edge").nth(1).locator(".react-flow__edge-interaction").click({ force: true });
await page.keyboard.press("Delete");
await sleep(1500);
await shot("06-cable-pulled");
report.noSignal = await picture();
report.benchAfterPull = await page.evaluate(() => window.__fb.bench.last.links);

// 5. the wrong cable: RF jack to VIDEO IN
const drag = async (from, to) => {
  const f = await page.locator(from).boundingBox(), t = await page.locator(to).boundingBox();
  await page.mouse.move(f.x + f.width / 2, f.y + f.height / 2); await page.mouse.down();
  await page.mouse.move((f.x + t.x) / 2, (f.y + t.y) / 2, { steps: 8 });
  await page.mouse.move(t.x + t.width / 2, t.y + t.height / 2, { steps: 8 }); await page.mouse.up();
  await sleep(1500);
};
const xl = '.react-flow__node-computer', tv0 = '.react-flow__node-tv';
await drag(`${xl} [data-handleid="rf"]`, `${tv0} [data-handleid="video"]`);
await shot("07-rf-into-video-in");
report.rfIntoVideo = { picture: await picture(), links: await page.evaluate(() => window.__fb.bench.last.links) };
await page.locator(".react-flow__edge").nth(1).locator(".react-flow__edge-interaction").click({ force: true });
await page.keyboard.press("Delete");

// 6. the right cable again
await drag(`${xl} [data-handleid="monitor"]`, `${tv0} [data-handleid="video"]`);
await sleep(1500);
await shot("08-reconnected");
report.reconnected = await picture();

// 7. the wrong input on the set, then back
await page.locator('[data-act="tv-input-0"]').first().click(); await sleep(1500);
await shot("09-input-on-antenna");
report.wrongInput = await picture();
await page.locator('[data-act="tv-input-1"]').first().click(); await sleep(1000);

// 8. move the set and resize it
let box = await tvBox();
await page.mouse.move(box.x + 120, box.y + 14); await page.mouse.down();
await page.mouse.move(box.x + 90, box.y + 20, { steps: 10 }); await page.mouse.up();
box = await tvBox();
await page.mouse.move(box.x + box.width - 5, box.y + box.height - 5); await page.mouse.down();
await page.mouse.move(box.x + box.width + 90, box.y + box.height + 80, { steps: 10 }); await page.mouse.up();
await sleep(800);
await shot("10-moved-resized");
report.tvBoxAfter = await tvBox();

// 8b. fill the window from the set's button, leave with Esc
await page.locator('[data-act="tv-fill"]').first().click(); await sleep(800);
await shot("11-fill-window");
await page.keyboard.press("Escape"); await sleep(400);
report.fillLeftByEsc = (await page.locator(".fb-fill").count()) === 0;

// 8c. open the computer's box by a double click on its body, close it with the title strip's control
report.hintBeforeOpen = await page.locator(".fb-note").innerText();
await page.locator(".fb-computer .fb-keys").dblclick(); await sleep(500);
await shot("12-computer-open");
report.openControlSays = await page.locator('.fb-computer [data-act="open"]').innerText();
await page.locator('.fb-computer [data-act="open"]').click(); await sleep(400);
report.closedControlSays = await page.locator('.fb-computer [data-act="open"]').innerText();
report.hintAfterOpen = await page.locator(".fb-note").innerText();

// 9. instruments and a second set from the palette
const drop = async (kind, x, y) => {
  const data = await page.evaluateHandle(() => new DataTransfer());
  await page.dispatchEvent(`.fb-palette-item[data-kind="${kind}"]`, "dragstart", { dataTransfer: data });
  await page.dispatchEvent(".fb-desk", "drop", { dataTransfer: data, clientX: x, clientY: y });
  await sleep(800);
};
await drop("scope", 130, 600);
await drop("inspector", 420, 70);
await drop("tv", 700, 640);
await page.locator('[data-act="fit"]').click(); await sleep(800);
await drag(`${xl} [data-handleid="monitor"]`, `.react-flow__node-scope [data-handleid="probe"]`);
await sleep(1500);
await shot("13-scope-inspector-second-tv");
report.secondTvUncabled = await picture(1);
await drag(`${xl} [data-handleid="rf"]`, `${tv0}:nth-of-type(n) >> nth=1 >> [data-handleid="antenna"]`).catch(async () => {
  await drag(`${xl} [data-handleid="rf"]`, `.react-flow__node-tv >> nth=1 >> [data-handleid="antenna"]`);
});
await page.locator('[data-act="tv-input-0"]').nth(1).click(); await sleep(2500);
await shot("14-second-tv-on-rf");
report.secondTvOnRf = await picture(1);
const c = await status();
report.withTwoSetsAndScope = { fps: +c.fps.toFixed(2), percentOfRealTime: +c.pct.toFixed(1), headroomPercent: +c.headroom.toFixed(0), tvThreads: c.threads, fastPath: c.status.fast };
report.bench = await page.evaluate(() => window.__fb.bench.last);

// 10. F11 fills the window with the selected set's picture
await page.locator(".fb-tv .fb-picture").first().click({ position: { x: 20, y: 20 } });
await page.keyboard.press("F11"); await sleep(800);
await shot("15-fill-window-f11");
await page.keyboard.press("Escape"); await sleep(400);

// 11. pull the cartridge: the computer restarts without it
try {
  await page.locator('[data-act="fit"]').click(); await sleep(800);
  const cb = await page.locator(".fb-cart").boundingBox();
  await page.mouse.click(cb.x + 48 * (cb.width / 160), cb.y + cb.height + 12);
  await page.keyboard.press("Delete");
  await sleep(9000);
  await shot("16-cartridge-pulled");
  report.afterCartPulled = await text();
  report.cartAfterPull = (await status()).status.cart;
} catch (e) { report.cartPullStep = "not run: " + e.message.split("\n")[0]; }

// 12. fast
await page.locator('[data-act="speed"]').click(); await sleep(4000);
const d = await status();
report.fast = { fps: +d.fps.toFixed(1), percentOfRealTime: +d.pct.toFixed(0) };
await page.locator('[data-act="speed"]').click();

const cdp = await page.context().newCDPSession(page);
const heap = await cdp.send("Runtime.getHeapUsage");
report.pageJsHeapMB = +(heap.usedSize / 1048576).toFixed(1);
fs.writeFileSync(`${out}/report.json`, JSON.stringify(report, null, 2));
console.log(JSON.stringify(report, null, 2));
await browser.close();
