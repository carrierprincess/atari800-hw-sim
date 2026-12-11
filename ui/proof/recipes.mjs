// recipes.mjs - drives the recipes in headless Chromium and saves pictures and figures.
//   node proof/recipes.mjs [url] [output directory]
// FUJIBENCH_DISK=/path/to/real.atr puts that disk in the 810 recipe's drive; without it the drive
// stays empty.
import { chromium } from "playwright";
import fs from "node:fs";
import path from "node:path";

const url = process.argv[2] || "http://127.0.0.1:3188/";
const out = process.argv[3] || "/home/user/dev/temp/fuji-recipes";
fs.mkdirSync(out, { recursive: true });
const report = {};
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

const browser = await chromium.launch();
const ctx = await browser.newContext({ viewport: { width: 1440, height: 900 }, acceptDownloads: true });
const page = await ctx.newPage();
const errors = [];
page.on("console", (m) => { if (m.type() === "error") { errors.push(m.text()); console.log("page error:", m.text()); } });
page.on("pageerror", (e) => { errors.push(e.message); console.log("page exception:", e.message); });
const shot = async (name) => { await page.screenshot({ path: `${out}/${name}.png` }); console.log("saved", `${out}/${name}.png`); };
const status = () => page.evaluate(() => ({ ...window.__fb.status.last, m: { ...window.__fb.metrics } }));
const bench = () => page.evaluate(() => window.__fb.bench.last);
const text = () => page.evaluate(() => window.__fb.screenText());
const picture = (tv = 0) => page.evaluate((tv) => {
  const f = window.__fb.frames.get(tv); if (!f) return null;
  const d = f.image.data; let sum = 0, sq = 0, n = 0;
  for (let i = 0; i < d.length; i += 4 * 37) { const v = (d[i] + d[i + 1] + d[i + 2]) / 3; sum += v; sq += v * v; n++; }
  const mean = sum / n; return { w: f.image.width, h: f.image.height, mean: +mean.toFixed(1), sd: +Math.sqrt(sq / n - mean * mean).toFixed(1) };
}, tv);
const machine = async () => { const s = (await status()).status; return s && { machine: s.machine, pal: s.pal, lines: s.lines, cpu_hz: s.cpu_hz, tvs: s.tvs, drive: s.drive, cart: s.cart }; };
const waitReady = (ms = 20000) => page.waitForFunction(() => /ready/i.test(window.__fbText || ""), null, { timeout: ms }).catch(() => null);
async function untilText(re, ms) {
  const t0 = Date.now();
  while (Date.now() - t0 < ms) { const t = await text(); if (re.test(t)) return { t, after: Date.now() - t0 }; await sleep(500); }
  return { t: await text(), after: null };
}
// a chip toggles one value of a group; "" clears every chip
const filter = async (k, v) => {
  if (!v) { if (await page.locator('[data-act="filters-clear"]:not([disabled])').count()) await page.locator('[data-act="filters-clear"]').click(); return; }
  await page.locator(`[data-chip="${k}:${v}"]`).click();
};
const loadRow = async (id) => {
  await page.locator(`tr[data-recipe="${id}"] [data-act="recipe-load"]`).click();
  await page.waitForFunction(() => window.__fb.status.last?.status, null, { timeout: 20000 });
};
const openRecipes = async () => { if (!(await page.locator(".fb-recipes").count())) await page.locator('[data-act="recipes"]').click(); await sleep(300); };

await page.goto(url);
await page.waitForFunction(() => window.__fb, null, { timeout: 30000 });
await sleep(1500);
await shot("01-empty-desk-recipes");
report.emptyDeskShowsRecipes = (await page.locator(".fb-recipes").count()) === 1;
report.rows = await page.locator(".fb-recipes tbody tr").evaluateAll((trs) => trs.map((t) => ({ id: t.dataset.recipe, available: t.dataset.available === "true", line: t.querySelector(".fb-recipe-text span")?.textContent })));

// 1. PAL filter, load 130XE + TV (PAL) (the PAL 800XL is marked not available: no PAL color in the core yet)
await filter("standard", "PAL");
await sleep(300);
await shot("02-filter-pal");
report.palRows = await page.locator(".fb-recipes tbody tr").evaluateAll((trs) => trs.map((t) => t.dataset.recipe));
const t0 = Date.now();
await loadRow("130xe-tv-pal");
const pal = await untilText(/ready/i, 20000);
report.pal = { readyAfterMs: pal.after, loadToReadyMs: Date.now() - t0, text: pal.t.trim(), core: await machine(), picture: await picture(0) };
await sleep(1500);
await shot("03-130xe-pal");
// real-time figures over 10 s on the PAL bench
const a = await status(); await sleep(10000); const b = await status();
report.palPacing = {
  seconds: 10, framesRun: b.status.frames - a.status.frames, framesExpected: +(10 / (312 * 114 / 1773447)).toFixed(1),
  fps: +b.fps.toFixed(2), percentOfRealTime: +b.pct.toFixed(1), headroomPercent: +b.headroom.toFixed(0),
  tvFieldsDecoded: b.status.tvs[0].fields - a.status.tvs[0].fields, tvThreads: b.threads, late: b.late - a.late,
};

// 2. an NTSC recipe
await openRecipes();
await filter("standard", "");
await filter("standard", "NTSC");
await loadRow("800-tv-ntsc");
const ntsc = await untilText(/ready/i, 20000);
await sleep(1500);
report.ntsc800 = { readyAfterMs: ntsc.after, text: ntsc.t.trim(), core: await machine(), picture: await picture(0) };
await shot("04-atari800-ntsc");

