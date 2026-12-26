/* SpectraForge dashboard service worker.
 *
 * Auto-update design:
 *  - VERSION is stamped by tools/build_pwa.py on every build; bumping it
 *    creates a new cache and retires the old one on activate.
 *  - The app shell is network-first with a 2.5 s cache fallback.
 *  - SKIP_WAITING is honored only on explicit user action (the "reload to
 *    update" button), so a scan in progress is never yanked away.
 *  - The page polls registration.update() on launch, hourly, and when the
 *    tab becomes visible again, so a new deploy is picked up automatically.
 */
const VERSION = "__SF_PWA_VERSION__";
const CACHE = "spectraforge-pwa-" + VERSION;
const SCOPE = new URL("./", self.registration.scope).href;
const SHELL = ["./", "./index.html", "./install.html", "./manifest.webmanifest", "./app.js", "./styles.css", "./icon-192.png", "./icon-512.png"];

self.addEventListener("install", (event) => {
  // A newer worker waits until the user taps "Reload to update" (or every
  // window is closed), so a running scan is never reloaded underneath them.
  event.waitUntil(caches.open(CACHE).then((cache) => cache.addAll(SHELL.map((u) => new Request(u, { cache: "reload" })))));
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

  if (url.origin !== self.location.origin || !url.href.startsWith(SCOPE)) return;

  // Network-first with a short fallback: on the board's Wi-Fi there is no
  // internet and requests can hang for a long time before failing. Only real
  // app files are cached, each under its own URL.
  event.respondWith((async () => {
    const cache = await caches.open(CACHE);
    const cached = await cache.match(request, { ignoreSearch: true });
    const network = fetch(request).then((res) => {
      if (res.ok && !url.search) cache.put(request, res.clone());
      return res;
    });
    if (!cached) {
      return network.catch(async () => (request.mode === "navigate" && await cache.match("./index.html")) || Response.error());
    }
    const slow = new Promise((resolve) => setTimeout(() => resolve(cached), 2500));
    return Promise.race([network.catch(() => cached), slow]);
  })());
});
