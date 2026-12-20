/*! coi-serviceworker — enables Cross-Origin-Isolation (SharedArrayBuffer) on static hosts like GitHub Pages */
if (typeof window === "undefined") {
  self.addEventListener("install", () => self.skipWaiting());
  self.addEventListener("activate", (e) => e.waitUntil(self.clients.claim()));
  self.addEventListener("fetch", (e) => {
    const req = e.request;
    if (req.cache === "only-if-cached" && req.mode !== "same-origin") return;
    // Never rewrite cross-origin requests (e.g. local http://127.0.0.1:8765/api/status handoff)
    try {
      if (new URL(req.url).origin !== self.location.origin) return;
    } catch {
      return;
    }
    e.respondWith(
      fetch(req).then((res) => {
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
    );
  });
} else if ("serviceWorker" in navigator && !window.crossOriginIsolated) {
  window.ensureCrossOriginIsolated = async function ensureCrossOriginIsolated(targetMode = "hw") {
    if (window.crossOriginIsolated) return true;
    try {
      const url = new URL(window.location.href);
      if (targetMode) url.searchParams.set("mode", targetMode);
      window.history.replaceState(null, "", url.toString());
    } catch {
      // Ignore URL update errors
    }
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
