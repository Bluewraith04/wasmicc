// Platform tests: the Rust bindings, the playground's modules in Node, and the built site (docs and
// playground) in Chromium, served under a sub-path the way GitHub Pages serves a project site.
import { spawnSync } from "node:child_process";
import fs from "node:fs";
import path from "node:path";
import { pathToFileURL } from "node:url";
import { wasmicc_vfs } from "../platform/playground/vfs.mjs";
import { hexDump } from "../platform/playground/memview.mjs";
import { EXAMPLES } from "../platform/playground/examples.mjs";
import { createZip, readZip } from "../platform/playground/zip.mjs";
import { wasmiccCreateCompiler } from "../platform/embed/wasmicc_embed.mjs";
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
        const sources = Object.keys(files).filter((k) => k.endsWith(".c"));
        const r = await compiler.compile({ files, args: [...ex.flags.split(" "), "-I", "/project", ...sources, "-o", "/out.wasm"] });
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
        // Prompts take answers from promptAnswers (first in, first out); other dialogs are accepted.
        const promptAnswers = [];
        page.on("dialog", (d) => (d.type() === "prompt" && promptAnswers.length ? d.accept(promptAnswers.shift()) : d.accept()));
        // Replaces the open file's text in CodeMirror.
        const setSource = async (text) => {
            await page.click("#editor .cm-content");
            await page.keyboard.press("ControlOrMeta+A");
            await page.keyboard.insertText(text);
        };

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

        // Interactive input: the program waits, the user types into the terminal, output continues.
        // The service worker answers the program's requests for input, so wait until it controls the page.
        await page.waitForFunction(() => navigator.serviceWorker.controller !== null, null, { timeout: 30000 });
        const waitForInput = () => page.waitForFunction(() => /waiting for input/.test(document.getElementById("output-status").textContent), null, { timeout: 15000 });
        await example("Reading input");
        await page.click("#btn-run");
        await waitForInput();
        if (!(await page.textContent("#output")).includes("What is your name? ")) fail("the prompt was not shown before input");
        if ((await page.evaluate(() => document.activeElement?.id)) !== "term-input") fail("the terminal did not take focus");
        await page.keyboard.type("Ada");
        await page.keyboard.press("Enter");
        await page.waitForFunction(() => document.getElementById("output").textContent.includes("Two numbers: "));
        await waitForInput();
        await page.keyboard.type("3 4");
        await page.keyboard.press("Enter");
        await page.waitForFunction(() => /exited/.test(document.getElementById("output-status").textContent), null, { timeout: 15000 });
        r = { out: await page.textContent("#output"), status: await status() };
        if (!r.out.includes("What is your name? Ada\nHello, Ada.") || !r.out.includes("Two numbers: 3 4\n3 + 4 = 7")) fail(`stdin example: ${JSON.stringify(r)}`);
        if (!(await page.isHidden("#term-input"))) fail("the input line is still shown after the program ended");

        // Ctrl+D ends input; Ctrl+C stops a program that waits for input.
        await setSource('#include <stdio.h>\nint main(void) {\n    int c, n = 0;\n    while ((c = getchar()) != EOF) n++;\n    printf("read %d bytes\\n", n);\n    return 0;\n}\n');
        await page.click("#btn-run");
        await waitForInput();
        await page.keyboard.type("abc");
        await page.keyboard.press("Enter");
        await waitForInput();
        await page.keyboard.press("Control+D");
        await page.waitForFunction(() => /exited/.test(document.getElementById("output-status").textContent), null, { timeout: 15000 });
        if (!(await page.textContent("#output")).includes("read 4 bytes")) fail(`Ctrl+D: ${await page.textContent("#output")}`);
        await page.click("#btn-run");
        await waitForInput();
        await page.keyboard.press("Control+C");
        await page.waitForFunction(() => document.getElementById("output-status").textContent === "stopped", null, { timeout: 15000 });
        console.log("  [platform] interactive input: prompt, typing, Ctrl+D, Ctrl+C: PASSED");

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
        await setSource("#include <wasm_gfx.h>\nint main(void) {\n    gfx_init(64, 64);\n    for (;;) {}\n}\n");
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
        await setSource("int main(void) {\n    return 0\n}\n");
        r = await runAndWait();
        if (!r.status.startsWith("compile failed")) fail(`syntax error not reported: ${JSON.stringify(r)}`);
        if (!/Diagnostics \([1-9]/.test(await page.textContent("#tab-diags"))) fail("Diagnostics tab count did not update");
        if ((await page.locator("#editor .cm-lint-marker-error").count()) < 1) fail("no error marker in the editor gutter");
        await page.click("#diags button");

        // A program that never ends runs in a worker and can be stopped.
        await setSource("int main(void) {\n    for (;;) {}\n}\n");
        await page.click("#btn-run");
        await page.waitForSelector("#btn-stop:not([hidden])", { timeout: 15000 });
        await page.click("#btn-stop");
        await page.waitForFunction(() => document.getElementById("output-status").textContent === "stopped");

        // -g shows the Memory tab.
        await setSource('#include <stdio.h>\nint main(void) {\n    puts("mem");\n    return 3;\n}\n');
        await page.fill("#flags", "-std=c17 -g");
        r = await runAndWait();
        if (r.status !== "exited with code 3") fail(`-g run: ${JSON.stringify(r)}`);
        if (await page.isHidden("#tab-memory")) fail("-g did not show the Memory tab");
        await page.click("#tab-memory");
        if (!(await page.textContent("#memory")).includes("stack pointer 0x")) fail("Memory tab has no stack pointer");
        console.log("  [platform] diagnostics, Stop for endless loops, -g memory view: PASSED");

        // The project as a mini IDE: folders, several modules, tabs, new/rename/delete, zip out and in.
        await page.fill("#flags", "-std=c17");
        await example("Modules and folders");
        r = await runAndWait();
        if (!r.out.includes("perimeter 20.0, longest side 5.0")) fail(`modules example: ${JSON.stringify(r)}`);
        const treeText = await page.textContent("#file-list");
        for (const name of ["geom", "util", "vec.c", "stats.h", "main.c"]) if (!treeText.includes(name)) fail(`file tree lacks ${name}: ${treeText}`);
        // Syntax highlighting: keywords and strings get CodeMirror's highlight classes.
        if ((await page.locator("#editor .cm-line span").count()) < 10) fail("the editor shows no highlighted tokens");

        // An error in a file inside a folder: listed with its path, marked in the tree, opened on click.
        await page.click('#file-list button[title="geom/vec.c"]');
        await setSource('#include "vec.h"\ndouble vec2_dist(vec2 a, vec2 b) { return a.x - b.x + undefined_name; }\n');
        r = await runAndWait();
        if (!r.status.startsWith("compile failed")) fail(`error in geom/vec.c not reported: ${JSON.stringify(r)}`);
        if (!(await page.textContent("#diags")).includes("geom/vec.c:2:")) fail(`diagnostic lacks the folder path: ${await page.textContent("#diags")}`);
        if ((await page.locator('#file-list button[title="geom/vec.c"][data-problem="error"]').count()) !== 1) fail("geom/vec.c is not marked in the tree");
        await page.click('#editor-tabs button[title="main.c"]');
        await page.click("#diags button");
        if ((await page.getAttribute("#editor-tabs .pg-etab.active button", "title")) !== "geom/vec.c") fail("clicking a diagnostic did not open its file");
        await setSource('#include <math.h>\n#include "vec.h"\ndouble vec2_dist(vec2 a, vec2 b) { return hypot(a.x - b.x, a.y - b.y); }\n');

        // New file in a folder (a prompt), then rename it, then delete it.
        promptAnswers.push("util/extra.c");
        await page.click("#btn-new-file");
        await page.waitForSelector('#editor-tabs button[title="util/extra.c"]');
        await setSource('int extra(void) { return 7; }\n');
        promptAnswers.push("util/more.c");
        await page.locator('#file-list .item:has(button[title="util/extra.c"]) .act[aria-label^="Rename"]').dispatchEvent("click");
        await page.waitForSelector('#file-list button[title="util/more.c"]');
        if ((await page.locator('#editor-tabs button[title="util/more.c"]').count()) !== 1) fail("renaming did not update the tab");
        r = await runAndWait();
        if (!r.out.includes("perimeter 20.0")) fail(`modules example after edits: ${JSON.stringify(r)}`);

        // Download the project as a .zip and check its contents.
        const [zipDownload] = await Promise.all([page.waitForEvent("download"), page.click("#btn-download")]);
        const zipPath = path.join(ROOT, "build", "test_out", "project.zip");
        fs.mkdirSync(path.dirname(zipPath), { recursive: true });
        await zipDownload.saveAs(zipPath);
        const zipped = await readZip(fs.readFileSync(zipPath));
        for (const name of ["main.c", "geom/vec.c", "geom/vec.h", "util/stats.c", "util/more.c"]) if (!zipped[name]) fail(`downloaded zip lacks ${name}: ${Object.keys(zipped)}`);
        if (!new TextDecoder().decode(zipped["util/more.c"]).includes("return 7")) fail("downloaded zip has stale file contents");

        await page.locator('#file-list .item:has(button[title="util/more.c"]) .act[aria-label^="Delete"]').dispatchEvent("click");
        await page.waitForFunction(() => !document.querySelector('#file-list button[title="util/more.c"]'));

        // Import a .zip project (with a top-level folder, as zipping a folder makes): it replaces the project.
        const importZip = path.join(ROOT, "build", "test_out", "import.zip");
        fs.writeFileSync(importZip, await createZip({
            "demo/main.c": '#include <stdio.h>\n#include "lib/answer.h"\nint main(void) { printf("imported %d\\n", answer()); return 0; }\n',
            "demo/lib/answer.h": "int answer(void);\n",
            "demo/lib/answer.c": '#include "answer.h"\nint answer(void) { return 42; }\n',
        }));
        await page.setInputFiles("#import-input", importZip);
        await page.waitForSelector('#file-list button[title="lib/answer.c"]');
        r = await runAndWait();
        if (!r.out.includes("imported 42")) fail(`imported zip project: ${JSON.stringify(r)}`);

        // Import single files: they are added to the project.
        await page.setInputFiles("#import-input", { name: "notes.txt", mimeType: "text/plain", buffer: Buffer.from("hello notes\n") });
        await page.waitForSelector('#file-list button[title="notes.txt"]');
        await page.locator("#editor-tabs .pg-etab.active .close").click();
        if ((await page.locator('#editor-tabs button[title="notes.txt"]').count()) !== 0) fail("closing a tab did not remove it");
        console.log("  [platform] IDE: folders, modules, tabs, new/rename/delete, zip download and import: PASSED");

        // Layout: the output moves below the editor and back; the file panel hides and shows (button and Ctrl+B).
        const layout = () => page.getAttribute("#work", "data-layout");
        const box = (sel) => page.locator(sel).boundingBox();
        await page.click("#btn-layout");
        if ((await layout()) !== "bottom") fail("the layout button did not move the output below");
        let [ed, res] = [await box(".pg-editor"), await box(".pg-results")];
        if (!(res.y >= ed.y + ed.height - 1 && Math.abs(res.x - ed.x) < 2)) fail(`output is not below the editor: ${JSON.stringify({ ed, res })}`);
        // Dragging the splitter changes the split.
        const sp = await box("#splitter");
        await page.mouse.move(sp.x + sp.width / 2, sp.y + 2);
        await page.mouse.down();
        await page.mouse.move(sp.x + sp.width / 2, sp.y - 80, { steps: 4 });
        await page.mouse.up();
        const grown = await box(".pg-results");
        if (!(grown.height > res.height + 40)) fail(`dragging the splitter did not resize the output: ${res.height} -> ${grown.height}`);
        await page.click("#btn-layout");
        if ((await layout()) !== "side") fail("the layout button did not move the output back beside the editor");
        [ed, res] = [await box(".pg-editor"), await box(".pg-results")];
        if (!(res.x >= ed.x + ed.width - 1)) fail("output is not beside the editor");
        await page.click("#btn-files");
        if (await page.isVisible(".pg-files")) fail("the file panel did not hide");
        await page.click("#editor .cm-content");
        await page.keyboard.press("ControlOrMeta+B");
        if (!(await page.isVisible(".pg-files"))) fail("Ctrl+B did not show the file panel");
        console.log("  [platform] layout: output beside or below, splitter, file panel toggle: PASSED");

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
