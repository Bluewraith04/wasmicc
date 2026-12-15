// The wasmicc playground.
//
// This file is also the worked example of using wasmicc in a web page. The parts that use wasmicc
// are marked "wasmicc:"; everything else is the editor and the page.
//
//   1. Create the compiler once:          wasmiccCreateCompiler()
//   2. Compile the project on every Run:  compiler.compile({ files, args })
//   3. Run the result:                    wasmiccCreateHost() + runMain(), then startFrameLoop()
//                                         for programs that draw with sys_on_frame()
//
// All URLs are relative to this file, so the site works at a domain root or under a sub-path
// (for example https://<user>.github.io/wasmicc/playground/).
import { wasmiccCreateCompiler, exportStandaloneHtml } from "../wasmicc/wasmicc_embed.mjs";
import { wasmiccCreateHost, runMain, startFrameLoop, wasmiccAttachInput } from "../wasmicc/wasmicc_host.mjs";
import { wasmicc_vfs } from "./vfs.mjs";
import { createEditor } from "./editor.mjs";
import { EXAMPLES } from "./examples.mjs";
import { renderMemoryView } from "./memview.mjs";

const $ = (id) => document.getElementById(id);
const SETTINGS_KEY = "wasmicc-playground";
const SOURCE_RE = /\.(c|h)$/;
const CPP_RE = /\.(cpp|cc|cxx|C|hpp|hh|hxx)$/;

// ---------------------------------------------------------------------------------------------
// Settings kept between visits (the files themselves are kept by the vfs).

const settings = Object.assign(
    { flags: "-std=c17", stdin: "", example: "hello", active: "main.c", examplesOpen: true, hot: false, pristine: "", offline: false },
    (() => { try { return JSON.parse(localStorage.getItem(SETTINGS_KEY)) || {}; } catch { return {}; } })(),
);
const saveSettings = () => { try { localStorage.setItem(SETTINGS_KEY, JSON.stringify(settings)); } catch { /* storage blocked */ } };

/** A short hash of the project files, to tell whether the user changed an example. */
function filesHash(files) {
    let h = 2166136261;
    const s = JSON.stringify(Object.entries(files).sort());
    for (let i = 0; i < s.length; i++) h = Math.imul(h ^ s.charCodeAt(i), 16777619);
    return (h >>> 0).toString(16);
}

const vfs = new wasmicc_vfs();
const currentFiles = () => Object.fromEntries(vfs.listFiles().map((f) => [f, vfs.readFile(f)]));
const isDirty = () => vfs.listFiles().length > 0 && filesHash(currentFiles()) !== settings.pristine;

// ---------------------------------------------------------------------------------------------
// wasmicc: the compiler. Created once and reused for every compile. With no options it loads
// wasmicc.wasm and packs/manifest.json from next to wasmicc_embed.mjs (here ../wasmicc/).
// useWorker compiles in a Web Worker, so a large file does not freeze the page.

let compiler = null;
const compilerReady = (async () => {
    const t0 = performance.now();
    compiler = await wasmiccCreateCompiler({ useWorker: true });
    return performance.now() - t0;
})();

/** Compiles every .c file of the project; returns the compiler's result plus the time taken. */
async function compileProject() {
    await compilerReady;
    // wasmicc: the compiler reads files from this map instead of the disk. Paths are absolute;
    // the project lives under /project so that #include "util.h" finds its neighbours.
    const files = vfs.toVirtualFilesMap("/project");
    const sources = vfs.listFiles().filter((f) => f.endsWith(".c")).map((f) => `/project/${f}`);
    const flags = settings.flags.trim().split(/\s+/).filter(Boolean);
    if (flags.some((f, i) => /^-std=(c|gnu)\+\+/.test(f) || (f === "-x" && flags[i + 1] === "c++") || f === "-xc++")) {
        const message = "C++ is not available in the playground; wasmicc++ is experimental and command-line only";
        return { ok: false, wasm: null, ms: 0, stderr: `wasmicc: error: ${message}\n`, diags: [{ severity: "error", file: "", line: 0, col: 0, message }] };
    }
    const args = [...flags, "-I", "/project", ...sources, "-o", "/out.wasm"];
    const t0 = performance.now();
    // wasmicc: compile() returns { ok, rc, wasm, diags, stderr }. If a source includes a power
    // pack header (wasm_simd.h, wasm_gpu.h, webgpu.h) the pack is fetched first, once.
    const res = sources.length
        ? await compiler.compile({ files, args })
        : { ok: false, wasm: null, diags: [], stderr: "wasmicc: error: the project has no .c files\n" };
    return { ...res, ms: performance.now() - t0 };
}