// 3. filter by drive: the 810 recipe
await openRecipes();
await filter("standard", "");
await filter("device", "drive");
await sleep(300);
await shot("05-filter-drive");
await filter("standard", "PAL");
await filter("standard", "NTSC");                  // PAL + NTSC: both, combined with drive
await page.locator('[data-sort="machine"]').click();
await page.locator('[data-sort="machine"]').click();   // reversed
await sleep(200);
report.chipsDriveNtscPalMachineDesc = await page.locator(".fb-recipes tbody tr").evaluateAll((trs) => trs.map((t) => t.dataset.recipe));
await shot("05b-chips-multi-sorted");
await filter("standard", "PAL"); await filter("standard", "NTSC");
report.driveRows = await page.locator(".fb-recipes tbody tr").evaluateAll((trs) => trs.map((t) => ({ id: t.dataset.recipe, available: t.dataset.available === "true" })));
// a row that is not available: select it to read what it holds
await page.locator('tr[data-recipe="130xe-fujinet-810-tv-ntsc"]').click();
await sleep(200);
report.unavailableDetail = await page.locator(".fb-recipe-detail").innerText();
await shot("06-not-available-detail");
await loadRow("800xl-810-tv-ntsc");
await sleep(1000);
const disk = process.env.FUJIBENCH_DISK;
if (disk) {
  await page.setInputFiles('[data-act="drive-file"]', disk);
  await sleep(500);
  await page.locator('[data-act="reset"]').click();
  report.disk = path.basename(disk);
}
await sleep(12000);
report.drive810 = { core: await machine(), text: (await text()).trim(), picture: await picture(0), disk: disk ? path.basename(disk) : "none given (FUJIBENCH_DISK unset): drive left empty" };
await shot("07-800xl-810-ntsc");

// 4. save the bench to a file, load it back, compare
await page.locator('[data-act="recipes"]').click();
await page.fill('[data-act="save-name"]', "Proof bench");
const [dl] = await Promise.all([page.waitForEvent("download"), page.locator('[data-act="save-file"]').click()]);
const saved = `${out}/${dl.suggestedFilename()}`;
await dl.saveAs(saved);
const savedJson = JSON.parse(fs.readFileSync(saved, "utf8"));
const benchBefore = await bench();
await loadRow("800xl-tv-ntsc");           // something else on the desk first
await sleep(1500);
await openRecipes();
await page.setInputFiles('[data-act="recipe-file"]', saved);
await page.waitForFunction(() => window.__fb.status.last?.status?.drive?.attached, null, { timeout: 20000 }).catch(() => null);
await sleep(2000);
const benchAfter = await bench();
await page.locator('[data-act="recipes"]').click();
await page.fill('[data-act="save-name"]', "Proof bench");
const [dl2] = await Promise.all([page.waitForEvent("download"), page.locator('[data-act="save-file"]').click()]);
const saved2 = `${out}/again-${dl2.suggestedFilename()}`;
await dl2.saveAs(saved2);
const again = JSON.parse(fs.readFileSync(saved2, "utf8"));
const linksOf = (bj) => bj.links.map((l) => `${l.a.block}:${l.a.port}-${l.b.block}:${l.b.port}`).sort();
report.saveLoad = {
  file: saved, blocks: savedJson.blocks.length, cables: savedJson.cables.length,
  sameRecipeAfterReload: JSON.stringify(savedJson) === JSON.stringify(again),
  sameCoreLinks: JSON.stringify(linksOf(benchBefore)) === JSON.stringify(linksOf(benchAfter)),
  coreLinks: linksOf(benchAfter), core: await machine(),
};
await page.keyboard.press("Escape");
await shot("08-loaded-from-file");

// 5. share as a link, open it in a fresh page, compare
await page.locator('[data-act="recipes"]').click();
await page.locator('[data-act="copy-link"]').click();
await sleep(300);
const link = await page.evaluate(() => window.__fbLink);
await page.keyboard.press("Escape");
await page.locator('[data-act="pause"]').click();     // the first page holds still while the link's page runs
const page2 = await ctx.newPage();
page2.on("pageerror", (e) => { errors.push(e.message); });
await page2.setViewportSize({ width: 1440, height: 900 });
await page2.goto(link);
await page2.waitForFunction(() => window.__fb?.status.last?.status, null, { timeout: 30000 });
await sleep(12000);
const linkBench = await page2.evaluate(() => window.__fb.bench.last);
const linkStatus = await page2.evaluate(() => window.__fb.status.last.status);
report.link = {
  length: link.length,
  sameCoreLinks: JSON.stringify(linksOf(linkBench)) === JSON.stringify(linksOf(benchAfter)),
  machine: `${linkStatus.machine} ${linkStatus.pal ? "PAL" : "NTSC"}`, drive: linkStatus.drive,
  recipesPanelClosed: (await page2.locator(".fb-recipes").count()) === 0,
};
await page2.screenshot({ path: `${out}/09-opened-from-link.png` });
console.log("saved", `${out}/09-opened-from-link.png`);

// 6. a broken file is refused with its problems
await page2.close();
await page.locator('[data-act="pause"]').click();
await openRecipes();
const badFile = `${out}/bad-recipe.json`;
fs.writeFileSync(badFile, JSON.stringify({ version: 1, id: "Bad Id", name: "x", blocks: [{ id: "a", kind: "toaster", x: 0, y: 0 }], cables: [] }));
await page.setInputFiles('[data-act="recipe-file"]', badFile);
await sleep(500);
report.badFileProblems = await page.locator("[data-problems]").innerText().catch(() => null);
await shot("10-bad-file-refused");

report.errors = errors;
fs.writeFileSync(`${out}/report.json`, JSON.stringify(report, null, 2));
console.log(JSON.stringify(report, null, 2));
await browser.close();
