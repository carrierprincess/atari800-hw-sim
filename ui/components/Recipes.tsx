"use client";

// Recipes.tsx - the recipe table: ready-made benches, one row per recipe with its video standard
// picked on the row, filtered by maker, machine, devices and purpose, with a search box. Choosing
// an available row replaces the desk; a row the web bench cannot build yet is shown with the
// reason and can only be read. The same panel saves
// the bench on the desk as a recipe file or a link, and opens a recipe file.

import { Activity, Disc, Download, FolderOpen, Link2, Wifi, X } from "lucide-react";
import { useEffect, useMemo, useRef, useState, type KeyboardEvent } from "react";
import { DEVICES, PURPOSES, STANDARDS, missingParts, type Recipe, type RecipeBlock, type Standard } from "@/lib/recipe";

/** Remembered in this browser: when set, the page starts on the empty desk with the recipes closed. */
const NO_START_KEY = "fujibench.recipes.dontOpenAtStart";

/** Does the recipe panel open by itself on an empty desk. Read it after the page is mounted. */
export function recipesOpenAtStart(): boolean {
  try { return localStorage.getItem(NO_START_KEY) !== "1"; } catch { return true; }
}

export type RecipeRow = { recipe: Recipe; missing: string[]; source: "built-in" | "file" | "link" };

export function toRow(recipe: Recipe, source: RecipeRow["source"] = "built-in"): RecipeRow {
  return { recipe, missing: missingParts(recipe), source };
}

// ---- the picture of a bench, drawn from its block list ----

const SIZE: Record<string, [number, number]> = {
  computer: [320, 176], tv: [448, 392], cart: [160, 96], drive: [200, 152], fujinet: [160, 96], disk2: [200, 152],
  scope: [400, 232], inspector: [208, 160], psu: [200, 120],
};
const FAMILY: Record<string, string> = {
  computer: "computer", tv: "display", cart: "media", drive: "storage", fujinet: "network", disk2: "storage", disk2card: "storage", joystick: "control",
  scope: "instrument", inspector: "instrument", psu: "power",
};
const UNBUILT = new Set(["fujinet", "disk2", "psu"]);

const CABLE_COLOR = (a: string, b: string, pa: string, pb: string) =>
  [pa, pb].includes("probe") ? "var(--cable-probe)" : [pa, pb].includes("edge") ? "var(--cable-cart)"
    : [pa, pb].includes("out") || [pa, pb].includes("power") ? "var(--fam-power)"
    : [pa, pb].some((p) => p === "sio" || p === "chain" || p === "disk" || p === "drive") ? "var(--fam-storage)" : "var(--cable-video)";

export function BenchThumb({ recipe, w = 128, h = 80 }: { recipe: Recipe; w?: number; h?: number }) {
  const boxes = recipe.blocks.map((b: RecipeBlock) => {
    const [dw, dh] = SIZE[b.kind] ?? [160, 96];
    return { b, x: b.x, y: b.y, w: b.w ?? dw, h: b.h ?? dh };
  });
  const x0 = Math.min(...boxes.map((q) => q.x)), y0 = Math.min(...boxes.map((q) => q.y));
  const x1 = Math.max(...boxes.map((q) => q.x + q.w)), y1 = Math.max(...boxes.map((q) => q.y + q.h));
  const pad = 4, k = Math.min((w - 2 * pad) / (x1 - x0), (h - 2 * pad) / (y1 - y0));
  const ox = (w - (x1 - x0) * k) / 2, oy = (h - (y1 - y0) * k) / 2;
  const at = new Map(boxes.map((q) => [q.b.id, q]));
  const mid = (id: string) => { const q = at.get(id)!; return [ox + (q.x - x0 + q.w / 2) * k, oy + (q.y - y0 + q.h / 2) * k]; };
  return (
    <svg className="fb-thumb" width={w} height={h} viewBox={`0 0 ${w} ${h}`} aria-hidden>
      {recipe.cables.map((c, i) => {
        if (!at.has(c.from.block) || !at.has(c.to.block)) return null;
        const [ax, ay] = mid(c.from.block), [bx, by] = mid(c.to.block);
        return <line key={i} x1={ax} y1={ay} x2={bx} y2={by} stroke={CABLE_COLOR(c.from.block, c.to.block, c.from.port, c.to.port)} strokeWidth={1.5} />;
      })}
      {boxes.map((q) => (
        <rect key={q.b.id} x={ox + (q.x - x0) * k} y={oy + (q.y - y0) * k} width={Math.max(3, q.w * k)} height={Math.max(3, q.h * k)} rx={1.5}
          fill={`color-mix(in srgb, var(--fam-${FAMILY[q.b.kind] ?? "media"}) 22%, var(--surface-2))`} stroke={`var(--fam-${FAMILY[q.b.kind] ?? "media"})`} strokeWidth={1.25}
          strokeDasharray={UNBUILT.has(q.b.kind) || (q.b.kind === "computer" && String(q.b.settings?.model).startsWith("Apple")) ? "2 2" : undefined} />
      ))}
    </svg>
  );
}