// ---------------------------------------------------------------------------------------------
// Running programs.

let stopCurrent = () => {};

/**
 * Runs a compiled program. Programs that draw (wasm_gfx.h, wasm_gpu.h, webgpu.h) run on the page
 * so they can use the canvas; all others run in a Worker, so Stop can end an endless loop.
 */
async function runProgram(wasmBytes, out) {
    stopCurrent();
    const mod = await WebAssembly.compile(wasmBytes);
    const imports = new Set(WebAssembly.Module.imports(mod).map((i) => i.module));
    const draws = imports.has("wasmicc_gfx") || imports.has("wasmicc_gpu") || imports.has("wasmicc_webgpu");
    const wantMemory = /(^|\s)-g(?!0)\S*/.test(settings.flags);
    showTab("canvas", draws);
    showTab("memory", wantMemory);
    return draws ? runOnPage(mod, imports, out, wantMemory) : runInWorker(wasmBytes, out, wantMemory);
}

function runInWorker(wasmBytes, out, wantMemory) {
    return new Promise((resolve) => {
        const worker = new Worker(new URL("./runner.worker.mjs", import.meta.url), { type: "module" });
        let finished = false;
        const finish = (result) => {
            if (finished) return;
            finished = true;
            worker.terminate();
            stopCurrent = () => {};
            resolve(result);
        };
        stopCurrent = () => finish({ status: null, stopped: true });
        out.running(stopCurrent);
        worker.onmessage = ({ data }) => {
            if (data.type === "stdout" || data.type === "stderr") out.write(data.text, data.type);
            else if (data.type === "exit") finish({ status: data.status, ms: data.ms, memory: data.memory, sp: data.sp });
            else if (data.type === "trap") finish({ status: null, trap: data.message, ms: data.ms, memory: data.memory, sp: data.sp });
        };
        worker.onerror = (e) => finish({ status: null, trap: e.message || "the runner failed to start" });
        // wasmicc: the program's stdin is the text of the stdin box, read from the start.
        worker.postMessage({ wasm: wasmBytes, stdin: settings.stdin, wantMemory });
    });
}

