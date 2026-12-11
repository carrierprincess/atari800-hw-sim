// sim.ts - the page's side of the simulator worker.

import { TvPresenter } from "./tvpresent";
import { recall, SOCKETS } from "./roms";

export type TvStatus = { id: number; standard: "NTSC" | "PAL"; on: boolean; input: "antenna" | "video"; h_locked: boolean; v_locked: boolean; color: boolean; rows: number; fields: number };
export type CoreStatus = {
  power: boolean; pc: number; a: number; x: number; y: number; s: number; p: number; fast: boolean;
  frames: number; cart: string | null; tvs: TvStatus[];
  machine: "800" | "800XL" | "130XE" | "Apple II Plus"; pal: boolean; lines: number; cpu_hz: number;
};
export type StatusMsg = {
  status: CoreStatus | null;          // null while the desk has no computer
  fps: number;                        // the computer's video frames a second
  displayFps: number;                 // display refreshes a second that drew the screens
  shown: number; maxGap: number;      // refreshes drawn in all; longest wait between two, ms
  pct: number; headroom: number; late: number; paused: boolean;
  fast: boolean; threads: number; heap: number;
};
export type BenchPort = { name: string; family: string; kind: string; dir: string; pins: number; linked: boolean };
export type BenchBlock = { name: string; type: string; title: string; detail: string | null; in_graph_blocks: boolean; ports: BenchPort[] };
export type BenchLink = { a: { block: string; port: string }; b: { block: string; port: string }; family: string; tight: boolean };
export type BenchJson = { blocks: BenchBlock[]; links: BenchLink[]; by_hand: string[] };
export type Picture = { image: ImageData } | null;
export type PresentRecord = { t: number; emuMs: number | null; beam: number };
export type ScopeData = { samples: Uint8Array; rate: number };

type Listener<T> = (v: T) => void;

class Emitter<T> {
  private ls = new Set<Listener<T>>();
  last: T | null = null;
  on(l: Listener<T>) { this.ls.add(l); return () => { this.ls.delete(l); }; }
  emit(v: T) { this.last = v; this.ls.forEach((l) => l(v)); }
}

export const FUJI_CART = { url: "/sim/fuji.car", name: "fuji.car" };

export class BenchSim {
  private worker: Worker;
  private rid = 1;
  private waiting = new Map<number, (m: Record<string, unknown>) => void>();
  private presenter: TvPresenter;
  /** The set the present record follows (the first set of the bench). */
  watchTv = 0;
  status = new Emitter<StatusMsg>();
  bench = new Emitter<BenchJson>();
  scopeData = new Emitter<ScopeData>();
  chars: Record<string, number> = {};
  ready: Promise<{ threads: number; frameMs: number }>;
  /** Figures the proof script reads. */
  metrics = { firstFrameMs: 0, framesSeen: 0, maxGapMs: 0, lastAt: 0, threads: 0 };

  constructor() {
    this.worker = new Worker("/worker/bench-worker.js", { type: "module" });
    this.presenter = new TvPresenter((m, transfer) => this.worker.postMessage(m, transfer ?? []));
    let ready!: (v: { threads: number; frameMs: number }) => void;
    this.ready = new Promise((res) => { ready = res; });
    this.worker.onmessage = (e: MessageEvent) => {
      const m = e.data;
      switch (m.t) {
        case "status": {
          const mt = this.metrics;
          if (!mt.firstFrameMs && m.shown > 0) mt.firstFrameMs = performance.now();
          mt.framesSeen = m.shown; mt.maxGapMs = m.maxGap;
          this.status.emit(m);
          break;
        }
        case "screenLost": console.error("simulator: a picture canvas came back after it was dropped"); break;
        case "bench": this.bench.emit(m.bench); break;
        case "scope": this.scopeData.emit({ samples: new Uint8Array(m.buf), rate: m.rate }); break;
        case "ready": this.chars = m.chars; this.metrics.threads = m.threads; ready(m); break;
        case "reply": this.waiting.get(m.rid)?.(m); this.waiting.delete(m.rid); break;
        case "error": console.error("simulator:", m.message); break;
      }
    };
    this.worker.onerror = (e) => console.error("simulator worker:", e.message);
    this.send({ t: "init" });
    this.presenter.start();
  }

