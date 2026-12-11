// preload.js - the little the window adds to the page, without changing the page.
//  - keeps the window's full screen in step with the page's "fill the window with a set" (F11,
//    or the button on a TV) and leaves the fill when full screen is left from outside the page;
//  - a disk image (.atr) dropped anywhere on the window goes into the 810's slot, a bench file
//    (.json) is opened as a recipe; both through the page's own file inputs.
"use strict";

const { ipcRenderer } = require("electron");

let hasTv = null, fill = null;

function look() {
  const t = !!document.querySelector(".react-flow__node-tv");
  const f = !!document.querySelector(".fb-fill");
  if (t !== hasTv) { hasTv = t; ipcRenderer.send("fb:has-tv", t); }
  if (f !== fill) { fill = f; ipcRenderer.send("fb:fill", f); }
}

ipcRenderer.on("fb:fullscreen", (_e, on) => {
  if (!on && document.querySelector(".fb-fill")) {
    window.dispatchEvent(new KeyboardEvent("keydown", { code: "Escape", key: "Escape", bubbles: true }));
  }
});

function give(input, file) {
  const dt = new DataTransfer();
  dt.items.add(file);
  input.files = dt.files;
  input.dispatchEvent(new Event("change", { bubbles: true }));
}

const isFiles = (e) => e.dataTransfer && [...e.dataTransfer.types].includes("Files");

window.addEventListener("DOMContentLoaded", () => {
  new MutationObserver(look).observe(document.body, { childList: true, subtree: true });
  look();

  // a file dragged from the file manager must never replace the page
  window.addEventListener("dragover", (e) => { if (isFiles(e)) { e.preventDefault(); e.dataTransfer.dropEffect = "copy"; } });
  // bubble phase: the drive's own slot handles a drop on it and stops it before it gets here
  window.addEventListener("drop", (e) => {
    if (!isFiles(e)) return;
    e.preventDefault();
    const f = e.dataTransfer.files[0];
    if (!f) return;
    const name = f.name.toLowerCase();
    if (name.endsWith(".atr")) {
      const input = document.querySelector('[data-act="drive-file"]');
      if (input) give(input, f);
    } else if (name.endsWith(".json")) {
      const open = () => document.querySelector('[data-act="recipe-file"]');
      if (open()) { give(open(), f); return; }
      document.querySelector('[data-act="recipes"]')?.click();
      setTimeout(() => { const input = open(); if (input) give(input, f); }, 100);
    }
  });
});
