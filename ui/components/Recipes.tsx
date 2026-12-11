"use client";

// Recipes.tsx - the recipe table: ready-made benches, filtered by maker, machine, standard,
// devices and purpose, with a search box. Choosing an available row replaces the desk; a row the
// web bench cannot build yet is shown with the reason and can only be read. The same panel saves
// the bench on the desk as a recipe file or a link, and opens a recipe file.

import { Download, FolderOpen, Link2, X } from "lucide-react";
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

export function BenchThumb({ recipe, w = 96, h = 60 }: { recipe: Recipe; w?: number; h?: number }) {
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
        return <line key={i} x1={ax} y1={ay} x2={bx} y2={by} stroke="var(--line-strong)" strokeWidth={1} />;
      })}
      {boxes.map((q) => (
        <rect key={q.b.id} x={ox + (q.x - x0) * k} y={oy + (q.y - y0) * k} width={Math.max(3, q.w * k)} height={Math.max(3, q.h * k)} rx={1.5}
          fill="var(--surface-3)" stroke={`var(--fam-${FAMILY[q.b.kind] ?? "media"})`} strokeWidth={1}
          strokeDasharray={UNBUILT.has(q.b.kind) || (q.b.kind === "computer" && String(q.b.settings?.model).startsWith("Apple")) ? "2 2" : undefined} />
      ))}
    </svg>
  );
}

// ---- the table ----

type Filters = { q: string; maker: string; machine: string; standard: string; device: string; purpose: string };
const NO_FILTER: Filters = { q: "", maker: "", machine: "", standard: "", device: "", purpose: "" };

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
  const [f, setF] = useState<Filters>(NO_FILTER);
  const [sel, setSel] = useState<string | null>(null);
  const [name, setName] = useState("My bench");
  const file = useRef<HTMLInputElement>(null);
  const body = useRef<HTMLTableSectionElement>(null);

  const opts = useMemo(() => ({
    maker: [...new Set(rows.map((r) => r.recipe.maker))],
    machine: [...new Set(rows.map((r) => r.recipe.machine))],
  }), [rows]);
  const shown = useMemo(() => rows.filter(({ recipe: r }) => {
    if (f.maker && r.maker !== f.maker) return false;
    if (f.machine && r.machine !== f.machine) return false;
    if (f.standard && r.standard !== f.standard) return false;
    if (f.device && !(f.device === "none" ? r.devices.length === 0 : r.devices.includes(f.device as never))) return false;
    if (f.purpose && !r.purpose.includes(f.purpose as never)) return false;
    if (f.q) {
      const hay = `${r.name} ${r.description} ${r.machine} ${r.maker} ${r.blocks.map(blockLine).join(" ")}`.toLowerCase();
      if (!f.q.toLowerCase().split(/\s+/).every((w) => hay.includes(w))) return false;
    }
    return true;
  }), [rows, f]);
  const current = shown.find((r) => r.recipe.id === sel) ?? null;

  const rowKey = (e: KeyboardEvent<HTMLTableRowElement>, row: RecipeRow, i: number) => {
    const go = (j: number) => { const tr = body.current?.children[j] as HTMLElement | undefined; tr?.focus(); };
    if (e.key === "ArrowDown") { e.preventDefault(); go(Math.min(i + 1, shown.length - 1)); }
    else if (e.key === "ArrowUp") { e.preventDefault(); go(Math.max(i - 1, 0)); }
    else if (e.key === "Enter") { e.preventDefault(); if (!row.missing.length) onLoad(row); else setSel(row.recipe.id); }
    else if (e.key === " ") { e.preventDefault(); setSel(row.recipe.id); }
  };
  const pick = (k: keyof Filters, label: string, values: string[], names?: Record<string, string>) => (
    <label className="fb-filter">
      <span>{label}</span>
      <select value={f[k]} data-filter={k} onChange={(e) => setF({ ...f, [k]: e.target.value })}>
        <option value="">Any</option>
        {values.map((v) => <option key={v} value={v}>{names?.[v] ?? v}</option>)}
      </select>
    </label>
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
          <input type="search" value={f.q} placeholder="name, machine, part" data-filter="q" autoFocus
            onChange={(e) => setF({ ...f, q: e.target.value })}
            onKeyDown={(e) => { if (e.key === "ArrowDown") { e.preventDefault(); (body.current?.children[0] as HTMLElement | undefined)?.focus(); } }} />
        </label>
        {pick("maker", "Maker", opts.maker)}
        {pick("machine", "Machine", opts.machine)}
        {pick("standard", "Video", STANDARDS)}
        {pick("device", "Devices", ["none", ...DEVICES], { none: "none", drive: "drive", fujinet: "FujiNet", instruments: "instruments" })}
        {pick("purpose", "Purpose", PURPOSES)}
      </div>
      <div className="fb-recipes-table">
        <table>
          <tbody ref={body}>
            {shown.map((row, i) => {
              const r = row.recipe, off = row.missing.length > 0;
              return (
                <tr key={r.id} tabIndex={0} data-recipe={r.id} data-available={!off} aria-selected={sel === r.id}
                  onClick={() => setSel(r.id)} onDoubleClick={() => { if (!off) onLoad(row); }} onKeyDown={(e) => rowKey(e, row, i)}>
                  <td className="fb-recipe-pic"><BenchThumb recipe={r} /></td>
                  <td className="fb-recipe-text">
                    <b>{r.name}</b>
                    <span>{off ? `Not available yet: ${row.missing[0]}` : r.description}</span>
                  </td>
                  <td className="fb-recipe-tags">
                    <span>{r.standard}</span>
                    {r.devices.map((d) => <span key={d}>{d === "fujinet" ? "FujiNet" : d}</span>)}
                  </td>
                  <td className="fb-recipe-act">
                    {off ? <span className="fb-recipe-off">not available yet</span>
                      : <button data-act="recipe-load" onClick={(e) => { e.stopPropagation(); onLoad(row); }} tabIndex={-1}>Load</button>}
                  </td>
                </tr>
              );
            })}
            {!shown.length && <tr><td className="fb-recipe-none" colSpan={4}>No recipe matches.</td></tr>}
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
