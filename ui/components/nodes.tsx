"use client";

// nodes.tsx - the objects on the desk. Each is a closed box with its ports on its edges.

import { Handle, NodeResizeControl, Position, useReactFlow, type NodeProps, type NodeTypes } from "@xyflow/react";
import { ArrowDown, ArrowLeft, ArrowRight, ArrowUp, Maximize2, PanelTopClose, PanelTopOpen, Power, X } from "lucide-react";
import { createContext, useContext, useEffect, useRef, useState, type CSSProperties, type ReactNode } from "react";
import type { BenchSim, StatusMsg } from "@/lib/sim";
import { remember, SOCKETS } from "@/lib/roms";

export type BenchContext = {
  sim: BenchSim | null;
  status: StatusMsg | null;
  scopeTarget: number;                    // what the oscilloscope's probe is on: 0 nothing
  setFill: (tv: number | null) => void;
  removeNode: (id: string) => void;
  setCart: (id: string, image: string) => void;
  insertDisk: (id: string, f: File) => void;
  setComputer: (id: string, model: string, standard: string) => void;
  insertDisk2: (id: string, f: File) => void;
};
export const BenchCtx = createContext<BenchContext>({ sim: null, status: null, scopeTarget: 0, setFill: () => {}, removeNode: () => {},
  setCart: () => {}, insertDisk: () => {}, setComputer: () => {}, insertDisk2: () => {} });

type Side = "left" | "right" | "top" | "bottom";
const POS: Record<Side, Position> = { left: Position.Left, right: Position.Right, top: Position.Top, bottom: Position.Bottom };

/** A port: a handle on the box's edge with its name beside it, inside the box. */
function Port({ id, side, at, label, fam }: { id: string; side: Side; at: number; label: string; fam: string }) {
  const along: CSSProperties = side === "left" || side === "right" ? { top: at } : { left: at };
  return (
    <>
      <Handle id={id} type="source" position={POS[side]} style={{ ...along, borderColor: `var(--fam-${fam})` }} className="fb-port" />
      <span className={`fb-port-label is-${side}`} style={along}>{label}</span>
    </>
  );
}

/** A box on the desk. One that can be opened (onOpen given) says so on its title strip, with the
 * word, and opens on a double click of its body as well. */
function Box({ id, title, sub, live, selected, extra, children, className = "", open, onOpen }:
  { id: string; title: string; sub?: string; live?: boolean; selected?: boolean; extra?: boolean; children?: ReactNode; className?: string;
    open?: boolean; onOpen?: (open: boolean) => void }) {
  const { removeNode } = useContext(BenchCtx);
  const toggle = () => {
    if (!onOpen) return;
    onOpen(!open);
    window.dispatchEvent(new Event("fujibench:opened"));
  };
  return (
    <div className={`fb-box ${selected ? "is-selected" : ""} ${open ? "is-open" : ""} ${className}`}
      onDoubleClick={(e) => { if (!(e.target as HTMLElement).closest("button, canvas, .nodrag")) toggle(); }}>
      <header>
        <i data-live={!!live} title={live ? "live" : undefined} />
        <b>{title}</b>
        {sub && <span>{sub}</span>}
        {onOpen && (
          <button className="nodrag fb-open" data-act="open" title={open ? "Close the box" : "Open the box and look inside"} onClick={toggle}>
            {open ? <PanelTopClose size={12} /> : <PanelTopOpen size={12} />}{open ? "Close" : "Open"}
          </button>
        )}
        {extra && <button className="nodrag fb-x" title="Take it off the desk" onClick={() => removeNode(id)}><X size={12} /></button>}
      </header>
      {children}
    </div>
  );
}

// ---- the computer ----

const CONSOLE = [["RESET", 0], ["OPTION", 3], ["SELECT", 2], ["START", 1]] as const;

const INSIDE = ["Board", "Schematic", "Manual", "Parts"] as const;

const MODELS = ["800", "800XL", "130XE", "Apple II Plus"];

