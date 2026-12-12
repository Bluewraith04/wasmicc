import fs from "node:fs";
import path from "node:path";
import http from "node:http";
import assert from "node:assert/strict";
import { chromium } from "./browser_deps/node_modules/playwright/index.mjs";
import { exportStandaloneHtml } from "../platform/embed/wasmicc_embed.mjs";
import { buildPacks } from "../scripts/build_packs.mjs";

const ROOT = process.cwd();
const MIME = {
    ".html": "text/html; charset=utf-8",
    ".mjs": "text/javascript; charset=utf-8",
    ".js": "text/javascript; charset=utf-8",
    ".wasm": "application/wasm",
    ".json": "application/json; charset=utf-8",
};

function startServer() {
    return new Promise((resolve) => {
        const server = http.createServer((req, res) => {
            const urlPath = (req.url || "/").split("?")[0];
            if (urlPath === "/test.html") {
                res.writeHead(200, { "Content-Type": "text/html; charset=utf-8" });
                res.end(`<!doctype html><html><body><canvas id="cv" width="64" height="64"></canvas></body></html>`);
                return;
            }
            const rel = urlPath.replace(/^\/+/, "");
            const full = path.resolve(ROOT, rel);
            if (!full.startsWith(ROOT) || !fs.existsSync(full) || fs.statSync(full).isDirectory()) {
                res.writeHead(404);
                res.end("not found");
                return;
            }
            const ext = path.extname(full);
            res.writeHead(200, { "Content-Type": MIME[ext] || "application/octet-stream" });
            fs.createReadStream(full).pipe(res);
        });
        server.listen(0, "127.0.0.1", () => {
            const addr = server.address();
            resolve({ server, baseUrl: `http://127.0.0.1:${addr.port}` });
        });
    });
}

