import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import fs from "node:fs";
import path from "node:path";
import { formatV128Debug } from "../platform/embed/wasmicc_embed.mjs";
import { buildWasmCompiler } from "../scripts/build_wasm.mjs";

const M5_WASMICC_RAW_BASELINE = 160386;

function runCmd(cmd, args) {
    return spawnSync(cmd, args, { encoding: "utf8" });
}

export async function runSimdTests({ WASMICC, OUT_DIR, fail }) {
    const outDir = path.join(OUT_DIR, "simd");
    fs.mkdirSync(outDir, { recursive: true });
    const simdInc = path.resolve("runtime/simd");

    // 1. LIB-SIMD-01, 02, 04, 05, 06, 09: Full intrinsic + ABI parity with zig cc
    const paritySrc = `#include <stdint.h>
#include <wasm_simd.h>
#include <wasm_simd128.h>
#ifndef __wasm_simd128__
#error "missing __wasm_simd128__"
#endif

typedef struct {
    int32_t tag;
    v128_t vec;
} Box;

v128_t g_vec;
v128_t g_arr[2];

static v128_t add_vec(v128_t a, v128_t b) {
    return wasm_i32x4_add(a, b);
}

__attribute__((export_name("run")))
int run(void) {
    v128_t a = wasm_i32x4_const(1, 2, 3, 4);
    v128_t b = wasm_i32x4_splat(10);
    v128_t c = add_vec(a, b);
    v128_t d = wasm_i32x4_sub(c, wasm_i32x4_make(1, 1, 1, 1));
    v128_t sh = wasm_i32x4_shuffle(a, b, 0, 5, 2, 7);
    int32_t sum = wasm_i32x4_extract_lane(d, 0) + wasm_i32x4_extract_lane(d, 1) +
                  wasm_i32x4_extract_lane(d, 2) + wasm_i32x4_extract_lane(d, 3);
    int32_t sh_sum = wasm_i32x4_extract_lane(sh, 0) + wasm_i32x4_extract_lane(sh, 1) +
                     wasm_i32x4_extract_lane(sh, 2) + wasm_i32x4_extract_lane(sh, 3);

    Box bx;
    bx.tag = 7;
    bx.vec = wasm_i32x4_replace_lane(a, 2, 99);
    g_vec = bx.vec;
    g_arr[1] = c;

    _Alignas(16) uint8_t buf[16];
    wasm_v128_store(buf, g_arr[1]);
    v128_t ld = wasm_v128_load(buf);

    v128_t f1 = wasm_f32x4_const(1.5f, 2.5f, 3.0f, 4.0f);
    v128_t f2 = wasm_f32x4_add(f1, wasm_f32x4_splat(0.5f));
    v128_t fi = wasm_i32x4_trunc_sat_f32x4(f2);
    int32_t fsum = wasm_i32x4_extract_lane(fi, 0) + wasm_i32x4_extract_lane(fi, 1) +
                   wasm_i32x4_extract_lane(fi, 2) + wasm_i32x4_extract_lane(fi, 3);

    v128_t mask = wasm_i32x4_gt(c, wasm_i32x4_splat(12));
    v128_t sel = wasm_v128_bitselect(a, b, mask);
    int32_t bm = wasm_i32x4_bitmask(mask);

    v128_t u8a = wasm_u8x16_const_splat(200);
    v128_t u8b = wasm_u8x16_const_splat(100);
    v128_t u8sat = wasm_u8x16_add_sat(u8a, u8b);

    return sum + sh_sum + wasm_i32x4_extract_lane(g_vec, 2) +
           wasm_i32x4_extract_lane(ld, 3) + fsum + bm +
           wasm_i32x4_extract_lane(sel, 3) + wasm_u8x16_extract_lane(u8sat, 0);
}
`;
    const cPath = path.join(outDir, "simd_parity.c");
    const wOut = path.join(outDir, "simd_parity_w.wasm");
    const zOut = path.join(outDir, "simd_parity_z.wasm");
    fs.writeFileSync(cPath, paritySrc);

    const rw = runCmd(WASMICC, ["-msimd128", "-I", simdInc, "-o", wOut, cPath]);
    if (rw.status !== 0) {
        fail(`LIB-SIMD parity wasmicc compile failed: ${rw.stderr}`);
        return;
    }
    const valW = runCmd("wasm-tools", ["validate", "--features", "wasm2,simd", wOut]);
    if (valW.status !== 0) {
        fail(`LIB-SIMD wasm-tools validate failed: ${valW.stderr}`);
        return;
    }
    const rz = runCmd("zig", [
        "cc", "--target=wasm32-freestanding", "-nostdlib", "-O2", "-msimd128",
        "-I", simdInc, "-Wl,--no-entry", "-Wl,--export=run", "-o", zOut, cPath,
    ]);
    if (rz.status !== 0) {
        fail(`LIB-SIMD parity zig cc compile failed: ${rz.stderr}`);
        return;
    }
    const wInst = await WebAssembly.instantiate(fs.readFileSync(wOut), {});
    const zInst = await WebAssembly.instantiate(fs.readFileSync(zOut), {});
    const wRes = wInst.instance.exports.run();
    const zRes = zInst.instance.exports.run();
    if (wRes !== zRes) {
        fail(`LIB-SIMD parity mismatch: wasmicc=${wRes}, zig=${zRes}`);
    }

    // 2. LIB-SIMD-03: Including wasm_simd.h without -msimd128 produces 1 error naming -msimd128
    const noFlagPath = path.join(outDir, "no_flag.c");
    fs.writeFileSync(noFlagPath, `#include <wasm_simd.h>\nint main(void) { return 0; }\n`);
    const rNoFlag = runCmd(WASMICC, ["-I", simdInc, "-o", path.join(outDir, "no_flag.wasm"), noFlagPath]);
    if (rNoFlag.status === 0 || !rNoFlag.stderr.includes("-msimd128")) {
        fail(`LIB-SIMD-03 failed: expected error naming -msimd128, got: ${rNoFlag.stderr}`);
    }

    // 3. LIB-SIMD-07: Non-constant lane / shuffle index rejected with error naming parameter
    const badLanePath = path.join(outDir, "bad_lane.c");
    fs.writeFileSync(badLanePath, `#include <wasm_simd.h>\nint f(v128_t v, int lane) { return wasm_i32x4_extract_lane(v, lane); }\n`);
    const rBadLane = runCmd(WASMICC, ["-msimd128", "-I", simdInc, "-c", "-o", path.join(outDir, "bad_lane.o"), badLanePath]);
    if (rBadLane.status === 0 || !rBadLane.stderr.includes("lane")) {
        fail(`LIB-SIMD-07 failed: expected error naming lane, got: ${rBadLane.stderr}`);
    }

    // 4. LIB-SIMD-08: Operators / subscript on v128_t rejected naming wasm_simd.h function
    const badOpPath = path.join(outDir, "bad_op.c");
    fs.writeFileSync(badOpPath, `#include <wasm_simd.h>\nv128_t f(v128_t a, v128_t b) { return a + b; }\n`);
    const rBadOp = runCmd(WASMICC, ["-msimd128", "-I", simdInc, "-c", "-o", path.join(outDir, "bad_op.o"), badOpPath]);
    if (rBadOp.status === 0 || !rBadOp.stderr.includes("wasm_i32x4_add")) {
        fail(`LIB-SIMD-08 failed: expected error naming wasm_i32x4_add, got: ${rBadOp.stderr}`);
    }

    // 5. LIB-SIMD-10: Debug mode traps on NULL and OOB SIMD load
    const dbgPath = path.join(outDir, "simd_dbg.c");
    const dbgWasm = path.join(outDir, "simd_dbg.wasm");
    fs.writeFileSync(dbgPath, `#include <wasm_simd.h>
v128_t g_dbg;
__attribute__((export_name("trap_null")))
int trap_null(void) {
    v128_t v = wasm_v128_load((void *)0);
    return wasm_i32x4_extract_lane(v, 0);
}
__attribute__((export_name("trap_oob")))
int trap_oob(void) {
    uint8_t arr[16];
    v128_t v = wasm_v128_load(arr + 4);
    g_dbg = v;
    return wasm_i32x4_extract_lane(v, 0);
}
`);
    const rDbg = runCmd(WASMICC, ["-g", "-msimd128", "-I", simdInc, "-o", dbgWasm, dbgPath]);
    if (rDbg.status !== 0) {
        fail(`LIB-SIMD-10 compile failed: ${rDbg.stderr}`);
    } else {
        const dbgBytes = fs.readFileSync(dbgWasm);
        const dbgMod = await WebAssembly.compile(dbgBytes);
        const dbgInst = await WebAssembly.instantiate(dbgMod, {});
        let trappedNull = false;
        try { dbgInst.exports.trap_null(); } catch { trappedNull = true; }
        if (!trappedNull) fail("LIB-SIMD-10: trap_null did not trap");
        let trappedOob = false;
        try { dbgInst.exports.trap_oob(); } catch { trappedOob = true; }
        if (!trappedOob) fail("LIB-SIMD-10: trap_oob did not trap");

        // 6. LIB-SIMD-12: debug metadata contains v128 + formatV128Debug
        const dbgSecs = WebAssembly.Module.customSections(dbgMod, "wasmicc.debug");
        const dbgText = dbgSecs.map((b) => Buffer.from(b).toString("utf8")).join("\n");
        if (!dbgText.includes("v128")) {
            fail("LIB-SIMD-12: wasmicc.debug section missing v128 type");
        }
        const fmt = formatV128Debug(new Uint8Array([1, 0, 0, 0, 2, 0, 0, 0, 3, 0, 0, 0, 4, 0, 0, 0]));
        assert.equal(fmt.bytes.length, 16);
        assert.deepEqual(fmt.i32x4, [1, 2, 3, 4]);
    }

    // 7. LIB-SIMD-11: Non-SIMD output has zero SIMD instructions
    const plainPath = path.join(outDir, "plain.c");
    const plainWasm = path.join(outDir, "plain.wasm");
    fs.writeFileSync(plainPath, `int add(int a, int b) { return a + b; }\n`);
    const rPlain = runCmd(WASMICC, ["-o", plainWasm, plainPath]);
    if (rPlain.status === 0) {
        const vPlain = runCmd("wasm-tools", ["validate", "--features", "wasm2", plainWasm]);
        if (vPlain.status !== 0) fail(`LIB-SIMD-11 failed: ${vPlain.stderr}`);
    } else {
        fail(`LIB-SIMD-11 compile failed: ${rPlain.stderr}`);
    }

    // 8. LIB-UC4 & LIB-NFR-PERF-02: Vectorized 256x256 image brighten filter (>= 2x speedup)
    const uc4Path = path.join(outDir, "uc4_filter.c");
    const uc4Wasm = path.join(outDir, "uc4_filter.wasm");
    fs.writeFileSync(uc4Path, `#include <wasm_simd.h>
#include <stdint.h>

_Alignas(16) static uint8_t img_scalar[262144];
_Alignas(16) static uint8_t img_simd[262144];

__attribute__((export_name("init_bufs")))
void init_bufs(void) {
    uint32_t i;
    for (i = 0; i < 262144; ++i) {
        uint8_t v = (uint8_t)((i * 37u + 13u) & 0xffu);
        img_scalar[i] = v;
        img_simd[i] = v;
    }
}

__attribute__((export_name("filter_scalar")))
uint32_t filter_scalar(int iters) {
    int k;
    for (k = 0; k < iters; ++k) {
        uint32_t i;
        for (i = 0; i < 262144; ++i) {
            uint32_t v = (uint32_t)img_scalar[i] + 25u;
            img_scalar[i] = (uint8_t)(v > 255u ? 255u : v);
        }
    }
    return img_scalar[0] + img_scalar[12345] + img_scalar[262143];
}

__attribute__((export_name("filter_simd")))
uint32_t filter_simd(int iters) {
    int k;
    v128_t addv = wasm_u8x16_const_splat(25);
    for (k = 0; k < iters; ++k) {
        uint32_t i;
        for (i = 0; i < 262144; i += 16) {
            v128_t px = wasm_v128_load(img_simd + i);
            px = wasm_u8x16_add_sat(px, addv);
            wasm_v128_store(img_simd + i, px);
        }
    }
    return img_simd[0] + img_simd[12345] + img_simd[262143];
}
`);
    const rUc4 = runCmd(WASMICC, ["-msimd128", "-I", simdInc, "-o", uc4Wasm, uc4Path]);
    if (rUc4.status !== 0) {
        fail(`LIB-UC4 compile failed: ${rUc4.stderr}`);
    } else {
        const uc4Inst = (await WebAssembly.instantiate(fs.readFileSync(uc4Wasm), {})).instance;
        uc4Inst.exports.init_bufs();
        const s0 = performance.now();
        const sr = uc4Inst.exports.filter_scalar(50);
        const sMs = performance.now() - s0;
        const v0 = performance.now();
        const vr = uc4Inst.exports.filter_simd(50);
        const vMs = performance.now() - v0;
        if (sr !== vr) fail(`LIB-UC4 pixel mismatch: scalar=${sr}, simd=${vr}`);
        const speedup = sMs / Math.max(vMs, 0.01);
        console.log(`[simd] UC4 256x256x50: scalar=${sMs.toFixed(2)}ms, simd=${vMs.toFixed(2)}ms, speedup=${speedup.toFixed(2)}x`);
        if (speedup < 2.0) {
            fail(`LIB-NFR-PERF-02 failed: speedup=${speedup.toFixed(2)}x < 2.00x`);
        }
    }

    // 9. LIB-NFR-SIZE-06 (SIMD headers ship in the power pack) & LIB-NFR-SIZE-07 (raw delta <= 12 KB)
    const powerPackPath = path.join("build", "dist", "packs", "power.pack.json");
    if (!fs.existsSync(powerPackPath) ||
        !JSON.parse(fs.readFileSync(powerPackPath, "utf8")).files["/wasmicc/include/wasm_simd.h"]) {
        fail("LIB-NFR-SIZE-06: build/dist/packs/power.pack.json missing or has no wasm_simd.h");
    }
    const wasmRes = await buildWasmCompiler();
    const delta = wasmRes.rawBytes - M5_WASMICC_RAW_BASELINE;
    console.log(`[simd] wasmicc.wasm raw=${wasmRes.rawBytes} B (delta=+${delta} B <= 12288 B)`);
    if (delta > 12 * 1024) {
        fail(`LIB-NFR-SIZE-07 failed: raw delta=${delta} B > 12288 B`);
    }
}
