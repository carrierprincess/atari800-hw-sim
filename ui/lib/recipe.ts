// recipe.ts - recipes: ready-made benches, and the file format a bench is saved and shared in.
//
// A recipe is one JSON object (schema version 1):
//
//   {
//     "version": 1,
//     "id": "800xl-tv-pal",                 letters, digits and dashes
//     "name": "800XL + TV (PAL)",
//     "description": "one line on what it is for",
//     "maker": "Atari",                     who made the computer
//     "machine": "800XL",                   "800", "800XL", "130XE", "Apple II Plus", ...
//     "standard": "PAL",                    "NTSC", "PAL" or "SECAM": the computer's and its set's
//     "devices": ["drive"],                 any of "drive", "fujinet", "instruments"
//     "purpose": ["program", "learn"],      any of "play", "program", "learn", "repair"
//     "blocks": [                           everything on the desk
//       { "id": "computer", "kind": "computer", "x": 80, "y": 224,
//         "settings": { "model": "800XL", "standard": "PAL" } },
//       { "id": "tv", "kind": "tv", "x": 560, "y": 96, "w": 448, "h": 392,
//         "settings": { "standard": "PAL", "on": true, "input": "video" } }
//     ],
//     "cables": [                           port to port, by block id and port name
//       { "from": { "block": "computer", "port": "monitor" }, "to": { "block": "tv", "port": "video" } }
//     ]
//   }
//
// Block kinds and their settings:
//   computer   model ("800" | "800XL" | "130XE" | "Apple II Plus"), standard, fault (a hidden fault)
//              ports cart, monitor, rf, sio, power, joy1, joy2, joy3, joy4 (Atari); monitor, slot0..slot7 (Apple)
//   tv         standard, on (mains switch), input ("video" | "antenna"); ports antenna, video
//   cart       image ("basic" | "fuji-basic" | "fujios"); port edge
//   drive      an Atari 810 (a recipe never holds a diskette); ports sio, chain
//   fujinet    port sio                      disk2   Apple Disk II drive; port cable
//   disk2card  the Disk II interface card; ports slot (into an Apple slot0..slot7), drive1, drive2
//   scope      port probe                    inspector   chip state; no ports
//   psu        bench power supply; port out
//   joystick   an Atari joystick; port plug (into a computer's joy1..joy4, joy3 and joy4 on the 800 only)
//
// A saved or shared bench is a recipe in this same format. A recipe is only a starting bench:
// once loaded it is edited like any other.

export const RECIPE_VERSION = 1;

export type Standard = "NTSC" | "PAL" | "SECAM";
export type Device = "drive" | "fujinet" | "instruments";
export type Purpose = "play" | "program" | "learn" | "repair";
export type BlockKind = "computer" | "tv" | "cart" | "drive" | "fujinet" | "disk2" | "disk2card" | "scope" | "inspector" | "psu" | "joystick";
export type RecipeBlock = { id: string; kind: BlockKind; x: number; y: number; w?: number; h?: number; settings?: Record<string, unknown> };
export type PortRef = { block: string; port: string };
export type RecipeCable = { from: PortRef; to: PortRef };
export type Recipe = {
  version: 1; id: string; name: string; description: string; maker: string; machine: string;
  standard: Standard; devices: Device[]; purpose: Purpose[]; blocks: RecipeBlock[]; cables: RecipeCable[];
};

export const STANDARDS: Standard[] = ["NTSC", "PAL", "SECAM"];
export const DEVICES: Device[] = ["drive", "fujinet", "instruments"];
export const PURPOSES: Purpose[] = ["play", "program", "learn", "repair"];
export const ATARI_MODELS = ["800", "800XL", "130XE"] as const;
const MODELS = [...ATARI_MODELS, "Apple II Plus"];
const CARTS = ["basic", "fuji-basic", "fujios"];

const PORTS: Record<BlockKind, string[]> = {
  computer: ["cart", "monitor", "rf", "sio", "power", "joy1", "joy2", "joy3", "joy4",
    "slot0", "slot1", "slot2", "slot3", "slot4", "slot5", "slot6", "slot7"],
  tv: ["antenna", "video"],
  cart: ["edge"],
  drive: ["sio", "chain"],
  fujinet: ["sio"],
  disk2: ["cable"],
  disk2card: ["slot", "drive1", "drive2"],
  scope: ["probe"],
  inspector: [],
  psu: ["out"],
  joystick: ["plug"],
};

const isStr = (v: unknown): v is string => typeof v === "string" && v.length > 0;
const isNum = (v: unknown): v is number => typeof v === "number" && Number.isFinite(v);