async function main() {
    buildPacks();
    const { server, baseUrl } = await startServer();
    const browser = await chromium.launch({ headless: true });
    try {
        const page = await browser.newPage();
        const errors = [];
        page.on("pageerror", (e) => errors.push(e.message));
        await page.goto(`${baseUrl}/test.html`);

        // 1. Web Worker compile + libc + wasm_gfx + canvas + structured diags + wasm_js
        const res = await page.evaluate(async () => {
            const { wasmiccCreateCompiler } = await import("/platform/embed/wasmicc_embed.mjs");
            const { wasmiccCreateHost, createJsMemoryHelpers, validateModuleImports } = await import("/platform/host_abi/wasmicc_host.mjs");

            const compiler = await wasmiccCreateCompiler({
                wasmUrl: "/build/dist/wasmicc.wasm",
                manifestUrl: "/build/dist/packs/manifest.json",
                useWorker: true,
            });

            // UC1-UC4 + LIB-UC1: compile in Web Worker with libc + wasm_gfx
            const gfxC = `#include <stdio.h>
#include <wasmicc.h>
#include <wasm_gfx.h>
#include <wasm_sys.h>
WASMICC_EXPORT("draw")
int draw(void) {
    gfx_init(64, 64);
    gfx_clear(wasm_rgba(16, 32, 48, 255));
    gfx_fill_rect(8, 8, 24, 24, wasm_rgba(255, 64, 32, 255));
    printf("browser_abi=%d\\n", sys_abi_version());
    return 42;
}`;
            const comp = await compiler.compile({
                files: { "gfx.c": gfxC },
                args: ["gfx.c", "-lc", "-o", "gfx.wasm"],
            });
            if (!comp.ok) return { ok: false, step: "compile_gfx", stderr: comp.stderr };

            const mod = await WebAssembly.compile(comp.wasm);
            validateModuleImports(mod, { allowJs: false });
            const canvas = document.getElementById("cv");
            let stdout = "";
            const host = wasmiccCreateHost({
                canvas,
                onStdout: (s) => { stdout += s; },
            });
            const inst = await WebAssembly.instantiate(mod, host.importObject);
            host.bindMemory(inst.exports.memory);
            const rc = inst.exports.draw();
            const px = Array.from(canvas.getContext("2d").getImageData(12, 12, 1, 1).data);

            // Structured diagnostics check
            const bad = await compiler.compile({
                files: { "bad.c": "int f(void) {\n  int x = 1\n  return x;\n}\n" },
                args: ["bad.c", "-o", "bad.wasm"],
            });

            // LIB-UC9: wasm_js.h interop
            const jsC = `#include <wasmicc.h>
#include <wasm_js.h>
WASM_JS_IMPORT(int, page_cb, (const char *s, int len));
WASM_JS_EXPORT(run_js)
int run_js(void) {
    const char *t = "playwright";
    return page_cb(t, (int)wasm_js_str_len(t));
}`;
            const compJs = await compiler.compile({
                files: { "js.c": jsC },
                args: ["js.c", "-o", "js.wasm"],
            });
            if (!compJs.ok) return { ok: false, step: "compile_js", stderr: compJs.stderr };
            const modJs = await WebAssembly.compile(compJs.wasm);
            validateModuleImports(modJs, { allowJs: true });
            let helpers = null;
            let seenStr = "";
            const jsHost = wasmiccCreateHost({
                jsImports: {
                    page_cb(ptr, len) {
                        seenStr = helpers.readUtf8(ptr, len);
                        return seenStr.length + 100;
                    },
                },
            });
            const instJs = await WebAssembly.instantiate(modJs, jsHost.importObject);
            jsHost.bindMemory(instJs.exports.memory);
            helpers = createJsMemoryHelpers(instJs.exports.memory);
            const jsRc = instJs.exports.run_js();

            compiler.terminate();
            return {
                ok: true,
                rc,
                px,
                stdout,
                badOk: bad.ok,
                badDiagsLen: bad.diags.length,
                seenStr,
                jsRc,
                wasmBytes: Array.from(comp.wasm),
            };
        });

        assert.equal(res.ok, true, `browser eval failed: ${JSON.stringify(res)}`);
        assert.equal(res.rc, 42);
        assert.equal(res.px[0], 255);
        assert.equal(res.px[1], 64);
        assert.equal(res.px[2], 32);
        assert.equal(res.px[3], 255);
        assert.ok(res.stdout.includes("browser_abi=1"));
        assert.equal(res.badOk, false);
        assert.ok(res.badDiagsLen > 0);
        assert.equal(res.seenStr, "playwright");
        assert.equal(res.jsRc, 110);

        // 2. FR-EMB-08 & LIB-V-07: standalone HTML offline execution
        const standaloneHtml = exportStandaloneHtml({
            title: "Offline Test",
            wasmBytes: new Uint8Array(res.wasmBytes),
            entry: "draw",
        });
        const offlinePage = await browser.newPage();
        await offlinePage.route("**/*", (route) => route.abort());
        await offlinePage.setContent(standaloneHtml);
        await offlinePage.waitForFunction(() => typeof window.__wasmiccResult === "number");
        const offRes = await offlinePage.evaluate(() => {
            const cv = document.getElementById("c");
            const px = Array.from(cv.getContext("2d").getImageData(12, 12, 1, 1).data);
            return {
                result: window.__wasmiccResult,
                px,
                outText: document.getElementById("out").textContent,
            };
        });
        assert.equal(offRes.result, 42);
        assert.equal(offRes.px[0], 255);
        assert.ok(offRes.outText.includes("browser_abi=1"));
        assert.equal(errors.length, 0, `unexpected page errors: ${errors.join("; ")}`);
        console.log("[browser_tests] Chromium Playwright checks ALL PASSED (worker, canvas, diags, wasm_js, offline standalone HTML)");
    } finally {
        await browser.close();
        server.close();
    }
}

main().catch((err) => {
    console.error("[browser_tests] FAILED:", err);
    process.exit(1);
});