function ComputerNode({ id, data, selected }: NodeProps) {
  const { sim, status, setComputer } = useContext(BenchCtx);
  const flow = useReactFlow();
  const [tab, setTab] = useState(0);
  const on = status?.status?.power ?? false;
  const open = !!data.open;
  const model = (data.model as string) || "800XL", std = (data.standard as string) || "NTSC";
  const apple = model === "Apple II Plus";
  const consoleKeys = (
    <div className="fb-console">
      {CONSOLE.map(([name, sw]) => (
        <button key={name} className="nodrag" title={`${name} key`}
          onPointerDown={() => sim?.consoleKey(sw, true)} onPointerUp={() => sim?.consoleKey(sw, false)}
          onPointerLeave={() => sim?.consoleKey(sw, false)}>{name}</button>
      ))}
    </div>
  );
  return (
    <Box id={id} title={apple ? model : `Atari ${model}`} sub={std} live={on} selected={selected} extra className="fb-computer"
      open={open} onOpen={(o) => flow.updateNodeData(id, { open: o })}>
      {open ? (
        <div className="fb-inside">
          <nav className="nodrag">
            {INSIDE.map((name, i) => <button key={name} data-on={tab === i} onClick={() => setTab(i)}>{name}</button>)}
            {consoleKeys}
          </nav>
          <div className="fb-inside-panel" data-tab={INSIDE[tab]}>
            {INSIDE[tab]}: not in this build yet.<br />The box opens and closes; what is inside it is still the old window&apos;s.
          </div>
        </div>
      ) : (
        <div className="fb-face">
          <div className="fb-params nodrag" title={on ? "Switch it off to change these" : "This computer's model and video standard"}>
            <select className="fb-cart-label" data-act="computer-model" value={model} disabled={on}
              onChange={(e) => setComputer(id, e.target.value, std)}>
              {MODELS.map((m) => <option key={m} value={m}>{m}</option>)}
            </select>
            <select className="fb-cart-label" data-act="computer-standard" value={std} disabled={on || apple}
              title={apple ? "The II Plus here is the NTSC board" : undefined}
              onChange={(e) => setComputer(id, model, e.target.value)}>
              {(apple ? ["NTSC"] : ["NTSC", "PAL"]).map((s) => <option key={s} value={s}>{s}</option>)}
            </select>
          </div>
          {!apple && consoleKeys}
          {apple && <RomSockets type="apple2plus" name={data.name as string} />}
          <div className="fb-keys" aria-hidden />
        </div>
      )}
      {apple ? (
        <>
          {/* the slots along the back of the main board, 0 (the language card's) to 7 */}
          {[0, 1, 2, 3, 4, 5, 6, 7].map((n) => (
            <Port key={n} id={`slot${n}`} side="top" at={32 + n * 36} label={`${n}`} fam="storage" />
          ))}
          <Port id="monitor" side="right" at={72} label="Video out" fam="display" />
          <Port id="power" side="left" at={104} label="Power" fam="power" />
        </>
      ) : (
        <>
          <Port id="cart" side="top" at={104} label="Cartridge" fam="media" />
          <Port id="monitor" side="right" at={72} label="Monitor" fam="display" />
          <Port id="rf" side="right" at={104} label="RF" fam="display" />
          <Port id="sio" side="left" at={72} label="SIO" fam="storage" />
          <Port id="power" side="left" at={104} label="Power" fam="power" />
          {(model === "800" ? [56, 120, 184, 248] : [72, 200]).map((at, i) => (
            <Port key={i} id={`joy${i + 1}`} side="bottom" at={at} label={`Ctrl ${i + 1}`} fam="control" />
          ))}
        </>
      )}
    </Box>
  );
}

// ---- the television ----

/** A set's live picture. The simulator worker draws it, at every refresh of the display, as the
 * set's beam has painted it by then (lib/tvpresent.ts); the canvas is handed to it once. */
export function TvPicture({ tv }: { tv: number }) {
  const { sim } = useContext(BenchCtx);
  const ref = useRef<HTMLCanvasElement>(null);
  useEffect(() => {
    const cv = ref.current;
    if (!sim || !cv) return;
    return sim.showTv(tv, cv);
  }, [sim, tv]);
  return <canvas ref={ref} className="fb-picture" width={768} height={240} data-tv={tv} />;
}

