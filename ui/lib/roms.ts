// roms.ts - the ROM sockets on the blocks that have them, and the owner's ROM files remembered in
// this browser. The site never serves a ROM image: the owner picks the file on the block's face,
// the browser keeps it, and every new block of that type gets it in its socket. A socket with no
// file stays empty, and the block shows what an empty socket does on the real board.

export type Socket = { id: string; label: string; accept: string };

export const SOCKETS: Record<string, Socket[]> = {
  apple2plus: [
    { id: "rom", label: "System ROM", accept: ".rom,.bin" },
    { id: "chargen", label: "Character ROM", accept: ".rom,.bin" },
  ],
  "disk2-card": [
    { id: "p5", label: "P5 boot PROM", accept: ".rom,.bin" },
    { id: "p6", label: "P6 sequencer PROM", accept: ".rom,.bin" },
  ],
};

const key = (type: string, socket: string) => `fujibench.rom.${type}.${socket}`;

export type RomFile = { name: string; buf: ArrayBuffer };

/** The file the owner last put in this socket on this browser, if any. */
export function recall(type: string, socket: string): RomFile | null {
  try {
    const v = localStorage.getItem(key(type, socket));
    if (!v) return null;
    const { name, b64 } = JSON.parse(v) as { name: string; b64: string };
    const bin = atob(b64), bytes = new Uint8Array(bin.length);
    for (let i = 0; i < bin.length; i++) bytes[i] = bin.charCodeAt(i);
    return { name, buf: bytes.buffer };
  } catch { return null; }
}

/** Keeps a file the socket took, for the next block of this type. */
export function remember(type: string, socket: string, f: RomFile) {
  const bytes = new Uint8Array(f.buf);
  let bin = "";
  for (let i = 0; i < bytes.length; i++) bin += String.fromCharCode(bytes[i]);
  try { localStorage.setItem(key(type, socket), JSON.stringify({ name: f.name, b64: btoa(bin) })); } catch { /* storage refused: only this visit */ }
}
