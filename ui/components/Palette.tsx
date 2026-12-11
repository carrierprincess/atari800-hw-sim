"use client";
// Palette.tsx - the things that can be put on the desk: a rail of makers and families down the
// left edge, and a drawer with a picture, the name and the connectors of each thing in the group
// chosen. A thing is put down by dragging it from the drawer onto the desk; what is dragged is
// its kind (and for a computer its model), as the desk's drop handler reads it.
import { useState, type ReactNode } from "react";

export type PaletteItem = {
  kind: string;          // what the drop handler puts down: "computer:800XL", "tv", "drive", ...
  name: string;
  plugs: string;         // its connectors, in a few words
  art: string;           // the drawing's symbol id
  live: boolean;         // false: not in this build yet
};
type Group = { id: string; name: string; color: string; logo?: string; art: string; items: PaletteItem[] };

const GROUPS: Group[] = [
  { id: "atari", name: "Atari", color: "var(--maker-atari)", logo: "logo-atari", art: "a800xl", items: [
    { kind: "computer:800XL", name: "800XL", plugs: "SIO · cartridge · TV · joysticks", art: "a800xl", live: true },
    { kind: "computer:130XE", name: "130XE", plugs: "SIO · cartridge · TV · joysticks", art: "a130xe", live: true },
    { kind: "computer:800", name: "800", plugs: "SIO · two cartridges · TV", art: "a800", live: true },
    { kind: "computer:2600", name: "2600", plugs: "cartridge · TV · joysticks", art: "a2600", live: false },
    { kind: "computer:5200", name: "5200", plugs: "cartridge · TV · controllers", art: "a5200", live: false },
    { kind: "computer:ST", name: "ST", plugs: "floppy · ACSI · monitor · mouse", art: "st", live: false },
  ] },
  { id: "commodore", name: "Commodore", color: "var(--maker-commodore)", logo: "logo-commodore", art: "c64", items: [
    { kind: "computer:C64", name: "C64", plugs: "serial bus · cartridge · TV", art: "c64", live: false },
  ] },
  { id: "apple", name: "Apple", color: "var(--maker-apple)", logo: "logo-apple", art: "apple2", items: [
    { kind: "computer:Apple II Plus", name: "Apple II Plus", plugs: "eight slots · monitor", art: "apple2", live: true },
  ] },
  { id: "others", name: "Others", color: "var(--fam-computer)", art: "kim1", items: [
    { kind: "computer:KIM-1", name: "KIM-1", plugs: "application · expansion · tape", art: "kim1", live: false },
    { kind: "computer:ColecoVision", name: "ColecoVision", plugs: "cartridge · TV · controllers", art: "coleco", live: false },
  ] },
  { id: "display", name: "Displays", color: "var(--fam-display)", art: "tv", items: [
    { kind: "tv", name: "TV set", plugs: "RF or composite in", art: "tv", live: true },
  ] },
  { id: "media", name: "Media", color: "var(--fam-storage)", art: "cart", items: [
    { kind: "cart", name: "Cartridge", plugs: "a cartridge slot", art: "cart", live: true },
    { kind: "drive", name: "Atari 810 drive", plugs: "SIO in · SIO chain", art: "d810", live: true },
    { kind: "disk2card", name: "Disk II card", plugs: "an Apple slot · two drives", art: "card", live: true },
    { kind: "disk2", name: "Disk II drive", plugs: "the Disk II card", art: "disk2", live: true },
  ] },
  { id: "network", name: "Network", color: "var(--fam-network)", art: "fujinet", items: [
    { kind: "fujinet", name: "FujiNet", plugs: "SIO · network", art: "fujinet", live: false },
  ] },
  { id: "control", name: "Controls", color: "var(--fam-control)", art: "stick", items: [
    { kind: "joystick", name: "Joystick", plugs: "a controller port", art: "stick", live: true },
  ] },
  { id: "instrument", name: "Instruments", color: "var(--fam-instrument)", art: "scope", items: [
    { kind: "scope", name: "Oscilloscope", plugs: "any pin", art: "scope", live: true },
    { kind: "inspector", name: "Chip state", plugs: "any chip", art: "chip", live: true },
  ] },
];

const Art = ({ id, color, className }: { id: string; color?: string; className?: string }) => (
  <svg className={className} style={color ? { color } : undefined} aria-hidden><use href={`#${id}`} /></svg>
);

