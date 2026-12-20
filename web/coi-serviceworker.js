/*! coi-serviceworker — enables Cross-Origin-Isolation (SharedArrayBuffer) on static hosts like GitHub Pages */
if (typeof window === "undefined") {
  self.addEventListener("install", () => self.skipWaiting());
  self.addEventListener("activate", (e) => e.waitUntil(self.clients.claim()));
  self.addEventListener("fetch", (e) => {
    const req = e.request;
    if (req.cache === "only-if-cached" && req.mode !== "same-origin") return;
    e.respondWith(
      fetch(req)
        .then((res) => {
          if (res.status === 0) return res;
          const headers = new Headers(res.headers);
          headers.set("Cross-Origin-Embedder-Policy", "require-corp");
          headers.set("Cross-Origin-Opener-Policy", "same-origin");
          headers.set("Cross-Origin-Resource-Policy", "same-origin");
          return new Response(res.body, {
            status: res.status,
            statusText: res.statusText,
            headers,
          });
        })
        .catch((err) => console.error("COI fetch error:", err))
    );
  });
} else if ("serviceWorker" in navigator && !window.crossOriginIsolated) {
  // Only register automatically when ?coi=1 or when Hardware .bin WASM needs SharedArrayBuffer
  window.ensureCrossOriginIsolated = async function ensureCrossOriginIsolated() {
    if (window.crossOriginIsolated) return true;
    const reg = await navigator.serviceWorker.register("./coi-serviceworker.js");
    if (reg.active && !navigator.serviceWorker.controller) {
      window.location.reload();
      return false;
    }
    navigator.serviceWorker.addEventListener("controllerchange", () => {
      window.location.reload();
    });
    return false;
  };
}
