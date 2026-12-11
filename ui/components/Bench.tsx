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
  Activity, BookOpen, CircleHelp, CircuitBoard, Cpu, Disc, Gamepad2, Gauge, HardDrive, Keyboard, Maximize, MemoryStick, Pause, Play, Power,
  RotateCcw, Tv, Wifi,
} from "lucide-react";
import { useCallback, useEffect, useMemo, useRef, useState, type DragEvent } from "react";
import { getCore, type BenchCore, type StatusMsg } from "@/lib/core";
import { CONSOLE_KEYS, strokeFor, type KeyStroke } from "@/lib/keys";
import {
  decodeRecipe, encodeRecipe, missingParts, RECIPE_VERSION, slugify, validateRecipe,
  type BlockKind, type Device, type Recipe, type RecipeBlock, type Standard,
} from "@/lib/recipe";
import { RECIPE_FILES } from "@/recipes";
import { BenchCtx, nodeTypes, STICK, TvPicture, type BenchContext } from "./nodes";
import { RecipePanel, recipesOpenAtStart, toRow, type RecipeRow } from "./Recipes";

type CableData = { kind: "video"; tv: number; jack: 0 | 1; input: 0 | 1; live?: boolean; why?: string }
  | { kind: "cart" } | { kind: "scope"; target: number } | { kind: "sio" }
  | { kind: "ctrl"; stick: string; computer: string; jack: string; live?: boolean; why?: string }
  | { kind: "link"; a: string; pa: string; b: string; pb: string; live?: boolean; why?: string };
type End = { type: string; node: Node; handle: string };

/** The recipes that come with the page, each checked as a file from outside would be. */
const BUILT_IN: { rows: RecipeRow[]; problems: string[] } = (() => {
  const rows: RecipeRow[] = [], problems: string[] = [];
  RECIPE_FILES.forEach((raw, i) => {
    const { recipe, problems: p } = validateRecipe(raw);
    if (recipe) rows.push(toRow(recipe));
    else problems.push(`recipe file ${i + 1}: ${p.join("; ")}`);
  });
  return { rows, problems };
})();

const CART_WHICH: Record<string, number> = { basic: 1, "fuji-basic": 2 };
/** The block type of each computer model, as the web build names them. */
const COMPUTER_TYPE: Record<string, string> = { "800": "atari800", "800XL": "atari800xl", "130XE": "atari130xe", "Apple II Plus": "apple2plus" };
/** The port each handle stands for on blocks cabled by name (the Apple, the Disk II card and drive). */
const PORT_NAME: Record<string, string> = { slot: "SLOT", drive1: "DRIVE 1", drive2: "DRIVE 2", cable: "CABLE" };
const portName = (handle: string) => PORT_NAME[handle] ?? (/^slot\d$/.test(handle) ? `SLOT ${handle.slice(4)}` : handle);
/** Keys of the host keyboard the Apple II Plus has as characters (it has no others). */
const APPLE_KEYS: Record<string, number> = { Enter: 13, Backspace: 8, ArrowLeft: 8, ArrowRight: 21, Escape: 27, Tab: 9 };
const STICK_KEYS: Record<string, number> = {
  ArrowUp: STICK.up, ArrowDown: STICK.down, ArrowLeft: STICK.left, ArrowRight: STICK.right, Space: STICK.fire,
};

/** What a cable between two ports is, or null when no such cable exists. */
function classify(a: End, b: End): CableData | null {
  const pair = (t1: string, t2: string) => (a.type === t1 && b.type === t2 ? [a, b] : a.type === t2 && b.type === t1 ? [b, a] : null);
  let p = pair("computer", "tv");
  if (p && (p[0].handle === "monitor" || p[0].handle === "rf"))
    return { kind: "video", tv: p[1].node.data.tv as number, jack: p[0].handle === "monitor" ? 1 : 0, input: p[1].handle === "video" ? 1 : 0 };
  p = pair("computer", "cart");
  if (p && p[0].handle === "cart") return { kind: "cart" };
  p = pair("computer", "drive");
  if (p && p[0].handle === "sio" && p[1].handle === "sio") return { kind: "sio" };
  p = pair("computer", "joystick");
  if (p && /^joy[1-4]$/.test(p[0].handle) && p[1].handle === "plug")
    return { kind: "ctrl", stick: p[1].node.data.name as string, computer: (p[0].node.data.name as string) || (p[0].node.data.model as string) || "800XL", jack: `CTRL ${p[0].handle.slice(3)}` };
  p = pair("computer", "scope");
  if (p && (p[0].handle === "monitor" || p[0].handle === "rf")) return { kind: "scope", target: p[0].handle === "monitor" ? 1 : 2 };
  // blocks cabled by name: the bench itself says whether the plug fits
  const named = (e: End) => (e.type === "computer" && /^slot\d$/.test(e.handle)) || e.type === "disk2card" || e.type === "disk2";
  if (named(a) && named(b) && a.node.id !== b.node.id)
    return { kind: "link", a: a.node.data.name as string, pa: portName(a.handle), b: b.node.data.name as string, pb: portName(b.handle) };
  return null;
}