export function Palette() {
  const [open, setOpen] = useState<string | null>("atari");
  const group = GROUPS.find((g) => g.id === open) ?? null;
  return (
    <>
      <Symbols />
      <nav className="fb-palette" aria-label="Objects">
        {GROUPS.map((g) => (
          <button key={g.id} className={`fb-rail-btn ${open === g.id ? "is-on" : ""}`} title={g.name} data-group={g.id}
            onClick={() => setOpen(open === g.id ? null : g.id)}>
            {g.logo ? <Art id={g.logo} className="fb-rail-logo" /> : <Art id={g.art} color={g.color} className="fb-rail-art" />}
            <span>{g.name}</span>
          </button>
        ))}
      </nav>
      {group && (
        <aside className="fb-drawer" aria-label={group.name}>
          <header>
            {group.logo ? <Art id={group.logo} className="fb-drawer-logo" /> : <i style={{ background: group.color }} />}
            <span>{group.name}</span><small>drag one onto the desk</small>
            <button title="Close" onClick={() => setOpen(null)}>×</button>
          </header>
          {group.items.map((it) => (
            <div key={it.kind} className={`fb-drawer-item ${it.live ? "" : "is-off"}`} data-kind={it.kind}
              draggable={it.live} title={it.live ? `${it.name}: drag onto the desk` : `${it.name}: not in this build yet`}
              onDragStart={(e) => { e.dataTransfer.setData("application/x-fujibench", it.kind); e.dataTransfer.effectAllowed = "copy"; }}>
              <Art id={it.art} color={group.color} className="fb-drawer-art" />
              <div><b>{it.name}{it.live ? "" : <small> · soon</small>}</b><small>{it.plugs}</small></div>
            </div>
          ))}
        </aside>
      )}
    </>
  );
}

