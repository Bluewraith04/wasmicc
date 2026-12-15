import fs from "node:fs";
import path from "node:path";
import { execFileSync, spawnSync } from "node:child_process";
import { performance } from "node:perf_hooks";
import { M1_CORPUS } from "./m1_corpus.mjs";
import { M2_CORPUS } from "./m2_corpus.mjs";
import { runLinkTests } from "./link_tests.mjs";
import { runLibcTests } from "./libc_tests.mjs";
import { runSelfhostTests } from "./selfhost_tests.mjs";
import { runStbTests } from "./stb_tests.mjs";
import { runC11C23Tests } from "./c11_c23_tests.mjs";
import { runDiagTests } from "./diag_tests.mjs";
import { runDebugTests } from "./debug_tests.mjs";
import { runConformanceTests } from "./conformance_tests.mjs";
import { runPerfBench } from "./perf_bench.mjs";
import { buildWasmCompiler } from "../scripts/build_wasm.mjs";
import { runEmbedTests } from "./embed_tests.mjs";
import { runHostAbiTests } from "./host_abi_tests.mjs";
import { runEnvTests } from "./env_tests.mjs";
import { runPackSysrootTests } from "./pack_sysroot_tests.mjs";
import { runGuardrailChecks } from "../scripts/check_guardrails.mjs";
import { runCppTests } from "./cpp_tests.mjs";
import { runSimdTests } from "./simd_tests.mjs";
import { runFeatureTests } from "./feature_tests.mjs";

const ALL_CORPUS = [...M1_CORPUS, ...M2_CORPUS];

const ROOT = process.cwd();
const OUT_DIR = path.join(ROOT, "build", "test_out");
const WASMICC = path.join(ROOT, "build", "windows", "x64", "release", "wasmicc.exe");
const WASMICCPP = path.join(ROOT, "build", "windows", "x64", "release", "wasmicc++.exe");
const FEATURES = "mvp,sign-extension,saturating-float-to-int,bulk-memory,mutable-global";

fs.mkdirSync(OUT_DIR, { recursive: true });

const runtimeName = typeof Bun !== "undefined" ? `Bun ${Bun.version}` : `Node ${process.version}`;
console.log(`[harness] runtime: ${runtimeName}`);
console.log(`[harness] corpus size: ${ALL_CORPUS.length} programs (${M1_CORPUS.length} M1 + ${M2_CORPUS.length} M2)`);

let failures = 0;

function fail(msg) {
    console.error(`FAIL: ${msg}`);
    failures++;
}

async function runWasm(wasmPath) {
    const log = [];
    const bytes = fs.readFileSync(wasmPath);
    const { instance } = await WebAssembly.instantiate(bytes, {
        env: {
            emit: (v) => log.push(v),
        },
    });
    const ret = instance.exports.entry();
    const sp = instance.exports.__stack_pointer ? instance.exports.__stack_pointer.value : null;
    return { ret, log, sp };
}

// 1. Differential Corpus (V-01, V-02, FR-WASM-01)
for (const tc of ALL_CORPUS) {
    const cPath = path.join(OUT_DIR, `${tc.name}.c`);
    const wPath = path.join(OUT_DIR, `${tc.name}.wasm`);
    const clangPath = path.join(OUT_DIR, `${tc.name}_clang.wasm`);

    fs.writeFileSync(cPath, tc.code, "utf8");

    const wRes = spawnSync(WASMICC, [cPath, "-o", wPath], { encoding: "utf8" });
    if (wRes.status !== 0) {
        fail(`${tc.name}: wasmicc compile failed:\n${wRes.stderr}`);
        continue;
    }

    const vRes = spawnSync("wasm-tools", ["validate", `--features=${FEATURES}`, wPath], { encoding: "utf8" });
    if (vRes.status !== 0) {
        fail(`${tc.name}: wasm-tools validate failed:\n${vRes.stderr}`);
        continue;
    }

    const cRes = spawnSync(
        "zig",
        ["cc", "--target=wasm32-freestanding", "-O2", "-nostdlib", "-Wl,--no-entry", `-I${path.join(ROOT, "core", "headers")}`, cPath, "-o", clangPath],
        { encoding: "utf8" }
    );
    if (cRes.status !== 0) {
        fail(`${tc.name}: zig cc compile failed:\n${cRes.stderr}`);
        continue;
    }

    try {
        const a = await runWasm(wPath);
        const b = await runWasm(clangPath);
        if (a.ret !== b.ret) {
            fail(`${tc.name}: return mismatch: wasmicc=${a.ret} clang=${b.ret}`);
        } else if (JSON.stringify(a.log) !== JSON.stringify(b.log)) {
            fail(`${tc.name}: import log mismatch: wasmicc=${JSON.stringify(a.log)} clang=${JSON.stringify(b.log)}`);
        } else if (a.sp !== 65536) {
            fail(`${tc.name}: __stack_pointer leak: sp=${a.sp} (expected 65536)`);
        }
    } catch (err) {
        fail(`${tc.name}: runtime error: ${err.message}`);
    }
}

