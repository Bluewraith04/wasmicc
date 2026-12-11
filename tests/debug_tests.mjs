import fs from "node:fs";
import path from "node:path";
import { spawnSync } from "node:child_process";

async function instantiateBytes(bytes) {
    const mod = await WebAssembly.compile(bytes);
    const instance = await WebAssembly.instantiate(mod, { env: {} });
    return { mod, instance };
}

function assertTraps(fn, label, fail) {
    let trapped = false;
    try {
        fn();
    } catch (err) {
        if (err instanceof WebAssembly.RuntimeError || /unreachable/i.test(String(err))) {
            trapped = true;
        } else {
            fail(`${label}: unexpected error type: ${err}`);
            return;
        }
    }
    if (!trapped) {
        fail(`${label}: expected WebAssembly trap, but execution returned normally`);
    }
}

export async function runDebugTests({ WASMICC, OUT_DIR, FEATURES, fail }) {
    const ROOT = process.cwd();
    const LIBC_INC = path.join(ROOT, "runtime", "libc", "include");
    const MALLOC_C = path.join(ROOT, "runtime", "libc", "src", "malloc.c");
    const STRING_C = path.join(ROOT, "runtime", "libc", "src", "string.c");
    const MISC_C = path.join(ROOT, "runtime", "libc", "src", "misc.c");

    // 1. -g safety rails: null deref, array OOB, use-after-return, shadow stack overflow
    {
        const cPath = path.join(OUT_DIR, "dbg_rails.c");
        const wDbg = path.join(OUT_DIR, "dbg_rails_g.wasm");
        const wRel = path.join(OUT_DIR, "dbg_rails_rel.wasm");
        fs.writeFileSync(
            cPath,
            `#include <wasmicc.h>

static int g_val = 42;
static int g_arr[4] = {10, 20, 30, 40};

__attribute__((noinline))
static int *escape_local(void) {
    int local_v = 99;
    return &local_v;
}

WASMICC_EXPORT("ok_reads")
int ok_reads(void) {
    int a[4] = {1, 2, 3, 4};
    int *p = &g_val;
    return *p + a[0] + a[3] + g_arr[2];
}

WASMICC_EXPORT("null_deref")
int null_deref(int *p) {
    return *p;
}

WASMICC_EXPORT("oob_high")
int oob_high(int idx) {
    int a[4] = {1, 2, 3, 4};
    return a[idx];
}

WASMICC_EXPORT("use_after_ret")
int use_after_ret(void) {
    int *dangling = escape_local();
    return *dangling;
}

WASMICC_EXPORT("stack_overflow")
int stack_overflow(int n) {
    int buf[256];
    buf[0] = n;
    if (n <= 0) return buf[0];
    return buf[0] + stack_overflow(n - 1);
}

WASMICC_EXPORT("has_dbg_macro")
int has_dbg_macro(void) {
#ifdef __WASMICC_DEBUG__
    return 1;
#else
    return 0;
#endif
}
`,
            "utf8"
        );

        const r1 = spawnSync(WASMICC, ["-g", cPath, "-o", wDbg], { encoding: "utf8" });
        if (r1.status !== 0) {
            fail(`dbg_rails -g compile failed:\n${r1.stderr}`);
            return;
        }
        const r2 = spawnSync(WASMICC, [cPath, "-o", wRel], { encoding: "utf8" });
        if (r2.status !== 0) {
            fail(`dbg_rails release compile failed:\n${r2.stderr}`);
            return;
        }
        const v1 = spawnSync("wasm-tools", ["validate", `--features=${FEATURES}`, wDbg], { encoding: "utf8" });
        if (v1.status !== 0) {
            fail(`dbg_rails -g wasm-tools validate failed:\n${v1.stderr}`);
            return;
        }

        const dbgBytes = fs.readFileSync(wDbg);
        const relBytes = fs.readFileSync(wRel);

        const { mod: dbgMod, instance: dbgInst } = await instantiateBytes(dbgBytes);
        const { mod: relMod, instance: relInst } = await instantiateBytes(relBytes);

        // Valid execution works
        if (dbgInst.exports.ok_reads() !== 77) {
            fail(`dbg_rails ok_reads: expected 77, got ${dbgInst.exports.ok_reads()}`);
        }
        if (dbgInst.exports.has_dbg_macro() !== 1 || relInst.exports.has_dbg_macro() !== 0) {
            fail(`__WASMICC_DEBUG__ mismatch: dbg=${dbgInst.exports.has_dbg_macro()} rel=${relInst.exports.has_dbg_macro()}`);
        }

        // Traps under -g
        assertTraps(() => dbgInst.exports.null_deref(0), "dbg_null_deref", fail);
        assertTraps(() => dbgInst.exports.oob_high(4), "dbg_oob_high", fail);
        assertTraps(() => dbgInst.exports.oob_high(-1), "dbg_oob_neg", fail);
        assertTraps(() => dbgInst.exports.use_after_ret(), "dbg_use_after_ret", fail);
        assertTraps(() => dbgInst.exports.stack_overflow(200), "dbg_stack_overflow", fail);

        // Custom sections present under -g, absent without -g (FR-DBG-03, FR-WASM-05, FR-DBG-05)
        const nameSecs = WebAssembly.Module.customSections(dbgMod, "name");
        const wdbgSecs = WebAssembly.Module.customSections(dbgMod, "wasmicc.debug");
        if (nameSecs.length !== 1 || wdbgSecs.length !== 1) {
            fail(`dbg custom sections missing: name=${nameSecs.length} wasmicc.debug=${wdbgSecs.length}`);
        } else {
            const hdr = new Uint8Array(wdbgSecs[0], 0, 4);
            if (String.fromCharCode(...hdr) !== "WDBG") {
                fail(`wasmicc.debug bad magic: ${Array.from(hdr)}`);
            }
        }
        if (WebAssembly.Module.customSections(relMod, "name").length !== 0 ||
            WebAssembly.Module.customSections(relMod, "wasmicc.debug").length !== 0) {
            fail("release module must have zero debug custom sections (FR-DBG-03)");
        }
        if (relBytes.length >= dbgBytes.length) {
            fail(`release binary (${relBytes.length}) should be smaller than debug binary (${dbgBytes.length})`);
        }
    }

    // 2. Signed integer overflow checks (-ftrapv, FR-DBG-04)
    {
        const cPath = path.join(OUT_DIR, "dbg_trapv.c");
        const wTrap = path.join(OUT_DIR, "dbg_trapv.wasm");
        const wWrap = path.join(OUT_DIR, "dbg_wrap.wasm");
        fs.writeFileSync(
            cPath,
            `#include <wasmicc.h>
WASMICC_EXPORT("sadd") int sadd(int a, int b) { return a + b; }
WASMICC_EXPORT("ssub") int ssub(int a, int b) { return a - b; }
WASMICC_EXPORT("smul") int smul(int a, int b) { return a * b; }
WASMICC_EXPORT("sdiv") int sdiv(int a, int b) { return a / b; }
WASMICC_EXPORT("sadd64") long long sadd64(long long a, long long b) { return a + b; }
`,
            "utf8"
        );
        if (spawnSync(WASMICC, ["-ftrapv", cPath, "-o", wTrap], { encoding: "utf8" }).status !== 0) {
            fail("dbg_trapv compile failed");
            return;
        }
        if (spawnSync(WASMICC, [cPath, "-o", wWrap], { encoding: "utf8" }).status !== 0) {
            fail("dbg_wrap compile failed");
            return;
        }
        const { instance: t } = await instantiateBytes(fs.readFileSync(wTrap));
        const { instance: w } = await instantiateBytes(fs.readFileSync(wWrap));

        if (t.exports.sadd(10, 20) !== 30 || t.exports.smul(6, 7) !== 42) {
            fail("dbg_trapv valid arithmetic failed");
        }
        assertTraps(() => t.exports.sadd(0x7fffffff, 1), "trapv_sadd_max", fail);
        assertTraps(() => t.exports.ssub(-2147483648, 1), "trapv_ssub_min", fail);
        assertTraps(() => t.exports.smul(100000, 100000), "trapv_smul", fail);
        assertTraps(() => t.exports.sdiv(-2147483648, -1), "trapv_sdiv_min", fail);
        assertTraps(() => t.exports.sadd64(0x7fffffffffffffffn, 1n), "trapv_sadd64", fail);

        // Without -ftrapv, signed addition wraps without trapping
        if (w.exports.sadd(0x7fffffff, 1) !== -2147483648) {
            fail("non-trapv sadd should wrap cleanly");
        }
    }

    // 3. Debug malloc/free checks & live heap metadata (LIB-C-12, LIB-C-13)
    {
        const cPath = path.join(OUT_DIR, "dbg_heap.c");
        const wPath = path.join(OUT_DIR, "dbg_heap.wasm");
        fs.writeFileSync(
            cPath,
            `#include <wasmicc.h>
#include <stdlib.h>

size_t __wasmicc_heap_live_blocks(void);
size_t __wasmicc_heap_live_bytes(void);

static void *g_p1 = NULL;

WASMICC_EXPORT("alloc_and_check")
int alloc_and_check(void) {
    void *a = malloc(32);
    void *b = malloc(64);
    int b1 = (int)__wasmicc_heap_live_blocks();
    int bytes1 = (int)__wasmicc_heap_live_bytes();
    free(a);
    int b2 = (int)__wasmicc_heap_live_blocks();
    g_p1 = b;
    return (b1 == 2 && bytes1 >= 96 && b2 == 1) ? 1 : 0;
}

WASMICC_EXPORT("double_free")
void double_free(void) {
    free(g_p1);
    free(g_p1);
}

WASMICC_EXPORT("invalid_free")
void invalid_free(void) {
    int stack_v = 123;
    free(&stack_v);
}
`,
            "utf8"
        );
        const r = spawnSync(
            WASMICC,
            ["-g", `-I${LIBC_INC}`, cPath, MALLOC_C, STRING_C, MISC_C, "-o", wPath],
            { encoding: "utf8" }
        );
        if (r.status !== 0) {
            fail(`dbg_heap compile failed:\n${r.stderr}`);
            return;
        }
        const { instance } = await instantiateBytes(fs.readFileSync(wPath));
        if (instance.exports.alloc_and_check() !== 1) {
            fail("dbg_heap alloc_and_check failed");
        }
        assertTraps(() => instance.exports.double_free(), "dbg_double_free", fail);
        assertTraps(() => instance.exports.invalid_free(), "dbg_invalid_free", fail);
    }
}
