import { wasmiccCreateCompiler } from "../embed/wasmicc_embed.mjs";
import { wasmiccCreateHost, runMain } from "../host_abi/wasmicc_host.mjs";
import { wasmicc_vfs } from "./vfs.mjs";
import { inspectWasmMemory, renderMemoryVisualizerSvg } from "./memvis.mjs";
import { wasmicc_hotreload_session } from "./hotreload.mjs";

const DEFAULT_HEADER = `#ifndef DEMO_UTIL_H
#define DEMO_UTIL_H
static inline int add_nums(int a, int b) { return a + b; }
#endif
`;

const DEFAULT_MAIN = `#include "util.h"
int main(void) {
    return add_nums(20, 22);
}
`;

export async function prefetchAllPacks(manifestUrl = "/packs/manifest.json") {
    if (!("serviceWorker" in navigator)) {
        return { ok: false, error: "Service Worker not supported" };
    }
    const reg = await navigator.serviceWorker.ready;
    const worker = reg.active || navigator.serviceWorker.controller;
    if (!worker) {
        return { ok: false, error: "No active Service Worker" };
    }
    return new Promise((resolve) => {
        const chan = new MessageChannel();
        chan.port1.onmessage = (e) => resolve(e.data);
        worker.postMessage({ type: "PREFETCH_ALL_PACKS", manifestUrl }, [chan.port2]);
    });
}

async function bootLab() {
    const statusEl = document.getElementById("status-text");
    const editorEl = document.getElementById("editor");
    const fileListEl = document.getElementById("file-list");
    const activeFileEl = document.getElementById("active-file-name");
    const stdoutEl = document.getElementById("stdout-log");
    const memvisEl = document.getElementById("memvis-root");
    const replayEl = document.getElementById("replay-log");

    const vfs = new wasmicc_vfs();
    await vfs.init();
    if (!vfs.readFile("util.h")) await vfs.writeFile("util.h", DEFAULT_HEADER);
    if (!vfs.readFile("main.c")) await vfs.writeFile("main.c", DEFAULT_MAIN);

    let activeFile = "main.c";
    const session = new wasmicc_hotreload_session();

    const renderFiles = () => {
        fileListEl.innerHTML = "";
        for (const name of vfs.listFiles()) {
            const btn = document.createElement("button");
            btn.textContent = name;
            btn.className = "secondary";
            btn.style.display = "block";
            btn.style.width = "100%";
            btn.style.textAlign = "left";
            btn.style.marginBottom = "4px";
            btn.onclick = () => {
                activeFile = name;
                activeFileEl.textContent = name;
                editorEl.value = vfs.readFile(name) || "";
            };
            fileListEl.appendChild(btn);
        }
        editorEl.value = vfs.readFile(activeFile) || "";
    };
    renderFiles();

    editorEl.addEventListener("input", () => {
        vfs.writeFile(activeFile, editorEl.value);
    });

    if ("serviceWorker" in navigator) {
        try {
            await navigator.serviceWorker.register("./sw.js");
            statusEl.textContent = `Ready (${vfs.backend}, SW active)`;
        } catch (err) {
            statusEl.textContent = `Ready (${vfs.backend}, SW error: ${err.message})`;
        }
    } else {
        statusEl.textContent = `Ready (${vfs.backend})`;
    }

    let compiler = null;
    const ensureCompiler = async () => {
        if (!compiler) {
            compiler = await wasmiccCreateCompiler({
                wasmUrl: "/wasmicc.wasm",
                manifestUrl: "/packs/manifest.json",
            });
        }
        return compiler;
    };

    const runCurrent = async () => {
        stdoutEl.textContent = "";
        try {
            const comp = await ensureCompiler();
            const vfiles = vfs.toVirtualFilesMap("/project");
            const src = vfs.readFile("main.c") || editorEl.value;
            const res = await comp.compile({
                files: vfiles,
                args: ["-I", "/project", "-o", "/out.wasm", "/project/main.c"],
            });
            if (!res.ok) {
                stdoutEl.textContent = `Compile error:\n${res.stderr}`;
                return;
            }
            const host = wasmiccCreateHost({
                onStdout: (txt) => { stdoutEl.textContent += txt; },
                onStderr: (txt) => { stdoutEl.textContent += txt; },
            });
            const mod = await WebAssembly.compile(res.wasm);
            const instance = await WebAssembly.instantiate(mod, host.importObject);
            if (instance.exports.memory) host.bindMemory(instance.exports.memory);
            const rc = instance.exports.main ? runMain(instance) : 0;
            stdoutEl.textContent += `\n[exit ${rc}]`;
            const snap = inspectWasmMemory(instance);
            memvisEl.innerHTML = renderMemoryVisualizerSvg(snap);
            session.attachInstance(instance, 0);
            replayEl.textContent = session.exportReplay();
        } catch (err) {
            stdoutEl.textContent = `Error: ${err.message}`;
        }
    };

    document.getElementById("btn-run").onclick = runCurrent;
    document.getElementById("btn-hotreload").onclick = runCurrent;
    document.getElementById("btn-prefetch").onclick = async () => {
        statusEl.textContent = "Downloading packs...";
        const res = await prefetchAllPacks("/packs/manifest.json");
        statusEl.textContent = res.ok
            ? `Offline ready (${res.packs.length} packs cached)`
            : `Prefetch failed: ${res.error}`;
    };
    document.getElementById("btn-new-file").onclick = async () => {
        const name = prompt("New file path:", "helper.c");
        if (name && /\.(cpp|cc|cxx|C|hpp|hh|hxx)$/.test(name)) {
            statusEl.textContent = "C++ is not available in the lab yet; wasmicc++ is experimental and command-line only.";
            return;
        }
        if (name) {
            await vfs.writeFile(name, "");
            activeFile = name;
            activeFileEl.textContent = name;
            renderFiles();
        }
    };
    document.getElementById("btn-open-dir").onclick = async () => {
        if (typeof window.showDirectoryPicker === "function") {
            const dh = await window.showDirectoryPicker();
            const n = await vfs.importDirectoryHandle(dh);
            renderFiles();
            statusEl.textContent = `Imported ${n} files`;
        }
    };
}

if (typeof document !== "undefined") {
    bootLab();
}