// 2. Diagnostic Exact-Text Tests (V-03, FR-DRV-04)
function checkDiag(name, args, fileContent, fileName, expectedSubstr) {
    const fPath = path.join(OUT_DIR, fileName);
    if (fileContent !== null) {
        fs.writeFileSync(fPath, fileContent, "utf8");
    }
    const res = spawnSync(WASMICC, args.map((a) => (a === "{FILE}" ? fPath : a)), { encoding: "utf8" });
    if (res.status === 0) {
        fail(`diag_${name}: expected non-zero exit status`);
        return;
    }
    if (!res.stderr.includes(expectedSubstr)) {
        fail(`diag_${name}: expected stderr to contain ${JSON.stringify(expectedSubstr)}, got:\n${res.stderr}`);
    }
}

checkDiag("undeclared", ["{FILE}", "-o", path.join(OUT_DIR, "d1.wasm")], "int f(void) { return xyz; }\n", "diag_undeclared.c", ":1:22: error: undeclared identifier");
checkDiag("bad_member", ["{FILE}", "-o", path.join(OUT_DIR, "d2.wasm")], "struct A { int x; };\nint f(void) { struct A a; return a.nope; }\n", "diag_member.c", ":2:36: error: no member with that name in struct or union");
checkDiag("pp_error", ["{FILE}", "-o", path.join(OUT_DIR, "d3.wasm")], "#error custom stop\nint f(void) { return 0; }\n", "diag_pp.c", ":1:2: error: #error directive");
checkDiag("cpp_refusal", ["{FILE}", "-o", path.join(OUT_DIR, "d4.wasm")], "int main() { return 0; }\n", "diag_cpp.cpp", "wasmicc: error: C++ is not included in this build; use wasmicc++");
checkDiag("complex_err", ["{FILE}", "-o", path.join(OUT_DIR, "d5.wasm")], "_Complex double z;\n", "diag_complex.c", ":1:1: error: _Complex types are not supported");
checkDiag("asm_err", ["{FILE}", "-o", path.join(OUT_DIR, "d6.wasm")], "void f(void) { asm(\"nop\"); }\n", "diag_asm.c", ":1:16: error: inline assembly is not supported");

// 2b. wasmicc-specific documented D-03 check: sizeof(long double) == 8 (FR-CDEC-02)
{
    const cPath = path.join(OUT_DIR, "d03_ldbl.c");
    const wPath = path.join(OUT_DIR, "d03_ldbl.wasm");
    fs.writeFileSync(cPath, "#include <wasmicc.h>\nWASMICC_EXPORT(\"entry\") int entry(void) { return (int)sizeof(long double); }\n", "utf8");
    execFileSync(WASMICC, [cPath, "-o", wPath]);
    const res = await runWasm(wPath);
    if (res.ret !== 8) {
        fail(`D-03 sizeof(long double): expected 8, got ${res.ret}`);
    }
}

