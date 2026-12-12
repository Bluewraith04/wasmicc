import fs from "node:fs";
import path from "node:path";
import { spawnSync } from "node:child_process";

function createEmbedHelpers(instance) {
    const exp = instance.exports;
    const enc = new TextEncoder();
    const dec = new TextDecoder();

    const writeCString = (str) => {
        const bytes = enc.encode(str);
        const ptr = exp.wasmicc_alloc(bytes.length + 1);
        const mem = new Uint8Array(exp.memory.buffer, ptr, bytes.length + 1);
        mem.set(bytes);
        mem[bytes.length] = 0;
        return ptr;
    };

    const addFile = (vfsPath, content) => {
        const bytes = typeof content === "string" ? enc.encode(content) : content;
        const pPtr = writeCString(vfsPath);
        const dPtr = exp.wasmicc_alloc(bytes.length > 0 ? bytes.length : 1);
        if (bytes.length > 0) {
            new Uint8Array(exp.memory.buffer, dPtr, bytes.length).set(bytes);
        }
        const rc = exp.wasmicc_vfs_add(pPtr, dPtr, bytes.length);
        exp.wasmicc_free(pPtr);
        exp.wasmicc_free(dPtr);
        if (rc !== 0) {
            throw new Error(`wasmicc_vfs_add failed for ${vfsPath}`);
        }
    };

    const runCompile = (args) => {
        const parts = args.map((a) => enc.encode(a));
        const total = parts.reduce((acc, p) => acc + p.length + 1, 0);
        const ptr = exp.wasmicc_alloc(total > 0 ? total : 1);
        const buf = new Uint8Array(exp.memory.buffer, ptr, total);
        let off = 0;
        for (const p of parts) {
            buf.set(p, off);
            off += p.length;
            buf[off++] = 0;
        }
        const rc = exp.compile(ptr, total);
        exp.wasmicc_free(ptr);
        const outLen = exp.wasmicc_output_len();
        const outPtr = exp.wasmicc_output_ptr();
        const outBytes = outLen > 0
            ? new Uint8Array(exp.memory.buffer.slice(outPtr, outPtr + outLen))
            : new Uint8Array(0);
        const diagLen = exp.wasmicc_diag_json_len();
        const diagPtr = exp.wasmicc_diag_json_ptr();
        const diags = JSON.parse(dec.decode(new Uint8Array(exp.memory.buffer, diagPtr, diagLen)));
        const errLen = exp.wasmicc_stderr_len();
        const errPtr = exp.wasmicc_stderr_ptr();
        const stderr = errLen > 0
            ? dec.decode(new Uint8Array(exp.memory.buffer, errPtr, errLen))
            : "";
        return { rc, outBytes, diags, stderr };
    };

    return { addFile, runCompile, reset: () => exp.wasmicc_reset(), exp };
}