// ---- maker marks: our own drawings of each maker's best-known machine, never a company logo ----

const MAKER_COLOR: Record<string, string> = { atari: "var(--maker-atari)", apple: "var(--maker-apple)", commodore: "var(--maker-commodore)" };

export function MakerMark({ maker, size = 20 }: { maker: string; size?: number }) {
  const m = maker.toLowerCase();
  const line = { fill: "none", stroke: "var(--desk)", strokeWidth: 1.5, strokeLinecap: "round", strokeLinejoin: "round" } as const;
  return (
    <svg className="fb-maker-mark" width={size} height={size} viewBox="0 0 20 20" aria-hidden>
      <rect x={0} y={0} width={20} height={20} rx={4} fill={MAKER_COLOR[m] ?? "var(--line-strong)"} />
      {m === "atari" && (<>
        {/* a low home-computer wedge with its keyboard */}
        <path d="M3 14 L5 8 L17 8 L17 14 Z" {...line} />
        <path d="M6.5 10.2 H15 M6 12 H15" {...line} strokeWidth={1} />
      </>)}
      {m === "apple" && (<>
        {/* a tall case with a sloped keyboard in front */}
        <path d="M5 4 H15 V10 L17 15 H3 L5 10 Z" {...line} />
        <path d="M5 10 H15 M6 12.5 H14" {...line} strokeWidth={1} />
      </>)}
      {m === "commodore" && (<>
        {/* a rounded breadbox case */}
        <path d="M3 14 Q3 8 6 8 H14 Q17 8 17 14 Z" {...line} />
        <path d="M6 11 H14" {...line} strokeWidth={1} />
      </>)}
    </svg>
  );
}

// ---- the table ----
//
// A recipe comes as one file per video standard (the file format holds a single standard), named
// <recipe>-ntsc and <recipe>-pal. The table shows each recipe once, with the standard picked on
// its row, and loads the file of the picked standard.

/** One row of the table: the files of one recipe, one per standard, in file order. */
type Line = { key: string; variants: RecipeRow[] };

const baseId = (id: string) => id.replace(/-(ntsc|pal|secam)$/, "");

function toLines(rows: RecipeRow[]): Line[] {
  const lines = new Map<string, Line>();
  for (const row of rows) {
    const base = baseId(row.recipe.id);
    const key = row.source === "built-in" ? base : `${row.source}:${base}`;
    const line = lines.get(key);
    if (!line) lines.set(key, { key, variants: [row] });
    else if (!line.variants.some((v) => v.recipe.standard === row.recipe.standard)) line.variants.push(row);
  }
  for (const line of lines.values())
    line.variants.sort((a, b) => STANDARDS.indexOf(a.recipe.standard) - STANDARDS.indexOf(b.recipe.standard));
  return [...lines.values()];
}

/** A standard can be picked unless the page cannot build it while it can build another. */
const pickable = (line: Line, v: RecipeRow) => !v.missing.length || line.variants.every((x) => x.missing.length > 0);