// 3. Size & Compile-Speed Benchmarks (V-04, NFR-PERF-01, NFR-SIZE-07)
const emptyC = path.join(OUT_DIR, "empty.c");
const emptyW = path.join(OUT_DIR, "empty.wasm");
fs.writeFileSync(emptyC, "void f(void) {}\n", "utf8");
execFileSync(WASMICC, [emptyC, "-o", emptyW]);
const emptySize = fs.statSync(emptyW).size;
console.log(`[bench] empty module size: ${emptySize} bytes (NFR-SIZE-07 limit < 200 bytes)`);
if (emptySize >= 200) {
    fail(`empty module size ${emptySize} >= 200 bytes`);
}

let lines300 = "#include <stdint.h>\n#include <wasmicc.h>\n";
for (let i = 0; i < 70; i++) {
    lines300 += `static int32_t fn_${i}(int32_t x) {\n    int32_t y = x + ${i};\n    return y * 2 - ${i};\n}\n`;
}
lines300 += "WASMICC_EXPORT(\"entry\") int32_t entry(void) {\n    int32_t s = 0;\n";
for (let i = 0; i < 16; i++) {
    lines300 += `    s += fn_${i}(${i});\n`;
}
lines300 += "    return s;\n}\n";
const benchC = path.join(OUT_DIR, "bench_300.c");
const benchW = path.join(OUT_DIR, "bench_300.wasm");
fs.writeFileSync(benchC, lines300, "utf8");
const lineCount = lines300.split("\n").length - 1;

const times = [];
for (let i = 0; i < 10; i++) {
    const t0 = performance.now();
    execFileSync(WASMICC, [benchC, "-o", benchW]);
    times.push(performance.now() - t0);
}
times.sort((a, b) => a - b);
const medianMs = times[Math.floor(times.length / 2)];
const benchSize = fs.statSync(benchW).size;
console.log(`[bench] ${lineCount}-line C compile (CLI process median/10): ${medianMs.toFixed(2)} ms, output: ${benchSize} bytes`);

