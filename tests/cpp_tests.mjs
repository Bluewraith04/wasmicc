import fs from "node:fs";
import path from "node:path";
import { spawnSync } from "node:child_process";
import { CPP_CORPUS, CPP_NONGOAL_CORPUS } from "./cpp_corpus.mjs";

/** Minimal libc host imports for modules that link libc. */
const STUB_IMPORTS = {
    env: {
        wasmicc_read_fd: () => 0, wasmicc_write_fd: (_fd, _ptr, len) => len,
        wasmicc_exit: (code) => { throw new Error(`exit(${code})`); },
    },
};

export async function runCppTests({ WASMICC, WASMICCPP, OUT_DIR, FEATURES, fail }) {
    const outDir = path.join(OUT_DIR, "cpp_tests");
    fs.mkdirSync(outDir, { recursive: true });

    // 1. C-only wasmicc must reject .cpp files (FR-SEP-01)
    const sepCpp = path.join(outDir, "sep_check.cpp");
    fs.writeFileSync(sepCpp, "int main() { return 0; }\n", "utf8");
    const rSep = spawnSync(WASMICC, [sepCpp, "-o", path.join(outDir, "sep.wasm")], { encoding: "utf8" });
    if (rSep.status === 0 || !rSep.stderr.includes("wasmicc++")) {
        fail(`FR-SEP-01: C-only wasmicc should reject .cpp with wasmicc++ hint, got: ${rSep.stderr}`);
    }

    // 2. Non-goal diagnostics (FR-CPP-12)
    for (const ng of CPP_NONGOAL_CORPUS) {
        const ngPath = path.join(outDir, `${ng.name}.cpp`);
        fs.writeFileSync(ngPath, ng.code, "utf8");
        const r = spawnSync(WASMICCPP, [ngPath, "-o", path.join(outDir, `${ng.name}.wasm`)], { encoding: "utf8" });
        if (r.status === 0 || !r.stderr.toLowerCase().includes(ng.expectedDiag.toLowerCase())) {
            fail(`FR-CPP-12 ${ng.name}: expected diagnostic '${ng.expectedDiag}', got status=${r.status} stderr=${r.stderr}`);
        }
    }

    // 3. CP 5.2 + CP 5.3 corpus: cpp_01 .. cpp_10 + extra CP 5.3 checks
    const cp53Extra = [
        {
            name: "cpp_53_partial_spec_ref_lambda",
            entry: "run",
            expected: 42,
            code: `
template <typename T>
struct Wrap {
    T v;
    int kind() const { return 1; }
};
template <typename T>
struct Wrap<T*> {
    T *p;
    int kind() const { return 2; }
};
extern "C" int run() {
    int x = 10;
    Wrap<int*> wp{&x};
    auto inc = [&](int d) { x += d; };
    inc(30);
    return x + wp.kind();
}
`,
        },
    ];
    const cpTests = CPP_CORPUS.concat(cp53Extra);
    const sysLibDir = path.join(process.cwd(), "build", "dist", "sysroot", "lib");
    const libcA = path.join(sysLibDir, "libc.a");
    const stlRtA = path.join(sysLibDir, "libstl_rt.a");
    for (const tc of cpTests) {
        const cPath = path.join(outDir, `${tc.name}.cpp`);
        const wPath = path.join(outDir, `${tc.name}.wasm`);
        const zPath = path.join(outDir, `${tc.name}_zig.wasm`);
        const needsLib = tc.code.includes("#include <");
        fs.writeFileSync(cPath, tc.code, "utf8");

        const sysrootDir = path.join(process.cwd(), "build", "dist", "sysroot");
        const wArgs = needsLib && fs.existsSync(libcA)
            ? [cPath, "--sysroot", sysrootDir, "-lstl_rt", "-lc", "-o", wPath]
            : [cPath, "-o", wPath];
        const rw = spawnSync(WASMICCPP, wArgs, { encoding: "utf8" });
        if (rw.status !== 0) {
            fail(`cpp ${tc.name} compile failed:\n${rw.stderr}`);
            continue;
        }
        const vw = spawnSync("wasm-tools", ["validate", `--features=${FEATURES}`, wPath], { encoding: "utf8" });
        if (vw.status !== 0) {
            fail(`cpp ${tc.name} validate failed:\n${vw.stderr}`);
            continue;
        }
        const { instance: iw } = await WebAssembly.instantiate(fs.readFileSync(wPath), STUB_IMPORTS);
        const gotW = iw.exports[tc.entry]();
        if (gotW !== tc.expected) {
            fail(`cpp ${tc.name} expected ${tc.expected}, got ${gotW}`);
            continue;
        }

        // Differential check against zig c++ -fno-exceptions -fno-rtti
        const zSrcPath = path.join(outDir, `${tc.name}_zig.cpp`);
        const zigStubs = (tc.code.includes("virtual ~") || tc.code.includes("= 0"))
            ? `\nextern "C" void __cxa_pure_virtual() {}\nvoid operator delete(void *) noexcept {}\nvoid operator delete(void *, unsigned long) noexcept {}\n`
            : "";
        fs.writeFileSync(zSrcPath, tc.code + zigStubs, "utf8");
        const zArgs = [
            "c++", "--target=wasm32-freestanding",
            "-mcpu=mvp+sign_ext+bulk_memory+mutable_globals+nontrapping_fptoint",
            "-fno-exceptions", "-fno-rtti", "-fno-sanitize=undefined",
            "-nostdlib", "-Wl,--no-entry", `-Wl,--export=${tc.entry}`,
            ...(needsLib && fs.existsSync(libcA)
                ? ["-I", path.join(process.cwd(), "lang", "cpp", "headers"), "-I", path.join(process.cwd(), "runtime", "libc", "include"), zSrcPath, stlRtA, libcA]
                : [zSrcPath]),
            "-o", zPath,
        ];
        const rz = spawnSync("zig", zArgs, { encoding: "utf8" });
        if (rz.status !== 0) {
            fail(`cpp ${tc.name} zig c++ failed:\n${rz.stderr}`);
            continue;
        }
        const { instance: iz } = await WebAssembly.instantiate(fs.readFileSync(zPath), STUB_IMPORTS);
        const gotZ = iz.exports[tc.entry]();
        if (gotW !== gotZ) {
            fail(`cpp ${tc.name} parity mismatch: wasmicc++=${gotW} zig++=${gotZ}`);
        }
    }

    // 4. CP 5.3 C++ debug records (-g): wasmicc.debug must contain class/vtable/this records
    const dbgSrc = path.join(outDir, "cpp_dbg.cpp");
    const dbgWasm = path.join(outDir, "cpp_dbg.wasm");
    fs.writeFileSync(dbgSrc, CPP_CORPUS[6].code, "utf8");
    const rDbg = spawnSync(WASMICCPP, ["-g", dbgSrc, "-o", dbgWasm], { encoding: "utf8" });
    if (rDbg.status !== 0) {
        fail(`cpp -g compile failed:\n${rDbg.stderr}`);
    } else {
        const mod = await WebAssembly.compile(fs.readFileSync(dbgWasm));
        const secs = WebAssembly.Module.customSections(mod, "wasmicc.debug");
        if (secs.length === 0) {
            fail("cpp -g missing wasmicc.debug section");
        } else {
            const txt = Buffer.from(secs[0]).toString("latin1");
            if (!txt.includes("Rect") || !txt.includes("fields=") || !txt.includes("slot0:")) {
                fail("cpp -g wasmicc.debug missing class/vtable/this records");
            }
        }
    }

    // 5. CP 5.4 Debug-mode STL bounds checks (-g traps on OOB, LIB-CPP-07/08)
    if (fs.existsSync(libcA)) {
        const oobSrc = path.join(outDir, "cpp_oob.cpp");
        const oobWasm = path.join(outDir, "cpp_oob.wasm");
        fs.writeFileSync(oobSrc, `#include <vector>\nextern "C" int run() { std::vector<int> v; v.push_back(7); return v[5]; }\n`, "utf8");
        const rOob = spawnSync(WASMICCPP, ["-g", oobSrc, "--sysroot", path.join(process.cwd(), "build", "dist", "sysroot"), "-lstl_rt", "-lc", "-o", oobWasm], { encoding: "utf8" });
        if (rOob.status !== 0) {
            fail(`cpp -g OOB compile failed:\n${rOob.stderr}`);
        } else {
            const { instance: iOob } = await WebAssembly.instantiate(fs.readFileSync(oobWasm), STUB_IMPORTS);
            let trapped = false;
            try { iOob.exports.run(); } catch { trapped = true; }
            if (!trapped) fail("cpp -g OOB vector::operator[] should trap");
        }
    }

    // 6. M5 FR-SEP-08: byte-identical C output between wasmicc and wasmicc++
    const sepC = path.join(outDir, "sep_c.c");
    const sepCW1 = path.join(outDir, "sep_c1.wasm");
    const sepCW2 = path.join(outDir, "sep_c2.wasm");
    fs.writeFileSync(sepC, "int add(int a, int b) { return a + b; }\nint main(void) { return add(20, 22); }\n", "utf8");
    const rc1 = spawnSync(WASMICC, [sepC, "-o", sepCW1], { encoding: "utf8" });
    const rc2 = spawnSync(WASMICCPP, [sepC, "-o", sepCW2], { encoding: "utf8" });
    if (rc1.status !== 0 || rc2.status !== 0 || !fs.readFileSync(sepCW1).equals(fs.readFileSync(sepCW2))) {
        fail("FR-SEP-08: wasmicc and wasmicc++ did not produce byte-identical C output");
    }
}
