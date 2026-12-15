const WASMICC_CACHE_NAME = "wasmicc-lab-v2";
// The lab is C only; C++-only packs are never cached.
const WASMICC_SKIP_PACKS = new Set(["stl-rt"]);
const PRECACHE_URLS = [
    "./",
    "./index.html",
    "./app.mjs",
    "./vfs.mjs",
    "./memvis.mjs",
    "./hotreload.mjs",
    "./manifest.webmanifest",
    "../embed/wasmicc_embed.mjs",
    "../host_abi/wasmicc_host.mjs",
    "../host_abi/wasmicc_gpu.mjs",
    "../host_abi/wasmicc_webgpu.mjs",
    "/wasmicc.wasm",
    "/packs/manifest.json",
    "/packs/libc.pack.json",
    "/packs/env.pack.json",
];

self.addEventListener("install", (event) => {
    event.waitUntil(
        caches.open(WASMICC_CACHE_NAME).then(async (cache) => {
            for (const url of PRECACHE_URLS) {
                try {
                    const resp = await fetch(url);
                    if (resp.ok) await cache.put(url, resp);
                } catch (_) {
                    // Best-effort precache for optional assets
                }
            }
        }).then(() => self.skipWaiting())
    );
});

self.addEventListener("activate", (event) => {
    event.waitUntil(
        caches.keys().then((keys) => Promise.all(
            keys.filter((k) => k !== WASMICC_CACHE_NAME).map((k) => caches.delete(k))
        )).then(() => self.clients.claim())
    );
});

self.addEventListener("fetch", (event) => {
    if (event.request.method !== "GET") return;
    event.respondWith(
        caches.match(event.request).then((cached) => {
            if (cached) return cached;
            return fetch(event.request).then((resp) => {
                if (resp && resp.ok) {
                    const copy = resp.clone();
                    caches.open(WASMICC_CACHE_NAME).then((c) => c.put(event.request, copy));
                }
                return resp;
            });
        })
    );
});

self.addEventListener("message", (event) => {
    const data = event.data || {};
    if (data.type !== "PREFETCH_ALL_PACKS") return;
    const manifestUrl = data.manifestUrl || "/packs/manifest.json";
    const port = event.ports && event.ports[0];
    event.waitUntil((async () => {
        const cache = await caches.open(WASMICC_CACHE_NAME);
        const mResp = await fetch(manifestUrl);
        if (!mResp.ok) throw new Error(`manifest fetch failed: ${mResp.status}`);
        await cache.put(manifestUrl, mResp.clone());
        const manifest = await mResp.json();
        const packs = Object.values(manifest.packs || {}).filter((p) => !WASMICC_SKIP_PACKS.has(p.name));
        const cachedPacks = [];
        for (const p of packs) {
            const url = new URL(`../${p.url}`, new URL(manifestUrl, self.location.href)).href;
            const resp = await fetch(url);
            if (!resp.ok) throw new Error(`pack fetch failed: ${url} (${resp.status})`);
            await cache.put(url, resp);
            cachedPacks.push(p.name);
        }
        if (port) port.postMessage({ ok: true, packs: cachedPacks });
    })().catch((err) => {
        if (port) port.postMessage({ ok: false, error: String(err) });
    }));
});
