// tv-present.js - draws the television sets' screens from the simulator worker.
//
// The page hands each set's picture canvas to this worker once (an OffscreenCanvas), and sends a
// tick at every refresh of its display. On each tick the worker runs the computer for the time
// that has passed and then draws every screen as the set's beam has painted it by then: the rows
// already repainted in this field show the new field, the rest still show the one before, which
// is what the set's own image buffer holds at that moment. The bytes go straight from the
// simulator's memory to the canvas, unchanged; the page's thread does nothing per refresh.

const screens = new Map();      // key -> { tv, cv, g, on, offAt }
let images = new Map();         // set id -> ImageData of the picture's size, reused

export function screenAdd(key, tv, cv) {
  const g = cv.getContext("2d", { alpha: false });
  screens.set(key, { tv, cv, g, on: true, offAt: 0 });
}

/** The page's canvas is back (the same element mounted again, or moved to another set). */
export function screenOn(key, tv) {
  const s = screens.get(key);
  if (!s) return false;
  s.tv = tv; s.on = true; s.offAt = 0;
  return true;
}

/** The page's canvas has gone away. It is dropped a while later unless it comes back: React may
 * take a component away and put it back at once, and a canvas can be handed over only once. */
export function screenOff(key, now) {
  const s = screens.get(key);
  if (s) { s.on = false; s.offAt = now; }
}

export function screensLive() {
  for (const s of screens.values()) if (s.on) return true;
  return false;
}

export function screensSweep(now) {
  for (const [k, s] of screens) if (!s.on && now - s.offAt > 5000) screens.delete(k);
}

/** Draws every screen that is on. Returns how many were drawn. */
export function present(M) {
  let drawn = 0;
  const done = new Set();
  const w = M._wc_tv_width();
  for (const s of screens.values()) {
    if (!s.on) continue;
    const ptr = M._wc_tv_image(s.tv), rows = M._wc_tv_rows(s.tv);
    if (!ptr || !rows) continue;
    let img = images.get(s.tv);
    if (!img || img.width !== w || img.height !== rows) { img = new ImageData(w, rows); images.set(s.tv, img); done.delete(s.tv); }
    if (!done.has(s.tv)) {          // one read of the screen per set, however many canvases show it
      img.data.set(M.HEAPU8.subarray(ptr, ptr + w * rows * 4));
      done.add(s.tv);
    }
    if (s.cv.width !== w || s.cv.height !== rows) { s.cv.width = w; s.cv.height = rows; }
    s.g.putImageData(img, 0, 0);
    drawn++;
  }
  return drawn;
}

/** A copy of a set's screen as it is now, for the page to look at (proof scripts). */
export function pictureCopy(M, tv) {
  const ptr = M._wc_tv_image(tv), rows = M._wc_tv_rows(tv), w = M._wc_tv_width();
  if (!ptr || !rows) return null;
  return { w, h: rows, buf: M.HEAPU8.slice(ptr, ptr + w * rows * 4).buffer };
}

export function screensForget(tv) {
  images.delete(tv);
}
