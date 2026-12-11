#!/usr/bin/env python3
"""Browser test for the web build in web/dist.

Serves the build locally with the headers the site sends, opens it in a headless Chromium, clicks
the toolbar the way a visitor would, and reads the program's own report after each step.

    python3 tests/web_smoke.py            # needs the playwright Python package and its Chromium
    WEB_NO_NET=1 python3 tests/web_smoke.py   skips the FujiNet boot (it needs the internet)
    WEB_MIN_SPEED=90                      lowest speed, in percent of real time, that passes
    WEB_GPU=1                             render on the GPU instead of in software
    WEB_URL=https://fujibench.com/        test a deployed site instead of web/dist

Pictures of every step are left in the folder it prints. Exit status is the number of failures.
"""
import functools, http.server, os, re, sys, tempfile, threading, time
from playwright.sync_api import sync_playwright

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "web", "dist")
MIN_SPEED = int(os.environ.get("WEB_MIN_SPEED", "90"))
OUT = tempfile.mkdtemp(prefix="fujibench-web.")

# Toolbar buttons are 48 px apart, starting at the left edge (see toolbar_window in src/ui.c).
BTN = {"machine": 30, "vbxe": 78, "parts": 126, "tv": 174}
TOOLBAR_Y = 22


class Handler(http.server.SimpleHTTPRequestHandler):
    def end_headers(self):
        self.send_header("Cross-Origin-Opener-Policy", "same-origin")
        self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        self.send_header("Cross-Origin-Resource-Policy", "same-origin")
        super().end_headers()

    def log_message(self, *a):
        pass