export async function runEmbedTests({ WASMICC, OUT_DIR, FEATURES, fail }) {
    const wasmPath = path.join(process.cwd(), "build", "wasmicc.wasm");
    if (!fs.existsSync(wasmPath)) {
        fail(`embed_tests: missing ${wasmPath}`);
        return;
    }

    const modBytes = fs.readFileSync(wasmPath);
    const mod = await WebAssembly.compile(modBytes);

    // 1. FR-EMB-04: strict import minimization (0 imports)
    const imports = WebAssembly.Module.imports(mod);
    if (imports.length !== 0) {
        fail(`FR-EMB-04: expected 0 imports in wasmicc.wasm, got ${JSON.stringify(imports)}`);
    }

    const instance = await WebAssembly.instantiate(mod, {});
    const { addFile, runCompile, reset, exp } = createEmbedHelpers(instance);
    const outDir = path.join(OUT_DIR, "embed_tests");
    fs.mkdirSync(outDir, { recursive: true });

    // 2. FR-EMB-01: basic compile() with virtual files
    reset();
    addFile("helper.h", "#define SCALE 7\nstatic int mul_scale(int x) { return x * SCALE; }\n");
    addFile("main.c", "#include <wasmicc.h>\n#include \"helper.h\"\nWASMICC_EXPORT(\"calc\") int calc(int v) { return mul_scale(v) + 3; }\n");
    const r1 = runCompile(["main.c", "-o", "out.wasm"]);
    if (r1.rc !== 0 || r1.outBytes.length === 0) {
        fail(`FR-EMB-01: basic compile() failed (rc=${r1.rc}):\n${r1.stderr}`);
    } else {
        const p1 = path.join(outDir, "basic.wasm");
        fs.writeFileSync(p1, r1.outBytes);
        const val1 = spawnSync("wasm-tools", ["validate", `--features=${FEATURES}`, p1], { encoding: "utf8" });
        if (val1.status !== 0) {
            fail(`FR-EMB-01: wasm-tools validate failed:\n${val1.stderr}`);
        } else {
            const { instance: prog1 } = await WebAssembly.instantiate(r1.outBytes, {});
            if (prog1.exports.calc(6) !== 45) {
                fail(`FR-EMB-01: calc(6) expected 45, got ${prog1.exports.calc(6)}`);
            }
        }
    }

    // 3. FR-EMB-02: structured diagnostics (error + fix + warning)
    reset();
    addFile("bad.c", "int f(void) {\n    int x = 1\n    return x;\n}\n");
    const rErr = runCompile(["bad.c", "-o", "bad.wasm"]);
    if (rErr.rc === 0 || rErr.diags.length === 0) {
        fail("FR-EMB-02: expected non-zero rc and structured diagnostics for bad.c");
    } else {
        const d0 = rErr.diags[0];
        if (d0.severity !== "error" || d0.file !== "bad.c" || d0.line < 2 || d0.col < 1 || !d0.message || d0.fix == null) {
            fail(`FR-EMB-02: unexpected error diag shape: ${JSON.stringify(d0)}`);
        }
    }

    reset();
    addFile("warn.c", "#include <wasmicc.h>\nWASMICC_EXPORT(\"w\") int w(void) { int u; return u; }\n");
    const rWarn = runCompile(["warn.c", "-o", "warn.wasm"]);
    if (rWarn.rc !== 0 || !rWarn.diags.some((d) => d.severity === "warning" && d.file === "warn.c")) {
        fail(`FR-EMB-02: expected warning diag for warn.c, got ${JSON.stringify(rWarn.diags)}`);
    }

    // 4. FR-DRV-06: byte-identical output between native CLI and wasmicc.wasm
    const paritySrc = [
        "#include <wasmicc.h>",
        "#ifndef BONUS",
        "#define BONUS 1",
        "#endif",
        "static int acc = 10;",
        "WASMICC_EXPORT(\"step\")",
        "int step(int n) {",
        "    int s = acc;",
        "    for (int i = 0; i < n; i++) s += (i * 3) + BONUS;",
        "    acc = s;",
        "    return s;",
        "}",
    ].join("\n") + "\n";
    const nativeC = path.join(outDir, "parity.c");
    const nativeW = path.join(outDir, "parity_native.wasm");
    fs.writeFileSync(nativeC, paritySrc, "utf8");
    const natRes = spawnSync(WASMICC, ["-O2", "-DBONUS=5", nativeC, "-o", nativeW], { encoding: "utf8" });
    if (natRes.status !== 0) {
        fail(`FR-DRV-06: native compile failed:\n${natRes.stderr}`);
    } else {
        reset();
        addFile("parity.c", paritySrc);
        const embRes = runCompile(["-O2", "-DBONUS=5", "parity.c", "-o", "parity.wasm"]);
        if (embRes.rc !== 0) {
            fail(`FR-DRV-06: embed compile failed:\n${embRes.stderr}`);
        } else {
            const natBytes = fs.readFileSync(nativeW);
            if (Buffer.compare(natBytes, Buffer.from(embRes.outBytes)) !== 0) {
                fail(`FR-DRV-06: native (${natBytes.length} B) != embed (${embRes.outBytes.length} B)`);
            }
        }
    }

    // 5. LIB-LAY-01..07 & LIB-REQ-04: /wasmicc/include, /wasmicc/lib, /wasmicc/lib/index, -I precedence, --sysroot
    const objAC = path.join(outDir, "foo_a.c");
    const objBC = path.join(outDir, "foo_b.c");
    const objAO = path.join(outDir, "libfoo_a.o");
    const objBO = path.join(outDir, "libfoo_b.o");
    fs.writeFileSync(objAC, "int foo_a(int x) { return x + 10; }\n", "utf8");
    fs.writeFileSync(objBC, "int foo_b(int x) { return x * 2; }\n", "utf8");
    spawnSync(WASMICC, ["-c", objAC, "-o", objAO], { encoding: "utf8" });
    spawnSync(WASMICC, ["-c", objBC, "-o", objBO], { encoding: "utf8" });

    reset();
    addFile("/wasmicc/include/vtest.h", "#define VTEST_BASE 100\nint foo_a(int x);\nint foo_b(int x);\n");
    addFile("/wasmicc/lib/libfoo_a.o", fs.readFileSync(objAO));
    addFile("/wasmicc/lib/libfoo_b.o", fs.readFileSync(objBO));
    addFile("/wasmicc/lib/index", "# pack index\nfoo: libfoo_a.o libfoo_b.o\n");
    addFile("use_sys.c", "#include <wasmicc.h>\n#include <vtest.h>\nWASMICC_EXPORT(\"run\") int run(int x) { return VTEST_BASE + foo_a(x) + foo_b(x); }\n");
    const rSys = runCompile(["use_sys.c", "-lfoo", "-o", "use_sys.wasm"]);
    if (rSys.rc !== 0) {
        fail(`LIB-LAY: /wasmicc default sysroot + index failed:\n${rSys.stderr}`);
    } else {
        const { instance: pSys } = await WebAssembly.instantiate(rSys.outBytes, {});
        if (pSys.exports.run(5) !== 125) {
            fail(`LIB-LAY: run(5) expected 125, got ${pSys.exports.run(5)}`);
        }
    }

    // User -I takes precedence over /wasmicc/include
    addFile("/custom/inc/vtest.h", "#define VTEST_BASE 200\nint foo_a(int x);\nint foo_b(int x);\n");
    const rPrec = runCompile(["-I", "/custom/inc", "use_sys.c", "-lfoo", "-o", "prec.wasm"]);
    if (rPrec.rc !== 0) {
        fail(`LIB-LAY: -I precedence compile failed:\n${rPrec.stderr}`);
    } else {
        const { instance: pPrec } = await WebAssembly.instantiate(rPrec.outBytes, {});
        if (pPrec.exports.run(5) !== 225) {
            fail(`LIB-LAY: -I precedence run(5) expected 225, got ${pPrec.exports.run(5)}`);
        }
    }

    // --sysroot overrides /wasmicc
    addFile("/alt/include/vtest.h", "#define VTEST_BASE 300\nint foo_a(int x);\nint foo_b(int x);\n");
    addFile("/alt/lib/libfoo.o", fs.readFileSync(objAO));
    addFile("use_alt.c", "#include <wasmicc.h>\n#include <vtest.h>\nWASMICC_EXPORT(\"run\") int run(int x) { return VTEST_BASE + foo_a(x); }\n");
    const rAlt = runCompile(["--sysroot=/alt", "use_alt.c", "-lfoo", "-o", "alt.wasm"]);
    if (rAlt.rc !== 0) {
        fail(`LIB-REQ-04: --sysroot=/alt compile failed:\n${rAlt.stderr}`);
    } else {
        const { instance: pAlt } = await WebAssembly.instantiate(rAlt.outBytes, {});
        if (pAlt.exports.run(5) !== 315) {
            fail(`LIB-REQ-04: --sysroot run(5) expected 315, got ${pAlt.exports.run(5)}`);
        }
    }

    // 6. FR-EMB-05: 1,000 consecutive compiles grow linear memory by <= 10%
    reset();
    const leakSrc = "#include <wasmicc.h>\nWASMICC_EXPORT(\"f\") int f(int a, int b) { int s = 0; for (int i = 0; i < b; i++) s += a + i; return s; }\n";
    let memAfterWarmup = 0;
    for (let i = 1; i <= 1000; i++) {
        addFile("leak.c", leakSrc);
        const r = runCompile(["leak.c", "-o", "leak.wasm"]);
        if (r.rc !== 0) {
            fail(`FR-EMB-05: compile #${i} failed:\n${r.stderr}`);
            break;
        }
        if (i === 10) {
            memAfterWarmup = exp.memory.buffer.byteLength;
        }
    }
    const memFinal = exp.memory.buffer.byteLength;
    const growthRatio = memAfterWarmup > 0 ? (memFinal - memAfterWarmup) / memAfterWarmup : 0;
    console.log(`[embed] 1000-compile memory: warmup=${memAfterWarmup} B, final=${memFinal} B, growth=${(growthRatio * 100).toFixed(2)}%`);
    if (growthRatio > 0.10) {
        fail(`FR-EMB-05: memory grew by ${(growthRatio * 100).toFixed(2)}% (> 10%)`);
    }
}
