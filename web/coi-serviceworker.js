/* coi-serviceworker.js - automatically enables Cross-Origin Isolation (SharedArrayBuffer
 * + WebAssembly pthread Web Workers) on static hosts like GitHub Pages that don't set
 * custom HTTP headers. If the server already sends COOP/COEP headers, this is a no-op. */
if (typeof window === 'undefined') {
  self.addEventListener('install', () => self.skipWaiting());
  self.addEventListener('activate', (e) => e.waitUntil(self.clients.claim()));
  self.addEventListener('fetch', (e) => {
    const req = e.request;
    if (req.cache === 'only-if-cached' && req.mode !== 'same-origin') return;
    e.respondWith(
      fetch(req).then((res) => {
        if (res.status === 0) return res;
        const headers = new Headers(res.headers);
        headers.set('Cross-Origin-Embedder-Policy', 'require-corp');
        headers.set('Cross-Origin-Opener-Policy', 'same-origin');
        headers.set('Cross-Origin-Resource-Policy', 'same-origin');
        return new Response(res.body, {
          status: res.status,
          statusText: res.statusText,
          headers,
        });
      })
    );
  });
} else if (!window.crossOriginIsolated && window.isSecureContext && 'serviceWorker' in navigator) {
  navigator.serviceWorker.register('./coi-serviceworker.js').then((reg) => {
    if (reg.installing && !navigator.serviceWorker.controller) {
      reg.installing.addEventListener('statechange', function () {
        if (this.state === 'activated') window.location.reload();
      });
    }
  }).catch(() => {});
}
