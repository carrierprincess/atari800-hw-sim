// web_check.mjs - a headless check of the web bench's C interface (src/web/web.c),
// on a build for node:
//
//   WEB_ENV=node WEB_THREADS=0 WEB_OUT=/some/dir tools/build_web.sh
//   node tools/web_check.mjs /some/dir/fujibench.mjs
//
// For each machine and standard it puts the computer and a set of the same standard on the
// bench, cables the monitor jack to VIDEO IN, runs it, and checks the computer's status (model,
// PAL parts, lines a frame), the set's locks and line count, and that BASIC says READY. The run
// is at least 10 s of simulated time and must keep up with real time: below SMOKE_MIN_SPEED
// percent (default 90) of it, on one thread with the set included, the check fails. Then it
// puts an 810 block down, cables it to an 800XL's SIO jack and checks the OS's cold start spins
// the empty drive, and that with the cable pulled it does not. With FUJIBENCH_DISK=path/to/real.atr
// it also inserts that disk, cold-starts, and prints the screen.
// Exit status 1 when a check fails.
import fs from "node:fs";
import path from "node:path";

const modPath = path.resolve(process.argv[2] || "fujibench.mjs");
const { default: createSim } = await import(modPath);
const M = await createSim();
const str = (p) => M.UTF8ToString(p);
const status = () => JSON.parse(str(M._wc_status_json()));
const text = () => str(M._wc_screen_text());
let failed = 0;
const MIN_SPEED = Number(process.env.SMOKE_MIN_SPEED || 90);
const check = (ok, what) => { console.log(`${ok ? "pass" : "FAIL"}  ${what}`); if (!ok) failed++; };
const bytes = (buf, fn) => { const p = M._malloc(buf.length); M.HEAPU8.set(buf, p); try { return fn(p); } finally { M._free(p); } };
const cstr = (s) => { const n = M.lengthBytesUTF8(s) + 1, p = M._malloc(n); M.stringToUTF8(s, p, n); return p; };
const call = (fn, ...args) => { const ps = args.map(cstr); try { return str(fn(...ps)); } finally { ps.forEach((x) => M._free(x)); } };
// a computer put down as a block, its standard set on it, switched on
const putComputer = (type, std) => {
  const name = call(M._wc_block_add, type);
  if (name && std === "PAL") call(M._wc_block_set, name, "standard", "PAL");
  M._wc_power(1);
  return name;
};

M._wc_init();
check(str(M._wc_machine_name()) === "" && str(M._wc_status_json()) === "{}", "an empty bench has no computer");

const MODELS = [["800", "atari800"], ["800XL", "atari800xl"], ["130XE", "atari130xe"]];
for (const [name, type] of process.env.ONLY ? MODELS.filter((m) => m[0] === process.env.ONLY) : MODELS) {
  for (const pal of [0, 1]) {
    const std = pal ? "PAL" : "NTSC";
    const block = putComputer(type, std);
    check(block !== "", `${name} ${std}: put on the bench as ${block}`);
    check(call(M._wc_block_add, type) === "" && /one computer/.test(str(M._wc_block_refusal())), `${name} ${std}: a second computer is refused: ${str(M._wc_block_refusal())}`);
    if (type === "atari800") check(str(M._wc_cart_builtin(1)) === "", `${name} ${std}: built-in BASIC cartridge pushed in`);
    const tv = M._wc_tv_add(pal);
    M._wc_tv_input(tv, 1);
    check(str(M._wc_tv_plug(tv, 1, 1)) === "", `${name} ${std}: monitor jack to VIDEO IN`);
    const frames = Math.max(pal ? 400 : 450, Math.ceil(10 / M._wc_frame_seconds()));
    const t0 = performance.now();
    M._wc_run(frames);
    const ms = performance.now() - t0;
    const s = status();
    const set = s.tvs.find((x) => x.id === tv);
    check(s.machine === name && s.pal === !!pal, `${name} ${std}: status says ${s.machine} ${s.pal ? "PAL" : "NTSC"}`);
    check(s.lines === (pal ? 312 : 262), `${name} ${std}: ${s.lines} lines a frame, ${s.cpu_hz} Hz`);
    check(set && set.standard === std && set.h_locked && set.v_locked, `${name} ${std}: ${set?.standard} set locked h=${set?.h_locked} v=${set?.v_locked}, ${set?.rows} rows`);
    const scr = text();
    check(/READY/i.test(scr), `${name} ${std}: BASIC says READY`);
    if (!/READY/i.test(scr)) console.log("      screen:", JSON.stringify(scr.slice(0, 200)), "pc", s.pc.toString(16), "fast", s.fast);
    const sim = frames * M._wc_frame_seconds(), speed = (sim * 1000) / ms * 100;
    check(speed >= MIN_SPEED, `${name} ${std}: ${speed.toFixed(0)}% of real time (${frames} frames, ${sim.toFixed(1)} s simulated in ${(ms / 1000).toFixed(1)} s, one thread, set included; at least ${MIN_SPEED}% passes)`);
    M._wc_tv_remove(tv);
    call(M._wc_block_remove, block);
    check(str(M._wc_status_json()) === "{}" && str(M._wc_audit()) === "", `${name} ${std}: taken off the bench, audit clean`);
  }
}

