"use client";

// Bench.tsx - the desk: objects as boxes with ports, cables between ports, a palette of things
// to put down, one row of controls and a status line. Everything the objects show comes from
// the simulator through lib/core.ts.

import "@xyflow/react/dist/style.css";
import {
  addEdge, Background, BackgroundVariant, ConnectionMode, ReactFlow, ReactFlowProvider,
  useEdgesState, useNodesState, useReactFlow,
  type Connection, type Edge, type Node, type OnSelectionChangeParams,
} from "@xyflow/react";
import {
  Activity, CircleHelp, Cpu, Disc, Gauge, Keyboard, Maximize, MemoryStick, Pause, Play, Power,
  RotateCcw, Tv, Wifi,
} from "lucide-react";
import { useCallback, useEffect, useMemo, useRef, useState, type DragEvent } from "react";
import { getCore, type BenchCore, type StatusMsg } from "@/lib/core";
import { CONSOLE_KEYS, strokeFor, type KeyStroke } from "@/lib/keys";
import { BenchCtx, nodeTypes, TvPicture, type BenchContext } from "./nodes";

type CableData = { kind: "video"; tv: number; jack: 0 | 1; input: 0 | 1; live?: boolean; why?: string }
  | { kind: "cart" } | { kind: "scope"; target: number };
type End = { type: string; node: Node; handle: string };

const XL = "xl";

const firstNodes: Node[] = [
  { id: "cart", type: "cart", position: { x: 136, y: 40 }, data: { title: "FujiOS" }, deletable: false },
  { id: XL, type: "computer", position: { x: 80, y: 224 }, data: {}, deletable: false },
  { id: "tv-0", type: "tv", position: { x: 560, y: 96 }, width: 448, height: 392, data: { tv: 0, on: true, input: 1 }, deletable: false },
];
const firstEdges: Edge[] = [
  { id: "c-cart", source: "cart", sourceHandle: "edge", target: XL, targetHandle: "cart", className: "fb-cable-cart", data: { kind: "cart" } },
  { id: "c-video-0", source: XL, sourceHandle: "monitor", target: "tv-0", targetHandle: "video", className: "fb-cable-video",
    data: { kind: "video", tv: 0, jack: 1, input: 1, live: true } },
];

/** What a cable between two ports is, or null when no such cable exists. */
function classify(a: End, b: End): CableData | null {
  const pair = (t1: string, t2: string) => (a.type === t1 && b.type === t2 ? [a, b] : a.type === t2 && b.type === t1 ? [b, a] : null);
  let p = pair("computer", "tv");
  if (p && (p[0].handle === "monitor" || p[0].handle === "rf"))
    return { kind: "video", tv: p[1].node.data.tv as number, jack: p[0].handle === "monitor" ? 1 : 0, input: p[1].handle === "video" ? 1 : 0 };
  p = pair("computer", "cart");
  if (p && p[0].handle === "cart") return { kind: "cart" };
  p = pair("computer", "scope");
  if (p && (p[0].handle === "monitor" || p[0].handle === "rf")) return { kind: "scope", target: p[0].handle === "monitor" ? 1 : 2 };
  return null;
}

const PALETTE = [
  { kind: "computer", label: "Computer", icon: Keyboard, fam: "computer", live: false },
  { kind: "tv", label: "TV set", icon: Tv, fam: "display", live: true },
  { kind: "cart", label: "Cartridge", icon: MemoryStick, fam: "media", live: false },
  { kind: "drive", label: "Disk drive", icon: Disc, fam: "storage", live: false },
  { kind: "fujinet", label: "FujiNet", icon: Wifi, fam: "network", live: false },
  { kind: "scope", label: "Oscilloscope", icon: Activity, fam: "instrument", live: true },
  { kind: "inspector", label: "Chip state", icon: Cpu, fam: "instrument", live: true },
] as const;