/* The drawings: each is the thing's own outline, drawn in its group's color over the box color. */
function Symbols(): ReactNode {
  const body = { fill: "var(--surface-3)", stroke: "currentColor", strokeWidth: 2 };
  const keys = { fill: "currentColor", opacity: 0.55 };
  return (
    <svg width="0" height="0" style={{ position: "absolute" }} aria-hidden>
      <defs>
        <symbol id="a800xl" viewBox="0 0 120 60"><path d="M6 44 L14 22 L106 22 L114 44 Z" {...body} /><rect x="6" y="44" width="108" height="8" {...body} /><g {...keys}><rect x="20" y="27" width="64" height="4" /><rect x="18" y="33" width="66" height="4" /><rect x="16" y="39" width="68" height="4" /></g><g fill="currentColor"><rect x="90" y="26" width="13" height="3" /><rect x="91" y="31" width="13" height="3" /><rect x="92" y="36" width="13" height="3" /><rect x="93" y="41" width="13" height="3" /></g></symbol>
        <symbol id="a130xe" viewBox="0 0 120 60"><path d="M6 46 L12 24 L108 24 L114 46 Z" {...body} /><rect x="6" y="46" width="108" height="6" {...body} /><g {...keys}><rect x="18" y="29" width="70" height="4" /><rect x="16" y="35" width="72" height="4" /><rect x="14" y="41" width="74" height="4" /></g><g fill="currentColor"><rect x="93" y="29" width="14" height="4" /><rect x="94" y="35" width="14" height="4" /><rect x="95" y="41" width="14" height="4" /></g></symbol>
        <symbol id="a800" viewBox="0 0 120 60"><rect x="8" y="10" width="104" height="22" rx="2" {...body} /><line x1="8" y1="21" x2="112" y2="21" stroke="currentColor" strokeWidth="1.5" /><path d="M8 32 L4 50 L116 50 L112 32 Z" {...body} /><g {...keys}><rect x="16" y="36" width="70" height="4" /><rect x="14" y="42" width="72" height="4" /></g><g fill="currentColor"><rect x="92" y="35" width="14" height="3" /><rect x="93" y="40" width="14" height="3" /><rect x="94" y="45" width="14" height="3" /></g></symbol>
        <symbol id="a2600" viewBox="0 0 120 60"><path d="M10 48 L18 22 L102 22 L110 48 Z" {...body} /><rect x="40" y="16" width="40" height="8" {...body} /><g fill="currentColor"><rect x="22" y="34" width="6" height="8" rx="1" /><rect x="34" y="34" width="6" height="8" rx="1" /><rect x="80" y="34" width="6" height="8" rx="1" /><rect x="92" y="34" width="6" height="8" rx="1" /></g><g stroke="currentColor" opacity=".55"><line x1="14" y1="30" x2="106" y2="30" /><line x1="12" y1="45" x2="108" y2="45" /></g></symbol>
        <symbol id="a5200" viewBox="0 0 120 60"><path d="M6 48 L12 18 L108 18 L114 48 Z" {...body} /><rect x="30" y="22" width="60" height="7" {...body} /><g stroke="currentColor" opacity=".55"><line x1="12" y1="34" x2="108" y2="34" /><line x1="11" y1="39" x2="109" y2="39" /><line x1="10" y1="44" x2="110" y2="44" /></g></symbol>
        <symbol id="c64" viewBox="0 0 120 60"><path d="M6 48 L10 20 Q12 16 18 16 L102 16 Q108 16 110 20 L114 48 Z" {...body} /><g {...keys}><rect x="16" y="23" width="72" height="4" /><rect x="15" y="29" width="74" height="4" /><rect x="14" y="35" width="76" height="4" /><rect x="28" y="41" width="44" height="4" /></g><g fill="currentColor"><rect x="96" y="23" width="9" height="4" /><rect x="96" y="29" width="9" height="4" /><rect x="96" y="35" width="9" height="4" /><rect x="96" y="41" width="9" height="4" /></g></symbol>
        <symbol id="apple2" viewBox="0 0 120 60"><path d="M14 30 L18 8 L102 8 L106 30 Z" {...body} /><path d="M14 30 L8 52 L112 52 L106 30 Z" {...body} /><g {...keys}><rect x="22" y="35" width="76" height="4" /><rect x="20" y="41" width="80" height="4" /></g><line x1="30" y1="15" x2="90" y2="15" stroke="currentColor" opacity=".55" /></symbol>
        <symbol id="st" viewBox="0 0 120 60"><path d="M4 48 L10 20 L110 20 L116 48 Z" {...body} /><g {...keys}><rect x="14" y="24" width="60" height="3" /><rect x="13" y="30" width="62" height="4" /><rect x="12" y="36" width="63" height="4" /><rect x="24" y="42" width="40" height="4" /></g><g fill="currentColor"><rect x="80" y="30" width="10" height="10" /><rect x="94" y="24" width="14" height="22" opacity=".8" /></g></symbol>
        <symbol id="kim1" viewBox="0 0 120 60"><rect x="6" y="6" width="108" height="48" rx="2" {...body} /><rect x="62" y="12" width="44" height="9" fill="currentColor" opacity=".8" /><g fill="currentColor" opacity=".7">{[26, 35, 44].flatMap((y) => [66, 76, 86, 96].map((x) => <rect key={`${x}-${y}`} x={x} y={y} width="7" height="6" />))}</g><g fill="none" stroke="currentColor" opacity=".55"><rect x="12" y="14" width="22" height="10" /><rect x="38" y="14" width="16" height="10" /><rect x="12" y="30" width="16" height="16" /><rect x="34" y="32" width="20" height="10" /></g></symbol>
        <symbol id="coleco" viewBox="0 0 120 60"><path d="M6 46 L10 18 L110 18 L114 46 Z" {...body} /><rect x="18" y="22" width="22" height="18" fill="none" stroke="currentColor" strokeWidth="1.5" /><rect x="80" y="22" width="22" height="18" fill="none" stroke="currentColor" strokeWidth="1.5" /><rect x="46" y="22" width="28" height="6" fill="currentColor" opacity=".6" /></symbol>
        <symbol id="tv" viewBox="0 0 120 60"><rect x="22" y="4" width="76" height="46" rx="6" {...body} /><rect x="30" y="10" width="54" height="34" rx="4" fill="currentColor" opacity=".35" /><circle cx="91" cy="16" r="2.5" fill="currentColor" /><circle cx="91" cy="26" r="2.5" fill="currentColor" /><line x1="40" y1="50" x2="34" y2="57" stroke="currentColor" strokeWidth="2" /><line x1="80" y1="50" x2="86" y2="57" stroke="currentColor" strokeWidth="2" /></symbol>
        <symbol id="cart" viewBox="0 0 120 60"><path d="M36 6 L84 6 L84 44 L78 44 L78 54 L42 54 L42 44 L36 44 Z" {...body} /><rect x="42" y="12" width="36" height="22" fill="currentColor" opacity=".35" /><g stroke="currentColor" opacity=".7">{[46, 52, 58, 64, 70].map((x) => <line key={x} x1={x} y1="48" x2={x} y2="54" />)}</g></symbol>
        <symbol id="d810" viewBox="0 0 120 60"><rect x="14" y="10" width="92" height="40" rx="3" {...body} /><rect x="22" y="18" width="56" height="6" fill="currentColor" opacity=".6" /><rect x="44" y="17" width="12" height="8" fill="none" stroke="currentColor" strokeWidth="1.5" /><circle cx="94" cy="20" r="2.5" fill="currentColor" /><line x1="22" y1="40" x2="98" y2="40" stroke="currentColor" opacity=".55" /></symbol>
        <symbol id="disk2" viewBox="0 0 120 60"><rect x="22" y="8" width="76" height="44" rx="2" {...body} /><rect x="30" y="16" width="60" height="8" fill="currentColor" opacity=".55" /><rect x="54" y="14" width="10" height="12" fill="none" stroke="currentColor" strokeWidth="1.5" /><circle cx="34" cy="44" r="2" fill="currentColor" /></symbol>
        <symbol id="card" viewBox="0 0 120 60"><path d="M16 8 L104 8 L104 44 L80 44 L80 52 L30 52 L30 44 L16 44 Z" {...body} /><g fill="currentColor" opacity=".6"><rect x="24" y="14" width="22" height="10" /><rect x="52" y="14" width="14" height="10" /><rect x="72" y="14" width="24" height="16" /></g><g stroke="currentColor" opacity=".7">{[36, 44, 52, 60, 68].map((x) => <line key={x} x1={x} y1="46" x2={x} y2="52" />)}</g></symbol>
        <symbol id="fujinet" viewBox="0 0 120 60"><rect x="30" y="22" width="60" height="30" rx="3" {...body} /><g fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round"><path d="M44 14 Q60 2 76 14" /><path d="M50 19 Q60 12 70 19" /></g><circle cx="60" cy="22" r="2" fill="currentColor" /><g fill="currentColor"><circle cx="40" cy="44" r="2" /><circle cx="48" cy="44" r="2" /><rect x="62" y="30" width="20" height="8" opacity=".6" /></g></symbol>
        <symbol id="stick" viewBox="0 0 120 60"><rect x="38" y="32" width="44" height="22" rx="3" {...body} /><line x1="60" y1="32" x2="60" y2="10" stroke="currentColor" strokeWidth="4" strokeLinecap="round" /><circle cx="60" cy="9" r="5" fill="currentColor" /><circle cx="46" cy="36" r="3" fill="currentColor" /></symbol>
        <symbol id="scope" viewBox="0 0 120 60"><rect x="12" y="8" width="96" height="44" rx="3" {...body} /><rect x="18" y="14" width="58" height="32" fill="currentColor" opacity=".2" /><path d="M20 36 L30 36 L30 22 L44 22 L44 36 L56 36 L56 22 L70 22 L70 36 L74 36" fill="none" stroke="currentColor" strokeWidth="2" /><g fill="currentColor"><circle cx="88" cy="20" r="3.5" /><circle cx="100" cy="20" r="3.5" /><circle cx="88" cy="34" r="3.5" /><circle cx="100" cy="34" r="3.5" /></g></symbol>
        <symbol id="chip" viewBox="0 0 120 60"><rect x="34" y="12" width="52" height="36" rx="2" {...body} /><g stroke="currentColor" strokeWidth="2">{[40, 50, 60, 70, 80].map((x) => <g key={x}><line x1={x} y1="12" x2={x} y2="6" /><line x1={x} y1="48" x2={x} y2="54" /></g>)}</g><circle cx="42" cy="20" r="2" fill="currentColor" /></symbol>
        <symbol id="logo-atari" viewBox="0 0 100 100"><g fill="var(--logo-atari)"><rect x="44" y="8" width="12" height="84" /><path d="M30 8 H41 V58 Q41 84 16 92 H8 Q30 80 30 56 Z" /><path d="M70 8 H59 V58 Q59 84 84 92 H92 Q70 80 70 56 Z" /></g></symbol>
        <symbol id="logo-commodore" viewBox="0 0 100 100"><path d="M74 26 A34 34 0 1 0 74 74 L62 64 A19 19 0 1 1 62 36 Z" fill="var(--logo-commodore-blue)" /><path d="M60 37 H90 L78 50 H60 Z" fill="var(--logo-commodore-blue)" /><path d="M60 52 H78 L90 63 H60 Z" fill="var(--logo-commodore-red)" /></symbol>
        <symbol id="logo-apple" viewBox="0 0 100 100"><clipPath id="fb-apple-clip"><path d="M50 30 C40 22 18 22 16 46 C14 66 28 92 40 92 C46 92 46 89 50 89 C54 89 54 92 60 92 C72 92 82 74 84 64 C72 58 70 40 82 32 C76 24 60 22 50 30 Z" /></clipPath><path d="M50 26 C50 16 58 8 66 6 C66 16 58 24 50 26 Z" fill="var(--logo-apple-1)" /><g clipPath="url(#fb-apple-clip)">{[1, 2, 3, 4, 5, 6].map((k) => <rect key={k} x="0" y={20 + (k - 1) * 12} width="100" height={k === 6 ? 14 : 12} fill={`var(--logo-apple-${k})`} />)}</g></symbol>
      </defs>
    </svg>
  );
}
