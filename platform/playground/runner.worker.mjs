// Runs a compiled program off the main thread, so a program that never ends can be stopped with
// worker.terminate(). Used for programs that do not draw; drawing needs the page's canvas.
import { wasmiccCreateHost, runMain } from "../wasmicc/wasmicc_host.mjs";

const OUTPUT_LIMIT = 1 << 20; // stop forwarding output after 1 MiB so the page stays responsive

self.onmessage = async ({ data }) => {
    const { wasm, stdin, wantMemory } = data;
    let sent = 0;
    const forward = (stream) => (text) => {
        if (sent > OUTPUT_LIMIT) return;
        sent += text.length;
        self.postMessage({ type: stream, text: sent > OUTPUT_LIMIT ? text + "\n[output truncated at 1 MiB]\n" : text });
    };
    const host = wasmiccCreateHost({ stdin, onStdout: forward("stdout"), onStderr: forward("stderr") });
    const t0 = performance.now();
    let instance = null;
    try {
        instance = (await WebAssembly.instantiate(wasm, host.importObject)).instance;
        host.bindMemory(instance.exports.memory);
        const status = runMain(instance);
        self.postMessage({ type: "exit", status, ms: performance.now() - t0, ...snapshot(instance, wantMemory) });
    } catch (err) {
        self.postMessage({ type: "trap", message: String(err?.message || err), ms: performance.now() - t0, ...snapshot(instance, wantMemory) });
    }
};

/** Copies memory and the stack pointer for the Memory tab. */
function snapshot(instance, wantMemory) {
    const ex = instance?.exports;
    if (!wantMemory || !ex?.memory) return {};
    return { memory: new Uint8Array(ex.memory.buffer.slice(0)), sp: ex.__stack_pointer ? ex.__stack_pointer.value >>> 0 : -1 };
}