function TvNode({ id, data, selected }: NodeProps) {
  const { sim, setFill } = useContext(BenchCtx);
  const flow = useReactFlow();
  const tv = data.tv as number, on = data.on as boolean, input = data.input as 0 | 1;
  return (
    <Box id={id} title={`${(data.standard as string) || "NTSC"} TV`} sub={tv ? `set ${tv + 1}` : undefined} live={on} selected={selected} extra={!!data.extra} className="fb-tv">
      <div className="fb-screen"><TvPicture tv={tv} /></div>
      <div className="fb-bezel">
        <button className="nodrag fb-switch" data-on={on} data-act="tv-power" title={on ? "Switch the set off" : "Switch the set on"}
          onClick={() => { sim?.tvPower(tv, !on); flow.updateNodeData(id, { on: !on }); }}>
          <Power size={12} />
        </button>
        <div className="fb-selector nodrag" role="group" title="Input selector">
          {(["Antenna", "Video"] as const).map((name, i) => (
            <button key={name} data-on={input === i} data-act={`tv-input-${i}`}
              onClick={() => { sim?.tvInput(tv, i as 0 | 1); flow.updateNodeData(id, { input: i }); }}>{name}</button>
          ))}
        </div>
        <span className="fb-grow" />
        <button className="nodrag fb-icon" data-act="tv-fill" title="Fill the window (F11)" onClick={() => setFill(tv)}><Maximize2 size={12} /></button>
      </div>
      <Port id="antenna" side="left" at={72} label="Ant" fam="display" />
      <Port id="video" side="left" at={104} label="Video in" fam="display" />
      <NodeResizeControl position="bottom-right" minWidth={240} minHeight={232} keepAspectRatio className="fb-resize" />
    </Box>
  );
}

// ---- the cartridge ----

export const CART_IMAGES: Record<string, string> = { basic: "BASIC", "fuji-basic": "Fuji BASIC", fujios: "FujiOS" };

function CartNode({ id, data, selected }: NodeProps) {
  const { setCart } = useContext(BenchCtx);
  const image = (data.image as string) || "basic";
  return (
    <Box id={id} title="Cartridge" sub={CART_IMAGES[image]} selected={selected} extra={!!data.extra} className="fb-cart">
      <select className="nodrag fb-cart-label" value={image} title="What the cartridge holds" data-act="cart-image"
        onChange={(e) => setCart(id, e.target.value)}>
        {Object.entries(CART_IMAGES).filter(([k]) => k !== "fujios" || data.fujios || image === "fujios")
          .map(([k, v]) => <option key={k} value={k}>{v}</option>)}
      </select>
      <Port id="edge" side="bottom" at={48} label="Edge" fam="media" />
    </Box>
  );
}

// ---- the 810 drive ----

/** An Atari 810, a block of its own. Its face is the door: empty, or with the diskette's label.
 * Click it or drop an .atr on it to put a diskette in; Eject takes it out. The rear switches set
 * its drive number. Its two SIO jacks are wired together: the computer's cable in one, the next
 * device's in the other. */
function DriveNode({ id, data, selected }: NodeProps) {
  const { insertDisk, sim } = useContext(BenchCtx);
  const file = useRef<HTMLInputElement>(null);
  const name = data.name as string;
  const [d, setFace] = useState<{ disk?: string | null; busy?: boolean; track?: number; drive?: number }>({});
  useEffect(() => {
    if (!sim || !name) return;
    const t = setInterval(() => { sim.d810Face(name).then(setFace); }, 250);
    return () => clearInterval(t);
  }, [sim, name]);
  const disk = d.disk ?? null;
  return (
    <Box id={id} title="Atari 810" sub={disk ?? undefined} live selected={selected} className="fb-drive">
      <div className="fb-drive-face">
        <button className="nodrag fb-slot" data-act="drive-slot" data-disk={disk ?? ""} title={disk ? disk : "The drive door: click or drop an .atr disk image"}
          onClick={() => file.current?.click()}
          onDragOver={(e) => { e.preventDefault(); e.stopPropagation(); }}
          onDrop={(e) => {
            e.preventDefault(); e.stopPropagation();
            const f = e.dataTransfer.files?.[0];
            if (f) insertDisk(id, f);
          }}>
          <span className="fb-slot-mouth" />
          {disk && <span className="fb-slot-label">{disk}</span>}
        </button>
        <div className="fb-drive-row">
          <i className="fb-led" data-on={!!d.busy} title="busy" />
          <select className="nodrag" data-act="drive-number" title="The rear switches: the drive number" value={d.drive ?? 1}
            onChange={(e) => { sim?.blockSet(name, "drive", e.target.value); }}>
            {[1, 2, 3, 4].map((n) => <option key={n} value={n}>D{n}:</option>)}
          </select>
          <span className="fb-grow" />
          {disk && <button className="nodrag fb-text" data-act="drive-eject" title="Take the diskette out" onClick={() => sim?.d810Eject(name)}>Eject</button>}
        </div>
        <input ref={file} type="file" accept=".atr,.ATR" hidden data-act="drive-file"
          onChange={(e) => { const f = e.target.files?.[0]; if (f) insertDisk(id, f); e.target.value = ""; }} />
      </div>
      <Port id="sio" side="right" at={136} label="SIO" fam="storage" />
      <Port id="chain" side="left" at={136} label="Chain" fam="storage" />
    </Box>
  );
}

