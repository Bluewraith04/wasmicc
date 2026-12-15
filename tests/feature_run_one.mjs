// Runs one compiled test program in its own process and prints {stdout, rc, error} as JSON.
// Usage: node tests/feature_run_one.mjs ours|wasi <module.wasm> <dir>
import fs from "node:fs";
import path from "node:path";
import { WASI } from "node:wasi";
import { wasmiccCreateHost, runMain } from "../platform/host_abi/wasmicc_host.mjs";

const [mode, wasmPath, dir] = process.argv.slice(2);

/** Runs a wasmicc-built module on the wasmicc host. */
async function runOurs() {
    let out = "";
    const host = wasmiccCreateHost({ onStdout: (t) => { out += t; }, onStderr: () => {} });
    try {
        const { instance } = await WebAssembly.instantiate(fs.readFileSync(wasmPath), host.importObject);
        if (instance.exports.memory) host.bindMemory(instance.exports.memory);
        if (typeof instance.exports.main !== "function") return { stdout: out, rc: null, error: "no main export" };
        const rc = runMain(instance);
        return { stdout: out, rc };
    } catch (err) {
        return { stdout: out, rc: null, error: `trap: ${err.message}` };
    }
}

/** Runs a wasm32-wasi module with stdout captured to a file. */
async function runWasi() {
    const outFile = path.join(dir, "ref_stdout.txt");
    const outFd = fs.openSync(outFile, "w");
    const errFd = fs.openSync(path.join(dir, "ref_stderr.txt"), "w");
    let rc = null;
    let error = null;
    try {
        const wasi = new WASI({ version: "preview1", args: ["main"], env: {}, stdout: outFd, stderr: errFd, returnOnExit: true });
        const instance = await WebAssembly.instantiate(await WebAssembly.compile(fs.readFileSync(wasmPath)), wasi.getImportObject());
        rc = wasi.start(instance);
    } catch (err) {
        error = `trap: ${err.message}`;
    } finally {
        fs.closeSync(outFd);
        fs.closeSync(errFd);
    }
    return { stdout: fs.readFileSync(outFile, "utf8"), rc, error };
}

const res = mode === "wasi" ? await runWasi() : await runOurs();
process.stdout.write(JSON.stringify(res));