/** Checks a parsed recipe file. Returns the recipe, or null with every problem found. */
export function validateRecipe(raw: unknown): { recipe: Recipe | null; problems: string[] } {
  const p: string[] = [];
  const r = raw as Record<string, unknown>;
  if (!r || typeof r !== "object" || Array.isArray(r)) return { recipe: null, problems: ["not a JSON object"] };
  if (r.version !== RECIPE_VERSION) p.push(`version is ${JSON.stringify(r.version)}, this page reads version ${RECIPE_VERSION}`);
  if (!isStr(r.id) || !/^[a-z0-9-]+$/.test(r.id)) p.push("id must be letters, digits and dashes");
  for (const k of ["name", "description", "maker", "machine"]) if (!isStr(r[k])) p.push(`${k} is missing`);
  if (!STANDARDS.includes(r.standard as Standard)) p.push(`standard must be one of ${STANDARDS.join(", ")}`);
  const list = (k: string, allowed: string[]) => {
    if (!Array.isArray(r[k])) p.push(`${k} must be a list`);
    else for (const v of r[k] as unknown[]) if (!allowed.includes(v as string)) p.push(`${k}: unknown ${JSON.stringify(v)}`);
  };
  list("devices", DEVICES);
  list("purpose", PURPOSES);
  const ids = new Map<string, BlockKind>();
  if (!Array.isArray(r.blocks) || !r.blocks.length) p.push("blocks must be a list with at least one block");
  else (r.blocks as RecipeBlock[]).forEach((b, i) => {
    const at = `block ${i + 1}${b && isStr(b.id) ? ` (${b.id})` : ""}`;
    if (!b || typeof b !== "object") { p.push(`${at}: not an object`); return; }
    if (!isStr(b.id)) p.push(`${at}: id is missing`);
    else if (ids.has(b.id)) p.push(`${at}: the id is used twice`);
    if (!(b.kind in PORTS)) p.push(`${at}: unknown kind ${JSON.stringify(b.kind)}`);
    else if (isStr(b.id)) ids.set(b.id, b.kind);
    if (!isNum(b.x) || !isNum(b.y)) p.push(`${at}: x and y must be numbers`);
    if ((b.w !== undefined && !isNum(b.w)) || (b.h !== undefined && !isNum(b.h))) p.push(`${at}: w and h must be numbers`);
    const s = (b.settings ?? {}) as Record<string, unknown>;
    if (b.kind === "computer") {
      if (!MODELS.includes(s.model as string)) p.push(`${at}: model must be one of ${MODELS.join(", ")}`);
      if (!STANDARDS.includes(s.standard as Standard)) p.push(`${at}: standard must be one of ${STANDARDS.join(", ")}`);
    }
    if (b.kind === "tv") {
      if (!STANDARDS.includes(s.standard as Standard)) p.push(`${at}: standard must be one of ${STANDARDS.join(", ")}`);
      if (s.input !== undefined && s.input !== "video" && s.input !== "antenna") p.push(`${at}: input must be "video" or "antenna"`);
    }
    if (b.kind === "cart" && !CARTS.includes(s.image as string)) p.push(`${at}: image must be one of ${CARTS.join(", ")}`);
  });
  if (!Array.isArray(r.cables)) p.push("cables must be a list");
  else (r.cables as RecipeCable[]).forEach((c, i) => {
    for (const end of [c?.from, c?.to]) {
      if (!end || !isStr(end.block) || !isStr(end.port)) { p.push(`cable ${i + 1}: each end needs a block and a port`); continue; }
      const kind = ids.get(end.block);
      if (!kind) p.push(`cable ${i + 1}: no block ${end.block}`);
      else if (!PORTS[kind].includes(end.port)) p.push(`cable ${i + 1}: a ${kind} has no port ${end.port}`);
    }
  });
  return { recipe: p.length ? null : (r as unknown as Recipe), problems: p };
}

/** Why this page cannot build the recipe yet: one line per missing part, none when it can. A
 * recipe with any of these is shown but not loaded, so nothing is dropped from it silently. */
export function missingParts(r: Recipe): string[] {
  const why = new Set<string>();
  let tvs = 0;
  for (const b of r.blocks) {
    const s = (b.settings ?? {}) as Record<string, unknown>;
    if (b.kind === "computer") {
      if (!(MODELS as readonly string[]).includes(s.model as string)) why.add(`needs the ${s.model} in the web version`);
      if (s.standard === "SECAM") why.add("needs SECAM parts and sets");
      // The simulator feeds the PAL GTIA its 4.43 MHz color clock only on the 130XE board
      // (src/blocks/atari800/atari800.c, the PAL pin): a PAL 800 or 800XL comes out gray, color killed.
      if (s.standard === "PAL" && (s.model === "800" || s.model === "800XL")) why.add("needs PAL color on this board: the simulator gives only the 130XE's PAL GTIA its 4.43 MHz clock, so the picture is gray");
      if (s.fault) why.add("needs faults and the opened box (board, schematic) in the web version");
    }
    if (b.kind === "tv" && s.standard === "SECAM") why.add("needs SECAM sets");
    if (b.kind === "tv") tvs++;
    if (b.kind === "fujinet") why.add("needs FujiNet in the web version (it needs networking)");
    if (b.kind === "psu") why.add("needs the bench power supply block in the web version");
  }
  if (r.blocks.filter((b) => b.kind === "computer").length !== 1) why.add("the web bench holds exactly one computer");
  if (tvs > 4) why.add("the web bench holds four sets");
  if (r.blocks.filter((b) => b.kind === "drive").length > 1) why.add("the web bench holds one 810");
  if (r.blocks.filter((b) => b.kind === "scope").length > 1) why.add("the web bench holds one oscilloscope");
  for (const c of r.cables)
    if (c.from.port === "chain" || c.to.port === "chain") why.add("needs the 810's chain jack in the web version");
  return [...why];
}

// ---- sharing ----

/** The recipe as the text of a link's fragment (#recipe=...): base64url of its JSON. */
export function encodeRecipe(r: Recipe): string {
  const bytes = new TextEncoder().encode(JSON.stringify(r));
  let bin = "";
  bytes.forEach((b) => { bin += String.fromCharCode(b); });
  return btoa(bin).replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/, "");
}

export function decodeRecipe(text: string): unknown {
  const b64 = text.replace(/-/g, "+").replace(/_/g, "/");
  const bin = atob(b64 + "=".repeat((4 - (b64.length % 4)) % 4));
  return JSON.parse(new TextDecoder().decode(Uint8Array.from(bin, (c) => c.charCodeAt(0))));
}

export function slugify(s: string): string {
  return s.toLowerCase().replace(/[^a-z0-9]+/g, "-").replace(/^-|-$/g, "") || "bench";
}
