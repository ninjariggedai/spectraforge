/* SpectraForge dashboard service worker.
 *
 * Auto-update design:
 *  - VERSION is stamped by tools/build_pwa.py on every build; bumping it
 *    creates a new cache and retires the old one on activate.
 *  - The app shell is network-first: when online you always get the newest
 *    files and the cache refreshes in the background, so updates apply
 *    without waiting for every tab to close. Offline, the cache serves.
 *  - SKIP_WAITING is honored only on explicit user action (the "reload to
 *    update" toast) or when no client is controlled yet, so a scan in
 *    progress is never yanked out from under the user.
 *  - The page polls registration.update() on launch, hourly, and when the
 *    tab becomes visible again, so a new deploy is picked up automatically.
 */
const VERSION = "__SF_PWA_VERSION__";
const CACHE = "spectraforge-pwa-" + VERSION;
const SCOPE = new URL("./", self.registration.scope).href;
const SHELL = ["./", "./index.html", "./manifest.webmanifest", "./app.js", "./styles.css", "./icon-192.png", "./icon-512.png"];

self.addEventListener("install", (event) => {
  event.waitUntil(
    caches.open(CACHE)
      .then((cache) => cache.addAll(SHELL))
      .then(() => {
        // Always take over immediately. Earlier builds only skipWaiting on
        // first install, which let a stale (even poisoned) shell keep
        // serving until every tab closed — users unzip-over and still see
        // the old app. The page still gates its visible "reload to update"
        // prompt on user action, but the worker itself must not linger.
        return self.skipWaiting();
      })
  );
});

self.addEventListener("activate", (event) => {
  event.waitUntil(
    caches.keys()
      .then((keys) => Promise.all(
        keys.filter((k) => k.startsWith("spectraforge-") && k !== CACHE).map((k) => caches.delete(k))
      ))
      .then(() => self.clients.claim())
  );
});

self.addEventListener("message", (event) => {
  if (event.data && event.data.type === "SKIP_WAITING") self.skipWaiting();
});

self.addEventListener("fetch", (event) => {
  const { request } = event;
  if (request.method !== "GET") return; // API writes always go to the network
  const url = new URL(request.url);
  // Live board data and update checks are never served from cache.
  if (url.pathname.startsWith("/api/") || url.pathname === "/ws" || url.pathname.endsWith("/sw.js") || url.pathname.endsWith("/version.txt")) return;

  // Navigations: network-first. ONLY the dashboard itself (scope root or
  // index.html) may be stored as the offline shell — caching arbitrary
  // navigations (e.g. install.html) under ./index.html poisoned the shell
  // with an unstyled page that then served as "the dashboard" offline.
  if (request.mode === "navigate") {
    event.respondWith(
      fetch(request)
        .then((res) => {
          const p = new URL(request.url).pathname;
          if (p.endsWith("/") || p.endsWith("/index.html")) {
            const copy = res.clone();
            caches.open(CACHE).then((c) => c.put("./index.html", copy));
          }
          return res;
        })
        .catch(() => caches.match("./index.html", { ignoreSearch: true }))
    );
    return;
  }

  // Static shell assets (same origin, inside our scope): network-first,
  // cache fallback — this is what makes updates land on the next launch.
  if (url.origin === self.location.origin && url.href.startsWith(SCOPE)) {
    event.respondWith(
      fetch(request)
        .then((res) => {
          if (res.ok) {
            const copy = res.clone();
            caches.open(CACHE).then((c) => c.put(request, copy));
          }
          return res;
        })
        .catch(() => caches.match(request, { ignoreSearch: true }))
    );
  }
});
