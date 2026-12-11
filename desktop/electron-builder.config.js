// electron-builder.config.js - packaging for desktop/build.sh.
// The page (the static export in ui/out/) goes in as resources/page. The FujiOS cartridge
// (core/fuji.car) is private and is left out unless FUJIBENCH_INCLUDE_FUJIOS=1.
"use strict";

const includeFujiOS = process.env.FUJIBENCH_INCLUDE_FUJIOS === "1";

module.exports = {
  appId: "com.fujibench.desktop",
  productName: "fujibench",
  executableName: "fujibench",
  copyright: "fujibench",
  directories: { output: "dist", buildResources: "build" },
  files: ["main.js", "preload.js", "test.js", "package.json", "build/icon.png"],
  extraResources: [{
    from: "../ui/out",
    to: "page",
    filter: includeFujiOS ? ["**/*"] : ["**/*", "!core/fuji.car"],
  }],
  asar: true,
  electronLanguages: ["en-US"],
  publish: null,
  linux: {
    target: [{ target: "AppImage", arch: ["x64"] }],
    icon: "build/icon.png",
    category: "Development",
    synopsis: "A bench of working computers, built from their circuit boards",
    syncDesktopName: true,
  },
  appImage: { artifactName: "fujibench-${version}-${arch}.AppImage" },
  win: { target: [{ target: "nsis", arch: ["x64"] }], icon: "build/icon.png" },
  nsis: { oneClick: false, allowToChangeInstallationDirectory: true, artifactName: "fujibench-${version}-setup.exe" },
  mac: { target: [{ target: "dmg", arch: ["arm64", "x64"] }], icon: "build/icon.png", category: "public.app-category.developer-tools" },
};
