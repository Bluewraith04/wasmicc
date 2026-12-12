import fs from "node:fs";
import path from "node:path";
import zlib from "node:zlib";

const ROOT = process.cwd();

function walkFiles(dir, exts, out = []) {
    if (!fs.existsSync(dir)) return out;
    for (const ent of fs.readdirSync(dir, { withFileTypes: true })) {
        const full = path.join(dir, ent.name);
        if (ent.isDirectory()) {
            walkFiles(full, exts, out);
        } else if (ent.isFile() && exts.some((e) => ent.name.endsWith(e))) {
            out.push(full);
        }
    }
    return out;
}

export async function runGuardrailChecks({ fail }) {
    // 1. FR-NAME-03: Only 'wasmicc' (all lower) and 'WASMICC' (all upper)
    const nameCheckDirs = ["core", "subprojects", "cli", "platform", "runtime", "scripts"];
    const nameFiles = [path.join(ROOT, "xmake.lua")];
    for (const d of nameCheckDirs) {
        walkFiles(path.join(ROOT, d), [".c", ".h", ".mjs", ".lua"], nameFiles);
    }
    const nameRe = /wasm[-_ ]?icc/gi;
    for (const f of nameFiles) {
        const txt = fs.readFileSync(f, "utf8");
        let m;
        while ((m = nameRe.exec(txt)) !== null) {
            if (m[0] !== "wasmicc" && m[0] !== "WASMICC") {
                fail(`FR-NAME-03: invalid casing/separator '${m[0]}' in ${path.relative(ROOT, f)}`);
                break;
            }
        }
    }

    // 2. CON-04: No <stdio.h> in core/, subprojects/, platform/embed/, runtime/env/
    const noStdioFiles = [];
    for (const d of ["core", "subprojects", "platform/embed", "runtime/env"]) {
        walkFiles(path.join(ROOT, d), [".c", ".h"], noStdioFiles);
    }
    for (const f of noStdioFiles) {
        const txt = fs.readFileSync(f, "utf8");
        if (/#include\s*<stdio\.h>/.test(txt)) {
            fail(`CON-04: forbidden <stdio.h> include in ${path.relative(ROOT, f)}`);
        }
    }

    // 3. FR-SEP-02 & FR-SEP-03: Zero C++ concepts/symbols in core/ and subprojects/c/
    const cOnlyFiles = [];
    for (const d of ["core", "subprojects/c"]) {
        walkFiles(path.join(ROOT, d), [".c", ".h"], cOnlyFiles);
    }
    for (const f of cOnlyFiles) {
        const txt = fs.readFileSync(f, "utf8");
        if (/#include\s*["<].*(subprojects\/cpp|cpp_frontend|cpp_parser|cpp_lower)/.test(txt)) {
            fail(`FR-SEP-02: C++ header include in ${path.relative(ROOT, f)}`);
        }
        if (/\b(wasmicc_cpp_frontend|cpp_frontend)\b/.test(txt)) {
            fail(`FR-SEP-03: C++ symbol reference in ${path.relative(ROOT, f)}`);
        }
    }

    // 4. FR-SEP-07 & FR-SEP-03: C-only wasmicc.wasm must have 0 C++ exports and meet size budgets
    const wasmPath = path.join(ROOT, "build", "wasmicc.wasm");
    if (fs.existsSync(wasmPath)) {
        const bytes = fs.readFileSync(wasmPath);
        const gz = zlib.gzipSync(bytes, { level: 9 }).length;
        if (bytes.length > 350 * 1024 || gz > 120 * 1024) {
            fail(`FR-SEP-07: C-only wasmicc.wasm size budget exceeded (raw=${bytes.length}, gz=${gz})`);
        }
        const mod = await WebAssembly.compile(bytes);
        for (const exp of WebAssembly.Module.exports(mod)) {
            if (exp.name.toLowerCase().includes("cpp")) {
                fail(`FR-SEP-03: unexpected C++ export '${exp.name}' in C-only wasmicc.wasm`);
            }
        }
    }
}

const isMain = process.argv[1] && path.resolve(process.argv[1]) === path.resolve(new URL(import.meta.url).pathname.replace(/^\/([A-Za-z]:)/, "$1"));
if (isMain) {
    let failures = 0;
    await runGuardrailChecks({
        fail: (msg) => {
            failures++;
            console.error("FAIL:", msg);
        },
    });
    if (failures > 0) process.exit(1);
    console.log("[check_guardrails] ALL PASSED (FR-NAME-03, CON-04, FR-SEP-02, FR-SEP-03, FR-SEP-07)");
}