async function runOnPage(mod, imports, out, wantMemory) {
    // A fresh canvas per run: a canvas that has given out a 2D context cannot give a WebGPU one.
    const canvas = document.createElement("canvas");
    canvas.id = "canvas";
    canvas.width = 320;
    canvas.height = 240;
    canvas.tabIndex = 0;
    $("canvas-slot").replaceChildren(canvas);
    selectTab("canvas");

    // wasmicc: the host provides the imports a program uses: stdout, stdin, clocks, storage,
    // the 2D canvas of wasm_gfx.h and keyboard/pointer input.
    const host = wasmiccCreateHost({
        stdin: settings.stdin,
        canvas: imports.has("wasmicc_gfx") ? canvas : null,
        onStdout: (t) => out.write(t, "stdout"),
        onStderr: (t) => out.write(t, "stderr"),
    });
    const importObject = host.importObject;
    let instance = null;
    // wasmicc: the GPU libraries have their own hosts, loaded only when a program needs them.
    if (imports.has("wasmicc_gpu")) {
        const { wasmiccCreateGpuHost } = await import("../wasmicc/wasmicc_gpu.mjs");
        const gpu = wasmiccCreateGpuHost({
            canvas, getMemory: () => instance?.exports.memory, getTable: () => instance?.exports.__indirect_function_table,
            onStderr: (t) => out.write(t, "stderr"),
        });
        await gpu.init();
        importObject.wasmicc_gpu = gpu.imports;
    }
    if (imports.has("wasmicc_webgpu")) {
        const { wasmiccCreateWebGpuHost } = await import("../wasmicc/wasmicc_webgpu.mjs");
        const wgpu = wasmiccCreateWebGpuHost({
            canvas, resolveCanvas: (sel) => document.querySelector(sel),
            getMemory: () => instance?.exports.memory, getTable: () => instance?.exports.__indirect_function_table,
        });
        importObject.wasmicc_webgpu = wgpu.imports;
    }
    const detachInput = wasmiccAttachInput(canvas, host);

    const t0 = performance.now();
    let status;
    try {
        instance = await WebAssembly.instantiate(mod, importObject);
        host.bindMemory(instance.exports.memory);
        // wasmicc: runMain calls main, runs atexit handlers and flushes stdout; exit() inside
        // the program ends it with that status.
        status = runMain(instance);
    } catch (err) {
        detachInput();
        return { status: null, trap: String(err?.message || err), ms: performance.now() - t0, ...memorySnapshot(instance, wantMemory) };
    }
    const ms = performance.now() - t0;

    // wasmicc: a program that called sys_on_frame(fn) keeps running after main returns;
    // startFrameLoop calls fn once per animation frame until it stops.
    if (host.getFrameCallbackIndex() <= 0) {
        detachInput();
        return { status, ms, ...memorySnapshot(instance, wantMemory) };
    }
    const loop = startFrameLoop(instance, host);
    stopCurrent = () => loop.stop();
    out.running(stopCurrent);
    const result = await loop.done;
    stopCurrent = () => {};
    detachInput();
    if (result.error) return { status: null, trap: String(result.error.message || result.error), ms, ...memorySnapshot(instance, wantMemory) };
    return { status: result.stopped ? null : result.status, stopped: result.stopped, ms, ...memorySnapshot(instance, wantMemory) };
}

function memorySnapshot(instance, wantMemory) {
    const ex = instance?.exports;
    if (!wantMemory || !ex?.memory) return {};
    return { memory: new Uint8Array(ex.memory.buffer.slice(0)), sp: ex.__stack_pointer ? ex.__stack_pointer.value >>> 0 : -1 };
}

// ---------------------------------------------------------------------------------------------
// The page: editor, files, examples, tabs, output and the status bar.

const editor = createEditor($("editor"), {
    onChange: (text) => {
        vfs.writeFile(settings.active, text);
        scheduleHotReload();
    },
    onMarkerClick: (line) => {
        const d = lastDiags.find((x) => x.file === settings.active && x.line === line);
        if (d) selectTab("diags");
    },
});

const langOf = (name) => (SOURCE_RE.test(name) ? "c" : "text");

function openFile(name) {
    settings.active = name;
    saveSettings();
    editor.setValue(vfs.readFile(name) ?? "", langOf(name));
    editor.setMarkers(markersFor(name));
    renderFiles();
}

function renderFiles() {
    const list = $("file-list");
    list.replaceChildren(...vfs.listFiles().map((name) => {
        const item = document.createElement("div");
        item.className = "item file" + (name === settings.active ? " active" : "");
        const open = document.createElement("button");
        open.type = "button";
        open.textContent = name;
        open.title = name;
        open.onclick = () => openFile(name);
        item.append(open);
        if (vfs.listFiles().length > 1) {
            const del = document.createElement("button");
            del.type = "button";
            del.className = "del";
            del.textContent = "×";
            del.setAttribute("aria-label", `Delete ${name}`);
            del.onclick = async () => {
                if (!confirm(`Delete ${name}?`)) return;
                await vfs.deleteFile(name);
                if (settings.active === name) settings.active = vfs.listFiles().find((f) => f.endsWith(".c")) || vfs.listFiles()[0];
                openFile(settings.active);
            };
            item.append(del);
        }
        return item;
    }));
}

function renderExamples() {
    const list = $("examples-list");
    list.hidden = !settings.examplesOpen;
    $("btn-examples").setAttribute("aria-expanded", String(settings.examplesOpen));
    list.replaceChildren(...EXAMPLES.map((ex) => {
        const item = document.createElement("div");
        item.className = "item" + (ex.id === settings.example ? " active" : "");
        const b = document.createElement("button");
        b.type = "button";
        b.textContent = ex.title;
        b.onclick = () => loadExample(ex.id);
        item.append(b);
        return item;
    }));
}