function Desk() {
  const [core, setCore] = useState<BenchCore | null>(null);
  const [nodes, setNodes, onNodesChange] = useNodesState(firstNodes);
  const [edges, setEdges, onEdgesChange] = useEdgesState(firstEdges);
  const [status, setStatus] = useState<StatusMsg | null>(null);
  const [power, setPower] = useState(true);
  const [paused, setPaused] = useState(false);
  const [fast, setFast] = useState(false);
  const [fill, setFill] = useState<number | null>(null);
  const [help, setHelp] = useState(false);
  const [note, setNote] = useState("");
  const [hint, setHint] = useState(false);       // shown until a box has been opened once
  const flow = useReactFlow();
  const typing = useRef(false);          // keys go to the Atari
  const selectedTv = useRef<number | null>(null);
  const held = useRef(new Map<string, KeyStroke>());
  const serial = useRef(1);

  useEffect(() => {
    const c = getCore();
    setCore(c);
    setHint(!window.localStorage.getItem("fujibench.opened"));
    const opened = () => { window.localStorage.setItem("fujibench.opened", "1"); setHint(false); };
    window.addEventListener("fujibench:opened", opened);
    const off = c.status.on(setStatus);
    return () => { off(); window.removeEventListener("fujibench:opened", opened); };
  }, []);

  const say = useCallback((text: string) => {
    setNote(text);
    window.setTimeout(() => setNote((n) => (n === text ? "" : n)), 4000);
  }, []);

  const scopeTarget = useMemo(() => {
    const e = edges.find((x) => (x.data as CableData | undefined)?.kind === "scope");
    return e ? (e.data as { target: number }).target : 0;
  }, [edges]);

  // ---- cables ----
  const ends = useCallback((c: { source: string | null; target: string | null; sourceHandle?: string | null; targetHandle?: string | null }) => {
    const s = nodes.find((n) => n.id === c.source), t = nodes.find((n) => n.id === c.target);
    if (!s || !t || !c.sourceHandle || !c.targetHandle || s.id === t.id) return null;
    return [{ type: s.type!, node: s, handle: c.sourceHandle }, { type: t.type!, node: t, handle: c.targetHandle }] as [End, End];
  }, [nodes]);

  const isValidConnection = useCallback((c: Connection | Edge) => {
    const e = ends(c);
    if (!e || !classify(e[0], e[1])) return false;
    // one plug to a socket; the computer's video jacks may feed several things
    const busy = (id: string, h: string) => edges.some((x) => (x.source === id && x.sourceHandle === h) || (x.target === id && x.targetHandle === h));
    return !e.some((end) => end.type !== "computer" || end.handle === "cart" ? busy(end.node.id, end.handle) : false);
  }, [ends, edges]);

  const onConnect = useCallback(async (c: Connection) => {
    const e = ends(c);
    const data = e && classify(e[0], e[1]);
    if (!core || !data) return;
    const id = `c-${serial.current++}-${Date.now()}`;
    setEdges((es) => addEdge({ ...c, id, data, className: `fb-cable-${data.kind}` }, es));
    if (data.kind === "video") {
      // The bench decides whether this cable carries anything; the page draws it either way.
      const why = await core.plug(data.tv, data.jack, data.input);
      setEdges((es) => es.map((x) => (x.id === id ? { ...x, data: { ...data, live: why === "", why } } : x)));
    } else if (data.kind === "cart") {
      const why = await core.cartInsert();
      if (why) say(why);
      setPower(true);
    } else if (data.kind === "scope") {
      await core.scope(data.target);
    }
  }, [core, ends, setEdges, say]);

  const unplug = useCallback((gone: Edge[]) => {
    if (!core) return;
    for (const e of gone) {
      const d = e.data as CableData | undefined;
      if (d?.kind === "video" && d.live) core.unplug(d.tv, d.input);
      else if (d?.kind === "cart") { core.cartRemove(); setPower(true); }
      else if (d?.kind === "scope") core.scope(0);
    }
  }, [core]);

  const removeNode = useCallback((id: string) => {
    const n = flow.getNode(id);
    if (!n || !core) return;
    unplug(flow.getEdges().filter((e) => e.source === id || e.target === id));
    setEdges((es) => es.filter((e) => e.source !== id && e.target !== id));
    setNodes((ns) => ns.filter((x) => x.id !== id));
    if (n.type === "tv") core.tvRemove(n.data.tv as number);
  }, [core, flow, setEdges, setNodes, unplug]);

  // ---- palette ----
  const onDrop = useCallback(async (ev: DragEvent) => {
    ev.preventDefault();
    const kind = ev.dataTransfer.getData("application/x-fujibench");
    if (!core || !kind) return;
    const position = flow.screenToFlowPosition({ x: ev.clientX, y: ev.clientY });
    position.x = Math.round(position.x / 8) * 8;
    position.y = Math.round(position.y / 8) * 8;
    if (kind === "tv") {
      const tv = await core.tvAdd();
      if (tv < 0) { say("The bench holds four sets."); return; }
      setNodes((ns) => [...ns, { id: `tv-${tv}-${serial.current++}`, type: "tv", position, width: 320, height: 296,
        data: { tv, on: true, input: 1, extra: true }, deletable: false }]);
    } else if (kind === "scope") {
      if (flow.getNodes().some((n) => n.type === "scope")) { say("The bench has one oscilloscope."); return; }
      setNodes((ns) => [...ns, { id: "scope", type: "scope", position, data: { extra: true }, deletable: false }]);
    } else if (kind === "inspector") {
      setNodes((ns) => [...ns, { id: `inspector-${serial.current++}`, type: "inspector", position, data: { extra: true }, deletable: false }]);
    }
  }, [core, flow, setNodes, say]);

  // ---- keyboard ----
  const onSelectionChange = useCallback(({ nodes: sel }: OnSelectionChangeParams) => {
    typing.current = sel.some((n) => n.type === "tv" || n.type === "computer");
    const tv = sel.find((n) => n.type === "tv");
    selectedTv.current = tv ? (tv.data.tv as number) : null;
    if (!typing.current) { core?.keysUp(); held.current.clear(); }
  }, [core]);

  useEffect(() => {
    if (!core) return;
    const down = (e: KeyboardEvent) => {
      if (e.code === "F11") {
        e.preventDefault();
        setFill((f) => (f !== null ? null : selectedTv.current ?? 0));
        return;
      }
      if (fill !== null && e.code === "Escape") { e.preventDefault(); setFill(null); return; }
      if (!(typing.current || fill !== null)) return;
      const el = e.target as HTMLElement | null;
      if (el && (el.tagName === "INPUT" || el.tagName === "SELECT" || el.tagName === "TEXTAREA")) return;
      if (e.code in CONSOLE_KEYS) { e.preventDefault(); if (!e.repeat) core.consoleKey(CONSOLE_KEYS[e.code], true); return; }
      const stroke = strokeFor(e, core.chars);
      if (!stroke) return;
      e.preventDefault();
      e.stopPropagation();
      if (e.repeat || held.current.has(e.code)) return;      // the Atari repeats a held key itself
      held.current.set(e.code, stroke);
      stroke.forEach((k) => core.key(k, true));
    };
    const up = (e: KeyboardEvent) => {
      if (e.code in CONSOLE_KEYS) { core.consoleKey(CONSOLE_KEYS[e.code], false); return; }
      const stroke = held.current.get(e.code);
      if (!stroke) return;
      held.current.delete(e.code);
      [...stroke].reverse().forEach((k) => core.key(k, false));
    };
    const blur = () => { held.current.clear(); core.keysUp(); };
    window.addEventListener("keydown", down, true);
    window.addEventListener("keyup", up, true);
    window.addEventListener("blur", blur);
    return () => {
      window.removeEventListener("keydown", down, true);
      window.removeEventListener("keyup", up, true);
      window.removeEventListener("blur", blur);
    };
  }, [core, fill]);

  const ctx: BenchContext = useMemo(() => ({ core, status, scopeTarget, setFill, removeNode }),
    [core, status, scopeTarget, removeNode]);

  const st = status?.status;
  return (
    <BenchCtx.Provider value={ctx}>
      <div className="fb-desk" onDrop={onDrop} onDragOver={(e) => { e.preventDefault(); e.dataTransfer.dropEffect = "copy"; }}>
        <ReactFlow
          nodes={nodes} edges={edges} nodeTypes={nodeTypes}
          onNodesChange={onNodesChange} onEdgesChange={onEdgesChange}
          onConnect={onConnect} onEdgesDelete={unplug} isValidConnection={isValidConnection}
          onSelectionChange={onSelectionChange}
          connectionMode={ConnectionMode.Loose} connectionRadius={24}
          defaultEdgeOptions={{ type: "default", interactionWidth: 24 }}
          deleteKeyCode={["Backspace", "Delete"]}
          panActivationKeyCode={null} selectionKeyCode={null} multiSelectionKeyCode={null} zoomActivationKeyCode={null} zoomOnDoubleClick={false}
          disableKeyboardA11y snapToGrid snapGrid={[8, 8]}
          minZoom={0.25} maxZoom={3} fitView fitViewOptions={{ padding: 0.24, maxZoom: 0.8 }}
          onInit={(f) => { setTimeout(() => f.fitView({ padding: 0.24, maxZoom: 0.8 }), 400); }}
          proOptions={{ hideAttribution: true }}
        >
          <Background variant={BackgroundVariant.Cross} gap={64} size={4} lineWidth={1} color="var(--desk-dot)" bgColor="var(--desk)" />
        </ReactFlow>

        <nav className="fb-palette" aria-label="Objects">
          {PALETTE.map((p, i) => (
            <div key={p.kind} className={`fb-palette-item ${p.live ? "" : "is-off"} ${i === 5 ? "has-rule" : ""}`}
              style={{ color: `var(--fam-${p.fam})` }} draggable={p.live} data-kind={p.kind}
              title={p.live ? `${p.label}: drag onto the desk` : `${p.label}: not in this build yet`}
              onDragStart={(e) => { e.dataTransfer.setData("application/x-fujibench", p.kind); e.dataTransfer.effectAllowed = "copy"; }}>
              <p.icon size={20} strokeWidth={1.75} />
            </div>
          ))}
        </nav>

        <div className="fb-toolbar" role="toolbar">
          <span className="fb-mark">fujibench</span>
          <button className={power ? "is-on" : ""} title={power ? "Stop: switch the computer off" : "Run: switch the computer on"} data-act="power"
            onClick={() => { core?.power(!power); setPower(!power); }}>
            <Power size={16} /><span>{power ? "Stop" : "Run"}</span>
          </button>
          <button title="Reset: the RESET key" data-act="reset" onClick={() => core?.reset()}><RotateCcw size={16} /><span>Reset</span></button>
          <button className={paused ? "is-on" : ""} title={paused ? "Continue" : "Pause: hold everything where it is"} data-act="pause"
            onClick={() => { core?.pause(!paused); setPaused(!paused); }}>
            {paused ? <Play size={16} /> : <Pause size={16} />}<span>{paused ? "Continue" : "Pause"}</span>
          </button>
          <button className={fast ? "is-on" : ""} title="Speed: real time, or as fast as it goes" data-act="speed"
            onClick={() => { core?.speed(!fast); setFast(!fast); }}>
            <Gauge size={16} /><span>{fast ? "Fast" : "Real time"}</span>
          </button>
          <i />
          <button title="Fit view" data-act="fit" onClick={() => flow.fitView({ padding: 0.24, maxZoom: 0.8, duration: 300 })}><Maximize size={16} /><span>Fit view</span></button>
          <button className={help ? "is-on" : ""} title="Help" data-act="help" onClick={() => setHelp(!help)}><CircleHelp size={16} /><span>Help</span></button>
        </div>

        {help && (
          <aside className="fb-help">
            <h2>The desk</h2>
            <p>Drag the desk to move around, scroll to zoom. Drag a box by its body, a cable from port to port. Click a cable and press Delete to pull it out.</p>
            <p>Click the computer or a TV and the keyboard is the Atari&apos;s: arrow keys are the cursor keys, F1 BREAK, F2 START, F3 SELECT, F4 OPTION, F5 RESET.</p>
            <p>F11 or the button on a TV fills the window with its picture; Esc leaves.</p>
            <p>Drag a colored icon from the left strip to put another object down. Dim icons are not built yet.</p>
          </aside>
        )}

        <footer className="fb-status">
          <span>{!st ? "Starting" : !st.power ? "Off" : paused ? "Paused" : "Running"}</span>
          <span className="fb-note">{note || (hint ? "Double-click a box to open it" : "")}</span>
          <span data-stat="fps">{status ? status.fps.toFixed(1) : "--"} fps</span>
          <span data-stat="pct">{status ? status.pct.toFixed(0) : "--"}% of real time</span>
          <span>{!st ? "" : st.fast ? "fast path" : "pin level"}</span>
        </footer>

        {fill !== null && (
          <div className="fb-fill" data-fill={fill}>
            <TvPicture tv={fill} />
          </div>
        )}
      </div>
    </BenchCtx.Provider>
  );
}

export default function Bench() {
  return (
    <ReactFlowProvider>
      <Desk />
    </ReactFlowProvider>
  );
}
