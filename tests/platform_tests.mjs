import { spawnSync } from "node:child_process";
import fs from "node:fs";
import http from "node:http";
import path from "node:path";
import { pathToFileURL } from "node:url";
import { wasmicc_vfs } from "../platform/pwa/vfs.mjs";
import { inspectWasmMemory, renderMemoryVisualizerSvg } from "../platform/pwa/memvis.mjs";
import { wasmicc_hotreload_session } from "../platform/pwa/hotreload.mjs";
import { wasmiccCreateCompiler } from "../platform/embed/wasmicc_embed.mjs";
import { wasmiccCreateHost } from "../platform/host_abi/wasmicc_host.mjs";

const ROOT = process.cwd();
const PLAYWRIGHT_ENTRY = path.join(ROOT, "tests", "browser_deps", "node_modules", "playwright", "index.mjs");

function fail(msg) {
    console.error("FAIL [platform]:", msg);
    process.exit(1);
}

const MIME = {
    ".html": "text/html; charset=utf-8",
    ".mjs": "application/javascript; charset=utf-8",
    ".js": "application/javascript; charset=utf-8",
    ".json": "application/json; charset=utf-8",
    ".webmanifest": "application/manifest+json; charset=utf-8",
    ".wasm": "application/wasm",
    ".css": "text/css; charset=utf-8",
};

function startStaticServer() {
    const server = http.createServer((req, res) => {
        const cleanUrl = (req.url || "/").split("?")[0];
        let filePath = null;
        if (cleanUrl === "/" || cleanUrl === "/wasmicc.wasm" || cleanUrl.startsWith("/packs/")) {
            filePath = path.join(ROOT, "build", "dist", cleanUrl === "/" ? "index.html" : cleanUrl.slice(1));
        } else if (cleanUrl.startsWith("/pwa/") || cleanUrl.startsWith("/embed/") || cleanUrl.startsWith("/host_abi/")) {
            filePath = path.join(ROOT, "platform", cleanUrl.slice(1));
        } else {
            filePath = path.join(ROOT, "build", "dist", cleanUrl.slice(1));
        }
        if (cleanUrl === "/pwa/") filePath = path.join(ROOT, "platform", "pwa", "index.html");

        if (!filePath || !fs.existsSync(filePath) || fs.statSync(filePath).isDirectory()) {
            res.writeHead(404);
            res.end("Not Found");
            return;
        }
        const ext = path.extname(filePath).toLowerCase();
        res.writeHead(200, { "Content-Type": MIME[ext] || "application/octet-stream" });
        fs.createReadStream(filePath).pipe(res);
    });
    return new Promise((resolve) => {
        server.listen(0, "127.0.0.1", () => {
            const addr = server.address();
            resolve({ server, port: addr.port });
        });
    });
}

