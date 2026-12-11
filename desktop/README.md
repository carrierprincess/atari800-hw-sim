# fujibench desktop application

The web bench in `ui/` as a desktop program. It is an Electron shell (Chromium inside, the engine
the page is built and measured in) around the page's static export.

## How the page is served

`FUJIBENCH_EXPORT=1 next build` in `ui/` writes the page as static files to `ui/out/` (see
`ui/next.config.ts`; `next start` is unchanged). The package carries that folder as
`resources/page/`. `main.js` serves it under `app://fujibench/` with a protocol handler that adds
the same Cross-Origin-Opener-Policy, Cross-Origin-Embedder-Policy and Cross-Origin-Resource-Policy
headers `next start` sends, so the page is cross-origin isolated and the simulator's threads
(SharedArrayBuffer, WebAssembly threads, module workers) work. There is no server, no port and no
network access; the scheme is registered as standard and secure, so the page has an origin of its
own and its absolute paths (`/sim/fujibench.mjs`, `/worker/bench-worker.js`) resolve as on the web.

## Files

| File | What it is |
| --- | --- |
| `main.js` | The window, the `app://` handler, window size and place kept in `window.json` in the profile, menu, permissions, downloads |
| `preload.js` | Keeps full screen and the page's TV fill in step; files dropped on the window |
| `test.js` | Start-up check, run only with `FUJIBENCH_TEST=FILE` |
| `test.sh` | Runs the packaged application through `test.js` under Xvfb |
| `electron-builder.config.js` | Packaging (AppImage; Windows and macOS targets set up, not built) |
| `build.sh` | The one build command |

## Build

    desktop/build.sh

builds the simulator (`tools/build_web.sh`), the page export (`ui/out/`) and
`desktop/dist/fujibench-<version>-x86_64.AppImage`. `SKIP_SIM=1` reuses the simulator already in
`ui/public/sim/`. Running the AppImage needs FUSE 2 (`fuse2` on Arch).

**The FujiOS cartridge is not packaged by default.** `tools/build_web.sh` copies the private
`fuji.car` into `ui/public/sim/` when it is present, so it is in `ui/out/sim/` too, but the
package leaves `sim/fuji.car` out. Set `FUJIBENCH_INCLUDE_FUJIOS=1` when running `build.sh` to put it
in. `build.sh` prints which of the two it did. Without it the page offers no FujiOS cartridge,
as the web page does when the file is missing.

To run from the tree without packaging (serves `ui/out/` directly):

    cd desktop && npm ci && node node_modules/electron/install.js && npx electron .

## In the window

- Title "fujibench", the mark from `icons/fujibench.svg`.
- Opens at 1440 x 900 the first time, then at the size and place it was closed at.
- F11: with a television on the desk, the page fills the window with the set's picture (its own
  F11) and the window goes full screen; Esc, F11 again or leaving full screen undoes both. On a
  desk without a set, F11 is only full screen. The button on a TV that fills the window also
  makes it full screen.
- No menu bar on Linux and Windows; on macOS the standard application, Edit, View and Window menus.
- Save file in the recipe panel opens the system's save dialog; Open file opens the system's
  open dialog. Same `.fujibench.json` format as the web page.
- Drop a `.fujibench.json` bench file anywhere on the window to open it, or an `.atr` disk image to
  put it in the 810 (when the desk has one).
- Links out of the page open in the system browser. No telemetry, no crash reporter, no
  auto-update, no spell-check dictionary downloads.
- Developer tools only with `FUJIBENCH_DEVTOOLS=1` (then F12 or Ctrl+Shift+I).

## Testing

    desktop/test.sh [OUT]

runs the AppImage under `xvfb-run` with an X11 window (`WAYLAND_DISPLAY` unset, so nothing opens on
the desktop), loads "130XE + TV" in NTSC, waits for BASIC's READY, measures 10 seconds, tries F11
and Esc, drops `ui/recipes/130xe-tv-pal.json` on the window, and writes pictures and
`result.json` to OUT (default `/home/user/dev/temp/fuji-desktop/run`).

## Windows and macOS (not built yet)

The configuration has the targets; the builds are untested.

- Windows (on Windows, or Linux with Wine for the installer): build the simulator and the export as
  above (Emscripten and Node on the build machine), then
  `npx electron-builder --config electron-builder.config.js --win nsis`. Output:
  `dist/fujibench-<version>-setup.exe`. `build/icon.png` (512 x 512) is converted by
  electron-builder; an `.ico` can be added for sharper small sizes. Unsigned installers show a
  SmartScreen prompt until signed.
- macOS (on a Mac): same steps, then
  `npx electron-builder --config electron-builder.config.js --mac dmg`. Output: a `.dmg` per
  architecture (arm64, x64). Distribution outside the build Mac needs signing and notarization
  (an Apple Developer ID); without them Gatekeeper blocks the app.
- `build.sh` itself is Linux-only (it calls the AppImage target); a cross-platform script
  would pass the platform flag through.
