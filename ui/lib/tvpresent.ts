// tvpresent.ts - the page's side of drawing the television screens.
//
// The simulator worker draws each set's screen itself (public/worker/tv-present.js): a picture
// canvas is handed to it once, as an OffscreenCanvas, and the page then only tells it, at every
// refresh of the display, that a refresh has come. The worker runs the computer for the time
// since the last refresh and draws what the set's beam has painted by then. Nothing is copied
// or drawn on the page's thread.

type Post = (m: Record<string, unknown>, transfer?: Transferable[]) => void;

const keys = new WeakMap<HTMLCanvasElement, number>();
let nextKey = 1;

export class TvPresenter {
  private raf = 0;
  constructor(private post: Post) {}

  /** Starts the display clock: one message to the worker per refresh. */
  start() {
    if (this.raf || typeof requestAnimationFrame === "undefined") return;
    const origin = performance.timeOrigin;
    const tick = (ts: number) => {
      this.post({ t: "vsync", at: origin + ts, ts });
      this.raf = requestAnimationFrame(tick);
    };
    this.raf = requestAnimationFrame(tick);
  }

  /** Shows set `tv` on `canvas` until the returned function is called. A canvas is handed to the
   * worker the first time; after that the worker is only told it is back. */
  attach(tv: number, canvas: HTMLCanvasElement) {
    let key = keys.get(canvas);
    if (key === undefined) {
      key = nextKey++;
      keys.set(canvas, key);
      const off = canvas.transferControlToOffscreen();
      this.post({ t: "screen", key, tv, canvas: off }, [off]);
    } else {
      this.post({ t: "screen", key, tv });
    }
    const k = key;
    return () => this.post({ t: "screenOff", key: k });
  }
}
