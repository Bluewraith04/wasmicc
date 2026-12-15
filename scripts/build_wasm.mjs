import fs from "node:fs";
import path from "node:path";
import zlib from "node:zlib";
import { spawnSync } from "node:child_process";

const ROOT = process.cwd();
const OUT_WASM = path.join(ROOT, "build", "wasmicc.wasm");
const FEATURES = "mvp,sign-extension,saturating-float-to-int,bulk-memory,mutable-global";
const WASM_OPT_FLAGS = [
    "-Oz",
    "--enable-sign-ext",
    "--enable-bulk-memory",
    "--enable-mutable-globals",
    "--enable-nontrapping-float-to-int",
];

function runWasmOpt(wasmPath) {
    const optCheck = spawnSync("wasm-opt", ["--version"], { encoding: "utf8" });
    if (optCheck.status !== 0) return false;
    const tmpOpt = `${wasmPath}.opt.wasm`;
    const optRes = spawnSync("wasm-opt", [...WASM_OPT_FLAGS, wasmPath, "-o", tmpOpt], { encoding: "utf8" });
    if (optRes.status !== 0) {
        throw new Error(`wasm-opt failed on ${wasmPath}:\n${optRes.stderr || optRes.stdout}`);
    }
    fs.renameSync(tmpOpt, wasmPath);
    return true;
}

function collectCFiles(dir) {
    const out = [];
    for (const ent of fs.readdirSync(dir, { withFileTypes: true })) {
        const full = path.join(dir, ent.name);
        if (ent.isDirectory()) {
            out.push(...collectCFiles(full));
        } else if (ent.isFile() && ent.name.endsWith(".c")) {
            out.push(full);
        }
    }
    return out;
}

export function buildWasmCompiler() {
    fs.mkdirSync(path.dirname(OUT_WASM), { recursive: true });
    const sources = [
        ...collectCFiles(path.join(ROOT, "core")),
        ...collectCFiles(path.join(ROOT, "subprojects", "c")),
        ...collectCFiles(path.join(ROOT, "runtime", "libc", "src")),
        path.join(ROOT, "platform", "embed", "wasm_embed.c"),
    ];

    const args = [
        "cc",
        "--target=wasm32-freestanding",
        "-mcpu=mvp+sign_ext+bulk_memory+mutable_globals+nontrapping_fptoint",
        "-std=c99",
        "-DWASMICC_LIBC_EMBEDDED=1",
        "-Oz",
        "-fno-sanitize=undefined",
        "-nostdlib",
        "-Wl,--no-entry",
        "-ffunction-sections",
        "-fdata-sections",
        "-Wl,--gc-sections",
        "-Wl,--strip-all",
        `-I${path.join(ROOT, "core")}`,
        `-I${path.join(ROOT, "core", "headers")}`,
        `-I${path.join(ROOT, "subprojects", "c")}`,
        `-I${path.join(ROOT, "runtime", "libc", "include")}`,
        ...sources,
        "-o",
        OUT_WASM,
    ];

    const res = spawnSync("zig", args, { encoding: "utf8" });
    if (res.status !== 0) {
        throw new Error(`zig cc build_wasm failed:\n${res.stderr}`);
    }

    const usedWasmOpt = runWasmOpt(OUT_WASM);

    const val = spawnSync("wasm-tools", ["validate", `--features=${FEATURES}`, OUT_WASM], { encoding: "utf8" });
    if (val.status !== 0) {
        throw new Error(`wasm-tools validate failed:\n${val.stderr}`);
    }

    const rawBytes = fs.readFileSync(OUT_WASM);
    const gzBytes = zlib.gzipSync(rawBytes, { level: 9 });
    return {
        path: OUT_WASM,
        rawBytes: rawBytes.length,
        gzBytes: gzBytes.length,
        usedWasmOpt,
    };
}

export function buildWasmCppCompiler() {
    const outCpp = path.join(ROOT, "build", "wasmicc++.wasm");
    fs.mkdirSync(path.dirname(outCpp), { recursive: true });
    const sources = [
        ...collectCFiles(path.join(ROOT, "core")),
        ...collectCFiles(path.join(ROOT, "subprojects", "c")),
        ...collectCFiles(path.join(ROOT, "subprojects", "cpp")),
        ...collectCFiles(path.join(ROOT, "runtime", "libc", "src")),
        path.join(ROOT, "platform", "embed", "wasm_embed.c"),
    ];
    const args = [
        "cc",
        "--target=wasm32-freestanding",
        "-mcpu=mvp+sign_ext+bulk_memory+mutable_globals+nontrapping_fptoint",
        "-std=c99",
        "-DWASMICC_LIBC_EMBEDDED=1",
        "-Oz",
        "-DWASMICC_WITH_CPP=1",
        "-fno-sanitize=undefined",
        "-nostdlib",
        "-Wl,--no-entry",
        "-ffunction-sections",
        "-fdata-sections",
        "-Wl,--gc-sections",
        "-Wl,--strip-all",
        `-I${path.join(ROOT, "core")}`,
        `-I${path.join(ROOT, "core", "headers")}`,
        `-I${path.join(ROOT, "subprojects", "c")}`,
        `-I${path.join(ROOT, "subprojects", "cpp")}`,
        `-I${path.join(ROOT, "runtime", "libc", "include")}`,
        ...sources,
        "-o",
        outCpp,
    ];
    const res = spawnSync("zig", args, { encoding: "utf8" });
    if (res.status !== 0) {
        throw new Error(`zig cc buildWasmCppCompiler failed:\n${res.stderr}`);
    }
    const usedWasmOpt = runWasmOpt(outCpp);
    const val = spawnSync("wasm-tools", ["validate", `--features=${FEATURES}`, outCpp], { encoding: "utf8" });
    if (val.status !== 0) {
        throw new Error(`wasm-tools validate wasmicc++.wasm failed:\n${val.stderr}`);
    }
    const rawBytes = fs.readFileSync(outCpp);
    const gzBytes = zlib.gzipSync(rawBytes, { level: 9 });
    return { path: outCpp, rawBytes: rawBytes.length, gzBytes: gzBytes.length, usedWasmOpt };
}

const isMain = process.argv[1] && path.resolve(process.argv[1]) === path.resolve(new URL(import.meta.url).pathname.replace(/^\/([A-Za-z]:)/, "$1"));
if (isMain) {
    const info = buildWasmCompiler();
    const rawKB = (info.rawBytes / 1024).toFixed(2);
    const gzKB = (info.gzBytes / 1024).toFixed(2);
    console.log(`[build_wasm] ${info.path}: raw=${info.rawBytes} B (${rawKB} KB, limit <= 350 KB), gz=${info.gzBytes} B (${gzKB} KB, limit <= 120 KB), wasm-opt=${info.usedWasmOpt}`);
    if (info.rawBytes > 350 * 1024 || info.gzBytes > 120 * 1024) {
        console.error("[build_wasm] FAILED size budget");
        process.exit(1);
    }
}