export async function runPlatformTests() {
    // 1. Rust Host ABI bindings (FR-HOST-07)
    const cargoTest = spawnSync("cargo", ["test", "--manifest-path", path.join(ROOT, "platform", "bindings", "Cargo.toml")], {
        encoding: "utf8",
    });
    if (cargoTest.status !== 0) {
        fail(`cargo test failed:\n${cargoTest.stderr || cargoTest.stdout}`);
    }
    console.log("  [platform] Rust bindings cargo test: PASSED");

    // 2. Multi-file VFS + embed compiler (FR-PLT-03)
    const vfs = new wasmicc_vfs({ preferOpfs: false });
    await vfs.init();
    await vfs.writeFile("include/math_util.h", "static inline int mul2(int x) { return x * 2; }\n");
    await vfs.writeFile("main.c", '#include "include/math_util.h"\nint g_ptr_val = 21;\nint *g_ptr = &g_ptr_val;\nint main(void) { return mul2(*g_ptr); }\n');
    const wasmBytes = fs.readFileSync(path.join(ROOT, "build", "dist", "wasmicc.wasm"));
    const compiler = await wasmiccCreateCompiler({ wasmBytes });
    const vfiles = vfs.toVirtualFilesMap("/project");
    const cRes = await compiler.compile({
        files: vfiles,
        args: ["-I", "/project", "-o", "/out.wasm", "/project/main.c"],
    });
    if (!cRes.ok) fail(`VFS multi-file compile failed:\n${cRes.stderr}`);

    // 3. Live Memory & Pointer Visualizer (FR-PLT-04)
    const host = wasmiccCreateHost();
    const mod = await WebAssembly.compile(cRes.wasm);
    const inst = await WebAssembly.instantiate(mod, host.importObject);
    if (inst.exports.memory) host.bindMemory(inst.exports.memory);
    const exitCode = inst.exports.main();
    if (exitCode !== 42) fail(`VFS multi-file program expected 42, got ${exitCode}`);

    const snap = inspectWasmMemory(inst, {
        globals: [
            { name: "g_ptr_val", type: "i32", addr: 65536, size: 4, isPointer: false },
            { name: "g_ptr", type: "i32*", addr: 65540, size: 4, isPointer: true },
        ],
        heapBlocks: [{ addr: 66000, size: 32, label: "demo_blk" }],
    });
    const svg = renderMemoryVisualizerSvg(snap);
    if (!svg.includes('data-wasmicc-memvis="1"') || !svg.includes("Shadow Stack")) {
        fail("Live Memory Visualizer SVG missing expected nodes");
    }
    console.log("  [platform] VFS + Live Memory Visualizer: PASSED");

    // 4. Hot-Reload & Deterministic Replays (FR-PLT-05)
    const hrSrc1 = `
static unsigned char state_buf[64];
__attribute__((export_name("get_state_ptr")))
int get_state_ptr(void) { return (int)(unsigned long)&state_buf[0]; }
__attribute__((export_name("step")))
int step(int frame) {
    state_buf[0] = (unsigned char)(state_buf[0] + 1);
    return (int)state_buf[0];
}
int main(void) { return 0; }
`;
    const hrSrc2 = `
static unsigned char state_buf[64];
__attribute__((export_name("get_state_ptr")))
int get_state_ptr(void) { return (int)(unsigned long)&state_buf[0]; }
__attribute__((export_name("step")))
int step(int frame) {
    state_buf[0] = (unsigned char)(state_buf[0] + 10);
    return (int)state_buf[0];
}
int main(void) { return 0; }
`;
    const instantiateHr = async (bytes) => {
        const m = await WebAssembly.compile(bytes);
        const h = wasmiccCreateHost();
        const i = await WebAssembly.instantiate(m, h.importObject);
        return { instance: i, stateBaseAddr: i.exports.get_state_ptr() };
    };
    const rHr1 = await compiler.compile({ files: { "/hr1.c": hrSrc1 }, args: ["-o", "/out.wasm", "/hr1.c"] });
    if (!rHr1.ok) fail(`hr1 compile failed:\n${rHr1.stderr}`);
    const session = new wasmicc_hotreload_session({ stateSize: 64 });
    const i1 = await instantiateHr(rHr1.wasm);
    session.attachInstance(i1.instance, i1.stateBaseAddr);
    session.recordEvent(1, 65, 1);
    const s1 = session.stepFrame(host, "step");
    if (s1 !== 1) fail(`hot-reload step 1 expected 1, got ${s1}`);
    const reloaded = await session.hotReload(
        async (src) => {
            const r = await compiler.compile({ files: { "/hr2.c": src }, args: ["-o", "/out.wasm", "/hr2.c"] });
            if (!r.ok) throw new Error(r.stderr);
            return r.wasm;
        },
        instantiateHr,
        hrSrc2
    );
    const s2 = session.stepFrame(host, "step");
    if (s2 !== 11) fail(`hot-reload preserved state expected 11, got ${s2}`);
    const replayJson = session.exportReplay();
    const fresh = await instantiateHr(rHr1.wasm);
    const replayOut = session.replayInto(host, fresh.instance, replayJson, "step");
    if (replayOut !== 2) fail(`deterministic replay expected 2, got ${replayOut}`);
    console.log(`  [platform] Hot-Reload (${reloaded.compileMs.toFixed(2)} ms) & Replay: PASSED`);

    // 5. Offline PWA Lab + Service Worker + Pack Prefetch in Playwright Chromium (FR-PLT-01, FR-PLT-02, LIB-DIST-13)
    if (!fs.existsSync(PLAYWRIGHT_ENTRY)) {
        fail("Playwright not installed in tests/browser_deps");
    }
    const { chromium } = await import(pathToFileURL(PLAYWRIGHT_ENTRY).href);
    const { server, port } = await startStaticServer();
    const browser = await chromium.launch({ headless: true });
    try {
        const context = await browser.newContext();
        const page = await context.newPage();
        const pageErrors = [];
        page.on("pageerror", (e) => pageErrors.push(String(e)));

        await page.goto(`http://127.0.0.1:${port}/pwa/index.html`, { waitUntil: "networkidle" });
        await page.waitForFunction(() => navigator.serviceWorker && navigator.serviceWorker.ready, null, { timeout: 10000 });
        await page.click("#btn-prefetch");
        await page.waitForFunction(
            () => (document.getElementById("status-text")?.textContent || "").includes("Offline ready"),
            null,
            { timeout: 15000 }
        );
        await page.click("#btn-run");
        await page.waitForFunction(
            () => (document.getElementById("stdout-log")?.textContent || "").includes("[exit 42]"),
            null,
            { timeout: 15000 }
        );
        const hasMemvis = await page.locator('#memvis-root svg[data-wasmicc-memvis="1"]').count();
        if (hasMemvis < 1) fail("PWA Lab did not render memvis SVG on Run");
        if (pageErrors.length > 0) fail(`PWA Lab page errors: ${pageErrors.join("; ")}`);
        console.log("  [platform] Offline PWA Lab + SW + Prefetch + Memvis (Chromium): PASSED");
    } finally {
        await browser.close();
        server.close();
    }

    console.log("platform tests: ALL PASSED");
}

if (import.meta.url === pathToFileURL(process.argv[1] || "").href ||
    process.argv[1]?.endsWith("platform_tests.mjs")) {
    await runPlatformTests();
}
