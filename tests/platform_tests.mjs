// Platform tests: the Rust bindings, the playground's modules in Node, and the built site (docs and
// playground) in Chromium, served under a sub-path the way GitHub Pages serves a project site.
import { spawnSync } from "node:child_process";
import fs from "node:fs";
import path from "node:path";
import { pathToFileURL } from "node:url";
import { wasmicc_vfs } from "../platform/playground/vfs.mjs";
import { hexDump } from "../platform/playground/memview.mjs";
import { EXAMPLES } from "../platform/playground/examples.mjs";
import { wasmiccCreateCompiler, exportStandaloneHtml } from "../platform/embed/wasmicc_embed.mjs";
import { wasmiccCreateHost, runMain, startFrameLoop } from "../platform/host_abi/wasmicc_host.mjs";
import { buildSite } from "../scripts/build_site.mjs";
import { startSiteServer } from "../scripts/serve_site.mjs";

const ROOT = process.cwd();
const PLAYWRIGHT_ENTRY = path.join(ROOT, "tests", "browser_deps", "node_modules", "playwright", "index.mjs");
const BASE = "/wasmicc/";

function fail(msg) {
    console.error("FAIL [platform]:", msg);
    process.exit(1);
}

/** Every relative href and src in the site's HTML must point at a file in the site. */
function checkSiteLinks(siteDir) {
    let checked = 0;
    for (const file of fs.readdirSync(siteDir, { recursive: true })) {
        if (!String(file).endsWith(".html")) continue;
        const html = fs.readFileSync(path.join(siteDir, file), "utf8");
        const ids = new Set([...html.matchAll(/\sid="([^"]+)"/g)].map((m) => m[1]));
        for (const m of html.matchAll(/\s(?:href|src)="([^"]+)"/g)) {
            const ref = m[1];
            if (/^(https?:|mailto:|data:|blob:)/.test(ref)) continue;
            if (ref.startsWith("/")) fail(`${file}: absolute URL ${ref} breaks under a sub-path`);
            const [target, hash] = ref.split("#");
            let p = target ? path.join(siteDir, path.dirname(String(file)), target) : path.join(siteDir, String(file));
            if (fs.existsSync(p) && fs.statSync(p).isDirectory()) p = path.join(p, "index.html");
            if (!fs.existsSync(p)) fail(`${file}: broken link ${ref}`);
            if (hash && p.endsWith(".html")) {
                const targetIds = target ? new Set([...fs.readFileSync(p, "utf8").matchAll(/\sid="([^"]+)"/g)].map((x) => x[1])) : ids;
                if (!targetIds.has(hash)) fail(`${file}: link ${ref} has no #${hash} target`);
            }
            checked++;
        }
    }
    return checked;
}

export async function runPlatformTests() {
    // 1. Rust host ABI bindings
    const cargoTest = spawnSync("cargo", ["test", "--manifest-path", path.join(ROOT, "platform", "bindings", "Cargo.toml")], {
        encoding: "utf8",
    });
    if (cargoTest.status !== 0) fail(`cargo test failed:\n${cargoTest.stderr || cargoTest.stdout}`);
    console.log("  [platform] Rust bindings cargo test: PASSED");

    // 2. The playground's project files and compile arguments, in Node
    const vfs = new wasmicc_vfs({ preferOpfs: false });
    await vfs.init();
    await vfs.writeFile("util.h", "static inline int mul2(int x) { return x * 2; }\n");
    await vfs.writeFile("main.c", '#include "util.h"\nint helper(void);\nint main(void) { return mul2(helper()); }\n');
    await vfs.writeFile("helper.c", "int helper(void) { return 21; }\n");
    const compiler = await wasmiccCreateCompiler({
        wasmUrl: pathToFileURL(path.join(ROOT, "build", "dist", "wasmicc.wasm")).href,
        manifestUrl: pathToFileURL(path.join(ROOT, "build", "dist", "packs", "manifest.json")).href,
    });
    const sources = vfs.listFiles().filter((f) => f.endsWith(".c")).map((f) => `/project/${f}`);
    const cRes = await compiler.compile({ files: vfs.toVirtualFilesMap("/project"), args: ["-I", "/project", ...sources, "-o", "/out.wasm"] });
    if (!cRes.ok) fail(`multi-file compile failed:\n${cRes.stderr}`);
    const host = wasmiccCreateHost();
    const inst = (await WebAssembly.instantiate(cRes.wasm, host.importObject)).instance;
    host.bindMemory(inst.exports.memory);
    if (runMain(inst) !== 42) fail("multi-file program did not return 42");
    await vfs.clear();
    if (vfs.listFiles().length !== 0) fail("vfs.clear() left files behind");
    const dump = hexDump(new Uint8Array([72, 105, 0, 255]), 0, 1);
    if (!dump.includes("48 <span class=\"sp\">69</span> 00 ff") || !dump.includes("Hi..")) fail(`hexDump output unexpected:\n${dump}`);
    console.log("  [platform] project files, multi-file compile, memory view: PASSED");

    // 3. Frame callbacks: sys_on_frame + startFrameLoop, stopping by NULL and by exit()
    const frameSrc = (end) => `#include <stdio.h>\n#include <stdlib.h>\n#include <wasm_sys.h>\nstatic int n;\n` +
        `static void frame(double ms) { (void)ms; printf("frame %d\\n", ++n); if (n == 3) { ${end} } }\n` +
        `int main(void) { sys_on_frame(frame); return 0; }\n`;
    for (const [end, want] of [["sys_on_frame(NULL);", 0], ["exit(7);", 7]]) {
        const r = await compiler.compile({ files: { "/f.c": frameSrc(end) }, args: ["/f.c", "-o", "/f.wasm"] });
        if (!r.ok) fail(`frame program failed to compile:\n${r.stderr}`);
        let out = "";
        const h = wasmiccCreateHost({ onStdout: (t) => { out += t; } });
        const i = (await WebAssembly.instantiate(r.wasm, h.importObject)).instance;
        h.bindMemory(i.exports.memory);
        runMain(i);
        const res = await startFrameLoop(i, h, { requestFrame: (f) => setTimeout(f, 0), afterFrame: () => i.exports.__wasmicc_finish?.() }).done;
        if (res.status !== want || !out.includes("frame 3") || out.includes("frame 4")) {
            fail(`frame loop (${end}) gave status ${res.status}, output ${JSON.stringify(out)}`);
        }
    }
    console.log("  [platform] frame loop (sys_on_frame, startFrameLoop): PASSED");

    // 4. Every example compiles
    for (const ex of EXAMPLES) {
        const files = {};
        for (const [k, v] of Object.entries(ex.files)) files[`/project/${k}`] = v;
        for (const k of Object.keys(ex.fetch || {})) files[`/project/${k}`] = fs.readFileSync(path.join(ROOT, "tests", "fixtures", k), "utf8");
        const r = await compiler.compile({ files, args: [...ex.flags.split(" "), "-I", "/project", "/project/main.c", "-o", "/out.wasm"] });
        if (!r.ok) fail(`example "${ex.title}" does not compile:\n${r.stderr}`);
    }
    console.log(`  [platform] ${EXAMPLES.length} playground examples compile: PASSED`);

    // 5. The site: built, every link resolves, no absolute URLs
    const { out: siteDir, pages } = buildSite();
    const links = checkSiteLinks(siteDir);
    console.log(`  [platform] site: ${pages.length} pages, ${links} links resolve: PASSED`);

    // 6. In Chromium, under a sub-path
    if (!fs.existsSync(PLAYWRIGHT_ENTRY)) fail("Playwright not installed in tests/browser_deps");
    const { chromium } = await import(pathToFileURL(PLAYWRIGHT_ENTRY).href);
    const { server, url } = await startSiteServer({ base: BASE });
    const browser = await chromium.launch({ headless: true });
    try {
        const context = await browser.newContext({ acceptDownloads: true, colorScheme: "light" });
        const page = await context.newPage();
        const pageErrors = [];
        page.on("pageerror", (e) => pageErrors.push(String(e)));
        page.on("dialog", (d) => d.accept());

        // Docs: the overview page, the theme toggle, a section page.
        await page.goto(url, { waitUntil: "networkidle" });
        if (!(await page.textContent(".hero h1")).includes("wasmicc")) fail("docs index has no hero");
        // The site ships its fonts; both must load from assets/fonts.
        const fontsLoaded = () => page.evaluate(async () => { await document.fonts.ready; return [...document.fonts].filter((f) => f.status === "loaded").map((f) => f.family.replace(/"/g, "")); });
        const docFonts = await fontsLoaded();
        if (!docFonts.includes("Inter") || !docFonts.includes("JetBrains Mono")) fail(`docs fonts not loaded: ${docFonts}`);
        await page.click("[data-theme-toggle]");
        if ((await page.getAttribute("html", "data-theme")) !== "dark") fail("theme toggle did not switch to dark");
        await page.click("text=Command line");
        await page.waitForURL(/command-line\.html$/);
        if (!(await page.textContent("h1.page-title")).includes("Command line")) fail("command-line page title missing");
        console.log("  [platform] docs pages and theme toggle (Chromium): PASSED");

        // Playground: the theme carries over; the hello example runs.
        await page.click("text=Playground");
        await page.waitForFunction(() => document.documentElement.dataset.ready === "1", null, { timeout: 20000 });
        if ((await page.getAttribute("html", "data-theme")) !== "dark") fail("theme did not carry over to the playground");
        const pgFonts = await fontsLoaded();
        if (!pgFonts.includes("Inter") || !pgFonts.includes("JetBrains Mono")) fail(`playground fonts not loaded: ${pgFonts}`);
        const status = () => page.textContent("#output-status");
        const runAndWait = async (re = /exited|failed|trapped|stopped/) => {
            await page.click("#btn-run");
            await page.waitForFunction((src) => new RegExp(src).test(document.getElementById("output-status").textContent), re.source, { timeout: 30000 });
            return { out: await page.textContent("#output"), status: await status() };
        };
        const example = async (title) => {
            await page.click(`#examples-list >> text=${title}`);
            await page.waitForFunction((t) => document.querySelector("#examples-list .item.active")?.textContent === t, title);
        };
        let r = await runAndWait();
        if (!r.out.includes("hello, world") || r.status !== "exited with code 0") fail(`hello: ${JSON.stringify(r)}`);
        if (!/out\.wasm \d/.test(await page.textContent("#status"))) fail("status bar has no out.wasm size");

        await example("Reading input");
        r = await runAndWait();
        if (!r.out.includes("Hello, Ada.") || !r.out.includes("3 + 4 = 7")) fail(`stdin example: ${JSON.stringify(r)}`);

        await example("Structs and pointers");
        r = await runAndWait();
        if (!r.out.includes("1 -> 4 -> 9 -> 16 -> 25")) fail(`structs example: ${JSON.stringify(r)}`);

        await example("A SIMD loop");
        r = await runAndWait();
        if (!r.out.includes("out[10] = 11.0")) fail(`SIMD example: ${JSON.stringify(r)}`);

        await example("Decode an image (stb_image)");
        r = await runAndWait();
        if (!r.out.includes("decoded 16 x 12")) fail(`stb_image example: ${JSON.stringify(r)}`);
        if (await page.isHidden("#tab-canvas")) fail("stb_image example did not show the Canvas tab");

        // The bouncing ball keeps running until Stop; its canvas has drawn pixels.
        await example("Bouncing ball");
        await page.click("#btn-run");
        await page.waitForSelector("#btn-stop:not([hidden])", { timeout: 15000 });
        // The worker owns the canvas, so the page cannot read it; decode a screenshot instead.
        await page.waitForTimeout(300);
        const shot = (await page.locator("#canvas").screenshot()).toString("base64");
        const drawn = await page.evaluate(async (b64) => {
            const img = new Image();
            img.src = `data:image/png;base64,${b64}`;
            await img.decode();
            const c = new OffscreenCanvas(img.width, img.height);
            const g = c.getContext("2d");
            g.drawImage(img, 0, 0);
            const d = g.getImageData(0, 0, img.width, img.height).data;
            let dark = 0, light = 0;
            for (let i = 0; i < d.length; i += 4) {
                if (d[i] < 50) dark++;
                else if (d[i] > 240) light++;
            }
            return { w: img.width, h: img.height, dark, light };
        }, shot);
        if (drawn.dark < 100 || drawn.light < drawn.w * drawn.h / 2) fail(`bouncing ball canvas: ${JSON.stringify(drawn)}`);
        await page.click("#btn-stop");
        await page.waitForFunction(() => document.getElementById("output-status").textContent === "stopped");

        // A drawing program that never returns from main runs in the worker too, so Stop ends it.
        await page.fill("#editor textarea", "#include <wasm_gfx.h>\nint main(void) {\n    gfx_init(64, 64);\n    for (;;) {}\n}\n");
        await page.click("#btn-run");
        await page.waitForSelector("#btn-stop:not([hidden])", { timeout: 15000 });
        await page.waitForTimeout(200);
        await page.click("#btn-stop");
        await page.waitForFunction(() => document.getElementById("output-status").textContent === "stopped");

        // The WebGPU example either draws or reports that WebGPU is missing (headless CI has no GPU).
        await example("A WebGPU triangle");
        await page.click("#btn-run");
        await page.waitForFunction(() => /WebGPU device ready|not available/.test(document.getElementById("output").textContent), null, { timeout: 20000 });
        if (!(await page.isHidden("#btn-stop"))) await page.click("#btn-stop");
        console.log("  [platform] examples: hello, stdin, structs, SIMD, stb_image, frame loop, WebGPU: PASSED");

        // A compile error shows in Diagnostics and in the editor gutter.
        await example("Hello world");
        await page.fill("#editor textarea", "int main(void) {\n    return 0\n}\n");
        r = await runAndWait();
        if (!r.status.startsWith("compile failed")) fail(`syntax error not reported: ${JSON.stringify(r)}`);
        if (!/Diagnostics \([1-9]/.test(await page.textContent("#tab-diags"))) fail("Diagnostics tab count did not update");
        if ((await page.locator("#editor .marks span.error").count()) < 1) fail("no error marker in the gutter");
        await page.click("#diags button");

        // A program that never ends runs in a worker and can be stopped.
        await page.fill("#editor textarea", "int main(void) {\n    for (;;) {}\n}\n");
        await page.click("#btn-run");
        await page.waitForSelector("#btn-stop:not([hidden])", { timeout: 15000 });
        await page.click("#btn-stop");
        await page.waitForFunction(() => document.getElementById("output-status").textContent === "stopped");

        // -g shows the Memory tab.
        await page.fill("#editor textarea", '#include <stdio.h>\nint main(void) {\n    puts("mem");\n    return 3;\n}\n');
        await page.fill("#flags", "-std=c17 -g");
        r = await runAndWait();
        if (r.status !== "exited with code 3") fail(`-g run: ${JSON.stringify(r)}`);
        if (await page.isHidden("#tab-memory")) fail("-g did not show the Memory tab");
        await page.click("#tab-memory");
        if (!(await page.textContent("#memory")).includes("stack pointer 0x")) fail("Memory tab has no stack pointer");
        console.log("  [platform] diagnostics, Stop for endless loops, -g memory view: PASSED");

        // Export as HTML: the downloaded file runs from disk.
        await page.fill("#flags", "-std=c17");
        await page.fill("#editor textarea", '#include <stdio.h>\nint main(void) {\n    char s[32];\n    if (fgets(s, sizeof s, stdin)) printf("got %s", s);\n    return 0;\n}\n');
        await page.fill("#stdin", "exported\n");
        await runAndWait();
        const [download] = await Promise.all([page.waitForEvent("download"), page.click("#btn-export")]);
        const exported = path.join(ROOT, "build", "test_out", "exported.html");
        fs.mkdirSync(path.dirname(exported), { recursive: true });
        await download.saveAs(exported);
        const filePage = await context.newPage();
        await filePage.goto(pathToFileURL(exported).href);
        await filePage.waitForFunction(() => (document.getElementById("out")?.textContent || "").includes("got exported"), null, { timeout: 10000 });
        await filePage.close();
        console.log("  [platform] Export as HTML runs from disk with stdin: PASSED");

        // Work offline, then reload with the network off and run.
        await page.click("#btn-offline");
        await page.waitForFunction(() => document.getElementById("btn-offline").textContent === "Offline ready", null, { timeout: 30000 });
        await context.setOffline(true);
        await page.reload({ waitUntil: "load" });
        await page.waitForFunction(() => document.documentElement.dataset.ready === "1", null, { timeout: 20000 });
        await example("A SIMD loop");
        r = await runAndWait();
        if (!r.out.includes("out[10] = 11.0")) fail(`offline SIMD run: ${JSON.stringify(r)}`);
        await example("Decode an image (stb_image)");
        r = await runAndWait();
        if (!r.out.includes("decoded 16 x 12")) fail(`offline stb_image run: ${JSON.stringify(r)}`);
        await context.setOffline(false);
        console.log(`  [platform] playground offline under ${BASE} (service worker): PASSED`);

        if (pageErrors.length > 0) fail(`page errors: ${pageErrors.join("; ")}`);

        await checkWebGpuTriangle(chromium, url);
    } finally {
        await browser.close();
        server.close();
    }

    console.log("platform tests: ALL PASSED");
}

/**
 * Runs the WebGPU example on a real GPU and checks the triangle's pixels. Playwright's Chromium
 * cannot create a WebGPU device on Windows (it lacks dxcompiler.dll), so this uses an installed
 * Microsoft Edge, and is skipped where Edge or a GPU is missing (CI).
 */
async function checkWebGpuTriangle(chromium, url) {
    let browser;
    try {
        browser = await chromium.launch({ channel: "msedge", headless: true, args: ["--enable-unsafe-webgpu"] });
    } catch {
        console.log("  [platform] WebGPU triangle on a GPU: SKIPPED (Microsoft Edge not installed)");
        return;
    }
    try {
        const page = await browser.newPage();
        await page.goto(url + "playground/");
        await page.waitForFunction(() => document.documentElement.dataset.ready === "1", null, { timeout: 30000 });
        const hasDevice = await page.evaluate(async () => {
            try { return Boolean(await (await navigator.gpu?.requestAdapter())?.requestDevice()); } catch { return false; }
        });
        if (!hasDevice) {
            console.log("  [platform] WebGPU triangle on a GPU: SKIPPED (no WebGPU device)");
            return;
        }
        await page.click("#examples-list >> text=A WebGPU triangle");
        await page.click("#btn-run");
        await page.waitForFunction(() => /WebGPU device ready|not available|trapped/.test(document.getElementById("output").textContent), null, { timeout: 30000 });
        const out = await page.textContent("#output");
        if (!out.includes("WebGPU device ready")) { fail(`WebGPU example on a GPU: ${out}`); return; }
        await page.waitForTimeout(500);
        const shot = (await page.locator("#canvas").screenshot()).toString("base64");
        // The triangle covers half of 192 x 132 pixels of the 320 x 240 canvas; the rest is near-black.
        const px = await page.evaluate(async (b64) => {
            const img = new Image();
            img.src = `data:image/png;base64,${b64}`;
            await img.decode();
            const c = new OffscreenCanvas(img.width, img.height);
            const g = c.getContext("2d");
            g.drawImage(img, 0, 0);
            const d = g.getImageData(0, 0, img.width, img.height).data;
            let light = 0, dark = 0;
            for (let i = 0; i < d.length; i += 4) {
                if (d[i] > 230 && d[i + 1] > 230) light++;
                else if (d[i] < 20 && d[i + 1] < 20) dark++;
            }
            return { light, dark };
        }, shot);
        if (Math.abs(px.light - 12672) > 400 || px.dark < 60000) fail(`WebGPU triangle pixels: ${JSON.stringify(px)}`);
        else console.log("  [platform] WebGPU triangle on a GPU (Microsoft Edge): PASSED");
    } finally {
        await browser.close();
    }
}

if (import.meta.url === pathToFileURL(process.argv[1] || "").href) {
    await runPlatformTests();
}
