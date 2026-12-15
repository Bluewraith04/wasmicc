// Service worker for the playground: lets it work offline after the first visit.
// All URLs are relative to this file, so the site works under any sub-path.
// Requests go to the network first and fall back to the cache, so an online visit always gets the
// current compiler, and an offline visit gets the last one seen.
const CACHE = "wasmicc-playground-v4";
const HERE = new URL("./", self.location.href);
const WASMICC = new URL("../wasmicc/", HERE);
const rel = (p, base = HERE) => new URL(p, base).href;

// Cached on install: the page, the compiler and the packs every C program needs.
const CORE = [
    "./", "index.html", "app.mjs", "editor.mjs", "files.mjs", "zip.mjs", "examples.mjs", "memview.mjs", "vfs.mjs",
    "runner.worker.mjs", "vendor/codemirror.mjs",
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

// Interactive stdin. A running program's worker asks for input with a synchronous request to
// __stdin?run=<id>; it is answered with the next line typed in the terminal (sent here by the page
// with a STDIN message), or with 204 for end of input (Ctrl+D). The worker blocks until then.
const stdinRuns = new Map(); // run id -> { lines: [], eof, waiting }
const stdinRun = (id) => {
    if (!stdinRuns.has(id)) stdinRuns.set(id, { lines: [], eof: false, waiting: null });
    return stdinRuns.get(id);
};

function answerStdin(event, url) {
    const run = stdinRun(url.searchParams.get("run"));
    event.respondWith(new Promise((resolve) => {
        const answer = () => {
            const headers = { "Cache-Control": "no-store", "Content-Type": "application/octet-stream" };
            if (run.lines.length) resolve(new Response(run.lines.shift(), { headers }));
            else if (run.eof) resolve(new Response(null, { status: 204, headers }));
            else run.waiting = answer;
        };
        answer();
    }));
}

self.addEventListener("fetch", (event) => {
    const req = event.request;
    const url = new URL(req.url);
    if (url.origin === self.location.origin && url.pathname.endsWith("/__stdin")) { answerStdin(event, url); return; }
    if (req.method !== "GET" || url.origin !== self.location.origin) return;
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
    const msg = event.data || {};
    if (msg.type === "STDIN") {
        // { run, text } adds a line; { run, eof: true } ends input; { run, end: true } forgets the run.
        const run = stdinRun(msg.run);
        if (msg.end) stdinRuns.delete(msg.run);
        if (msg.eof || msg.end) run.eof = true; else run.lines.push(msg.text);
        const waiting = run.waiting;
        run.waiting = null;
        waiting?.();
        return;
    }
    if (msg.type !== "CACHE_ALL") return;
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