// the 810, empty, on an NTSC 800XL: a block of its own, cabled from the computer's SIO jack
const xl = putComputer("atari800xl", "NTSC");
const tv = M._wc_tv_add(0);
M._wc_tv_plug(tv, 1, 1);
const d810 = call(M._wc_block_add, "atari810");
check(d810 !== "", `810 put on the bench as ${d810}`);
const face = () => JSON.parse(call(M._wc_810_json, d810));
const links = () => JSON.parse(str(M._wc_bench_json())).links;
check(call(M._wc_link, d810, "SIO IN", xl, "CTRL 1") !== "", `an SIO plug in a controller jack is refused: ${call(M._wc_link, d810, "SIO IN", xl, "CTRL 1")}`);
check(call(M._wc_link, xl, "SIO", d810, "SIO IN") === "", "810 SIO IN cabled to the 800XL's SIO jack");
M._wc_power_cycle();
let spun = false;
for (let f = 0; f < 400 && !spun; f += 10) { M._wc_run(10); spun = face().busy; }
check(spun && face().disk === null, `810 cabled, no diskette: the OS asks D1: and the drive spins (${JSON.stringify(face())})`);
M._wc_run(1100);
console.log("      screen after 1500 frames with an empty 810:", JSON.stringify(text().split("\n").filter((l) => l.trim()).slice(0, 4)));
const junk = new Uint8Array(400);
check(str(bytes(junk, (p) => M._wc_810_insert(cstr(d810), p, 400, cstr("junk.atr")))) !== "", "a file that is not an ATR is refused");
M._wc_unlink(cstr(d810), cstr("SIO IN"));
check(!links().some((l) => l.a.block === d810 || l.b.block === d810), "810 cable pulled");
M._wc_run(600);                     // the spindle runs down on the drive's own supply
M._wc_power_cycle();
spun = false;
for (let f = 0; f < 400 && !spun; f += 10) { M._wc_run(10); spun = face().busy; }
check(!spun, "with the cable pulled the computer's cold start never reaches the drive");
check(str(M._wc_audit()) === "", "audit clean with the 810 on the bench");

const disk = process.env.FUJIBENCH_DISK;
if (disk) {
  call(M._wc_link, xl, "SIO", d810, "SIO IN");
  const buf = new Uint8Array(fs.readFileSync(disk));
  const why = str(bytes(buf, (p) => M._wc_810_insert(cstr(d810), p, buf.length, cstr(path.basename(disk)))));
  check(why === "", `disk ${path.basename(disk)} inserted ${why}`);
  M._wc_power_cycle();
  M._wc_run(1800);
  console.log("      drive:", JSON.stringify(face()), "screen:", JSON.stringify(text().split("\n").filter((l) => l.trim()).slice(0, 6)));
} else {
  console.log("      FUJIBENCH_DISK not set: no disk was booted");
}

