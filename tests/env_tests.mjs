import fs from "node:fs";
import path from "node:path";
import zlib from "node:zlib";
import { spawnSync } from "node:child_process";
import {
    createJsMemoryHelpers,
    createWasmiccHost,
    validateModuleImports,
} from "../platform/host_abi/wasmicc_host.mjs";

export async function runEnvTests({ WASMICC, OUT_DIR, FEATURES, fail }) {
    const ROOT = process.cwd();
    const envDir = path.join(ROOT, "runtime", "env");
    const coreInc = path.join(ROOT, "core", "headers");
    const outDir = path.join(OUT_DIR, "env_tests");
    fs.mkdirSync(outDir, { recursive: true });

    // 1. LIB-ENV-01, LIB-ENV-09, LIB-NFR-SIZE-02: exact 6 headers, zero .c/.o, <= 8 KB gz
    const expectedHeaders = [
        "wasm_mem.h",
        "wasm_gfx.h",
        "wasm_input.h",
        "wasm_audio.h",
        "wasm_sys.h",
        "wasm_js.h",
    ].sort();
    const actualFiles = fs.readdirSync(envDir).sort();
    if (JSON.stringify(actualFiles) !== JSON.stringify(expectedHeaders)) {
        fail(`LIB-ENV-01: runtime/env contents mismatch: ${JSON.stringify(actualFiles)}`);
    }
    const combinedEnv = Buffer.concat(
        expectedHeaders.map((f) => fs.readFileSync(path.join(envDir, f)))
    );
    const gzEnv = zlib.gzipSync(combinedEnv, { level: 9 });
    console.log(`[env] pack gzipped size: ${(gzEnv.length / 1024).toFixed(2)} KB (LIB-NFR-SIZE-02 limit <= 8 KB)`);
    if (gzEnv.length > 8 * 1024) {
        fail(`LIB-NFR-SIZE-02: env pack gz=${gzEnv.length} B > 8192 B`);
    }

    // 2. LIB-ENV-09: unused env headers add 0 imports and 0 bytes
    const baseC = path.join(outDir, "unused_base.c");
    const incC = path.join(outDir, "unused_inc.c");
    const baseW = path.join(outDir, "unused_base.wasm");
    const incW = path.join(outDir, "unused_inc.wasm");
    fs.writeFileSync(
        baseC,
        "#include <wasmicc.h>\nWASMICC_EXPORT(\"add\") int add(int a, int b) { return a + b; }\n",
        "utf8"
    );
    fs.writeFileSync(
        incC,
        "#include <wasmicc.h>\n#include <wasm_mem.h>\n#include <wasm_gfx.h>\n#include <wasm_input.h>\n#include <wasm_audio.h>\n#include <wasm_sys.h>\n#include <wasm_js.h>\nWASMICC_EXPORT(\"add\") int add(int a, int b) { return a + b; }\n",
        "utf8"
    );
    const rb = spawnSync(WASMICC, ["-I", coreInc, baseC, "-o", baseW], { encoding: "utf8" });
    const ri = spawnSync(WASMICC, ["-I", coreInc, "-I", envDir, incC, "-o", incW], { encoding: "utf8" });
    if (rb.status !== 0 || ri.status !== 0) {
        fail(`LIB-ENV-09 compile failed:\n${rb.stderr}\n${ri.stderr}`);
    } else {
        const bBytes = fs.readFileSync(baseW);
        const iBytes = fs.readFileSync(incW);
        const modInc = await WebAssembly.compile(iBytes);
        if (WebAssembly.Module.imports(modInc).length !== 0) {
            fail(`LIB-ENV-09: unused env headers added imports: ${JSON.stringify(WebAssembly.Module.imports(modInc))}`);
        }
        if (Buffer.compare(bBytes, iBytes) !== 0) {
            fail(`LIB-ENV-09: unused env headers changed output (${bBytes.length} B vs ${iBytes.length} B)`);
        }
    }

    // 3. LIB-UC6: env headers work identically on wasmicc and zig cc --target=wasm32-freestanding
    const appC = path.join(outDir, "env_app.c");
    const appW = path.join(outDir, "env_app_wasmicc.wasm");
    const appZ = path.join(outDir, "env_app_zig.wasm");
    fs.writeFileSync(
        appC,
        `#include <wasmicc.h>
#include <wasm_mem.h>
#include <wasm_gfx.h>
#include <wasm_input.h>
#include <wasm_audio.h>
#include <wasm_sys.h>

WASMICC_EXPORT("run")
int run(void) {
    if (wasm_mem_pages() == 0u) return 1;
    if (wasm_mem_heap_base() == 0u) return 2;
    if (gfx_init(32, 32) != 0) return 3;
    gfx_clear(wasm_rgba(10, 20, 30, 255));
    gfx_fill_circle(16, 16, 5, wasm_rgba(255, 0, 0, 255));
    if (gfx_width() != 32 || gfx_height() != 32) return 4;
    if (audio_init(WASM_AUDIO_SAMPLE_RATE, WASM_AUDIO_CHANNELS_STEREO, 64) != 0) return 5;
    if (audio_sample_rate() != WASM_AUDIO_SAMPLE_RATE) return 6;
    if (sys_abi_version() != WASM_SYS_ABI_VERSION) return 7;
    (void)input_key_down(WASM_KEY_SPACE);
    return 42;
}
`,
        "utf8"
    );
    const rw = spawnSync(WASMICC, ["-I", coreInc, "-I", envDir, appC, "-o", appW], { encoding: "utf8" });
    const rz = spawnSync(
        "zig",
        [
            "cc", "--target=wasm32-freestanding",
            "-mcpu=mvp+sign_ext+bulk_memory+mutable_globals+nontrapping_fptoint",
            "-Wall", "-Wextra", "-fno-sanitize=undefined", "-nostdlib", "-Wl,--no-entry", "-Wl,--export=run",
            "-I", coreInc, "-I", envDir, appC, "-o", appZ,
        ],
        { encoding: "utf8" }
    );
    if (rw.status !== 0 || rz.status !== 0) {
        fail(`LIB-UC6 env_app compile failed:\nwasmicc: ${rw.stderr}\nzig: ${rz.stderr}`);
    } else {
        for (const [label, wp] of [["wasmicc", appW], ["zig", appZ]]) {
            const val = spawnSync("wasm-tools", ["validate", `--features=${FEATURES}`, wp], { encoding: "utf8" });
            if (val.status !== 0) {
                fail(`LIB-UC6 ${label} validate failed:\n${val.stderr}`);
                continue;
            }
            const mod = await WebAssembly.compile(fs.readFileSync(wp));
            validateModuleImports(mod, { allowJs: false, extensions: [] });
            const host = createWasmiccHost();
            const inst = await WebAssembly.instantiate(mod, host.importObject);
            host.bindMemory(inst.exports.memory);
            const got = inst.exports.run();
            if (got !== 42) {
                fail(`LIB-UC6 ${label} run() expected 42, got ${got}`);
            }
        }
    }

    // 4. LIB-UC9 & LIB-ENV-11..16: wasm_js.h import/export + UTF-8 helpers + native refusal
    const jsC = path.join(outDir, "js_interop.c");
    const jsW = path.join(outDir, "js_interop.wasm");
    fs.writeFileSync(
        jsC,
        `#include <wasmicc.h>
#include <wasm_js.h>

WASM_JS_IMPORT(int, js_upper_sum, (const char *ptr, int len));

WASM_JS_EXPORT(greet)
int greet(void) {
    const char *msg = "hello";
    return js_upper_sum(msg, (int)wasm_js_str_len(msg));
}
`,
        "utf8"
    );
    const rj = spawnSync(WASMICC, ["-I", coreInc, "-I", envDir, jsC, "-o", jsW], { encoding: "utf8" });
    if (rj.status !== 0) {
        fail(`LIB-UC9 js_interop compile failed:\n${rj.stderr}`);
    } else {
        const mod = await WebAssembly.compile(fs.readFileSync(jsW));
        validateModuleImports(mod, { allowJs: true });
        let memHelpers = null;
        let seenText = "";
        const host = createWasmiccHost({
            jsImports: {
                js_upper_sum(ptr, len) {
                    seenText = memHelpers.readUtf8(ptr, len);
                    return seenText.length * 10;
                },
            },
        });
        const inst = await WebAssembly.instantiate(mod, host.importObject);
        host.bindMemory(inst.exports.memory);
        memHelpers = createJsMemoryHelpers(inst.exports.memory);
        const got = inst.exports.greet();
        if (seenText !== "hello" || got !== 50) {
            fail(`LIB-UC9 wasm_js interop mismatch: text=${JSON.stringify(seenText)} got=${got}`);
        }

        // Native runner must refuse wasm_js.h module clearly (LIB-ENV-16)
        const runner = path.join(ROOT, "platform", "host_abi", "wasmicc_run.mjs");
        const runRefuse = spawnSync("node", [runner, jsW], { encoding: "utf8" });
        if (runRefuse.status === 0 || !runRefuse.stderr.includes("wasmicc_js")) {
            fail(`LIB-ENV-16 expected wasmicc_run refusal naming wasmicc_js, got: ${runRefuse.stderr}`);
        }
    }
}