type SortKey = "name" | "maker" | "machine" | "devices" | "purpose" | "status";
function sortValue(row: RecipeRow, k: SortKey): string {
  const r = row.recipe;
  if (k === "name") return r.name;
  if (k === "maker") return r.maker;
  if (k === "machine") return r.machine;
  if (k === "devices") return r.devices.join(" ");
  if (k === "purpose") return r.purpose.join(" ");
  return row.missing.length ? "1" : "0";
}

type Group = "maker" | "machine" | "device" | "purpose";
const GROUPS: Group[] = ["maker", "machine", "device", "purpose"];
type Chips = Record<Group, string[]>;
const NO_CHIPS: Chips = { maker: [], machine: [], device: [], purpose: [] };
/** A chip is offered only when it narrows the table to a useful set: at least this many rows,
 * and not every row. */
const CHIP_MIN_ROWS = 3;

/** Does the recipe have this value in this group. Within a group chips combine with OR. */
function has(r: Recipe, g: Group, v: string) {
  if (g === "maker") return r.maker === v;
  if (g === "machine") return r.machine === v;
  if (g === "device") return v === "none" ? r.devices.length === 0 : r.devices.includes(v as never);
  return r.purpose.includes(v as never);
}

const KIND_NAMES: Record<string, string> = {
  computer: "computer", tv: "television", cart: "cartridge", drive: "Atari 810 drive", fujinet: "FujiNet", disk2: "Disk II drive", disk2card: "Disk II card", joystick: "joystick",
  scope: "oscilloscope", inspector: "chip state", psu: "bench power supply",
};

function blockLine(b: RecipeBlock) {
  const s = (b.settings ?? {}) as Record<string, unknown>;
  if (b.kind === "computer") return `${s.model} (${s.standard})${s.fault ? ", with a fault" : ""}`;
  if (b.kind === "tv") return `${s.standard} ${b.id === "monitor" ? "monitor" : "TV"}, input ${s.input ?? "video"}`;
  if (b.kind === "cart") return `cartridge: ${s.image}`;
  if (b.kind === "drive") return "Atari 810 drive, empty";
  return KIND_NAMES[b.kind] ?? b.kind;
}

