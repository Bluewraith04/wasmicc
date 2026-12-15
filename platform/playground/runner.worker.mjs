// Runs a compiled program off the main thread, so the page stays responsive and Stop works even
// when the program never returns. Programs that draw get the page's canvas as an OffscreenCanvas.
//
// Messages in:  { type: "run", wasm, stdin, wantMemory, canvas }   canvas is an OffscreenCanvas or null
//               { type: "input", args }                            a keyboard/pointer event for wasm_input.h
//               { type: "stop" }                                   ends a frame loop
// Messages out: stdout, stderr, resize { w, h }, frames (a frame loop started),
//               exit { status, stopped?, ms, memory?, sp? }, trap { message, ms, memory?, sp? }
import { wasmiccCreateHost, runMain, startFrameLoop } from "../wasmicc/wasmicc_host.mjs";

const OUTPUT_LIMIT = 1 << 20; // stop forwarding output after 1 MiB so the page stays responsive

let host = null;
let loop = null;

self.onmessage = ({ data }) => {
    if (data.type === "run") run(data);
    else if (data.type === "input") host?.pushEvent(...data.args);
    else if (data.type === "stop") loop?.stop();
};

async function run({ wasm, stdin, wantMemory, canvas }) {
    let sent = 0;
    const forward = (stream) => (text) => {
        if (sent > OUTPUT_LIMIT) return;
        sent += text.length;
        self.postMessage({ type: stream, text: sent > OUTPUT_LIMIT ? text + "\n[output truncated at 1 MiB]\n" : text });
    };
    const t0 = performance.now();
    let instance = null;
    try {
        const mod = await WebAssembly.compile(wasm);
        const imports = new Set(WebAssembly.Module.imports(mod).map((i) => i.module));

        // wasmicc: the host provides the imports a program uses: stdout, stdin, clocks, storage,
        // the 2D canvas of wasm_gfx.h and keyboard/pointer input.
        host = wasmiccCreateHost({
            stdin,
            canvas: imports.has("wasmicc_gfx") ? canvas : null,
            onStdout: forward("stdout"),
            onStderr: forward("stderr"),
            onResize: (w, h) => self.postMessage({ type: "resize", w, h }),
        });
        const importObject = host.importObject;
        const getMemory = () => instance?.exports.memory;
        const getTable = () => instance?.exports.__indirect_function_table;
        // wasmicc: the GPU libraries have their own hosts, loaded only when a program needs them.
        if (imports.has("wasmicc_gpu")) {
            const { wasmiccCreateGpuHost } = await import("../wasmicc/wasmicc_gpu.mjs");
            const gpu = wasmiccCreateGpuHost({ canvas, getMemory, getTable, onStderr: forward("stderr") });
            await gpu.init();
            importObject.wasmicc_gpu = gpu.imports;
        }
        if (imports.has("wasmicc_webgpu")) {
            const { wasmiccCreateWebGpuHost } = await import("../wasmicc/wasmicc_webgpu.mjs");
            // There is no document in a worker; every selector names the one canvas.
            const wgpu = wasmiccCreateWebGpuHost({ canvas, resolveCanvas: () => canvas, getMemory, getTable });
            importObject.wasmicc_webgpu = wgpu.imports;
        }

        instance = await WebAssembly.instantiate(mod, importObject);
        host.bindMemory(instance.exports.memory);
        // wasmicc: runMain calls main, runs atexit handlers and flushes stdout; exit() inside
        // the program ends it with that status.
        const status = runMain(instance);
        const ms = performance.now() - t0;

        // wasmicc: a program that called sys_on_frame(fn) keeps running after main returns;
        // startFrameLoop calls fn once per animation frame until it stops.
        if (host.getFrameCallbackIndex() <= 0) {
            self.postMessage({ type: "exit", status, ms, ...snapshot(instance, wantMemory) });
            return;
        }
        loop = startFrameLoop(instance, host);
        self.postMessage({ type: "frames" });
        const result = await loop.done;
        if (result.error) {
            self.postMessage({ type: "trap", message: String(result.error.message || result.error), ms, ...snapshot(instance, wantMemory) });
        } else {
            self.postMessage({ type: "exit", status: result.stopped ? null : result.status, stopped: result.stopped, ms, ...snapshot(instance, wantMemory) });
        }
    } catch (err) {
        self.postMessage({ type: "trap", message: String(err?.message || err), ms: performance.now() - t0, ...snapshot(instance, wantMemory) });
    }
}

/** Copies memory and the stack pointer for the Memory tab. */
function snapshot(instance, wantMemory) {
    const ex = instance?.exports;
    if (!wantMemory || !ex?.memory) return {};
    return { memory: new Uint8Array(ex.memory.buffer.slice(0)), sp: ex.__stack_pointer ? ex.__stack_pointer.value >>> 0 : -1 };
}
