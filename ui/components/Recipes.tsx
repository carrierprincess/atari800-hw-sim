"use client";

// Recipes.tsx - the recipe table: ready-made benches, filtered by maker, machine, standard,
// devices and purpose, with a search box. Choosing an available row replaces the desk; a row the
// web bench cannot build yet is shown with the reason and can only be read. The same panel saves
// the bench on the desk as a recipe file or a link, and opens a recipe file.

import { Activity, Disc, Download, FolderOpen, Link2, Wifi, X } from "lucide-react";
import { useMemo, useRef, useState, type KeyboardEvent } from "react";
import { DEVICES, PURPOSES, STANDARDS, missingParts, type Recipe, type RecipeBlock } from "@/lib/recipe";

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
  computer: "computer", tv: "display", cart: "media", drive: "storage", fujinet: "network", disk2: "storage",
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

type SortKey = "name" | "maker" | "machine" | "standard" | "devices" | "purpose" | "status";
function sortValue(row: RecipeRow, k: SortKey): string {
  const r = row.recipe;
  if (k === "name") return r.name;
  if (k === "maker") return r.maker;
  if (k === "machine") return r.machine;
  if (k === "standard") return r.standard;
  if (k === "devices") return r.devices.join(" ");
  if (k === "purpose") return r.purpose.join(" ");
  return row.missing.length ? "1" : "0";
}

type Group = "maker" | "machine" | "standard" | "device" | "purpose";
const GROUPS: Group[] = ["maker", "machine", "standard", "device", "purpose"];
type Chips = Record<Group, string[]>;
const NO_CHIPS: Chips = { maker: [], machine: [], standard: [], device: [], purpose: [] };

/** Does the recipe have this value in this group. Within a group chips combine with OR. */
function has(r: Recipe, g: Group, v: string) {
  if (g === "maker") return r.maker === v;
  if (g === "machine") return r.machine === v;
  if (g === "standard") return r.standard === v;
  if (g === "device") return v === "none" ? r.devices.length === 0 : r.devices.includes(v as never);
  return r.purpose.includes(v as never);
}

