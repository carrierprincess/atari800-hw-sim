// main.js - the fujibench desktop application: one window showing the web page from ui/.
//
// The page is the static export of ui/ (FUJIBENCH_EXPORT=1 next build, written to ui/out/). It is
// served from inside the application under app://fujibench/ by a protocol handler that adds the
// cross-origin isolation headers the simulator needs for its threads (SharedArrayBuffer). Nothing
// is fetched from the network, there is no server and no port.
//
// Environment:
//   FUJIBENCH_DEVTOOLS=1   allow the developer tools (F12 or Ctrl+Shift+I)
//   FUJIBENCH_PAGE=DIR     serve the page from DIR instead of the packaged copy
//   FUJIBENCH_TEST=FILE    run the start-up check in test.js and write its figures to FILE
"use strict";

const { app, BrowserWindow, Menu, protocol, session, shell, screen, ipcMain } = require("electron");
const path = require("node:path");
const fs = require("node:fs");

const SCHEME = "app";
const HOST = "fujibench";
const ORIGIN = `${SCHEME}://${HOST}`;
const DEVTOOLS = process.env.FUJIBENCH_DEVTOOLS === "1";

// The same three headers ui/next.config.ts sends from next start.
const ISOLATION = {
  "Cross-Origin-Opener-Policy": "same-origin",
  "Cross-Origin-Embedder-Policy": "require-corp",
  "Cross-Origin-Resource-Policy": "same-origin",
};

const TYPES = {
  ".html": "text/html; charset=utf-8", ".js": "text/javascript; charset=utf-8", ".mjs": "text/javascript; charset=utf-8",
  ".css": "text/css; charset=utf-8", ".json": "application/json", ".txt": "text/plain; charset=utf-8",
  ".wasm": "application/wasm", ".svg": "image/svg+xml", ".png": "image/png", ".ico": "image/x-icon",
  ".woff2": "font/woff2", ".woff": "font/woff", ".car": "application/octet-stream",
};

function pageRoot() {
  if (process.env.FUJIBENCH_PAGE) return path.resolve(process.env.FUJIBENCH_PAGE);
  if (app.isPackaged) return path.join(process.resourcesPath, "page");
  return path.resolve(__dirname, "..", "ui", "out");
}

// A standard, secure scheme: the page gets an origin of its own, fetch, module workers and
// cross-origin isolation behave as they do on https.
protocol.registerSchemesAsPrivileged([{
  scheme: SCHEME,
  privileges: { standard: true, secure: true, supportFetchAPI: true, corsEnabled: true, stream: true, codeCache: true },
}]);

app.setName("fujibench");
if (process.platform === "linux") app.commandLine.appendSwitch("class", "fujibench");

function serve(root) {
  protocol.handle(SCHEME, async (req) => {
    const url = new URL(req.url);
    if (url.host !== HOST) return new Response("not found", { status: 404 });
    let rel = decodeURIComponent(url.pathname);
    if (rel.endsWith("/")) rel += "index.html";
    let file = path.join(root, path.normalize(rel));
    if (file !== root && !file.startsWith(root + path.sep)) return new Response("not found", { status: 404 });
    // the export writes /_not-found.html and friends as NAME.html
    if (!fs.existsSync(file) && fs.existsSync(file + ".html")) file += ".html";
    let st;
    try { st = await fs.promises.stat(file); } catch { st = null; }
    if (!st || !st.isFile()) {
      const nf = path.join(root, "404.html");
      const body = fs.existsSync(nf) ? await fs.promises.readFile(nf) : "not found";
      return new Response(body, { status: 404, headers: { "Content-Type": TYPES[".html"], ...ISOLATION } });
    }
    const headers = { "Content-Type": TYPES[path.extname(file).toLowerCase()] || "application/octet-stream",
      "Content-Length": String(st.size), "Cache-Control": "no-cache", ...ISOLATION };
    if (req.method === "HEAD") return new Response(null, { status: 200, headers });
    return new Response(await fs.promises.readFile(file), { status: 200, headers });
  });
}

// ---- the window's size and place, kept between runs ----

const stateFile = () => path.join(app.getPath("userData"), "window.json");

function loadState() {
  const def = { width: 1440, height: 900, maximized: false };
  try {
    const s = JSON.parse(fs.readFileSync(stateFile(), "utf8"));
    if (!(s.width >= 640 && s.height >= 400)) return def;
    // drop a remembered place that no longer lies on any screen
    if (Number.isFinite(s.x) && Number.isFinite(s.y)) {
      const on = screen.getAllDisplays().some(({ workArea: a }) =>
        s.x + 64 > a.x && s.x < a.x + a.width - 64 && s.y >= a.y - 8 && s.y < a.y + a.height - 64);
      if (!on) { delete s.x; delete s.y; }
    }
    return { ...def, ...s };
  } catch { return def; }
}