// ---- ROM sockets ----

/** The ROM sockets on a block's face: each shows the file in it, or that it is empty, and takes
 * the owner's file by a click or a drop. The browser remembers the file for the next block of
 * this type. */
function RomSockets({ type, name }: { type: string; name: string }) {
  const { sim } = useContext(BenchCtx);
  const [files, setFiles] = useState<Record<string, string>>({});
  const [why, setWhy] = useState<Record<string, string>>({});
  const inputs = useRef<Record<string, HTMLInputElement | null>>({});
  const put = async (socket: string, f: File) => {
    if (!sim) return;
    const buf = await f.arrayBuffer();
    const no = await sim.romSet(name, socket, buf);
    setWhy((w) => ({ ...w, [socket]: no }));
    if (no) return;
    sim.noteRom(name, socket, f.name);
    remember(type, socket, { name: f.name, buf });
    setFiles((x) => ({ ...x, [socket]: f.name }));
  };
  return (
    <div className="fb-card-face nodrag">
      {(SOCKETS[type] ?? []).map((s) => {
        const file = files[s.id] || sim?.romFile(name, s.id) || "";
        return (
          <button key={s.id} className="fb-rom" data-act={`rom-${s.id}`} data-file={file}
            title={why[s.id] || (file ? `${s.label}: ${file}` : `${s.label}: click or drop the ROM file`)}
            onClick={() => inputs.current[s.id]?.click()}
            onDragOver={(e) => { e.preventDefault(); e.stopPropagation(); }}
            onDrop={(e) => { e.preventDefault(); e.stopPropagation(); const f = e.dataTransfer.files?.[0]; if (f) put(s.id, f); }}>
            {s.label}: {file || "empty socket"}
            <input ref={(el) => { inputs.current[s.id] = el; }} type="file" accept={s.accept} hidden data-act={`rom-file-${s.id}`}
              onChange={(e) => { const f = e.target.files?.[0]; if (f) put(s.id, f); e.target.value = ""; }} />
          </button>
        );
      })}
    </div>
  );
}

// ---- the Disk II ----

/** The Disk II interface card: its edge goes in one of the Apple's slots, and it has two drive
 * connectors. */
function Disk2CardNode({ id, data, selected }: NodeProps) {
  return (
    <Box id={id} title="Disk II card" sub={data.name as string} live={!!data.cabled} selected={selected} extra className="fb-disk2-card">
      <RomSockets type="disk2-card" name={data.name as string} />
      <Port id="slot" side="bottom" at={88} label="Slot" fam="storage" />
      <Port id="drive1" side="top" at={48} label="Drive 1" fam="storage" />
      <Port id="drive2" side="top" at={128} label="Drive 2" fam="storage" />
    </Box>
  );
}

/** A Disk II drive: its door takes a .dsk, .do, .po or .woz image; the light shows the spindle
 * turning. */