const KIND_NAMES: Record<string, string> = {
  computer: "computer", tv: "television", cart: "cartridge", drive: "Atari 810 drive", fujinet: "FujiNet", disk2: "Disk II drive",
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
  const [name, setName] = useState("My bench");
  const file = useRef<HTMLInputElement>(null);
  const body = useRef<HTMLTableSectionElement>(null);

  const values: Record<Group, string[]> = useMemo(() => ({
    maker: [...new Set(rows.map((r) => r.recipe.maker))],
    machine: [...new Set(rows.map((r) => r.recipe.machine))],
    standard: STANDARDS.filter((v) => rows.some((r) => r.recipe.standard === v)),
    device: ["none", ...DEVICES],
    purpose: PURPOSES,
  }), [rows]);
  // Across groups chips combine with AND; a group with nothing selected passes everything.
  const passes = useMemo(() => {
    const words = q.toLowerCase().split(/\s+/).filter(Boolean);
    return (r: Recipe, skip?: Group) => {
      for (const g of GROUPS) if (g !== skip && chips[g].length && !chips[g].some((v) => has(r, g, v))) return false;
      if (words.length) {
        const hay = `${r.name} ${r.description} ${r.machine} ${r.maker} ${r.blocks.map(blockLine).join(" ")}`.toLowerCase();
        if (!words.every((w) => hay.includes(w))) return false;
      }
      return true;
    };
  }, [chips, q]);
  const [sort, setSort] = useState<{ key: SortKey | null; dir: 1 | -1 }>({ key: null, dir: 1 });
  const shown = useMemo(() => {
    const keys: SortKey[] = sort.key ? [sort.key, "maker", "machine", "standard"] : ["maker", "machine", "standard"];
    return rows.filter(({ recipe }) => passes(recipe)).sort((a, b) => {
      for (const k of keys) {
        const c = sortValue(a, k).localeCompare(sortValue(b, k), undefined, { numeric: true });
        if (c) return k === sort.key ? c * sort.dir : c;
      }
      return Number(a.missing.length > 0) - Number(b.missing.length > 0);   // unavailable after available
    });
  }, [rows, passes, sort]);
  const sortBy = (k: SortKey) => setSort((s) => (s.key === k ? { key: k, dir: (s.dir * -1) as 1 | -1 } : { key: k, dir: 1 }));
  const th = (k: SortKey, label: string) => (
    <th aria-sort={sort.key === k ? (sort.dir > 0 ? "ascending" : "descending") : "none"}>
      <button data-sort={k} onClick={() => sortBy(k)}>{label}<i>{sort.key === k ? (sort.dir > 0 ? "\u25B2" : "\u25BC") : ""}</i></button>
    </th>
  );
  const toggle = (g: Group, v: string) => setChips((c) => ({ ...c, [g]: c[g].includes(v) ? c[g].filter((x) => x !== v) : [...c[g], v] }));
  const anyChip = GROUPS.some((g) => chips[g].length) || q !== "";
  const current = shown.find((r) => r.recipe.id === sel) ?? null;

  const rowKey = (e: KeyboardEvent<HTMLTableRowElement>, row: RecipeRow, i: number) => {
    const go = (j: number) => { const tr = body.current?.children[j] as HTMLElement | undefined; tr?.focus(); };
    if (e.key === "ArrowDown") { e.preventDefault(); go(Math.min(i + 1, shown.length - 1)); }
    else if (e.key === "ArrowUp") { e.preventDefault(); go(Math.max(i - 1, 0)); }
    else if (e.key === "Enter") { e.preventDefault(); if (!row.missing.length) onLoad(row); else setSel(row.recipe.id); }
    else if (e.key === " ") { e.preventDefault(); setSel(row.recipe.id); }
  };
  const NAMES: Record<string, string> = { none: "no devices", fujinet: "FujiNet" };
  const LABELS: Record<Group, string> = { maker: "Maker", machine: "Machine", standard: "Video", device: "Devices", purpose: "Purpose" };
  const group = (g: Group) => (
    <div className="fb-chip-group" role="group" aria-label={LABELS[g]} key={g}>
      <span>{LABELS[g]}</span>
      {values[g].map((v) => {
        // how many recipes this chip would show, given the other groups' selection
        const n = rows.filter(({ recipe }) => passes(recipe, g) && has(recipe, g, v)).length;
        const on = chips[g].includes(v);
        return (
          <button key={v} className="fb-chip" aria-pressed={on} data-chip={`${g}:${v}`} data-zero={n === 0 && !on}
            onClick={() => toggle(g, v)}>{g === "maker" && <MakerMark maker={v} size={14} />}{NAMES[v] ?? v}<i>{n}</i></button>
        );
      })}
    </div>
  );

  return (
    <section className="fb-recipes" aria-label="Recipes" onKeyDown={(e) => { if (e.key === "Escape" && canClose) onClose(); }}>
      <header>
        <h2>Recipes</h2>
        <span className="fb-recipes-count">{shown.length} of {rows.length}</span>
        <span className="fb-grow" />
        {canClose && <button className="fb-x" title="Close (Esc)" data-act="recipes-close" onClick={onClose}><X size={14} /></button>}
      </header>
      <div className="fb-filters">
        <label className="fb-filter fb-search">
          <span>Search</span>
          <input type="search" value={q} placeholder="name, machine, part" data-filter="q" autoFocus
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
              {th("name", "Name")}{th("maker", "Maker")}{th("machine", "Machine")}{th("standard", "Video")}
              {th("devices", "Devices")}{th("purpose", "Purpose")}{th("status", "Available")}
            </tr>
          </thead>
          <tbody ref={body}>
            {shown.map((row, i) => {
              const r = row.recipe, off = row.missing.length > 0;
              return (
                <tr key={r.id} tabIndex={0} data-recipe={r.id} data-available={!off} aria-selected={sel === r.id} data-maker={r.maker.toLowerCase()}
                  onClick={() => setSel(r.id)} onDoubleClick={() => { if (!off) onLoad(row); }} onKeyDown={(e) => rowKey(e, row, i)}>
                  <td className="fb-recipe-pic"><BenchThumb recipe={r} /></td>
                  <td className="fb-recipe-text">
                    <b>{r.name}</b>
                    <span>{r.description}</span>
                    {off && <em className="fb-recipe-note">Not available yet: {row.missing[0]}</em>}
                  </td>
                  <td className="fb-recipe-maker"><MakerMark maker={r.maker} /><span>{r.maker}</span></td>
                  <td className="fb-recipe-machine">{r.machine}</td>
                  <td><span className="fb-pill" data-std={r.standard.toLowerCase()}>{r.standard}</span></td>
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
        <button data-act="open-file" title="Open a recipe file" onClick={() => file.current?.click()}><FolderOpen size={14} />Open file</button>
        <input ref={file} type="file" accept=".json,application/json" hidden data-act="recipe-file"
          onChange={(e) => { const x = e.target.files?.[0]; if (x) onOpenFile(x); e.target.value = ""; }} />
      </footer>
    </section>
  );
}