/** Replaces the project with an example's files, flags and stdin. */
async function loadExample(id, { force = false } = {}) {
    const ex = EXAMPLES.find((e) => e.id === id);
    if (!ex) return;
    if (!force && isDirty() && !confirm(`Replace the files in your project with the "${ex.title}" example?`)) return;
    const files = { ...ex.files };
    for (const [name, url] of Object.entries(ex.fetch || {})) {
        setStatus([`loading ${name}…`]);
        const resp = await fetch(new URL(url, import.meta.url));
        if (!resp.ok) { setStatus([`could not load ${name} (${resp.status})`]); return; }
        files[name] = await resp.text();
    }
    stopCurrent();
    await vfs.clear();
    for (const [name, text] of Object.entries(files)) await vfs.writeFile(name, text);
    Object.assign(settings, { example: id, flags: ex.flags, stdin: ex.stdin || "", pristine: filesHash(files) });
    $("flags").value = settings.flags;
    $("stdin").value = settings.stdin;
    showDiagnostics([]);
    renderExamples();
    openFile("main.c");
    setStatus(["ready"]);
}

// Tabs
const TABS = ["output", "diags", "canvas", "memory"];
function selectTab(name) {
    for (const t of TABS) {
        $(`tab-${t}`).setAttribute("aria-selected", String(t === name));
        $(`panel-${t}`).hidden = t !== name;
    }
}
function showTab(name, visible) {
    $(`tab-${name}`).hidden = !visible;
    if (!visible && $(`tab-${name}`).getAttribute("aria-selected") === "true") selectTab("output");
}
for (const t of TABS) $(`tab-${t}`).onclick = () => selectTab(t);

