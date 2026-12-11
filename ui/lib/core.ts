// core.ts - the page's side of the simulator worker.

export type TvStatus = { id: number; on: boolean; input: "antenna" | "video"; h_locked: boolean; v_locked: boolean; color: boolean; rows: number; fields: number };
export type CoreStatus = {
  power: boolean; pc: number; a: number; x: number; y: number; s: number; p: number; fast: boolean;
  frames: number; cart: string | null; tvs: TvStatus[];
};
export type StatusMsg = {
  status: CoreStatus; fps: number; pct: number; headroom: number; late: number; paused: boolean;
  fast: boolean; threads: number; heap: number;
};
export type BenchPort = { name: string; family: string; kind: string; dir: string; pins: number; linked: boolean };
export type BenchBlock = { name: string; type: string; title: string; detail: string | null; in_graph_blocks: boolean; ports: BenchPort[] };
export type BenchLink = { a: { block: string; port: string }; b: { block: string; port: string }; family: string; tight: boolean };
export type BenchJson = { blocks: BenchBlock[]; links: BenchLink[]; by_hand: string[] };
export type Frame = { image: ImageData; frame: number; at: number };
export type ScopeData = { samples: Uint8Array; rate: number };

type Listener<T> = (v: T) => void;

class Emitter<T> {
  private ls = new Set<Listener<T>>();
  last: T | null = null;
  on(l: Listener<T>) { this.ls.add(l); return () => { this.ls.delete(l); }; }
  emit(v: T) { this.last = v; this.ls.forEach((l) => l(v)); }
}

export const FUJI_CART = { url: "/core/fuji.car", name: "fuji.car" };

export class BenchCore {
  private worker: Worker;
  private rid = 1;
  private waiting = new Map<number, (m: Record<string, unknown>) => void>();
  private frameLs = new Map<number, Set<Listener<Frame>>>();
  frames = new Map<number, Frame>();
  status = new Emitter<StatusMsg>();
  bench = new Emitter<BenchJson>();
  scopeData = new Emitter<ScopeData>();
  chars: Record<string, number> = {};
  ready: Promise<{ tv: number; cart: string; threads: number }>;
  /** Figures the proof script reads. */
  metrics = { firstFrameMs: 0, framesSeen: 0, maxGapMs: 0, lastAt: 0, threads: 0 };

  constructor() {
    this.worker = new Worker("/worker/bench-worker.js", { type: "module" });
    let ready!: (v: { tv: number; cart: string; threads: number }) => void;
    this.ready = new Promise((res) => { ready = res; });
    this.worker.onmessage = (e: MessageEvent) => {
      const m = e.data;
      switch (m.t) {
        case "frame": {
          const now = performance.now();
          const f = { image: new ImageData(new Uint8ClampedArray(m.buf), m.w, m.h), frame: m.frame, at: now };
          this.frames.set(m.id, f);
          const mt = this.metrics;
          if (!mt.firstFrameMs) mt.firstFrameMs = now;
          if (m.id === 0) {
            mt.framesSeen++;
            if (mt.lastAt && now - mt.lastAt > mt.maxGapMs) mt.maxGapMs = now - mt.lastAt;
            mt.lastAt = now;
          }
          this.frameLs.get(m.id)?.forEach((l) => l(f));
          break;
        }
        case "status": this.status.emit(m); break;
        case "bench": this.bench.emit(m.bench); break;
        case "scope": this.scopeData.emit({ samples: new Uint8Array(m.buf), rate: m.rate }); break;
        case "ready": this.chars = m.chars; this.metrics.threads = m.threads; ready(m); break;
        case "reply": this.waiting.get(m.rid)?.(m); this.waiting.delete(m.rid); break;
        case "error": console.error("simulator:", m.message); break;
      }
    };
    this.worker.onerror = (e) => console.error("simulator worker:", e.message);
    this.send({ t: "init", cart: FUJI_CART });
  }

  private send(m: Record<string, unknown>) { this.worker.postMessage(m); }
  private ask<T>(m: Record<string, unknown>): Promise<T> {
    const rid = this.rid++;
    return new Promise((res) => { this.waiting.set(rid, res as (m: Record<string, unknown>) => void); this.send({ ...m, rid }); });
  }

  onFrame(id: number, l: Listener<Frame>) {
    if (!this.frameLs.has(id)) this.frameLs.set(id, new Set());
    this.frameLs.get(id)!.add(l);
    const f = this.frames.get(id);
    if (f) l(f);
    return () => { this.frameLs.get(id)?.delete(l); };
  }

  pause(on: boolean) { this.send({ t: "pause", on }); }
  speed(fast: boolean) { this.send({ t: "speed", fast }); }
  power(on: boolean) { this.send({ t: "power", on }); }
  reset() { this.send({ t: "reset" }); }
  consoleKey(sw: number, down: boolean) { this.send({ t: "console", sw, down }); }
  key(akey: number, down: boolean) { this.send({ t: "key", akey, down }); }
  keysUp() { this.send({ t: "keysUp" }); }
  paste(text: string) { this.send({ t: "paste", text }); }
  async tvAdd() { return (await this.ask<{ id: number }>({ t: "tvAdd" })).id; }
  tvRemove(id: number) { this.frames.delete(id); this.send({ t: "tvRemove", id }); }
  tvPower(id: number, on: boolean) { this.send({ t: "tvPower", id, on }); }
  tvInput(id: number, input: 0 | 1) { this.send({ t: "tvInput", id, input }); }
  /** jack: 0 RF, 1 MONITOR; input: 0 ANTENNA, 1 VIDEO IN. Resolves to "" or the bench's refusal. */
  async plug(id: number, jack: 0 | 1, input: 0 | 1) { return (await this.ask<{ why: string }>({ t: "plug", id, jack, input })).why; }
  unplug(id: number, input: 0 | 1) { this.send({ t: "unplug", id, input }); }
  async cartInsert() { return (await this.ask<{ why: string }>({ t: "cart", ...FUJI_CART })).why; }
  cartRemove() { this.send({ t: "cartRemove" }); }
  /** 0 off, 1 the monitor jack's video pin, 2 the RF jack. */
  async scope(target: number) { return (await this.ask<{ ok: boolean }>({ t: "scope", target })).ok; }
  async screenText() { return (await this.ask<{ text: string }>({ t: "text" })).text; }
}

let core: BenchCore | null = null;
/** The one simulator of the page (made on first use, in the browser only). */
export function getCore(): BenchCore {
  if (!core) {
    core = new BenchCore();
    (window as unknown as { __fb: BenchCore }).__fb = core;
  }
  return core;
}
