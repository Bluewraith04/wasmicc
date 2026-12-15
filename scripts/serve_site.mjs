// Serves build/site under a sub-path, the way GitHub Pages serves a project site.
// Usage: node scripts/serve_site.mjs [port] [--base=/wasmicc/] [--build]
import fs from "node:fs";
import path from "node:path";
import http from "node:http";
import { pathToFileURL } from "node:url";
import { ROOT } from "./paths.mjs";

const SITE = path.join(ROOT, "build", "site");
const MIME = {
    ".html": "text/html; charset=utf-8",
    ".mjs": "text/javascript; charset=utf-8",
    ".js": "text/javascript; charset=utf-8",
    ".json": "application/json; charset=utf-8",
    ".webmanifest": "application/manifest+json; charset=utf-8",
    ".wasm": "application/wasm",
    ".css": "text/css; charset=utf-8",
    ".h": "text/plain; charset=utf-8",
    ".c": "text/plain; charset=utf-8",
};

/** Starts a static server for build/site at base; resolves to { server, port, url }. */
export function startSiteServer({ port = 0, base = "/wasmicc/" } = {}) {
    const prefix = base.endsWith("/") ? base : base + "/";
    const server = http.createServer((req, res) => {
        const url = decodeURIComponent((req.url || "/").split("?")[0]);
        if (!url.startsWith(prefix)) {
            if (url === "/" || url === prefix.slice(0, -1)) { res.writeHead(302, { Location: prefix }); res.end(); return; }
            res.writeHead(404); res.end("Not Found"); return;
        }
        let file = path.join(SITE, url.slice(prefix.length));
        if (!path.resolve(file).startsWith(path.resolve(SITE))) { res.writeHead(404); res.end("Not Found"); return; }
        if (fs.existsSync(file) && fs.statSync(file).isDirectory()) {
            // Like GitHub Pages: a folder without its trailing slash redirects, with it serves index.html.
            if (!url.endsWith("/")) { res.writeHead(301, { Location: url + "/" }); res.end(); return; }
            file = path.join(file, "index.html");
        }
        if (!fs.existsSync(file) || fs.statSync(file).isDirectory()) { res.writeHead(404); res.end("Not Found"); return; }
        res.writeHead(200, { "Content-Type": MIME[path.extname(file).toLowerCase()] || "application/octet-stream", "Cache-Control": "no-cache" });
        fs.createReadStream(file).pipe(res);
    });
    return new Promise((resolve) => {
        server.listen(port, "127.0.0.1", () => {
            const p = server.address().port;
            resolve({ server, port: p, url: `http://127.0.0.1:${p}${prefix}` });
        });
    });
}

if (import.meta.url === pathToFileURL(process.argv[1] || "").href) {
    const args = process.argv.slice(2);
    if (args.includes("--build")) (await import("./build_site.mjs")).buildSite();
    if (!fs.existsSync(path.join(SITE, "index.html"))) {
        console.error("build/site not found; run `node scripts/build_site.mjs` (or pass --build).");
        process.exit(1);
    }
    const port = Number(args.find((a) => /^\d+$/.test(a)) || 8080);
    const base = (args.find((a) => a.startsWith("--base=")) || "--base=/wasmicc/").slice(7);
    const { url } = await startSiteServer({ port, base });
    console.log(`wasmicc site: ${url} (playground: ${url}playground/)`);
}
