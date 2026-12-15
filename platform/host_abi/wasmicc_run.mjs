#!/usr/bin/env node
import fs from "node:fs";
import path from "node:path";
import { wasmiccCreateHost, validateModuleImports, runMain } from "./wasmicc_host.mjs";

function parseArgs(argv) {
    let kvPath = ".wasmicc_kv.json";
    let entry = "main";
    let wasmPath = null;
    for (const arg of argv) {
        if (arg.startsWith("--kv=")) {
            kvPath = arg.slice(5);
        } else if (arg.startsWith("--entry=")) {
            entry = arg.slice(8);
        } else if (!arg.startsWith("-")) {
            wasmPath = arg;
        }
    }
    return { kvPath, entry, wasmPath };
}

function loadDiskKv(kvPath) {
    const map = new Map();
    if (fs.existsSync(kvPath)) {
        try {
            const obj = JSON.parse(fs.readFileSync(kvPath, "utf8"));
            for (const [k, b64] of Object.entries(obj)) {
                map.set(k, new Uint8Array(Buffer.from(b64, "base64")));
            }
        } catch {
            // Ignore corrupt KV file
        }
    }
    return {
        get(key) {
            return map.has(key) ? map.get(key) : null;
        },
        set(key, bytes) {
            map.set(key, new Uint8Array(bytes));
            saveDiskKv(kvPath, map);
        },
        del(key) {
            map.delete(key);
            saveDiskKv(kvPath, map);
        },
    };
}

function saveDiskKv(kvPath, map) {
    const out = {};
    for (const [k, v] of map.entries()) {
        out[k] = Buffer.from(v).toString("base64");
    }
    fs.mkdirSync(path.dirname(path.resolve(kvPath)), { recursive: true });
    fs.writeFileSync(kvPath, JSON.stringify(out), "utf8");
}

async function main() {
    const { kvPath, entry, wasmPath } = parseArgs(process.argv.slice(2));
    if (!wasmPath) {
        console.error("usage: wasmicc_run [--kv=<path>] [--entry=<fn>] <module.wasm>");
        process.exit(1);
    }
    const bytes = fs.readFileSync(wasmPath);
    const mod = await WebAssembly.compile(bytes);
    try {
        validateModuleImports(mod, { allowJs: false, extensions: [] });
    } catch (err) {
        console.error(`wasmicc_run: error: ${err.message}`);
        process.exit(1);
    }

    // Programs that read stdin get all of it up front (until end of input), so a terminal needs Ctrl+D.
    const readsStdin = WebAssembly.Module.imports(mod).some((i) => i.module === "env" && i.name === "wasmicc_read_fd");
    const host = wasmiccCreateHost({
        stdin: readsStdin ? fs.readFileSync(0) : undefined,
        kvStore: loadDiskKv(kvPath),
        onStdout: (s) => process.stdout.write(s),
        onStderr: (s) => process.stderr.write(s),
    });

    const instance = await WebAssembly.instantiate(mod, host.importObject);
    if (instance.exports.memory instanceof WebAssembly.Memory) {
        host.bindMemory(instance.exports.memory);
    }

    if (entry === "main" && typeof instance.exports.main === "function") {
        process.exit(runMain(instance));
    }
    const fn = instance.exports[entry] || instance.exports._start;
    if (typeof fn !== "function") {
        console.error(`wasmicc_run: error: missing entry function '${entry}'`);
        process.exit(1);
    }
    const rc = fn();
    process.exit(typeof rc === "number" ? (rc | 0) : 0);
}

main().catch((err) => {
    console.error(`wasmicc_run: error: ${err && err.message ? err.message : String(err)}`);
    process.exit(1);
});