// Diagnostics: shown in their tab and as markers in the editor gutter.
let lastDiags = [];
const shortPath = (p) => (p || "").replace(/^\/project\//, "");
function markersFor(name) {
    return lastDiags.filter((d) => d.file === name).map((d) => ({ line: d.line, severity: d.severity, message: d.message }));
}
function showDiagnostics(diags) {
    lastDiags = diags.map((d) => ({ ...d, file: shortPath(d.file) }));
    $("tab-diags").textContent = `Diagnostics (${lastDiags.length})`;
    $("diags-empty").hidden = lastDiags.length > 0;
    $("diags").replaceChildren(...lastDiags.map((d) => {
        const li = document.createElement("li");
        const b = document.createElement("button");
        b.type = "button";
        b.innerHTML = `<span class="sev"></span> <span class="where"></span><br><span class="msg"></span>${d.fix ? '<br><span class="fix"></span>' : ""}`;
        b.querySelector(".sev").textContent = d.severity;
        b.querySelector(".where").textContent = `${d.file || "(command line)"}${d.line ? `:${d.line}:${d.col}` : ""}`;
        b.querySelector(".msg").textContent = d.message;
        if (d.fix) b.querySelector(".fix").textContent = `fix: ${d.fix}`;
        b.onclick = () => {
            if (!d.file || !vfs.readFile(d.file)) return;
            if (d.file !== settings.active) openFile(d.file);
            editor.goTo(d.line, d.col);
        };
        li.append(b);
        return li;
    }));
    editor.setMarkers(markersFor(settings.active));
}

// Output: program text, then one status line.
function createOutput() {
    const pre = $("output");
    const status = $("output-status");
    pre.replaceChildren();
    status.textContent = "";
    $("btn-stop").hidden = true;
    let timer = 0;
    return {
        write(text, stream) {
            const last = pre.lastChild;
            if (last && last.dataset.stream === stream) last.textContent += text;
            else {
                const span = document.createElement("span");
                span.dataset.stream = stream;
                if (stream === "stderr") span.className = "stderr";
                span.textContent = text;
                pre.append(span);
            }
        },
        running(stop) {
            // Shown only if the program is still running a moment later, so quick runs do not flicker.
            timer = setTimeout(() => {
                status.textContent = "running…";
                const btn = $("btn-stop");
                btn.hidden = false;
                btn.onclick = stop;
            }, 250);
        },
        done(text) {
            clearTimeout(timer);
            status.textContent = text;
            $("btn-stop").hidden = true;
        },
    };
}

function setStatus(items, right) {
    $("status").replaceChildren(...items.map((t) => Object.assign(document.createElement("span"), { textContent: t })));
    if (right !== undefined) $("status-right").textContent = right;
}
const kb = (n) => (n < 1024 ? `${n} B` : `${(n / 1024).toFixed(1)} KB`);

// Run: compile, show diagnostics, run, show the result.
let running = false, rerun = false, lastWasm = null;
async function run() {
    if (running) { rerun = true; stopCurrent(); return; }
    running = true;
    $("btn-run").setAttribute("aria-busy", "true");
    try {
        do {
            rerun = false;
            await runOnce();
        } while (rerun);
    } finally {
        running = false;
        $("btn-run").removeAttribute("aria-busy");
    }
}

async function runOnce() {
    const out = createOutput();
    setStatus(["compiling…"]);
    const res = await compileProject();
    showDiagnostics(res.diags || []);
    const compileItem = `compile ${Math.round(res.ms)} ms`;
    if (!res.ok) {
        lastWasm = null;
        const errors = lastDiags.filter((d) => d.severity === "error").length;
        if (!lastDiags.length && res.stderr) out.write(res.stderr, "stderr");
        out.done(errors ? `compile failed: ${errors} error${errors === 1 ? "" : "s"}` : "compile failed");
        showTab("canvas", false);
        showTab("memory", false);
        selectTab(lastDiags.length ? "diags" : "output");
        setStatus([compileItem, "compile failed"]);
        return;
    }
    lastWasm = res.wasm;
    selectTab("output");
    setStatus([compileItem, `out.wasm ${kb(res.wasm.length)}`, "running"]);
    const r = await runProgram(res.wasm, out);
    const runItem = `run ${r.ms !== undefined ? Math.round(r.ms) : "—"} ms`;
    const exitItem = r.trap ? "trapped" : r.stopped ? "stopped" : `exit ${r.status}`;
    out.done(r.trap ? `trapped: ${r.trap}` : r.stopped ? "stopped" : `exited with code ${r.status}`);
    if (r.memory) renderMemoryView($("memory"), { bytes: r.memory, sp: r.sp });
    setStatus([compileItem, runItem, `out.wasm ${kb(res.wasm.length)}`, exitItem]);
}

// Hot reload: recompile and rerun a moment after the last edit.
let hotTimer = 0;
function scheduleHotReload() {
    if (!settings.hot) return;
    clearTimeout(hotTimer);
    hotTimer = setTimeout(run, 400);
}
function renderHot() {
    $("btn-hot").textContent = `Hot reload: ${settings.hot ? "on" : "off"}`;
    $("btn-hot").setAttribute("aria-pressed", String(settings.hot));
}

// Export as HTML: one file that runs the last program when opened from disk.
async function exportHtml() {
    if (!lastWasm) {
        const res = await compileProject();
        showDiagnostics(res.diags || []);
        if (!res.ok) { selectTab("diags"); setStatus(["compile failed"]); return; }
        lastWasm = res.wasm;
    }
    const imports = new Set(WebAssembly.Module.imports(new WebAssembly.Module(lastWasm)).map((i) => i.module));
    const unsupported = ["wasmicc_gpu", "wasmicc_webgpu", "wasmicc_js"].filter((m) => imports.has(m));
    if (unsupported.length) {
        setStatus([`export supports the C library and wasm_gfx.h; this program uses ${unsupported.join(", ")}`]);
        return;
    }
    const title = EXAMPLES.find((e) => e.id === settings.example && !isDirty())?.title || "wasmicc program";
    // wasmicc: exportStandaloneHtml inlines the program and a small host into one file.
    const html = exportStandaloneHtml({ title, wasmBytes: lastWasm, stdin: settings.stdin });
    const a = document.createElement("a");
    a.href = URL.createObjectURL(new Blob([html], { type: "text/html" }));
    a.download = "program.html";
    a.click();
    setTimeout(() => URL.revokeObjectURL(a.href), 1000);
    setStatus([`exported program.html (${kb(html.length)})`]);
}

// Work offline: the service worker caches the page, the compiler and every pack.
async function goOffline() {
    const btn = $("btn-offline");
    if (!("serviceWorker" in navigator)) { setStatus(["this browser has no service workers"]); return; }
    btn.disabled = true;
    btn.textContent = "Saving…";
    const reg = await navigator.serviceWorker.ready;
    const result = await new Promise((resolve) => {
        const chan = new MessageChannel();
        chan.port1.onmessage = (e) => resolve(e.data);
        reg.active.postMessage({ type: "CACHE_ALL" }, [chan.port2]);
    });
    if (result.ok) {
        settings.offline = true;
        saveSettings();
        btn.textContent = "Offline ready";
        setStatus([`saved ${result.count} files for offline use`]);
    } else {
        btn.disabled = false;
        btn.textContent = "Work offline";
        setStatus([`could not save for offline use: ${result.error}`]);
    }
}

async function newFile() {
    const name = prompt("New file name (.c or .h):", "util.h");
    if (!name) return;
    const clean = vfs.normalize(name);
    if (CPP_RE.test(clean)) { setStatus(["the playground is C only; wasmicc++ is experimental and command-line only"]); return; }
    if (!SOURCE_RE.test(clean)) { setStatus(["file names must end in .c or .h"]); return; }
    if (vfs.readFile(clean) !== null) { openFile(clean); return; }
    await vfs.writeFile(clean, clean.endsWith(".h") ? "" : "#include <stdio.h>\n");
    openFile(clean);
}

async function openFolder() {
    if (typeof window.showDirectoryPicker !== "function") { setStatus(["opening a folder needs a Chromium-based browser"]); return; }
    let dir;
    try { dir = await window.showDirectoryPicker(); } catch { return; }
    if (isDirty() && !confirm("Replace the files in your project with the folder's .c and .h files?")) return;
    await vfs.clear();
    const n = await vfs.importDirectoryHandle(dir, (p) => SOURCE_RE.test(p));
    if (!n) await vfs.writeFile("main.c", "");
    settings.example = "";
    settings.pristine = filesHash(currentFiles());
    renderExamples();
    openFile(vfs.listFiles().includes("main.c") ? "main.c" : vfs.listFiles()[0]);
    setStatus([`opened ${n} file${n === 1 ? "" : "s"} from ${dir.name}`]);
}

// ---------------------------------------------------------------------------------------------
// Start-up.

async function boot() {
    $("flags").value = settings.flags;
    $("stdin").value = settings.stdin;
    $("flags").addEventListener("input", (e) => { settings.flags = e.target.value; saveSettings(); });
    $("stdin").addEventListener("input", (e) => { settings.stdin = e.target.value; saveSettings(); scheduleHotReload(); });
    $("btn-run").onclick = run;
    $("btn-export").onclick = exportHtml;
    $("btn-offline").onclick = goOffline;
    $("btn-new-file").onclick = newFile;
    $("btn-open-dir").onclick = openFolder;
    $("btn-examples").onclick = () => { settings.examplesOpen = !settings.examplesOpen; saveSettings(); renderExamples(); };
    $("btn-hot").onclick = () => { settings.hot = !settings.hot; saveSettings(); renderHot(); if (settings.hot) run(); };
    document.addEventListener("keydown", (e) => {
        if (e.key === "Enter" && (e.ctrlKey || e.metaKey)) { e.preventDefault(); run(); }
    });
    renderHot();
    if (settings.offline) { $("btn-offline").textContent = "Offline ready"; $("btn-offline").disabled = true; }

    await vfs.init();
    if (vfs.listFiles().length === 0) await loadExample(settings.example || "hello", { force: true });
    else {
        renderExamples();
        openFile(vfs.readFile(settings.active) !== null ? settings.active : vfs.listFiles()[0]);
    }

    if ("serviceWorker" in navigator) {
        navigator.serviceWorker.register("sw.js").catch((err) => console.warn("service worker:", err));
    }
    try {
        const ms = await compilerReady;
        setStatus([`compiler ready in ${Math.round(ms)} ms`, "press Ctrl+Enter to run"], vfs.backend === "opfs" ? "files saved in this browser" : "files kept in memory");
    } catch (err) {
        setStatus([`the compiler failed to load: ${err.message}`]);
    }
    document.documentElement.dataset.ready = "1";
}

boot();
