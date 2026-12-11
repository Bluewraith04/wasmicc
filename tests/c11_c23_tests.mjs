import fs from "node:fs";
import path from "node:path";
import { spawnSync } from "node:child_process";

async function runEntry(wasmPath) {
    const bytes = fs.readFileSync(wasmPath);
    const { instance } = await WebAssembly.instantiate(bytes, { env: {} });
    return {
        ret: instance.exports.entry(),
        sp: instance.exports.__stack_pointer ? instance.exports.__stack_pointer.value : null,
    };
}

export async function runC11C23Tests({ WASMICC, OUT_DIR, FEATURES, fail }) {
    const cases = [
        {
            name: "c11_features",
            stdFlag: "-std=c17",
            code: `#include <wasmicc.h>
#include <stdint.h>

_Static_assert(sizeof(int) == 4, "int must be 4 bytes");

struct AnonOuter {
    int tag;
    union {
        struct { uint16_t lo; uint16_t hi; };
        uint32_t word;
    };
    _Static_assert(sizeof(uint32_t) == 4, "member assert");
};

_Alignas(16) int g_aligned = 7;

_Noreturn static void dead_fn(void) {
    __builtin_trap();
}

#define type_tag(x) _Generic((x), int: 10, double: 20, char *: 30, default: 99)

WASMICC_EXPORT("entry")
int entry(void) {
    _Static_assert(_Alignof(long long) == 8, "ll align");
    struct AnonOuter o = { .tag = 1, .lo = 0x1234, .hi = 0x0002 };
    int sum = 0;
    if (0) dead_fn();
    sum += type_tag(1);
    sum += type_tag(2.5);
    sum += type_tag((char *)0);
    sum += type_tag(1.0f);
    sum += (int)o.word;
    sum += (int)_Alignof(struct AnonOuter);
    sum += (((uintptr_t)&g_aligned) & 15u) == 0 ? 1 : 0;
    return sum;
}
`,
        },
        {
            name: "c11_unicode_literals",
            stdFlag: "-std=c17",
            code: `#include <wasmicc.h>
#include <stdint.h>

WASMICC_EXPORT("entry")
int entry(void) {
    const char *u8s = u8"AB";
    const uint16_t *u16s = u"ABC";
    const uint32_t *u32s = U"XY";
    int c16 = u'Z';
    int c32 = U'\\u00e9';
    int r = (int)sizeof(u"ABC") + (int)sizeof(U"XY");
    r += (int)u8s[0] + (int)u8s[1];
    r += (int)u16s[0] + (int)u16s[2] + (int)u16s[3];
    r += (int)u32s[0] + (int)u32s[1] + (int)u32s[2];
    r += c16 + c32;
    return r;
}
`,
        },
        {
            name: "c23_features",
            stdFlag: "-std=c23",
            extraFiles: {
                "c23_data.bin": "XYZ",
                "c23_empty.bin": "",
            },
            code: `#include <wasmicc.h>
#include <stdint.h>

static_assert(true && !false);
static_assert(0b1010'0101 == 165);
static_assert(1'000'000 == 1000000);
#if __has_include(<stdint.h>) != 1 || __has_embed("c23_data.bin") != 1 || __has_embed("c23_empty.bin") != 2 || __has_c_attribute(nodiscard) < 202003L
#error C23 preprocessor query failed
#endif

constexpr int ARR_LEN = 4;

struct Pair {
    int a;
    int b;
};

[[nodiscard]] static int helper([[maybe_unused]] int unused_arg, int v) {
    switch (v) {
    case ARR_LEN:
        [[fallthrough]];
    case 5:
        return v + 10;
    default:
        return v;
    }
}

WASMICC_EXPORT("entry")
int entry(void) {
    int arr[ARR_LEN] = {};
    int zero_scalar = {};
    struct Pair p = {};
    typeof(ARR_LEN) x = 0b11'00;
    typeof_unqual(x) y = (int)1'000.5;
    void *np = nullptr;
    bool ok = (np == nullptr);
    const unsigned char emb[] = {
#embed "c23_data.bin" limit(2) prefix(5,) suffix(, 9)
    };
    const unsigned char emp[] = {
#embed "c23_empty.bin" if_empty(77)
    };
    return arr[0] + zero_scalar + p.a + p.b + x + y + (ok ? 1 : 0) +
           helper(0, ARR_LEN) + (int)emb[0] + (int)emb[1] + (int)emb[3] + (int)emp[0];
}
`,
        },
        {
            name: "std_c99_ident_compat",
            stdFlag: "-std=c99",
            code: `#include <wasmicc.h>
WASMICC_EXPORT("entry")
int entry(void) {
    int bool = 3;
    int true = 4;
    int false = 5;
    int nullptr = 6;
    return (int)(__STDC_VERSION__ == 199901L ? 100 : 0) + bool + true + false + nullptr;
}
`,
        },
        {
            name: "std_c11_version",
            stdFlag: "-std=c11",
            code: `#include <wasmicc.h>
WASMICC_EXPORT("entry")
int entry(void) {
    return __STDC_VERSION__ == 201112L ? 11 : 0;
}
`,
        },
        {
            name: "std_c17_version",
            stdFlag: "-std=c17",
            code: `#include <wasmicc.h>
WASMICC_EXPORT("entry")
int entry(void) {
    return __STDC_VERSION__ == 201710L ? 17 : 0;
}
`,
        },
    ];

    for (const tc of cases) {
        if (tc.extraFiles) {
            for (const [fname, content] of Object.entries(tc.extraFiles)) {
                fs.writeFileSync(path.join(OUT_DIR, fname), content, "utf8");
            }
        }
        const cPath = path.join(OUT_DIR, `${tc.name}.c`);
        const wPath = path.join(OUT_DIR, `${tc.name}.wasm`);
        const clangPath = path.join(OUT_DIR, `${tc.name}_clang.wasm`);
        fs.writeFileSync(cPath, tc.code, "utf8");

        const wRes = spawnSync(WASMICC, [tc.stdFlag, cPath, "-o", wPath], { encoding: "utf8" });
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
            ["cc", "--target=wasm32-freestanding", tc.stdFlag, "-O2", "-nostdlib", "-Wl,--no-entry",
             "-I", path.join(process.cwd(), "core", "headers"), cPath, "-o", clangPath],
            { encoding: "utf8" }
        );
        if (cRes.status !== 0) {
            fail(`${tc.name}: zig cc compile failed:\n${cRes.stderr}`);
            continue;
        }
        try {
            const a = await runEntry(wPath);
            const b = await runEntry(clangPath);
            if (a.ret !== b.ret) {
                fail(`${tc.name}: return mismatch: wasmicc=${a.ret} clang=${b.ret}`);
            } else if (a.sp !== 65536) {
                fail(`${tc.name}: __stack_pointer leak: sp=${a.sp}`);
            }
        } catch (err) {
            fail(`${tc.name}: runtime error: ${err.message}`);
        }
    }

    // Verify failing static_assert produces an error
    {
        const badPath = path.join(OUT_DIR, "bad_static_assert.c");
        fs.writeFileSync(badPath, "_Static_assert(0);\n", "utf8");
        const res = spawnSync(WASMICC, [badPath, "-o", path.join(OUT_DIR, "bad_sa.wasm")], { encoding: "utf8" });
        if (res.status === 0 || !res.stderr.includes("static assertion failed")) {
            fail(`bad_static_assert: expected failure with 'static assertion failed', got status=${res.status} stderr=${res.stderr}`);
        }
    }
}
