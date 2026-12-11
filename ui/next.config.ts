import type { NextConfig } from "next";

// The simulator runs each television set on a thread of its own, which needs
// SharedArrayBuffer, which browsers give only to a cross-origin isolated page.
const isolation = [
  { key: "Cross-Origin-Opener-Policy", value: "same-origin" },
  { key: "Cross-Origin-Embedder-Policy", value: "require-corp" },
  { key: "Cross-Origin-Resource-Policy", value: "same-origin" },
];

// FUJIBENCH_EXPORT=1 next build writes the page as static files to out/, its own build folder, so
// it never touches the .next/ that next start serves. The desktop application (desktop/) and a
// static web host serve that one export, and must send the three headers above themselves: a
// static export has no server, so it has no headers(). It also does not support
// cacheComponents or partialPrefetching, so those are off in that build.
const staticExport = process.env.FUJIBENCH_EXPORT === "1";

const nextConfig: NextConfig = {
  ...(staticExport ? { output: "export" as const, distDir: "out" } : {}),
  cacheComponents: !staticExport,
  partialPrefetching: !staticExport,
  turbopack: {
    rules: {
      "*.css": {
        loaders: ["@tailwindcss/turbopack"],
        as: "*.css",
      },
    },
  },
  ...(staticExport ? {} : {
    async headers() {
      return [{ source: "/:path*", headers: isolation }];
    },
  }),
};

export default nextConfig;