function saveState(win) {
  try {
    const b = win.getNormalBounds();
    fs.mkdirSync(path.dirname(stateFile()), { recursive: true });
    fs.writeFileSync(stateFile(), JSON.stringify({ ...b, maximized: win.isMaximized() }) + "\n");
  } catch { /* a read-only profile keeps the defaults */ }
}

// ---- menu: none on Linux and Windows; the minimum macOS expects ----

function setMenu() {
  if (process.platform !== "darwin") { Menu.setApplicationMenu(null); return; }
  Menu.setApplicationMenu(Menu.buildFromTemplate([
    { role: "appMenu", submenu: [{ role: "about" }, { type: "separator" }, { role: "hide" }, { role: "hideOthers" }, { role: "unhide" }, { type: "separator" }, { role: "quit" }] },
    { role: "editMenu" },
    { label: "View", submenu: [{ label: "Full Screen", accelerator: "Ctrl+Command+F", click: (_, w) => w && w.setFullScreen(!w.isFullScreen()) }] },
    { role: "windowMenu" },
  ]));
}

// ---- the window ----

let win = null;
let pageHasTv = false;      // reported by preload.js

function createWindow() {
  const st = loadState();
  win = new BrowserWindow({
    title: "fujibench",
    icon: path.join(__dirname, "build", "icon.png"),
    x: st.x, y: st.y, width: st.width, height: st.height, minWidth: 800, minHeight: 500,
    backgroundColor: "#14161a",
    show: false,
    autoHideMenuBar: true,
    webPreferences: {
      preload: path.join(__dirname, "preload.js"),
      contextIsolation: true,
      sandbox: true,
      nodeIntegration: false,
      spellcheck: false,          // no dictionary downloads
      devTools: DEVTOOLS,
      backgroundThrottling: false, // the bench keeps time while the window is behind others
    },
  });
  if (st.maximized) win.maximize();
  win.once("ready-to-show", () => win.show());
  win.on("page-title-updated", (e) => { e.preventDefault(); win.setTitle("fujibench"); });
  win.on("close", () => saveState(win));
  win.on("closed", () => { win = null; });

  const wc = win.webContents;
  // the page stays the page: links out of it go to the system browser, nothing opens in-app
  wc.setWindowOpenHandler(({ url }) => {
    if (/^https?:\/\//.test(url)) shell.openExternal(url);
    return { action: "deny" };
  });
  wc.on("will-navigate", (e, url) => {
    if (url.startsWith(ORIGIN + "/")) return;
    e.preventDefault();
    if (/^https?:\/\//.test(url)) shell.openExternal(url);
  });

  // F11: full screen. When there is a television on the desk the page's own F11 (fill the window
  // with the set's picture) also runs, and preload.js keeps the two in step; on a desk without a
  // set, F11 is only the window's full screen.
  wc.on("before-input-event", (e, input) => {
    if (input.type !== "keyDown") return;
    if (input.code === "F11" && !pageHasTv) { e.preventDefault(); win.setFullScreen(!win.isFullScreen()); }
    if (DEVTOOLS && (input.code === "F12" || (input.control && input.shift && input.code === "KeyI"))) {
      e.preventDefault(); wc.toggleDevTools();
    }
  });
  win.on("leave-full-screen", () => wc.send("fb:fullscreen", false));
  win.on("enter-full-screen", () => wc.send("fb:fullscreen", true));

  wc.loadURL(ORIGIN + "/");
  return win;
}

ipcMain.on("fb:has-tv", (_e, v) => { pageHasTv = !!v; });
ipcMain.on("fb:fill", (_e, on) => { if (win && win.isFullScreen() !== !!on) win.setFullScreen(!!on); });

app.whenReady().then(() => {
  setMenu();
  serve(pageRoot());

  const ses = session.defaultSession;
  // only what the page uses: the clipboard (copy link) and full screen
  ses.setPermissionRequestHandler((_wc, perm, cb) => cb(perm === "clipboard-sanitized-write" || perm === "fullscreen"));
  // saving a bench: the page's download becomes the system's save dialog for the same file
  ses.on("will-download", (_e, item) => {
    item.setSaveDialogOptions({
      title: "Save bench",
      defaultPath: path.join(app.getPath("documents"), item.getFilename()),
      filters: [{ name: "fujibench bench", extensions: ["json"] }, { name: "All files", extensions: ["*"] }],
    });
  });

  const w = createWindow();
  if (process.env.FUJIBENCH_TEST) require("./test.js")(w, process.env.FUJIBENCH_TEST);
});

app.on("window-all-closed", () => app.quit());
app.on("activate", () => { if (!win) createWindow(); });