call(M._wc_block_remove, d810);
check(!links().some((l) => l.a.block === d810 || l.b.block === d810) && str(M._wc_audit()) === "", "810 taken off the bench, its cable with it");
call(M._wc_block_remove, xl);
M._wc_tv_remove(tv);
check(str(M._wc_status_json()) === "{}", "computer taken off the bench");
// the Apple II Plus: put down as a block with a set on its VIDEO OUT, switched on: the APPLE ][
// title and the real-time check, as for the Ataris (one set, nothing else). Then a Disk II card in
// slot 6 with an empty drive on DRIVE 1: with the drive spinning it must keep up with real time as
// well. The ROMs are the owner's files (A800HW_A2_ROM, A800HW_A2_CHARGEN, A800HW_A2_P5,
// A800HW_A2_P6, or the reference folder), put in the sockets as the page does from its file inputs.
const A2_ROMS = "/home/user/dev/research/references/apple2/roms";
const a2files = {
  rom: process.env.A800HW_A2_ROM || `${A2_ROMS}/apple2plus_system.rom`,
  chargen: process.env.A800HW_A2_CHARGEN || `${A2_ROMS}/apple2plus_chargen.rom`,
  p5: process.env.A800HW_A2_P5 || `${A2_ROMS}/disk2_p5.rom`,
  p6: process.env.A800HW_A2_P6 || `${A2_ROMS}/disk2_p6.rom`,
};
const romIn = (block, socket) => {
  const buf = fs.readFileSync(a2files[socket]);
  return bytes(buf, (p) => call((b, s) => M._wc_rom_set(b, s, p, buf.length), block, socket));
};
if (!Object.values(a2files).every((f) => fs.existsSync(f))) {
  check(false, "Apple II tests not run: set A800HW_A2_ROM, A800HW_A2_CHARGEN, A800HW_A2_P5 and A800HW_A2_P6 to the ROM files");
} else {
  const a2 = call(M._wc_block_add, "apple2plus");
  check(a2 !== "", `Apple II Plus: put on the bench as ${a2}`);
  check(romIn(a2, "rom") === "" && romIn(a2, "chargen") === "", "Apple II Plus: system ROM and character generator in their sockets");
  check(romIn(a2, "p5") !== "", "Apple II Plus: a Disk II PROM is not taken by the main board");
  check(call(M._wc_block_add, "atari800xl") === "" && /one computer/.test(str(M._wc_block_refusal())), "Apple II Plus: an Atari beside it is refused");
  const tv = M._wc_tv_add(0);
  check(str(M._wc_tv_plug(tv, 1, 1)) === "", "Apple VIDEO OUT to the set's VIDEO IN");
  check(str(M._wc_audit()) === "", "Apple bench: audit clean");
  M._wc_power(1);
  const frames = Math.ceil(10 / M._wc_frame_seconds());
  const t0 = performance.now();
  M._wc_run(frames);
  const ms = performance.now() - t0, sim = frames * M._wc_frame_seconds(), speed = (sim * 1000) / ms * 100;
  const s = status(), set = s.tvs.find((x) => x.id === tv);
  check(s.machine === "Apple II Plus" && s.lines === 262, `Apple II Plus: status says ${s.machine}, ${s.lines} lines, ${s.cpu_hz} Hz`);
  check(set && set.h_locked && set.v_locked, `Apple II Plus: NTSC set locked h=${set?.h_locked} v=${set?.v_locked}`);
  const scr = text();
  check(/APPLE/.test(scr), `Apple II Plus: the screen says APPLE ][ (${JSON.stringify(scr.split("\n")[0])})`);
  check(speed >= MIN_SPEED, `Apple II Plus: ${speed.toFixed(0)}% of real time (${frames} frames, ${sim.toFixed(1)} s simulated in ${(ms / 1000).toFixed(1)} s, one thread, set included; at least ${MIN_SPEED}% passes)`);
  const card = call(M._wc_block_add, "disk2-card"), drive = call(M._wc_block_add, "disk2-drive");
  check(romIn(card, "p5") === "" && romIn(card, "p6") === "", "Disk II card: P5 and P6 PROMs in their sockets");
  check(call(M._wc_link, a2, "SLOT 6", card, "SLOT") === "", `Disk II card in ${a2} SLOT 6`);
  check(call(M._wc_link, card, "DRIVE 1", drive, "CABLE") === "", "Disk II drive on the card's DRIVE 1");
  check(call(M._wc_link, a2, "SLOT 5", drive, "CABLE") !== "", `a drive cable into a slot is refused: ${call(M._wc_link, a2, "SLOT 5", drive, "CABLE")}`);
  check(str(M._wc_audit()) === "", "Apple bench with the Disk II: audit clean");
  M._wc_power_cycle();
  const f2 = Math.ceil(10 / M._wc_frame_seconds()), t1 = performance.now();
  M._wc_run(f2);
  const ms2 = performance.now() - t1, sim2 = f2 * M._wc_frame_seconds(), speed2 = (sim2 * 1000) / ms2 * 100;
  check(JSON.parse(call(M._wc_disk2_json, drive)).spinning, "Apple II Plus with a Disk II card: the empty drive spins");
  check(speed2 >= MIN_SPEED, `Apple II Plus with a Disk II card and an empty drive spinning: ${speed2.toFixed(0)}% of real time (${f2} frames, ${sim2.toFixed(1)} s simulated in ${(ms2 / 1000).toFixed(1)} s, one thread, set included; at least ${MIN_SPEED}% passes)`);
  check(JSON.parse(call(M._wc_disk2_json, drive)).halftrack >= 0, `Disk II drive face: ${call(M._wc_disk2_json, drive)}`);
  call(M._wc_unlink, card, "DRIVE 1");
  check(str(M._wc_bench_json()).includes(drive) && !JSON.parse(str(M._wc_bench_json())).links.some((l) => l.a.block === drive || l.b.block === drive), "drive cable pulled");
  call(M._wc_block_remove, a2);
  check(str(M._wc_status_json()) === "{}" && JSON.parse(str(M._wc_bench_json())).links.every((l) => l.a.block !== a2 && l.b.block !== a2), "Apple II Plus taken off the bench, its cables with it");
  call(M._wc_block_remove, card); call(M._wc_block_remove, drive);
  M._wc_tv_remove(tv);
  check(str(M._wc_audit()) === "", "bench empty again, audit clean");
}

console.log(failed ? `${failed} check(s) failed` : "all checks passed");
process.exit(failed ? 1 : 0);