def main():
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(Handler, directory=ROOT))
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    url = os.environ.get("WEB_URL") or "http://127.0.0.1:%d/" % srv.server_address[1]
    results = []

    with sync_playwright() as p:
        # Software graphics by default so the test runs anywhere; WEB_GPU=1 uses the machine's GPU,
        # which is what a visitor's browser does and the fair way to read the speed figure.
        gpu = ["--use-angle=vulkan", "--enable-features=Vulkan", "--enable-gpu"] if os.environ.get("WEB_GPU") \
            else ["--enable-unsafe-swiftshader", "--use-angle=swiftshader"]
        browser = p.chromium.launch(headless=True, args=gpu + ["--ignore-gpu-blocklist"])
        page = browser.new_page(viewport={"width": 1600, "height": 900})
        console, errors = [], []
        page.on("console", lambda m: console.append(m.text))
        page.on("pageerror", lambda e: errors.append(str(e)))

        def click(x, y, wait):
            page.mouse.move(x, y); time.sleep(0.15)
            page.mouse.down(); time.sleep(0.08); page.mouse.up()
            time.sleep(wait)

        def report(step):
            """Ask the program for its state; returns (fields, screen text)."""
            del console[:]
            page.evaluate("Module._wasm_test_report()")
            time.sleep(0.5)
            page.screenshot(path=os.path.join(OUT, step + ".png"))
            text = "\n".join(console)
            m = re.search(r"FBTEST (.*)", text)
            fields = dict(kv.split("=", 1) for kv in m.group(1).split()) if m else {}
            return fields, text

        def check(name, ok, detail=""):
            results.append(ok)
            print("%s  %s%s" % ("PASS" if ok else "FAIL", name, ("   (" + detail + ")") if detail else ""))

        def locked(f):
            return f.get("h") == "1" and f.get("v") == "1" and f.get("color") == "1"

        page.goto(url)
        time.sleep(10)
        check("page is cross-origin isolated (the machine gets its own thread)",
              page.evaluate("self.crossOriginIsolated") is True)
        f, _ = report("1-start")
        check("starts on the 800XL with the machine on a worker", f.get("machine") == "800XL" and f.get("thread") == "1", str(f))
        check("800XL: television locked with color over RF", locked(f), str(f))

        click(120, 481, 1)                      # "Just let me explore" closes the start card
        click(BTN["machine"], TOOLBAR_Y, 12)    # 800XL -> 130XE
        f, text = report("2-130xe")
        check("machine button switches to the 130XE", f.get("machine") == "130XE", str(f))
        check("130XE boots to Ready", "Ready" in text)
        check("130XE: television locked with color", locked(f), str(f))
        speed = int(f.get("speed", "0"))
        check("130XE runs at %d%% of real time or better" % MIN_SPEED, speed >= MIN_SPEED, "%d%%, %s FPS" % (speed, f.get("fps")))

        click(BTN["vbxe"], TOOLBAR_Y, 3)
        f, _ = report("3-vbxe")
        check("VBXE button does nothing in the web build (the core is desktop only)", f.get("vbxe") == "0", str(f))

        click(BTN["parts"], TOOLBAR_Y, 10)      # fit the PAL chips
        f, text = report("4-pal-parts")
        check("PAL/NTSC button fits the PAL parts", f.get("pal") == "1", str(f))
        check("PAL 130XE boots to Ready", "Ready" in text)
        check("PAL computer on the NTSC set shows no color", f.get("color") == "0", str(f))

        slot = page.evaluate("Module._wasm_bench_add_display(1)")   # a PAL set beside the NTSC one, on the RF cable
        page.evaluate("Module._wasm_bench_display_cable(%d, 2)" % slot)  # move its cable to the monitor jack...
        time.sleep(6)
        f, _ = report("5-pal-tv-wrong-input")
        check("a second set goes on the bench", f.get("displays") == "2" and f.get("tv2", "").startswith("pal/mon"), str(f))
        check("PAL set with its cable in the monitor jack but its selector on antenna: no lock",
              "/h0/v0/c0" in f.get("tv2", ""), str(f))
        page.evaluate("Module._wasm_bench_display_cable(%d, 1)" % slot)  # ...and back to RF, where its selector is
        time.sleep(10)
        f, _ = report("5-pal-tv")
        check("PAL computer on the PAL set: locked with color", f.get("tv2") == "pal/rf/h1/v1/c1", str(f))
        check("the NTSC set beside it still shows no color", f.get("tv_pal") == "0" and f.get("color") == "0", str(f))
        check("host CPU load is reported", int(f.get("cpu", "0")) > 0, str(f))

        click(BTN["parts"], TOOLBAR_Y, 10)
        f, text = report("6-back-to-ntsc")
        check("back to NTSC parts: the NTSC set has Ready, locked, color; the PAL set loses color",
              f.get("pal") == "0" and locked(f) and "Ready" in text and f.get("tv2", "").endswith("/c0"), str(f))
        page.evaluate("Module._wasm_bench_remove_display(%d)" % slot)
        time.sleep(1)
        f, _ = report("6-one-set")
        check("the PAL set comes off the bench", f.get("displays") == "1", str(f))

        click(BTN["machine"], TOOLBAR_Y, 12)    # 130XE -> 800
        f, text = report("7-800")
        check("machine button switches to the 800, which boots", f.get("machine") == "800" and "Ready" in text, str(f))

        # Paste types on the keyboard and waits for each key; copy reads the screen back.
        page.evaluate("""(t) => { const n = Module.lengthBytesUTF8(t) + 1, p = Module._malloc(n);
                         Module.stringToUTF8(t, p, n); Module._wasm_paste_text(p); Module._free(p); }""",
                      '{CLEAR}PRINT "Pasted ";6*7\n')
        for _ in range(40):
            time.sleep(0.5)
            if page.evaluate("Module._wasm_paste_left()") == 0:
                break
        time.sleep(1.5)
        copied = page.evaluate("(() => { const p = Module._wasm_screen_text(); const t = p ? Module.UTF8ToString(p) : ''; if (p) Module._free(p); return t; })()")
        check("pasted text is typed and the screen copies back as text",
              'PRINT "Pasted ";6*7\nPasted 42' in copied, repr(copied[:80]))

        if not os.environ.get("WEB_NO_NET"):
            page.evaluate("Module._wasm_boot_fujinet()")
            ok = False
            for _ in range(12):
                time.sleep(8)
                f, text = report("8-fujinet")
                if "fujinet.online" in text:
                    ok = True
                    break
            check("FujiNet boots to its CONFIG screen", ok, text.strip().splitlines()[-1][:60] if text.strip() else "blank screen")

        check("no JavaScript errors on the page", not errors, "; ".join(errors)[:200])
        browser.close()

    failed = results.count(False)
    print("Summary: %d passed, %d failed (pictures in %s)" % (results.count(True), failed, OUT))
    return failed


if __name__ == "__main__":
    sys.exit(main())