const PALETTE = [
  { kind: "computer", label: "Computer", icon: Keyboard, fam: "computer", live: true },
  { kind: "tv", label: "TV set", icon: Tv, fam: "display", live: true },
  { kind: "cart", label: "Cartridge", icon: MemoryStick, fam: "media", live: true },
  { kind: "drive", label: "Atari 810 drive", icon: Disc, fam: "storage", live: true },
  { kind: "fujinet", label: "FujiNet", icon: Wifi, fam: "network", live: false },
  { kind: "joystick", label: "Joystick", icon: Gamepad2, fam: "control", live: true },
  { kind: "disk2card", label: "Disk II card (Apple)", icon: CircuitBoard, fam: "storage", live: true },
  { kind: "disk2", label: "Disk II drive (Apple)", icon: HardDrive, fam: "storage", live: true },
  { kind: "scope", label: "Oscilloscope", icon: Activity, fam: "instrument", live: true },
  { kind: "inspector", label: "Chip state", icon: Cpu, fam: "instrument", live: true },
] as const;

function Desk() {
  const [core, setCore] = useState<BenchCore | null>(null);
  const [nodes, setNodes, onNodesChange] = useNodesState<Node>([]);
  const [edges, setEdges, onEdgesChange] = useEdgesState<Edge>([]);
  const [showRecipes, setShowRecipes] = useState(false);
  // Closed by the person on the empty desk, or set not to open at start in this browser.
  const [recipesShut, setRecipesShut] = useState(false);
  useEffect(() => { if (!recipesOpenAtStart()) setRecipesShut(true); }, []);
  const [extraRows, setExtraRows] = useState<RecipeRow[]>([]);
  const [problems, setProblems] = useState<string[]>([]);
  const [loading, setLoading] = useState(false);
  const fujios = useRef(false);            // the page has the FujiOS cartridge file beside the simulator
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
  const selectedStick = useRef<{ id: string; name: string } | null>(null);
  const appleOnDesk = useRef(false);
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

  /** Does what plugging this cable does on the bench, through the same core calls as a hand. */
  const applyCable = useCallback(async (id: string, data: CableData, cartNode?: Node) => {
    if (!core) return;
    if (data.kind === "video") {
      // The bench decides whether this cable carries anything; the page draws it either way.
      const why = await core.plug(data.tv, data.jack, data.input);
      setEdges((es) => es.map((x) => (x.id === id ? { ...x, data: { ...data, live: why === "", why } } : x)));
    } else if (data.kind === "cart") {
      const image = (cartNode?.data.image as string) || "basic";
      const why = image === "fujios" ? await core.cartInsert() : await core.cartBuiltin(CART_WHICH[image] ?? 1);
      if (why) say(why);
      setPower(true);
    } else if (data.kind === "scope") {
      await core.scope(data.target);
    } else if (data.kind === "link") {
      const why = await core.link(data.a, data.pa, data.b, data.pb);
      if (why) say(`${data.a} ${data.pa} to ${data.b} ${data.pb}: ${why}`);
      setEdges((es) => es.map((x) => (x.id === id ? { ...x, data: { ...data, live: why === "", why } } : x)));
    } else if (data.kind === "ctrl") {
      const why = await core.link(data.stick, "PLUG", data.computer, data.jack);
      if (why) say(`${data.stick} to ${data.jack}: ${why}`);
      setEdges((es) => es.map((x) => (x.id === id ? { ...x, data: { ...data, live: why === "", why } } : x)));
      setNodes((ns) => ns.map((n) => (n.type === "joystick" && n.data.name === data.stick ? { ...n, data: { ...n.data, cabled: why === "" } } : n)));
    } else if (data.kind === "sio") {
      core.drivePlug(true);
      setNodes((ns) => ns.map((n) => (n.type === "drive" ? { ...n, data: { ...n.data, cabled: true } } : n)));
    }
  }, [core, setEdges, setNodes, say]);

  const onConnect = useCallback(async (c: Connection) => {
    const e = ends(c);
    const data = e && classify(e[0], e[1]);
    if (!core || !data) return;
    const id = `c-${serial.current++}-${Date.now()}`;
    setEdges((es) => addEdge({ ...c, id, data, className: `fb-cable-${data.kind}` }, es));
    await applyCable(id, data, e.find((x) => x.type === "cart")?.node);
  }, [core, ends, setEdges, applyCable]);

  const unplug = useCallback((gone: Edge[]) => {
    if (!core) return;
    for (const e of gone) {
      const d = e.data as CableData | undefined;
      if (d?.kind === "video" && d.live) core.unplug(d.tv, d.input);
      else if (d?.kind === "cart") { core.cartRemove(); setPower(true); }
      else if (d?.kind === "scope") core.scope(0);
      else if (d?.kind === "link") { if (d.live) core.unlink(d.a, d.pa); }
      else if (d?.kind === "ctrl") {
        if (d.live) core.unlink(d.stick, "PLUG");
        setNodes((ns) => ns.map((n) => (n.type === "joystick" && n.data.name === d.stick ? { ...n, data: { ...n.data, cabled: false } } : n)));
      }
      else if (d?.kind === "sio") {
        core.drivePlug(false);
        setNodes((ns) => ns.map((n) => (n.type === "drive" ? { ...n, data: { ...n.data, cabled: false } } : n)));
      }
    }
  }, [core, setNodes]);

  const removeNode = useCallback((id: string) => {
    const n = flow.getNode(id);
    if (!n || !core) return;
    unplug(flow.getEdges().filter((e) => e.source === id || e.target === id));
    setEdges((es) => es.filter((e) => e.source !== id && e.target !== id));
    setNodes((ns) => ns.filter((x) => x.id !== id));
    if (n.type === "tv") core.tvRemove(n.data.tv as number);
    if (n.type === "drive") core.diskEject();
    if (n.type === "joystick" || n.type === "computer" || n.type === "disk2card" || n.type === "disk2") core.blockRemove(n.data.name as string);
    if (n.type === "computer") setPower(false);
  }, [core, flow, setEdges, setNodes, unplug]);

  const setCart = useCallback(async (id: string, image: string) => {
    setNodes((ns) => ns.map((n) => (n.id === id ? { ...n, data: { ...n.data, image } } : n)));
    const e = flow.getEdges().find((x) => (x.data as CableData | undefined)?.kind === "cart" && (x.source === id || x.target === id));
    if (e && core) {               // the cartridge is in the slot: pull it, push the other one in
      core.cartRemove();
      const n = flow.getNode(id);
      if (n) await applyCable(e.id, { kind: "cart" }, { ...n, data: { ...n.data, image } });
    }
  }, [core, flow, setNodes, applyCable]);

  const insertDisk = useCallback(async (id: string, f: File) => {
    if (!core) return;
    const why = await core.diskInsert(await f.arrayBuffer(), f.name);
    if (why) { say(`${f.name}: ${why}`); return; }
    setNodes((ns) => ns.map((n) => (n.id === id ? { ...n, data: { ...n.data, disk: f.name } } : n)));
  }, [core, say, setNodes]);

  const insertDisk2 = useCallback(async (id: string, f: File) => {
    const n = flow.getNode(id);
    if (!core || !n) return;
    const why = await core.disk2Insert(n.data.name as string, f.name, await f.arrayBuffer());
    if (why) { say(`${f.name}: ${why}`); return; }
    setNodes((ns) => ns.map((x) => (x.id === id ? { ...x, data: { ...x.data, disk: f.name } } : x)));
  }, [core, flow, say, setNodes]);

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
    } else if (kind === "drive") {
      if (flow.getNodes().some((n) => n.type === "drive")) { say("The bench has one 810."); return; }
      setNodes((ns) => [...ns, { id: `drive-${serial.current++}`, type: "drive", position, data: { extra: true }, deletable: false }]);
    } else if (kind === "cart") {
      if (flow.getNodes().some((n) => n.type === "cart")) { say("The bench has one cartridge."); return; }
      setNodes((ns) => [...ns, { id: `cart-${serial.current++}`, type: "cart", position, data: { extra: true, image: "basic", fujios: fujios.current }, deletable: false }]);
    } else if (kind === "computer") {
      const { name, why } = await core.blockAdd(COMPUTER_TYPE["800XL"]);
      if (!name) { say(`No computer put down: ${why}`); return; }
      core.power(false);
      setPower(false);
      setNodes((ns) => [...ns, { id: `computer-${serial.current++}`, type: "computer", position, data: { name, model: "800XL", standard: "NTSC" }, deletable: false }]);
    } else if (kind === "disk2card" || kind === "disk2") {
      const { name, why } = await core.blockAdd(kind === "disk2" ? "disk2-drive" : "disk2-card");
      if (!name) { say(`Nothing put down: ${why}`); return; }
      setNodes((ns) => [...ns, { id: `${kind}-${serial.current++}`, type: kind, position, data: { name }, deletable: false }]);
    } else if (kind === "joystick") {
      const { name, why } = await core.blockAdd("joystick");
      if (!name) { say(`No joystick put down: ${why}`); return; }
      setNodes((ns) => [...ns, { id: `stick-${serial.current++}`, type: "joystick", position, data: { name, held: 0 }, deletable: false }]);
    } else if (kind === "inspector") {
      setNodes((ns) => [...ns, { id: `inspector-${serial.current++}`, type: "inspector", position, data: { extra: true }, deletable: false }]);
    }
  }, [core, flow, setNodes, say]);

  // ---- keyboard ----
  const onSelectionChange = useCallback(({ nodes: sel }: OnSelectionChangeParams) => {
    typing.current = sel.some((n) => n.type === "tv" || n.type === "computer");
    const st = sel.find((n) => n.type === "joystick");
    selectedStick.current = st ? { id: st.id, name: st.data.name as string } : null;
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
      const st = selectedStick.current;
      if (st && e.code in STICK_KEYS) {            // the selected joystick: arrows move it, space fires
        e.preventDefault();
        const n = flow.getNode(st.id);
        const bits = ((n?.data.held as number) || 0) | STICK_KEYS[e.code];
        core.joystick(st.name, bits);
        flow.updateNodeData(st.id, { held: bits });
        return;
      }
      if (!(typing.current || fill !== null)) return;
      const el = e.target as HTMLElement | null;
      if (el && (el.tagName === "INPUT" || el.tagName === "SELECT" || el.tagName === "TEXTAREA")) return;
      if (appleOnDesk.current) {                    // the Apple II Plus: it takes characters
        const ch = e.key.length === 1 && !e.ctrlKey && !e.metaKey ? e.key.toUpperCase().charCodeAt(0)
          : e.ctrlKey && e.key.length === 1 ? e.key.toUpperCase().charCodeAt(0) - 64 : APPLE_KEYS[e.key];
        if (ch === undefined || ch < 0 || ch > 127) return;
        e.preventDefault();
        e.stopPropagation();
        core.typeChar(ch);
        return;
      }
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
      const st = selectedStick.current;
      if (st && e.code in STICK_KEYS) {
        const n = flow.getNode(st.id);
        const bits = ((n?.data.held as number) || 0) & ~STICK_KEYS[e.code];
        core.joystick(st.name, bits);
        flow.updateNodeData(st.id, { held: bits });
        return;
      }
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
  }, [core, fill, flow]);

  // ---- recipes ----
  const loadRecipe = useCallback(async (r: Recipe) => {
    if (!core || loading) return false;
    const missing = missingParts(r);
    if (missing.length) { setProblems([`${r.name} is not available yet: it ${missing.join("; it ")}.`]); setShowRecipes(true); return false; }
    // Check every cable against the blocks before the desk is touched.
    const kindOf = new Map(r.blocks.map((b) => [b.id, b.kind]));
    const fake = (id: string) => ({ id, type: kindOf.get(id), position: { x: 0, y: 0 }, data: { tv: 0 } }) as Node;
    const bad = r.cables.filter((c) => !classify({ type: kindOf.get(c.from.block)!, node: fake(c.from.block), handle: c.from.port },
      { type: kindOf.get(c.to.block)!, node: fake(c.to.block), handle: c.to.port }));
    if (bad.length) {
      setProblems(bad.map((c) => `no cable joins ${c.from.block} ${c.from.port} to ${c.to.block} ${c.to.port}`));
      setShowRecipes(true);
      return false;
    }
    setLoading(true);
    setProblems([]);
    setFill(null);
    await core.clear();
    setEdges([]);
    setNodes([]);
    const comp = r.blocks.find((b) => b.kind === "computer")!;
    const cs = comp.settings as { model: string; standard: Standard };
    const pc = await core.blockAdd(COMPUTER_TYPE[cs.model]);
    if (!pc.name) { setProblems([`${r.name}: the bench refused the ${cs.model}: ${pc.why}`]); setLoading(false); setShowRecipes(true); return false; }
    if (cs.standard === "PAL" && cs.model !== "Apple II Plus") await core.blockSet(pc.name, "standard", "PAL");
    core.power(false);               // cabled with the switch off, switched on at the end
    const made: Node[] = [];
    let firstTv = -1;
    for (const b of r.blocks) {
      const s = (b.settings ?? {}) as Record<string, unknown>;
      const position = { x: b.x, y: b.y };
      if (b.kind === "computer") made.push({ id: b.id, type: "computer", position, data: { name: pc.name, model: s.model, standard: s.standard }, deletable: false });
      else if (b.kind === "tv") {
        const tv = await core.tvAdd(s.standard as "NTSC" | "PAL");
        if (firstTv < 0) firstTv = tv;
        const on = s.on !== false, input = s.input === "antenna" ? 0 : 1;
        if (!on) core.tvPower(tv, false);
        core.tvInput(tv, input as 0 | 1);
        made.push({ id: b.id, type: "tv", position, width: b.w ?? 448, height: b.h ?? 392, data: { tv, on, input, standard: s.standard, extra: tv !== firstTv }, deletable: false });
      } else if (b.kind === "disk2card" || b.kind === "disk2") {
        const { name } = await core.blockAdd(b.kind === "disk2" ? "disk2-drive" : "disk2-card");
        made.push({ id: b.id, type: b.kind, position, data: { name }, deletable: false });
      } else if (b.kind === "joystick") {
        const { name } = await core.blockAdd("joystick");
        made.push({ id: b.id, type: "joystick", position, data: { name, held: 0 }, deletable: false });
      } else if (b.kind === "cart") made.push({ id: b.id, type: "cart", position, data: { image: s.image, fujios: fujios.current, extra: true }, deletable: false });
      else made.push({ id: b.id, type: b.kind, position, data: { extra: true }, deletable: false });
    }
    core.watchTv = Math.max(0, firstTv);
    const byId = new Map(made.map((n) => [n.id, n]));
    const cables = r.cables.map((c, i) => {
      const a = byId.get(c.from.block)!, b = byId.get(c.to.block)!;
      const data = classify({ type: a.type!, node: a, handle: c.from.port }, { type: b.type!, node: b, handle: c.to.port })!;
      return { edge: { id: `c-r${i}-${serial.current++}`, source: a.id, sourceHandle: c.from.port, target: b.id, targetHandle: c.to.port,
        className: `fb-cable-${data.kind}`, data } as Edge, data, cart: a.type === "cart" ? a : b.type === "cart" ? b : undefined };
    });
    setNodes(made);
    setEdges(cables.map((c) => c.edge));
    for (const c of cables) await applyCable(c.edge.id, c.data, c.cart);
    core.powerCycle();               // the computer's switch: on, a cold start with everything cabled
    setPower(true);
    setPaused(false);
    core.pause(false);
    setShowRecipes(false);
    setLoading(false);
    setTimeout(() => flow.fitView({ padding: 0.24, maxZoom: 0.8, duration: 300 }), 120);
    return true;
  }, [core, loading, flow, setEdges, setNodes, applyCable]);

  /** The bench on the desk as a recipe, in the same format as the built-in ones. */
  const benchRecipe = useCallback((name: string): Recipe | null => {
    const ns = flow.getNodes(), es = flow.getEdges();
    const comp = ns.find((n) => n.type === "computer");
    if (!comp) return null;
    const blocks: RecipeBlock[] = ns.map((n) => {
      const b: RecipeBlock = { id: n.id, kind: n.type as BlockKind, x: Math.round(n.position.x), y: Math.round(n.position.y) };
      if (n.type === "tv") {
        b.w = Math.round(n.width ?? n.measured?.width ?? 448); b.h = Math.round(n.height ?? n.measured?.height ?? 392);
        b.settings = { standard: n.data.standard ?? "NTSC", on: n.data.on !== false, input: n.data.input === 0 ? "antenna" : "video" };
      } else if (n.type === "computer") b.settings = { model: n.data.model, standard: n.data.standard };
      else if (n.type === "cart") b.settings = { image: n.data.image ?? "basic" };
      return b;
    });
    const devices: Device[] = [];
    if (ns.some((n) => n.type === "drive")) devices.push("drive");
    if (ns.some((n) => n.type === "scope" || n.type === "inspector")) devices.push("instruments");
    return {
      version: RECIPE_VERSION, id: slugify(name), name, description: `A saved bench: ${blocks.length} blocks, ${es.length} cables.`,
      maker: "Atari", machine: String(comp.data.model), standard: comp.data.standard as Standard, devices, purpose: [],
      blocks, cables: es.map((e) => ({ from: { block: e.source, port: e.sourceHandle ?? "" }, to: { block: e.target, port: e.targetHandle ?? "" } })),
    };
  }, [flow]);

  const saveFile = useCallback((name: string) => {
    const r = benchRecipe(name);
    if (!r) return;
    const a = document.createElement("a");
    a.href = URL.createObjectURL(new Blob([JSON.stringify(r, null, 2) + "\n"], { type: "application/json" }));
    a.download = `${r.id}.fujibench.json`;
    a.click();
    setTimeout(() => URL.revokeObjectURL(a.href), 1000);
    say(`Saved ${a.download}`);
  }, [benchRecipe, say]);

  const copyLink = useCallback(async (name: string) => {
    const r = benchRecipe(name);
    if (!r) return;
    const url = `${location.origin}${location.pathname}#recipe=${encodeRecipe(r)}`;
    (window as unknown as { __fbLink: string }).__fbLink = url;
    try { await navigator.clipboard.writeText(url); say("Link copied"); } catch { say("The browser refused the clipboard; the link is in the address bar"); }
    history.replaceState(null, "", url);
  }, [benchRecipe, say]);

  const takeRecipe = useCallback(async (raw: unknown, source: RecipeRow["source"]) => {
    const { recipe, problems: p } = validateRecipe(raw);
    if (!recipe) { setProblems(p); setShowRecipes(true); return; }
    const row = toRow(recipe, source);
    setExtraRows((rows) => [row, ...rows.filter((x) => x.recipe.id !== recipe.id)]);
    if (row.missing.length) { setShowRecipes(true); setProblems([`${recipe.name} is not available yet: it ${row.missing.join("; it ")}.`]); return; }
    await loadRecipe(recipe);
  }, [loadRecipe]);

  const openFile = useCallback(async (f: File) => {
    let raw: unknown;
    try { raw = JSON.parse(await f.text()); } catch (e) { setProblems([`${f.name} is not JSON: ${(e as Error).message}`]); return; }
    await takeRecipe(raw, "file");
  }, [takeRecipe]);

  // A link with a recipe in its fragment loads it; otherwise the empty desk shows the recipes.
  useEffect(() => {
    if (!core) return;
    let gone = false;
    (async () => {
      await core.ready;
      fujios.current = await fetch("/core/fuji.car", { method: "HEAD" }).then((r) => r.ok).catch(() => false);
      if (gone) return;
      const m = location.hash.match(/^#recipe=([A-Za-z0-9_-]+)$/);
      if (!m) return;
      let raw: unknown;
      try { raw = decodeRecipe(m[1]); } catch { setProblems(["the link's recipe could not be read"]); return; }
      await takeRecipe(raw, "link");
    })();
    return () => { gone = true; };
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [core]);

  // A computer's own parameters, set on its face with it switched off. Another model is another
  // block: the one there comes off the desk, its cables with it, and the new one goes in its place.
  const setComputer = useCallback(async (id: string, model: string, standard: string) => {
    const n = flow.getNode(id);
    if (!n || !core) return;
    let name = n.data.name as string;
    if (model !== n.data.model) {
      unplug(flow.getEdges().filter((e) => e.source === id || e.target === id));
      setEdges((es) => es.filter((e) => e.source !== id && e.target !== id));
      core.blockRemove(name);
      const r = await core.blockAdd(COMPUTER_TYPE[model]);
      if (!r.name) { say(`No ${model} put down: ${r.why}`); setNodes((ns) => ns.filter((x) => x.id !== id)); return; }
      name = r.name;
      core.power(false);
    }
    const why = model === "Apple II Plus" ? "" : await core.blockSet(name, "standard", standard);
    if (why) say(`${name}: ${why}`);
    setNodes((ns) => ns.map((x) => (x.id === id ? { ...x, data: { ...x.data, name, model, standard: why ? x.data.standard : standard } } : x)));
  }, [core, flow, setEdges, setNodes, unplug, say]);

  const ctx: BenchContext = useMemo(() => ({ core, status, scopeTarget, setFill, removeNode, setCart, insertDisk, setComputer, insertDisk2 }),
    [core, status, scopeTarget, removeNode, setCart, insertDisk, setComputer, insertDisk2]);
  const empty = nodes.length === 0;
  const recipesOpen = showRecipes || (empty && !recipesShut);
  const closeRecipes = () => { setShowRecipes(false); setRecipesShut(true); };
  const rows = useMemo(() => [...extraRows, ...BUILT_IN.rows], [extraRows]);

  const st = status?.status;
  appleOnDesk.current = st?.machine === "Apple II Plus";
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
          {PALETTE.map((p) => (
            <div key={p.kind} className={`fb-palette-item ${p.live ? "" : "is-off"} ${p.kind === "scope" ? "has-rule" : ""}`}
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
          <button className={recipesOpen ? "is-on" : ""} title="Recipes: ready-made benches, and saving this one" data-act="recipes"
            onClick={() => (recipesOpen ? closeRecipes() : setShowRecipes(true))}><BookOpen size={16} /><span>Recipes</span></button>
          <button title="Fit view" data-act="fit" onClick={() => flow.fitView({ padding: 0.24, maxZoom: 0.8, duration: 300 })}><Maximize size={16} /><span>Fit view</span></button>
          <button className={help ? "is-on" : ""} title="Help" data-act="help" onClick={() => setHelp(!help)}><CircleHelp size={16} /><span>Help</span></button>
        </div>

        {recipesOpen && (
          <RecipePanel rows={rows} problems={[...BUILT_IN.problems, ...problems]} canClose canSave={!empty && !loading}
            onClose={closeRecipes} onLoad={(row) => loadRecipe(row.recipe)}
            onSaveFile={saveFile} onCopyLink={copyLink} onOpenFile={openFile} />
        )}

        {help && (
          <aside className="fb-help">
            <h2>The desk</h2>
            <p>Drag the desk to move around, scroll to zoom. Drag a box by its body, a cable from port to port. Click a cable and press Delete to pull it out.</p>
            <p>Click the computer or a TV and the keyboard is the Atari&apos;s: arrow keys are the cursor keys, F1 BREAK, F2 START, F3 SELECT, F4 OPTION, F5 RESET.</p>
            <p>F11 or the button on a TV fills the window with its picture; Esc leaves.</p>
            <p>Drag a colored icon from the left strip to put another object down. Dim icons are not built yet.</p>
            <p>Recipes in the toolbar lists ready-made benches; loading one replaces the desk. The same panel saves this bench as a file or a link.</p>
          </aside>
        )}

        <footer className="fb-status">
          <span>{!status ? "Starting" : !st ? "Empty desk" : !st.power ? "Off" : paused ? "Paused" : "Running"}</span>
          <span data-stat="machine">{st ? `${st.machine} ${st.pal ? "PAL" : "NTSC"}, ${st.lines} lines` : ""}</span>
          <span className="fb-note">{note || (hint ? "Double-click a box to open it" : "")}</span>
          <span data-stat="fps" title="The computer's video frames a second">{status ? status.fps.toFixed(1) : "--"} fps</span>
          <span data-stat="display-fps" title="Display refreshes a second that drew the screen">{status ? status.displayFps.toFixed(0) : "--"} Hz shown</span>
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
