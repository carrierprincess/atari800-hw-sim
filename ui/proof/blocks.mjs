// blocks.mjs - puts blocks on the desk by hand in headless Chromium, cables them, and checks that
// what they do reaches the computer only through the cable. Saves pictures and a report.
//   node proof/blocks.mjs [url] [output directory]
import { chromium } from "playwright";
import fs from "node:fs";

const url = process.argv[2] || "http://127.0.0.1:3188/";
const out = process.argv[3] || "/home/user/dev/temp/fuji-blocks";
fs.mkdirSync(out, { recursive: true });
const report = {};
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

const browser = await chromium.launch();
const page = await browser.newPage({ viewport: { width: 1440, height: 900 } });
const errors = [];
page.on("console", (m) => { if (m.type() === "error") { errors.push(m.text()); console.log("page error:", m.text()); } });
page.on("pageerror", (e) => { errors.push(e.message); console.log("page exception:", e.message); });
const shot = async (name) => { await page.screenshot({ path: `${out}/${name}.png` }); console.log("saved", `${out}/${name}.png`); };
const text = () => page.evaluate(() => window.__fb.screenText());
const audit = () => page.evaluate(() => window.__fb.audit());
const bench = () => page.evaluate(() => window.__fb.bench.last);
async function untilText(re, ms) {
  const t0 = Date.now();
  while (Date.now() - t0 < ms) { const t = await text(); if (re.test(t)) return { ok: true, after: Date.now() - t0, t }; await sleep(400); }
  return { ok: false, t: await text() };
}
const loadRow = async (id) => {
  if (!(await page.locator(".fb-recipes").count())) await page.locator('[data-act="recipes"]').click();
  await page.locator(`tr[data-recipe="${id}"] [data-act="recipe-load"]`).click();
  await page.waitForFunction(() => window.__fb.status.last?.status, null, { timeout: 20000 });
};
/** Drags a cable from one port handle to another, as a hand does. */
async function cable(fromNode, fromHandle, toNode, toHandle) {
  const a = await page.locator(`.react-flow__node[data-id="${fromNode}"] .react-flow__handle[data-handleid="${fromHandle}"]`).boundingBox();
  const b = await page.locator(`.react-flow__node[data-id="${toNode}"] .react-flow__handle[data-handleid="${toHandle}"]`).boundingBox();
  await page.mouse.move(a.x + a.width / 2, a.y + a.height / 2);
  await page.mouse.down();
  await page.mouse.move((a.x + b.x) / 2, (a.y + b.y) / 2, { steps: 8 });
  await page.mouse.move(b.x + b.width / 2, b.y + b.height / 2, { steps: 8 });
  await page.mouse.up();
  await sleep(500);
}

await page.goto(url);
await page.waitForFunction(() => window.__fb, null, { timeout: 30000 });
await page.evaluate(() => window.__fb.ready);

// ---- the joystick ----
await loadRow("130xe-tv-ntsc");
report.ready = (await untilText(/READY/i, 20000)).ok;

// a stick from the palette, dropped below the computer
const desk = await page.locator(".fb-desk").boundingBox();
const comp = await page.locator('.react-flow__node[data-id="computer"]').boundingBox();
await page.locator('.fb-palette-item[data-kind="joystick"]').dragTo(page.locator(".fb-desk"),
  { targetPosition: { x: comp.x - desk.x + 40, y: comp.y - desk.y + comp.height + 90 } });
await sleep(800);
const stick = await page.locator(".react-flow__node-joystick").getAttribute("data-id");
report.stickOnDesk = !!stick;
report.stickBlock = (await bench()).blocks.find((b) => b.type === "joystick")?.name ?? null;

// the program that shows what the computer reads, typed on the set
await page.locator(".fb-tv .fb-picture").first().click();
await page.keyboard.type('10 PRINT STICK(0);" ";STRIG(0):GOTO 10', { delay: 60 });
await page.keyboard.press("Enter");
await sleep(400);
await page.keyboard.type("RUN", { delay: 60 });
await page.keyboard.press("Enter");
await sleep(1500);
report.unplugged = (await text()).trim().split("\n").slice(-2);

// held up and fire before the cable is in: nothing arrives
await page.locator(`.react-flow__node[data-id="${stick}"] header`).click();
await page.keyboard.down("ArrowUp"); await page.keyboard.down("Space");
await sleep(1200);
report.heldUnplugged = (await untilText(/14 0/, 1500)).ok ? "reached the computer (wrong)" : "nothing arrives";
await shot("01-joystick-unplugged-held");
await page.keyboard.up("Space"); await page.keyboard.up("ArrowUp");

// cabled to CTRL 1
await cable(stick, "plug", "computer", "joy1");
report.cable = (await bench()).links.find((l) => l.a.port === "CTRL 1" || l.b.port === "CTRL 1") ?? null;
report.audit = await audit();
await page.locator(`.react-flow__node[data-id="${stick}"] header`).click();
await page.keyboard.down("ArrowUp"); await page.keyboard.down("Space");
const held = await untilText(/14 0/, 4000);
report.heldCabled = held.ok ? "STICK(0)=14 STRIG(0)=0" : `not seen: ${held.t.trim().split("\n").slice(-1)}`;
await shot("01-joystick-cabled-up-fire");
await page.keyboard.up("Space"); await page.keyboard.up("ArrowUp");
report.released = (await untilText(/15 1/, 4000)).ok;

// pulled out while held: the computer reads nothing again
await page.keyboard.down("ArrowLeft");
report.heldLeft = (await untilText(/11 1/, 4000)).ok;
// click on the cable itself (the middle of its path), then Delete, as a hand does
const mid = await page.locator(".react-flow__edge.fb-cable-ctrl path.react-flow__edge-path").evaluate((p) => {
  const pt = p.getPointAtLength(p.getTotalLength() / 2), m = p.getScreenCTM();
  return { x: pt.x * m.a + pt.y * m.c + m.e, y: pt.x * m.b + pt.y * m.d + m.f };
});
await page.keyboard.up("ArrowLeft");
await page.mouse.click(mid.x, mid.y);
report.cableSelected = await page.locator(".react-flow__edge.fb-cable-ctrl.selected").count();
report.mid = mid;
await page.keyboard.press("Delete");
await sleep(300);
await page.locator(`.react-flow__node[data-id="${stick}"] header`).click();
await page.keyboard.down("ArrowLeft");
await sleep(800);
report.pulledWhileHeld = (await untilText(/15 1/, 4000)).ok ? "15 1: nothing arrives" : "still arriving (wrong)";
report.auditAfterPull = await audit();
report.linksAfterPull = (await bench()).links.filter((l) => /CTRL/.test(l.a.port + l.b.port));
report.edgesAfterPull = await page.locator(".react-flow__edge.fb-cable-ctrl").count();
await page.keyboard.up("ArrowLeft");

// ---- FujiOS ----
await page.locator('[data-act="recipes"]').click();
await loadRow(process.env.FUJIOS_RECIPE || "800xl-fujios-tv-ntsc");
await sleep(12000);
await shot(`01-fujios-${process.env.FUJIOS_RECIPE || "800xl-fujios-tv-ntsc"}`);
report.fujiosText = (await text()).trim().split("\n").slice(0, 4);

report.errors = errors;
fs.writeFileSync(`${out}/01-report.json`, JSON.stringify(report, null, 2));
console.log(JSON.stringify(report, null, 2));
await browser.close();