  private send(m: Record<string, unknown>) { this.worker.postMessage(m); }
  private ask<T>(m: Record<string, unknown>): Promise<T> {
    const rid = this.rid++;
    return new Promise((res) => { this.waiting.set(rid, res as (m: Record<string, unknown>) => void); this.send({ ...m, rid }); });
  }

  /** Shows set `tv` on `canvas` (drawn by the worker) until the returned function is called. */
  showTv(tv: number, canvas: HTMLCanvasElement) { return this.presenter.attach(tv, canvas); }
  /** A copy of a set's screen as it is now, or null. */
  async picture(tv: number): Promise<Picture> {
    const m = await this.ask<{ w?: number; h?: number; buf?: ArrayBuffer }>({ t: "picture", tv });
    return m.buf && m.w && m.h ? { image: new ImageData(new Uint8ClampedArray(m.buf), m.w, m.h) } : null;
  }
  /** What each display refresh drew: start true begins a fresh record, false ends it and returns it. */
  async presentLog(start: boolean) { return (await this.ask<{ log: PresentRecord[] }>({ t: "presentLog", start, tv: this.watchTv })).log; }

  pause(on: boolean) { this.send({ t: "pause", on }); }
  speed(fast: boolean) { this.send({ t: "speed", fast }); }
  power(on: boolean) { this.send({ t: "power", on }); }
  reset() { this.send({ t: "reset" }); }
  consoleKey(sw: number, down: boolean) { this.send({ t: "console", sw, down }); }
  key(akey: number, down: boolean) { this.send({ t: "key", akey, down }); }
  keysUp() { this.send({ t: "keysUp" }); }
  paste(text: string) { this.send({ t: "paste", text }); }
  async tvAdd(standard: "NTSC" | "PAL" = "NTSC") { return (await this.ask<{ id: number }>({ t: "tvAdd", standard })).id; }
  /** Takes everything off the desk. */
  async clear() { await this.ask({ t: "clear" }); }
  /** Puts a computer down (model 0 Atari 800, 1 800XL, 2 130XE), switched on, nothing cabled. */
  powerCycle() { this.send({ t: "powerCycle" }); }
  /** 1 the built-in BASIC, 2 Fuji BASIC. Resolves to "" or why it was not taken. */
  async cartBuiltin(which: number) { return (await this.ask<{ why: string }>({ t: "cartBuiltin", which })).why; }
  /** A diskette (.atr) into an Atari 810 by its name; resolves to "" or why not. */
  async d810Insert(drive: string, name: string, buf: ArrayBuffer) {
    return (await this.ask<{ why: string }>({ t: "d810Insert", drive, name, buf })).why;
  }
  d810Eject(drive: string) { this.send({ t: "d810Eject", drive }); }
  /** An Atari 810's face: the diskette's label, the BUSY light, the head's track, its drive number. */
  async d810Face(drive: string) {
    return this.ask<{ disk?: string | null; busy?: boolean; track?: number; drive?: number }>({ t: "d810Face", drive });
  }
  async threads() { return (await this.ask<{ threads: number }>({ t: "threads" })).threads; }
  tvRemove(id: number) { this.send({ t: "tvRemove", id }); }
  tvPower(id: number, on: boolean) { this.send({ t: "tvPower", id, on }); }
  tvInput(id: number, input: 0 | 1) { this.send({ t: "tvInput", id, input }); }
  /** jack: 0 RF, 1 MONITOR; input: 0 ANTENNA, 1 VIDEO IN. Resolves to "" or the bench's refusal. */
  async plug(id: number, jack: 0 | 1, input: 0 | 1) { return (await this.ask<{ why: string }>({ t: "plug", id, jack, input })).why; }
  unplug(id: number, input: 0 | 1) { this.send({ t: "unplug", id, input }); }
  /** The FujiOS cartridge file, when the page has one beside the simulator (not part of any recipe). */
  async cartInsert() { return (await this.ask<{ why: string }>({ t: "cart", ...FUJI_CART })).why; }
  cartRemove() { this.send({ t: "cartRemove" }); }
  /** 0 off, 1 the monitor jack's video pin, 2 the RF jack. */
  async scope(target: number) { return (await this.ask<{ ok: boolean }>({ t: "scope", target })).ok; }
  /** Puts a block of a kind ("joystick", "atari800xl") down: resolves to its name on the bench,
   * or to name "" and the bench's reason for refusing it. */
  /** Puts a block on the bench. A block with ROM sockets gets the owner's files remembered in this
   * browser (lib/roms.ts); the sockets with none stay empty. */
  async blockAdd(type: string) {
    const r = await this.ask<{ name: string; why: string }>({ t: "blockAdd", type });
    if (r.name) for (const s of SOCKETS[type] ?? []) {
      const f = recall(type, s.id);
      if (f) this.romFiles.set(`${r.name}\n${s.id}`, (await this.romSet(r.name, s.id, f.buf)) ? "" : f.name);
    }
    return r;
  }
  /** Puts a ROM image in one of a block's sockets; resolves to "" or why the socket did not take it. */
  async romSet(name: string, socket: string, buf: ArrayBuffer) { return (await this.ask<{ why: string }>({ t: "romSet", name, socket, buf })).why; }
  /** The file name in a block's socket, as far as this page put one there. */
  romFile(name: string, socket: string) { return this.romFiles.get(`${name}\n${socket}`) ?? ""; }
  noteRom(name: string, socket: string, file: string) { this.romFiles.set(`${name}\n${socket}`, file); }
  private romFiles = new Map<string, string>();
  /** Sets one of a block's own parameters ("standard" to "PAL"); resolves to "" or the refusal. */
  async blockSet(name: string, key: string, value: string) { return (await this.ask<{ why: string }>({ t: "blockSet", name, key, value })).why; }
  blockRemove(name: string) { this.send({ t: "blockRemove", name }); }
  /** A cable from one block's port to another's, by name. Resolves to "" or the bench's refusal. */
  async link(a: string, pa: string, b: string, pb: string) { return (await this.ask<{ why: string }>({ t: "link", a, pa, b, pb })).why; }
  unlink(block: string, port: string) { this.send({ t: "unlink", block, port }); }
  /** The switches held on a joystick: 1 up, 2 down, 4 left, 8 right, 16 fire. */
  joystick(name: string, bits: number) { this.send({ t: "joystick", name, bits }); }
  /** A character typed on the Apple II Plus keyboard (13 RETURN, 8 left arrow, 21 right arrow). */
  typeChar(ch: number) { this.send({ t: "typeChar", ch }); }
  /** A diskette (.dsk, .do, .po, .woz) into a Disk II drive by its name; resolves to "" or why not. */
  async disk2Insert(drive: string, name: string, buf: ArrayBuffer) {
    return (await this.ask<{ why: string }>({ t: "disk2Insert", drive, name, buf })).why;
  }
  disk2Eject(drive: string) { this.send({ t: "disk2Eject", drive }); }
  /** A Disk II drive's face: whether it spins and where its head is. */
  async disk2Face(drive: string) { return this.ask<{ spinning?: boolean; halftrack?: number }>({ t: "disk2Face", drive }); }
  /** The graph audit: "" when the bench is blocks and cables only. */
  async audit() { return (await this.ask<{ why: string }>({ t: "audit" })).why; }
  async screenText() { return (await this.ask<{ text: string }>({ t: "text" })).text; }
}

let sim: BenchSim | null = null;
/** The one simulator of the page (made on first use, in the browser only). */
export function getSim(): BenchSim {
  if (!sim) {
    sim = new BenchSim();
    (window as unknown as { __fb: BenchSim }).__fb = sim;
  }
  return sim;
}