function Disk2DriveNode({ id, data, selected }: NodeProps) {
  const { sim, insertDisk2 } = useContext(BenchCtx);
  const file = useRef<HTMLInputElement>(null);
  const name = data.name as string, disk = (data.disk as string | null) ?? null;
  const [face, setFace] = useState<{ spinning?: boolean; halftrack?: number }>({});
  useEffect(() => {
    if (!sim) return;
    const t = setInterval(() => { sim.disk2Face(name).then(setFace); }, 250);
    return () => clearInterval(t);
  }, [sim, name]);
  return (
    <Box id={id} title="Disk II" sub={disk ?? name} live={!!face.spinning} selected={selected} extra className="fb-drive">
      <div className="fb-drive-face">
        <button className="nodrag fb-slot" data-act="disk2-slot" data-disk={disk ?? ""} title={disk ? disk : "The drive door: click or drop a .dsk, .do, .po or .woz disk image"}
          onClick={() => file.current?.click()}
          onDragOver={(e) => { e.preventDefault(); e.stopPropagation(); }}
          onDrop={(e) => { e.preventDefault(); e.stopPropagation(); const f = e.dataTransfer.files?.[0]; if (f) insertDisk2(id, f); }}>
          <span className="fb-slot-mouth" />
          {disk && <span className="fb-slot-label">{disk}</span>}
        </button>
        <div className="fb-drive-row">
          <i className="fb-led" data-on={!!face.spinning} title="in use" />
          <span className="fb-slot-label" style={{ position: "static" }}>track {face.halftrack !== undefined ? (face.halftrack / 2).toFixed(1) : "-"}</span>
          <span className="fb-grow" />
          {disk && <button className="nodrag fb-text" data-act="disk2-eject" title="Take the diskette out" onClick={() => sim?.disk2Eject(name)}>Eject</button>}
        </div>
        <input ref={file} type="file" accept=".dsk,.do,.po,.woz,.DSK,.DO,.PO,.WOZ" hidden data-act="disk2-file"
          onChange={(e) => { const f = e.target.files?.[0]; if (f) insertDisk2(id, f); e.target.value = ""; }} />
      </div>
      <Port id="cable" side="right" at={136} label="Cable" fam="storage" />
    </Box>
  );
}

// ---- the joystick ----

export const STICK = { up: 1, down: 2, left: 4, right: 8, fire: 16 } as const;

/** An Atari joystick: its plug and its five switches. The buttons on its face are the stick and
 * the fire button; with the box selected, the arrow keys and the space bar are too. */
function JoystickNode({ id, data, selected }: NodeProps) {
  const { sim, status } = useContext(BenchCtx);
  const name = data.name as string;
  const held = (data.held as number) || 0;
  const flow = useReactFlow();
  const set = (bits: number) => { sim?.joystick(name, bits); flow.updateNodeData(id, { held: bits }); };
  const hold = (bit: number) => ({
    onPointerDown: () => set(held | bit), onPointerUp: () => set(held & ~bit), onPointerLeave: () => { if (held & bit) set(held & ~bit); },
  });
  const dir = (bit: number, icon: ReactNode, area: string, label: string) => (
    <button className="nodrag fb-stick-dir" data-on={!!(held & bit)} data-act={`stick-${label}`} title={label} style={{ gridArea: area }} {...hold(bit)}>{icon}</button>
  );
  return (
    <Box id={id} title="Joystick" sub={name} live={!!data.cabled && !!status?.status?.power} selected={selected} extra className="fb-joystick">
      <div className="fb-stick">
        <div className="fb-stick-pad">
          {dir(STICK.up, <ArrowUp size={12} />, "u", "up")}
          {dir(STICK.left, <ArrowLeft size={12} />, "l", "left")}
          <i className="fb-stick-knob" data-held={held & 15} style={{ gridArea: "c" }} />
          {dir(STICK.right, <ArrowRight size={12} />, "r", "right")}
          {dir(STICK.down, <ArrowDown size={12} />, "d", "down")}
        </div>
        <button className="nodrag fb-stick-fire" data-on={!!(held & STICK.fire)} data-act="stick-fire" title="Fire" {...hold(STICK.fire)}>Fire</button>
      </div>
      <Port id="plug" side="top" at={64} label="Plug" fam="control" />
    </Box>
  );
}

// ---- the oscilloscope ----

const TIMEBASES = [5, 10, 20, 50, 100];     // microseconds a division

