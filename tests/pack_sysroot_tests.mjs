import fs from "node:fs";
import path from "node:path";
import zlib from "node:zlib";
import { spawnSync } from "node:child_process";
import { buildPacks } from "../scripts/build_packs.mjs";
import {
    wasmiccCreateCompiler,
    exportStandaloneHtml,
    verifyPack,
} from "../platform/embed/wasmicc_embed.mjs";
import { wasmiccCreateHost } from "../platform/host_abi/wasmicc_host.mjs";

export async function runPackSysrootTests({ OUT_DIR, FEATURES, fail }) {
    const ROOT = process.cwd();
    const outDir = path.join(OUT_DIR, "pack_sysroot_tests");
    fs.mkdirSync(outDir, { recursive: true });

    const info = buildPacks();
    const embedPath = path.join(ROOT, "platform", "embed", "wasmicc_embed.mjs");
    const embedGz = zlib.gzipSync(fs.readFileSync(embedPath), { level: 9 }).length;
    console.log(`[pack] wasmicc_embed.mjs gz=${(embedGz / 1024).toFixed(2)} KB (< 10 KB), base_excl_libc=${(info.baseExclLibcGz / 1024).toFixed(2)} KB (<= 16 KB)`);
    if (embedGz >= 10 * 1024) {
        fail(`NFR-SIZE-06: wasmicc_embed.mjs gz=${embedGz} >= 10240`);
    }

    const manifest = JSON.parse(fs.readFileSync(path.join(info.packsDir, "manifest.json"), "utf8"));
    const libcPack = JSON.parse(fs.readFileSync(path.join(info.packsDir, "libc.pack.json"), "utf8"));
    const envPack = JSON.parse(fs.readFileSync(path.join(info.packsDir, "env.pack.json"), "utf8"));
    const extraPack = JSON.parse(fs.readFileSync(path.join(info.packsDir, "test_extra.pack.json"), "utf8"));

    // 1. LIB-GEN-07 & LIB-DIST-09: verifyPack rejects tampered SHA-256 and version mismatch
    await verifyPack(libcPack, manifest.packs.libc);

    let shaRejected = false;
    try {
        const tampered = structuredClone(envPack);
        tampered.files["/wasmicc/include/wasm_sys.h"] = Buffer.from("/* tampered */").toString("base64");
        await verifyPack(tampered, manifest.packs.env);
    } catch {
        shaRejected = true;
    }
    if (!shaRejected) {
        fail("LIB-DIST-09: verifyPack failed to reject tampered pack");
    }

    let verRejected = false;
    try {
        const badVer = structuredClone(envPack);
        badVer.abiVersion = 999;
        await verifyPack(badVer, manifest.packs.env);
    } catch {
        verRejected = true;
    }
    if (!verRejected) {
        fail("LIB-GEN-07: verifyPack failed to reject ABI version mismatch");
    }

    // 2. Offline compile + LIB-LAY-06 unused pack check + on-demand pack (LIB-DIST-07)
    const wasmBytes = fs.readFileSync(path.join(info.distDir, "wasmicc.wasm"));
    let fetchCalls = 0;
    const offlineFetch = async (url) => {
        fetchCalls++;
        if (url.endsWith("test_extra.pack.json")) {
            return { json: async () => extraPack };
        }
        throw new Error(`unexpected fetch in offline mode: ${url}`);
    };

    const compiler = await wasmiccCreateCompiler({
        wasmBytes,
        manifest,
        packs: { libc: libcPack, env: envPack },
        fetchImpl: offlineFetch,
        useWorker: false,
    });

    const baseSrc = `#include <stdio.h>
#include <stdlib.h>
#include <wasmicc.h>
#include <wasm_sys.h>
WASMICC_EXPORT("run")
int run(void) {
    char *p = (char *)malloc(16);
    if (!p) return -1;
    p[0] = 'K';
    free(p);
    printf("offline=%d\\n", sys_abi_version());
    return 77;
}
`;
    const rBefore = await compiler.compile({
        files: { "app.c": baseSrc },
        args: ["app.c", "-lc", "-o", "app.wasm"],
    });
    if (!rBefore.ok) {
        fail(`LIB-V-07 offline base compile failed:\n${rBefore.stderr}`);
        return;
    }
    if (fetchCalls !== 0) {
        fail(`LIB-V-07 expected 0 network fetches for cached base compile, got ${fetchCalls}`);
    }

    // Load on-demand test_extra pack
    await compiler.loadPack("test_extra");
    if (fetchCalls !== 1 || !compiler.hasPack("test_extra")) {
        fail("LIB-DIST-07 failed to fetch & mount on-demand test_extra pack");
    }

    // LIB-LAY-06: unused pack adds 0 bytes / byte-identical output
    const rAfter = await compiler.compile({
        files: { "app.c": baseSrc },
        args: ["app.c", "-lc", "-o", "app.wasm"],
    });
    if (!rAfter.ok || Buffer.compare(Buffer.from(rBefore.wasm), Buffer.from(rAfter.wasm)) !== 0) {
        fail(`LIB-LAY-06: loading unused test_extra pack changed output (${rBefore.wasm.length} vs ${rAfter.wasm.length})`);
    }

    // Compile & run program using on-demand pack
    const rExtra = await compiler.compile({
        files: {
            "use_extra.c": `#include <wasmicc.h>\n#include <test_extra.h>\nWASMICC_EXPORT("run") int run(void) { return wasmicc_extra_magic(4); }\n`,
        },
        args: ["use_extra.c", "-lc", "-ltest_extra", "-o", "extra.wasm"],
    });
    if (!rExtra.ok) {
        fail(`LIB-DIST-07 use_extra compile failed:\n${rExtra.stderr}`);
    } else {
        const { instance } = await WebAssembly.instantiate(rExtra.wasm, {});
        if (instance.exports.run() !== 59) {
            fail(`LIB-DIST-07 use_extra expected 59, got ${instance.exports.run()}`);
        }
    }

    // 3. FR-EMB-08 & LIB-DIST-14: standalone HTML export
    const html = exportStandaloneHtml({ title: "Demo App", wasmBytes: rBefore.wasm, entry: "run" });
    if (!html.includes("<!doctype html>") || !html.includes("<canvas") || /https?:\/\/\S+\.js/.test(html)) {
        fail("FR-EMB-08: standalone HTML export missing required self-contained structure");
    }

    // 4. LIB-LAY-08 & LIB-UC6: Clang wasm32 sysroot (include + libc.a)
    const sysC = path.join(outDir, "sysroot_app.c");
    const sysW = path.join(outDir, "sysroot_app.wasm");
    fs.writeFileSync(
        sysC,
        `#include <stdio.h>
#include <stdlib.h>
#include <wasmicc.h>
#include <wasm_gfx.h>
#include <wasm_sys.h>
WASMICC_EXPORT("sysroot_run")
int sysroot_run(void) {
    gfx_init(16, 16);
    gfx_clear(wasm_rgba(1, 2, 3, 255));
    void *p = malloc(32);
    if (!p) return 1;
    free(p);
    printf("sysroot_ok=%d\\n", sys_abi_version());
    return 0;
}
`,
        "utf8"
    );
    const rz = spawnSync(
        "zig",
        [
            "cc", "--target=wasm32-freestanding",
            "-mcpu=mvp+sign_ext+bulk_memory+mutable_globals+nontrapping_fptoint",
            "-fno-sanitize=undefined", "-nostdlib",
            "-Wl,--no-entry",
            "-isystem", path.join(info.sysrootDir, "include"),
            sysC,
            path.join(info.sysrootDir, "lib", "libc.a"),
            "-o", sysW,
        ],
        { encoding: "utf8" }
    );
    if (rz.status !== 0) {
        fail(`LIB-LAY-08 zig cc with sysroot failed:\n${rz.stderr}`);
    } else {
        const val = spawnSync("wasm-tools", ["validate", `--features=${FEATURES}`, sysW], { encoding: "utf8" });
        if (val.status !== 0) {
            fail(`LIB-LAY-08 sysroot_app validate failed:\n${val.stderr}`);
        } else {
            let outTxt = "";
            const host = wasmiccCreateHost({ onStdout: (s) => { outTxt += s; } });
            const { instance } = await WebAssembly.instantiate(fs.readFileSync(sysW), host.importObject);
            host.bindMemory(instance.exports.memory);
            const rc = instance.exports.sysroot_run();
            if (rc !== 0 || !outTxt.includes("sysroot_ok=1")) {
                fail(`LIB-UC6 sysroot_app execution failed: rc=${rc} out=${JSON.stringify(outTxt)}`);
            }
        }
    }
}
