// Service worker for the playground: lets it work offline after the first visit.
// All URLs are relative to this file, so the site works under any sub-path.
// Requests go to the network first and fall back to the cache, so an online visit always gets the
// current compiler, and an offline visit gets the last one seen.
const CACHE = "wasmicc-playground-v2";
const HERE = new URL("./", self.location.href);
const WASMICC = new URL("../wasmicc/", HERE);
const rel = (p, base = HERE) => new URL(p, base).href;

// Cached on install: the page, the compiler and the packs every C program needs.
const CORE = [
    "./", "index.html", "app.mjs", "editor.mjs", "examples.mjs", "memview.mjs", "vfs.mjs", "runner.worker.mjs",
    "playground.css", "manifest.webmanifest", "../assets/site.css", "../assets/theme.js", "../assets/highlight.mjs", "../assets/favicon.svg",
    "../assets/fonts/inter-latin.woff2", "../assets/fonts/inter-latin-italic.woff2",
    "../assets/fonts/jetbrains-mono-latin.woff2", "../assets/fonts/jetbrains-mono-latin-italic.woff2",
    "../wasmicc/wasmicc_embed.mjs", "../wasmicc/wasmicc_host.mjs", "../wasmicc/wasmicc.wasm", "../wasmicc/packs/manifest.json",
].map((p) => rel(p));
// Added by "Work offline": the GPU hosts, the stb_image example header, and every pack.
const EXTRA = ["../wasmicc/wasmicc_gpu.mjs", "../wasmicc/wasmicc_webgpu.mjs", "examples/stb_image.h"].map((p) => rel(p));

async function packUrls(all) {
    const resp = await fetch(rel("packs/manifest.json", WASMICC));
    if (!resp.ok) throw new Error(`manifest: HTTP ${resp.status}`);
    const manifest = await resp.json();
    return Object.values(manifest.packs || {})
        .filter((p) => all || p.tier !== "on-demand")
        .map((p) => rel(p.url, WASMICC));
}

async function cacheUrls(urls) {
    const cache = await caches.open(CACHE);
    for (const url of urls) {
        const resp = await fetch(url, { cache: "no-cache" });
        if (!resp.ok) throw new Error(`${url}: HTTP ${resp.status}`);
        await cache.put(url, resp);
    }
    return urls.length;
}

self.addEventListener("install", (event) => {
    event.waitUntil((async () => {
        await cacheUrls([...CORE, ...(await packUrls(false))]);
        await self.skipWaiting();
    })());
});

self.addEventListener("activate", (event) => {
    event.waitUntil((async () => {
        for (const key of await caches.keys()) if (key !== CACHE) await caches.delete(key);
        await self.clients.claim();
    })());
});

self.addEventListener("fetch", (event) => {
    const req = event.request;
    if (req.method !== "GET" || new URL(req.url).origin !== self.location.origin) return;
    event.respondWith((async () => {
        try {
            const resp = await fetch(req);
            if (resp.ok) {
                const copy = resp.clone();
                caches.open(CACHE).then((c) => c.put(req, copy));
            }
            return resp;
        } catch (err) {
            const cached = await caches.match(req, { ignoreSearch: true });
            if (cached) return cached;
            throw err;
        }
    })());
});

self.addEventListener("message", (event) => {
    if (event.data?.type !== "CACHE_ALL") return;
    const port = event.ports[0];
    event.waitUntil((async () => {
        try {
            const count = await cacheUrls([...CORE, ...EXTRA, ...(await packUrls(true))]);
            port?.postMessage({ ok: true, count });
        } catch (err) {
            port?.postMessage({ ok: false, error: String(err?.message || err) });
        }
    })());
});