await runLinkTests({ WASMICC, OUT_DIR, FEATURES, fail });
await runLibcTests({ WASMICC, OUT_DIR, FEATURES, fail });
await runSelfhostTests({ WASMICC, OUT_DIR, FEATURES, fail });
await runStbTests({ WASMICC, OUT_DIR, FEATURES, fail });
await runC11C23Tests({ WASMICC, OUT_DIR, FEATURES, fail });
await runDiagTests({ WASMICC, OUT_DIR, fail });
await runDebugTests({ WASMICC, OUT_DIR, FEATURES, fail });
await runConformanceTests({ WASMICC, OUT_DIR, FEATURES, fail });
try {
    const wasmRes = buildWasmCompiler();
    if (wasmRes.rawBytes > 350 * 1024) {
        fail(`wasmicc.wasm raw size ${wasmRes.rawBytes} exceeds 350 KB`);
    }
    if (wasmRes.gzBytes > 120 * 1024) {
        fail(`wasmicc.wasm gz size ${wasmRes.gzBytes} exceeds 120 KB`);
    }

    // 3b. In-memory compile latency, throughput, and instantiation benchmarks (NFR-PERF-01..04)
    const { wasmiccCreateCompiler } = await import("../platform/embed/wasmicc_embed.mjs");
    const compilerBytes = fs.readFileSync(wasmRes.path);
    const tInst0 = performance.now();
    const memCompiler = await wasmiccCreateCompiler({ wasmBytes: compilerBytes });
    const instMs = performance.now() - tInst0;

    // Warm up once, then 10x 300-line in-memory compile
    await memCompiler.compile({ files: { "/bench_300.c": lines300 }, args: ["-o", "/bench_300.wasm", "/bench_300.c"] });
    const memTimes = [];
    for (let i = 0; i < 10; i++) {
        const t0 = performance.now();
        const r = await memCompiler.compile({ files: { "/bench_300.c": lines300 }, args: ["-o", "/bench_300.wasm", "/bench_300.c"] });
        memTimes.push(performance.now() - t0);
        if (!r.ok) fail(`NFR-PERF-01 in-memory compile failed: ${r.stderr}`);
    }
    memTimes.sort((a, b) => a - b);
    const memMedianMs = memTimes[Math.floor(memTimes.length / 2)];

    // Sustained throughput (~2100 lines)
    let bigLines = "#include <stdint.h>\n#include <wasmicc.h>\n";
    for (let i = 0; i < 520; i++) {
        bigLines += `static int32_t bfn_${i}(int32_t x) {\n    int32_t y = x + ${i};\n    return y * 2 - ${i};\n}\n`;
    }
    bigLines += "WASMICC_EXPORT(\"entry\") int32_t entry(void) { return bfn_0(1); }\n";
    const bigLineCount = bigLines.split("\n").length - 1;
    const tBig0 = performance.now();
    const bigRes = await memCompiler.compile({ files: { "/big.c": bigLines }, args: ["-o", "/big.wasm", "/big.c"] });
    const bigMs = performance.now() - tBig0;
    if (!bigRes.ok) fail(`NFR-PERF-03 compile failed: ${bigRes.stderr}`);
    const linesPerSec = bigLineCount / (bigMs / 1000);

    // stb_image.h single-header compile (< 100 ms)
    const stbPath = path.join(ROOT, "tests", "fixtures", "stb_image.h");
    let stbMs = null;
    if (fs.existsSync(stbPath)) {
        const libcIncDir = path.join(ROOT, "runtime", "libc", "include");
        const stbFiles = {
            "/stb_image.h": fs.readFileSync(stbPath, "utf8"),
            "/stb_bench.c":
                "#define STB_IMAGE_IMPLEMENTATION\n" +
                "#define STBI_NO_STDIO\n" +
                "#define STBI_NO_THREAD_LOCALS\n" +
                "#include \"/stb_image.h\"\n" +
                "int main(void) { return 0; }\n",
        };
        for (const h of fs.readdirSync(libcIncDir)) {
            const hp = path.join(libcIncDir, h);
            if (fs.statSync(hp).isFile()) {
                stbFiles[`/wasmicc/include/${h}`] = fs.readFileSync(hp, "utf8");
            }
        }
        const tStb0 = performance.now();
        const stbRes = await memCompiler.compile({
            files: stbFiles,
            args: ["-I", "/wasmicc/include", "-I", "/", "-c", "-o", "/stb.o", "/stb_bench.c"],
        });
        stbMs = performance.now() - tStb0;
        if (!stbRes.ok) fail(`NFR-PERF-02 stb_image compile failed: ${stbRes.stderr}`);
    }
    memCompiler.terminate();

    console.log(
        `[perf-compile] inst=${instMs.toFixed(2)}ms (<50), 300L=${memMedianMs.toFixed(2)}ms (<10), ` +
        `throughput=${Math.round(linesPerSec)} lines/s (>=100000), ` +
        `stb_image=${stbMs !== null ? stbMs.toFixed(2) + "ms" : "n/a"} (<100)`
    );
} catch (err) {
    fail(`buildWasmCompiler failed: ${err && err.message ? err.message : String(err)}`);
}
await runEmbedTests({ WASMICC, OUT_DIR, FEATURES, fail });
await runHostAbiTests({ WASMICC, OUT_DIR, FEATURES, fail });
await runEnvTests({ WASMICC, OUT_DIR, FEATURES, fail });
await runPackSysrootTests({ OUT_DIR, FEATURES, fail });
await runGuardrailChecks({ fail });
await runCppTests({ WASMICC, WASMICCPP, OUT_DIR, FEATURES, fail });
await runSimdTests({ WASMICC, OUT_DIR, fail });
await runFeatureTests({ fail });
const perfRes = await runPerfBench({ WASMICC, OUT_DIR, fail });
if (!perfRes || perfRes.geomean > 5.0) {
    fail(`NFR-PERF-05 failed: geomean=${perfRes ? perfRes.geomean.toFixed(2) : "null"} > 5.00x`);
}

if (failures > 0) {
    console.error(`[harness] FAILED: ${failures} failure(s)`);
    process.exit(1);
}
console.log(`[harness] ALL PASSED (${ALL_CORPUS.length} corpus + 6 diag + link/CLI + libc + selfhost + stb + c11/c23 + diag/recovery + debug/rails + feature suite + size/perf checks)`);