function ScopeNode({ id, data, selected }: NodeProps) {
  const { sim, scopeTarget } = useContext(BenchCtx);
  const ref = useRef<HTMLCanvasElement>(null);
  const [tb, setTb] = useState(2);
  const [trig, setTrig] = useState(true);
  useEffect(() => {
    const cv = ref.current;
    if (!sim || !cv) return;
    const g = cv.getContext("2d")!;
    const css = getComputedStyle(cv);
    const W = cv.width, H = cv.height, DIV = 10;
    const paint = (samples: Uint8Array | null, rate: number) => {
      g.fillStyle = css.getPropertyValue("--screen-off");
      g.fillRect(0, 0, W, H);
      g.strokeStyle = css.getPropertyValue("--line");
      g.lineWidth = 1;
      g.beginPath();
      for (let i = 1; i < DIV; i++) { g.moveTo((i * W) / DIV + 0.5, 0); g.lineTo((i * W) / DIV + 0.5, H); }
      for (let i = 1; i < 4; i++) { g.moveTo(0, (i * H) / 4 + 0.5); g.lineTo(W, (i * H) / 4 + 0.5); }
      g.stroke();
      if (!samples || !scopeTarget) return;
      const n = Math.min(samples.length, Math.round(TIMEBASES[tb] * 1e-6 * DIV * rate));
      const level = (s: number) => (s & 8 ? (s >> 4) / 15 : s & 2 ? 0.5 : s & 1 ? 0.85 : 0.1);
      let start = 0;
      if (trig) {                                 // falling edge through a quarter of full scale
        for (let i = 1; i + n < samples.length; i++)
          if (level(samples[i - 1]) > 0.2 && level(samples[i]) <= 0.2) { start = i; break; }
      }
      g.strokeStyle = css.getPropertyValue("--trace");
      g.lineWidth = 1.5;
      g.beginPath();
      for (let i = 0; i < n; i++) {
        const x = (i / n) * W, y = H - 8 - level(samples[start + i]) * (H - 16);
        if (i) { g.lineTo(x, y); } else g.moveTo(x, y);
      }
      g.stroke();
    };
    paint(scopeTarget ? sim.scopeData.last?.samples ?? null : null, sim.scopeData.last?.rate ?? 1);
    return sim.scopeData.on((d) => paint(d.samples, d.rate));
  }, [sim, tb, trig, scopeTarget]);
  return (
    <Box id={id} title="Oscilloscope" live={scopeTarget > 0} selected={selected} extra={!!data.extra} className="fb-scope">
      <canvas ref={ref} width={320} height={144} className="fb-trace" data-probe={scopeTarget} />
      <div className="fb-bezel">
        <button className="nodrag fb-text" data-act="scope-tb" title="Time base" onClick={() => setTb((tb + 1) % TIMEBASES.length)}>{TIMEBASES[tb]} us/div</button>
        <button className="nodrag fb-text" data-on={trig} data-act="scope-trig" title="Trigger on a falling edge" onClick={() => setTrig(!trig)}>Trigger {trig ? "edge" : "free"}</button>
        <span className="fb-grow" />
        <span className="fb-readout">{scopeTarget === 1 ? "Monitor, video" : scopeTarget === 2 ? "RF" : "no probe"}</span>
      </div>
      <Port id="probe" side="left" at={72} label="Probe" fam="instrument" />
    </Box>
  );
}

// ---- chip state ----

function InspectorNode({ id, data, selected }: NodeProps) {
  const { status } = useContext(BenchCtx);
  const s = status?.status ?? undefined;
  const hex = (v: number | undefined, n: number) => (v === undefined ? "-".repeat(n) : v.toString(16).toUpperCase().padStart(n, "0"));
  const flags = "NV-BDIZC".split("").map((f, i) => (s && s.p & (0x80 >> i) ? f : "."))
    .join("");
  return (
    <Box id={id} title="Chip state" sub={`${s?.machine ?? "800XL"}, 6502`} live={!!s?.power} selected={selected} extra={!!data.extra} className="fb-inspector">
      <dl>
        <dt>PC</dt><dd data-reg="pc">{hex(s?.pc, 4)}</dd>
        <dt>A</dt><dd>{hex(s?.a, 2)}</dd>
        <dt>X</dt><dd>{hex(s?.x, 2)}</dd>
        <dt>Y</dt><dd>{hex(s?.y, 2)}</dd>
        <dt>S</dt><dd>{hex(s?.s, 2)}</dd>
        <dt>P</dt><dd>{flags}</dd>
      </dl>
      <div className="fb-tabs"><b>6502</b><span>ANTIC</span><span>GTIA</span><span>POKEY</span><span>PIA</span></div>
    </Box>
  );
}

export const nodeTypes: NodeTypes = { computer: ComputerNode, tv: TvNode, cart: CartNode, drive: DriveNode, joystick: JoystickNode, disk2card: Disk2CardNode, disk2: Disk2DriveNode, scope: ScopeNode, inspector: InspectorNode };