export function RecipePanel({ rows, onLoad, onClose, canClose, canSave, onSaveFile, onCopyLink, onOpenFile, problems }: {
  rows: RecipeRow[];
  onLoad: (row: RecipeRow) => void;
  onClose: () => void;
  canClose: boolean;
  canSave: boolean;
  onSaveFile: (name: string) => void;
  onCopyLink: (name: string) => void;
  onOpenFile: (f: File) => void;
  problems: string[];
}) {
  const [q, setQ] = useState("");
  const [chips, setChips] = useState<Chips>(NO_CHIPS);
  const [sel, setSel] = useState<string | null>(null);
  const [pick, setPick] = useState<Record<string, Standard>>({});
  const [name, setName] = useState("My bench");
  const file = useRef<HTMLInputElement>(null);
  const body = useRef<HTMLTableSectionElement>(null);
  const panel = useRef<HTMLElement>(null);
  const [noStart, setNoStart] = useState(false);
  useEffect(() => { setNoStart(!recipesOpenAtStart()); }, []);
  const rememberNoStart = (on: boolean) => {
    setNoStart(on);
    try { if (on) localStorage.setItem(NO_START_KEY, "1"); else localStorage.removeItem(NO_START_KEY); } catch { /* storage refused: only this visit */ }
  };
  // A click on the desk outside the panel closes it. The toolbar's Recipes button toggles it itself.
  useEffect(() => {
    if (!canClose) return;
    const down = (e: PointerEvent) => {
      const t = e.target as Element | null;
      if (!t || panel.current?.contains(t) || t.closest('[data-act="recipes"]')) return;
      if (t.closest(".react-flow__pane, .react-flow__renderer, .react-flow__background")) onClose();
    };
    document.addEventListener("pointerdown", down, true);
    return () => document.removeEventListener("pointerdown", down, true);
  }, [canClose, onClose]);

  const lines = useMemo(() => toLines(rows), [rows]);
  /** The file a row loads: the picked standard, else the first the page can build, else the first. */
  const chosen = (line: Line) => {
    const v = line.variants.find((x) => x.recipe.standard === pick[line.key]);
    return v && pickable(line, v) ? v : line.variants.find((x) => !x.missing.length) ?? line.variants[0];
  };

  // Across groups chips combine with AND; a group with nothing selected passes everything.
  const passes = useMemo(() => {
    const words = q.toLowerCase().split(/\s+/).filter(Boolean);
    return (line: Line, skip?: Group) => {
      const r = line.variants[0].recipe;
      for (const g of GROUPS) if (g !== skip && chips[g].length && !chips[g].some((v) => has(r, g, v))) return false;
      if (words.length) {
        const hay = `${r.name} ${r.description} ${r.machine} ${r.maker} ${line.variants.map((v) => v.recipe.standard).join(" ")} ${r.blocks.map(blockLine).join(" ")}`.toLowerCase();
        if (!words.every((w) => hay.includes(w))) return false;
      }
      return true;
    };
  }, [chips, q]);
  // Chips worth offering: each narrows the table to at least CHIP_MIN_ROWS rows and not to all of
  // them. A chip that is on stays, so it can be turned off.
  const values: Record<Group, string[]> = useMemo(() => {
    const all: Record<Group, string[]> = {
      maker: [...new Set(lines.map((l) => l.variants[0].recipe.maker))],
      machine: [...new Set(lines.map((l) => l.variants[0].recipe.machine))],
      device: ["none", ...DEVICES],
      purpose: PURPOSES,
    };
    const out = { ...all };
    for (const g of GROUPS) out[g] = all[g].filter((v) => {
      const n = lines.filter((l) => has(l.variants[0].recipe, g, v)).length;
      return chips[g].includes(v) || (n >= CHIP_MIN_ROWS && n < lines.length);
    });
    return out;
  }, [lines, chips]);
  const [sort, setSort] = useState<{ key: SortKey | null; dir: 1 | -1 }>({ key: null, dir: 1 });
  const shown = useMemo(() => {
    const list = lines.filter((l) => passes(l));
    if (!sort.key) return list;                                          // file order: most inviting first
    const k = sort.key;
    return list.map((l, i) => ({ l, i })).sort((a, b) => {
      const c = sortValue(chosen(a.l), k).localeCompare(sortValue(chosen(b.l), k), undefined, { numeric: true });
      return c ? c * sort.dir : a.i - b.i;
    }).map((x) => x.l);
  }, [lines, passes, sort, pick]);
  const sortBy = (k: SortKey) => setSort((s) => (s.key === k ? { key: k, dir: (s.dir * -1) as 1 | -1 } : { key: k, dir: 1 }));
  const th = (k: SortKey, label: string) => (
    <th aria-sort={sort.key === k ? (sort.dir > 0 ? "ascending" : "descending") : "none"}>
      <button data-sort={k} onClick={() => sortBy(k)}>{label}<i>{sort.key === k ? (sort.dir > 0 ? "\u25B2" : "\u25BC") : ""}</i></button>
    </th>
  );
  const toggle = (g: Group, v: string) => setChips((c) => ({ ...c, [g]: c[g].includes(v) ? c[g].filter((x) => x !== v) : [...c[g], v] }));
  const anyChip = GROUPS.some((g) => chips[g].length) || q !== "";
  const currentLine = shown.find((l) => l.key === sel) ?? null;
  const current = currentLine ? chosen(currentLine) : null;

  const rowKey = (e: KeyboardEvent<HTMLTableRowElement>, line: Line, i: number) => {
    const go = (j: number) => { const tr = body.current?.children[j] as HTMLElement | undefined; tr?.focus(); };
    const row = chosen(line);
    if (e.key === "ArrowDown") { e.preventDefault(); go(Math.min(i + 1, shown.length - 1)); }
    else if (e.key === "ArrowUp") { e.preventDefault(); go(Math.max(i - 1, 0)); }
    else if (e.key === "Enter") { e.preventDefault(); if (!row.missing.length) onLoad(row); else setSel(line.key); }
    else if (e.key === " ") { e.preventDefault(); setSel(line.key); }
  };
  const NAMES: Record<string, string> = { none: "no devices", fujinet: "FujiNet" };
  const LABELS: Record<Group, string> = { maker: "Maker", machine: "Machine", device: "Devices", purpose: "Purpose" };
  const group = (g: Group) => values[g].length > 0 && (
    <div className="fb-chip-group" role="group" aria-label={LABELS[g]} key={g}>
      <span>{LABELS[g]}</span>
      {values[g].map((v) => {
        // how many recipes this chip would show, given the other groups' selection
        const n = lines.filter((l) => passes(l, g) && has(l.variants[0].recipe, g, v)).length;
        const on = chips[g].includes(v);
        return (
          <button key={v} className="fb-chip" aria-pressed={on} data-chip={`${g}:${v}`} data-zero={n === 0 && !on}
            onClick={() => toggle(g, v)}>{g === "maker" && <MakerMark maker={v} size={14} />}{NAMES[v] ?? v}<i>{n}</i></button>
        );
      })}
    </div>
  );
  // the standard picker on a row: one pill per file of the recipe
  const standards = (line: Line, row: RecipeRow) => (
    <span className="fb-std-pick" role="radiogroup" aria-label="Video standard" style={{ display: "inline-flex", gap: 4 }}>
      {line.variants.map((v) => {
        const std = v.recipe.standard, on = v === row, can = pickable(line, v);
        return (
          <button key={std} role="radio" aria-checked={on} className="fb-pill" data-std={std.toLowerCase()} data-pick={std}
            disabled={!can} title={can ? `${std}: the computer and its set` : `${std} is not available yet: it ${v.missing.join("; it ")}`}
            style={{ border: 0, cursor: can ? "pointer" : "not-allowed", opacity: on ? 1 : can ? 0.45 : 0.25,
              filter: can ? undefined : "grayscale(1)", outline: on ? "1px solid var(--text)" : undefined, outlineOffset: 1 }}
            onClick={(e) => { e.stopPropagation(); setPick((p) => ({ ...p, [line.key]: std })); setSel(line.key); }}
            onDoubleClick={(e) => e.stopPropagation()}>{std}</button>
        );
      })}
    </span>
  );

  return (
    <section ref={panel} className="fb-recipes" aria-label="Recipes" onKeyDown={(e) => { if (e.key === "Escape" && canClose) onClose(); }}>
      <header>
        <h2>Recipes</h2>
        <span className="fb-recipes-count">{shown.length} of {lines.length}</span>
        <span className="fb-grow" />
        {canClose && <button className="fb-x" title="Close (Esc)" aria-label="Close the recipes" data-act="recipes-close" onClick={onClose}><X size={16} /></button>}
      </header>
      <div className="fb-filters">
        <label className="fb-filter fb-search">
          <span>Search</span>
          <input type="search" value={q} placeholder="what to do, machine, part" data-filter="q" autoFocus
            onChange={(e) => setQ(e.target.value)}
            onKeyDown={(e) => { if (e.key === "ArrowDown") { e.preventDefault(); (body.current?.children[0] as HTMLElement | undefined)?.focus(); } }} />
        </label>
        <button className="fb-chip-clear" data-act="filters-clear" disabled={!anyChip} onClick={() => { setChips(NO_CHIPS); setQ(""); }}>Clear</button>
        <div className="fb-chip-groups">{GROUPS.map(group)}</div>
      </div>
      <div className="fb-recipes-table">
        <table>
          <thead>
            <tr>
              <th className="fb-recipe-pic" />
              {th("name", "Name")}{th("maker", "Maker")}{th("machine", "Machine")}<th>Video</th>
              {th("devices", "Devices")}{th("purpose", "Purpose")}{th("status", "Available")}
            </tr>
          </thead>
          <tbody ref={body}>
            {shown.map((line, i) => {
              const row = chosen(line), r = row.recipe, off = row.missing.length > 0;
              return (
                <tr key={line.key} tabIndex={0} data-recipe={r.id} data-group={line.key} data-available={!off} aria-selected={sel === line.key} data-maker={r.maker.toLowerCase()}
                  onClick={() => setSel(line.key)} onDoubleClick={() => { if (!off) onLoad(row); }} onKeyDown={(e) => rowKey(e, line, i)}>
                  <td className="fb-recipe-pic"><BenchThumb recipe={r} /></td>
                  <td className="fb-recipe-text">
                    <b>{r.name}</b>
                    <span>{r.description}</span>
                    {off && <em className="fb-recipe-note">Not available yet: {row.missing[0]}</em>}
                  </td>
                  <td className="fb-recipe-maker"><MakerMark maker={r.maker} /><span>{r.maker}</span></td>
                  <td className="fb-recipe-machine">{r.machine}</td>
                  <td>{standards(line, row)}</td>
                  <td className="fb-recipe-devices">
                    {r.devices.length ? r.devices.map((d) => {
                      const Icon = d === "drive" ? Disc : d === "fujinet" ? Wifi : Activity;
                      return <span key={d} className="fb-dev" data-dev={d}><Icon size={12} />{d === "fujinet" ? "FujiNet" : d}</span>;
                    }) : <span className="fb-none">none</span>}
                  </td>
                  <td>{r.purpose.map((p) => <span key={p} className="fb-tag">{p}</span>)}</td>
                  <td className="fb-recipe-act">
                    {off ? <span className="fb-recipe-off">not available yet</span>
                      : <button data-act="recipe-load" onClick={(e) => { e.stopPropagation(); onLoad(row); }} tabIndex={-1}>Load</button>}
                  </td>
                </tr>
              );
            })}
            {!shown.length && <tr><td className="fb-recipe-none" colSpan={8}>No recipe matches.</td></tr>}
          </tbody>
        </table>
      </div>
      {current && (
        <div className="fb-recipe-detail" data-detail={current.recipe.id}>
          <b>{current.recipe.name}</b>
          <p>{current.recipe.description}</p>
          <ul>{current.recipe.blocks.map((b) => <li key={b.id}>{blockLine(b)}</li>)}</ul>
          {current.missing.length > 0 && (
            <p className="fb-recipe-why">Not available yet in the web version. It {current.missing.join("; it ")}.</p>
          )}
        </div>
      )}
      {problems.length > 0 && (
        <div className="fb-recipe-problems" data-problems>
          <b>That recipe was not loaded:</b>
          <ul>{problems.map((p, i) => <li key={i}>{p}</li>)}</ul>
        </div>
      )}
      <footer>
        <input value={name} onChange={(e) => setName(e.target.value)} aria-label="Name for the saved bench" data-act="save-name" disabled={!canSave} />
        <button disabled={!canSave} data-act="save-file" title="Save the bench on the desk as a recipe file" onClick={() => onSaveFile(name)}><Download size={14} />Save file</button>
        <button disabled={!canSave} data-act="copy-link" title="Copy a link that holds the bench on the desk" onClick={() => onCopyLink(name)}><Link2 size={14} />Copy link</button>
        <span className="fb-grow" />
        <label className="fb-recipes-nostart" title="Start on the empty desk; the Recipes button opens this any time"
          style={{ display: "inline-flex", alignItems: "center", gap: 6, color: "var(--text-dim)", cursor: "pointer", userSelect: "none" }}>
          <input type="checkbox" data-act="recipes-no-start" checked={noStart} onChange={(e) => rememberNoStart(e.target.checked)}
            style={{ minWidth: 0, width: 14, height: 14, padding: 0, margin: 0, accentColor: "var(--accent)" }} />
          Don&apos;t open at start
        </label>
        <button data-act="open-file" title="Open a recipe file" onClick={() => file.current?.click()}><FolderOpen size={14} />Open file</button>
        <input ref={file} type="file" accept=".json,application/json" hidden data-act="recipe-file"
          onChange={(e) => { const x = e.target.files?.[0]; if (x) onOpenFile(x); e.target.value = ""; }} />
      </footer>
    </section>
  );
}
