// Serves the lab locally: build/dist at the root, platform/ under /pwa, /embed and /host_abi.
import fs from "node:fs";
import path from "node:path";
import http from "node:http";

const ROOT = process.cwd();
const PORT = Number(process.argv[2] || 8080);
const MIME = {
    ".html": "text/html; charset=utf-8",
    ".mjs": "application/javascript; charset=utf-8",
    ".js": "application/javascript; charset=utf-8",
    ".json": "application/json; charset=utf-8",
    ".webmanifest": "application/manifest+json; charset=utf-8",
    ".wasm": "application/wasm",
    ".css": "text/css; charset=utf-8",
};

if (!fs.existsSync(path.join(ROOT, "build", "dist", "wasmicc.wasm"))) {
    console.error("build/dist/wasmicc.wasm not found; run `node scripts/build_packs.mjs` first.");
    process.exit(1);
}

const server = http.createServer((req, res) => {
    const url = decodeURIComponent((req.url || "/").split("?")[0]);
    if (url === "/" || url === "/pwa") {
        res.writeHead(302, { Location: "/pwa/" });
        res.end();
        return;
    }
    let file;
    let base;
    if (/^\/(pwa|embed|host_abi)\//.test(url)) {
        base = path.join(ROOT, "platform");
        file = path.join(ROOT, "platform", url.endsWith("/") ? `${url}index.html` : url);
    } else {
        base = path.join(ROOT, "build", "dist");
        file = path.join(base, url);
    }
    if (!path.resolve(file).startsWith(path.resolve(base) + path.sep) || !fs.existsSync(file) || fs.statSync(file).isDirectory()) {
        res.writeHead(404);
        res.end("Not Found");
        return;
    }
    res.writeHead(200, { "Content-Type": MIME[path.extname(file).toLowerCase()] || "application/octet-stream" });
    fs.createReadStream(file).pipe(res);
});

server.listen(PORT, "127.0.0.1", () => console.log(`wasmicc lab: http://127.0.0.1:${PORT}/pwa/`));
