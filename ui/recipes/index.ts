// index.ts - every recipe file in this folder, in the order the table lists them.
// Written by hand: add a line for a new recipe file. A recipe comes in one file per video
// standard, named <recipe>-ntsc.json and <recipe>-pal.json; the table shows them as one row.
// The most inviting recipes come first.
import r0 from "./130xe-fujios-tv-ntsc.json";
import r1 from "./130xe-fujios-tv-pal.json";
import r2 from "./800-tv-ntsc.json";
import r3 from "./800-tv-pal.json";
import r4 from "./800xl-810-tv-ntsc.json";
import r5 from "./800xl-810-tv-pal.json";
import r6 from "./130xe-tv-ntsc.json";
import r7 from "./130xe-tv-pal.json";
import r8 from "./800xl-fujinet-tv-ntsc.json";
import r9 from "./800xl-fujinet-tv-pal.json";
import r10 from "./apple2plus-disk2-monitor-ntsc.json";
import r11 from "./apple2plus-fujinet-ntsc.json";
import r12 from "./broken-800xl-ntsc.json";
import r13 from "./broken-800xl-pal.json";
import r14 from "./instrument-bench-ntsc.json";
import r15 from "./instrument-bench-pal.json";

export const RECIPE_FILES: unknown[] = [
  r0,
  r1,
  r2,
  r3,
  r4,
  r5,
  r6,
  r7,
  r8,
  r9,
  r10,
  r11,
  r12,
  r13,
  r14,
  r15,
];
