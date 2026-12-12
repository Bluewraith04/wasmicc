import fs from "node:fs";
import path from "node:path";
import { spawnSync } from "node:child_process";
import { CPP_CORPUS, CPP_NONGOAL_CORPUS } from "./cpp_corpus.mjs";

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

    // 3. CP 5.2 corpus: cpp_01 .. cpp_08
    const cp52 = CPP_CORPUS.slice(0, 8);
    for (const tc of cp52) {
        const cPath = path.join(outDir, `${tc.name}.cpp`);
        const wPath = path.join(outDir, `${tc.name}.wasm`);
        const zPath = path.join(outDir, `${tc.name}_zig.wasm`);
        fs.writeFileSync(cPath, tc.code, "utf8");

        const rw = spawnSync(WASMICCPP, [cPath, "-o", wPath], { encoding: "utf8" });
        if (rw.status !== 0) {
            fail(`cpp ${tc.name} compile failed:\n${rw.stderr}`);
            continue;
        }
        const vw = spawnSync("wasm-tools", ["validate", `--features=${FEATURES}`, wPath], { encoding: "utf8" });
        if (vw.status !== 0) {
            fail(`cpp ${tc.name} validate failed:\n${vw.stderr}`);
            continue;
        }
        const { instance: iw } = await WebAssembly.instantiate(fs.readFileSync(wPath), {});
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
        const rz = spawnSync(
            "zig",
            [
                "c++", "--target=wasm32-freestanding",
                "-mcpu=mvp+sign_ext+bulk_memory+mutable_globals+nontrapping_fptoint",
                "-fno-exceptions", "-fno-rtti", "-fno-sanitize=undefined",
                "-nostdlib", "-Wl,--no-entry", `-Wl,--export=${tc.entry}`,
                zSrcPath, "-o", zPath,
            ],
            { encoding: "utf8" }
        );
        if (rz.status !== 0) {
            fail(`cpp ${tc.name} zig c++ failed:\n${rz.stderr}`);
            continue;
        }
        const { instance: iz } = await WebAssembly.instantiate(fs.readFileSync(zPath), {});
        const gotZ = iz.exports[tc.entry]();
        if (gotW !== gotZ) {
            fail(`cpp ${tc.name} parity mismatch: wasmicc++=${gotW} zig++=${gotZ}`);
        }
    }
}
