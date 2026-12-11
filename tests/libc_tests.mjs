import fs from "node:fs";
import path from "node:path";
import zlib from "node:zlib";
import { spawnSync } from "node:child_process";

export async function runLibcTests({ WASMICC, OUT_DIR, FEATURES, fail }) {
    const ROOT = process.cwd();
    const libcInc = path.join(ROOT, "runtime", "libc", "include");
    const envInc = path.join(ROOT, "runtime", "env", "include");
    const libcSrcDir = path.join(ROOT, "runtime", "libc", "src");
    const envSrcDir = path.join(ROOT, "runtime", "env", "src");
    const outDir = path.join(OUT_DIR, "libc_tests");
    fs.mkdirSync(outDir, { recursive: true });

    const sources = [
        path.join(libcSrcDir, "malloc.c"),
        path.join(libcSrcDir, "string.c"),
        path.join(libcSrcDir, "ctype.c"),
        path.join(libcSrcDir, "stdlib.c"),
        path.join(libcSrcDir, "math.c"),
        path.join(libcSrcDir, "stdio.c"),
        path.join(libcSrcDir, "misc.c"),
        path.join(envSrcDir, "wasm_mem.c"),
    ];

    const objs = [];
    for (const src of sources) {
        const base = path.basename(src, ".c");
        const objPath = path.join(outDir, `${base}.o`);
        const zigObjPath = path.join(outDir, `${base}_zig.o`);

        const r1 = spawnSync(WASMICC, ["-c", "-I", libcInc, "-I", envInc, src, "-o", objPath], { encoding: "utf8" });
        if (r1.status !== 0) {
            fail(`libc wasmicc -c ${base}.c failed: ${r1.stderr}`);
            return;
        }
        objs.push(objPath);

        const r2 = spawnSync(
            "zig",
            [
                "cc", "--target=wasm32-freestanding", "-std=c99", "-fno-sanitize=undefined",
                "-Wall", "-Wextra", "-Wno-unused-parameter",
                "-c", "-I", libcInc, "-I", envInc, src, "-o", zigObjPath
            ],
            { encoding: "utf8" }
        );
        if (r2.status !== 0) {
            fail(`libc zig cc -c ${base}.c failed: ${r2.stderr}`);
        }
    }

    // Comprehensive libc + wasm_mem test program
    const testC = path.join(outDir, "libc_suite.c");
    const testWasm = path.join(outDir, "libc_suite.wasm");
    fs.writeFileSync(testC,
        "#include <assert.h>\n" +
        "#include <ctype.h>\n" +
        "#include <errno.h>\n" +
        "#include <fenv.h>\n" +
        "#include <inttypes.h>\n" +
        "#include <locale.h>\n" +
        "#include <math.h>\n" +
        "#include <stdatomic.h>\n" +
        "#include <stdbool.h>\n" +
        "#include <stddef.h>\n" +
        "#include <stdint.h>\n" +
        "#include <stdio.h>\n" +
        "#include <stdlib.h>\n" +
        "#include <string.h>\n" +
        "#include <time.h>\n" +
        "#include <uchar.h>\n" +
        "#include <wchar.h>\n" +
        "#include <wctype.h>\n" +
        "#include <wasmicc.h>\n" +
        "#include <wasm_mem.h>\n" +
        "\n" +
        "static int cmp_i32(const void *a, const void *b) {\n" +
        "    int32_t va = *(const int32_t *)a;\n" +
        "    int32_t vb = *(const int32_t *)b;\n" +
        "    return (va > vb) - (va < vb);\n" +
        "}\n" +
        "\n" +
        "WASMICC_EXPORT(\"entry\") int32_t entry(void) {\n" +
        "    /* 1. malloc / calloc / realloc / aligned_alloc / free */\n" +
        "    uint8_t *p1 = (uint8_t *)malloc(100);\n" +
        "    uint8_t *p2 = (uint8_t *)calloc(16, 4);\n" +
        "    if (!p1 || !p2) return 1;\n" +
        "    if (((uintptr_t)p1 & 15u) != 0u || ((uintptr_t)p2 & 15u) != 0u) return 2;\n" +
        "    for (int i = 0; i < 64; i++) if (p2[i] != 0) return 3;\n" +
        "    memset(p1, 0x5a, 100);\n" +
        "    p1 = (uint8_t *)realloc(p1, 200);\n" +
        "    if (!p1 || p1[0] != 0x5a || p1[99] != 0x5a) return 4;\n" +
        "    void *pa = aligned_alloc(64, 128);\n" +
        "    if (!pa || ((uintptr_t)pa & 63u) != 0u) return 5;\n" +
        "    free(p1); free(p2);\n" +
        "\n" +
        "    /* 2. string.h + bulk memory */\n" +
        "    char sbuf[128];\n" +
        "    memset(sbuf, 'A', 64); sbuf[64] = '\\0';\n" +
        "    if (strlen(sbuf) != 64u) return 10;\n" +
        "    memcpy(sbuf + 10, \"hello_world_test_string\", 24);\n" +
        "    if (strstr(sbuf, \"world\") == NULL) return 11;\n" +
        "    char tokbuf[] = \"one,two;three\";\n" +
        "    char *t1 = strtok(tokbuf, \",;\");\n" +
        "    char *t2 = strtok(NULL, \",;\");\n" +
        "    char *t3 = strtok(NULL, \",;\");\n" +
        "    if (!t1 || !t2 || !t3 || strcmp(t2, \"two\") != 0 || strcmp(t3, \"three\") != 0) return 12;\n" +
        "\n" +
        "    /* 3. ctype.h */\n" +
        "    if (!isdigit('7') || !isalpha('Z') || tolower('Q') != 'q' || toupper('m') != 'M') return 20;\n" +
        "\n" +
        "    /* 4. stdlib.h (strtol, strtod, qsort, bsearch) */\n" +
        "    if (strtol(\"  -0x2a\", NULL, 0) != -42L) return 30;\n" +
        "    double dv = strtod(\"3.25e2\", NULL);\n" +
        "    if (fabs(dv - 325.0) > 1e-9) return 31;\n" +
        "    int32_t arr[6] = { 50, 10, 40, 20, 60, 30 };\n" +
        "    qsort(arr, 6, sizeof(int32_t), cmp_i32);\n" +
        "    if (arr[0] != 10 || arr[5] != 60) return 32;\n" +
        "    int32_t key = 40;\n" +
        "    int32_t *found = (int32_t *)bsearch(&key, arr, 6, sizeof(int32_t), cmp_i32);\n" +
        "    if (!found || *found != 40) return 33;\n" +
        "\n" +
        "    /* 5. math.h */\n" +
        "    if (fabs(sqrt(2.0) - 1.41421356237) > 1e-9) return 40;\n" +
        "    if (fabs(sin(M_PI_2) - 1.0) > 1e-9) return 41;\n" +
        "    if (fabs(cos(M_PI) + 1.0) > 1e-9) return 42;\n" +
        "    if (fabs(exp(1.0) - M_E) > 1e-9) return 43;\n" +
        "    if (fabs(log(M_E) - 1.0) > 1e-9) return 44;\n" +
        "    if (fabs(pow(2.0, 10.0) - 1024.0) > 1e-9) return 45;\n" +
        "    if (fabs(atan2(1.0, 1.0) - M_PI_4) > 1e-9) return 46;\n" +
        "    if (fabsf(sqrtf(9.0f) - 3.0f) > 1e-5f) return 47;\n" +
        "    if (floor(-2.3) != -3.0 || ceil(-2.3) != -2.0) return 48;\n" +
        "\n" +
        "    /* 6. stdio.h (snprintf, sscanf, stdout line-buffering, virtual FILE) */\n" +
        "    char fbuf[128];\n" +
        "    snprintf(fbuf, sizeof(fbuf), \"%s:%04d:0x%x:%.2f\", \"ok\", 42, 0xbeef, 3.14159);\n" +
        "    if (strcmp(fbuf, \"ok:0042:0xbeef:3.14\") != 0) return 50;\n" +
        "    int si = 0; char sw[16];\n" +
        "    if (sscanf(\"123 hello\", \"%d %15s\", &si, sw) != 2 || si != 123 || strcmp(sw, \"hello\") != 0) return 51;\n" +
        "    printf(\"line1\\n\");\n" +
        "    FILE *vf = fopen(\"test.txt\", \"w+\");\n" +
        "    if (!vf) return 52;\n" +
        "    fputs(\"abc123\", vf);\n" +
        "    rewind(vf);\n" +
        "    char rbuf[16]; memset(rbuf, 0, sizeof(rbuf));\n" +
        "    if (fread(rbuf, 1, 6, vf) != 6 || strcmp(rbuf, \"abc123\") != 0) return 53;\n" +
        "    fclose(vf);\n" +
        "\n" +
        "    /* 7. time.h, locale.h, fenv.h, stdatomic.h, wchar.h/uchar.h */\n" +
        "    if (strcmp(setlocale(LC_ALL, \"C\"), \"C\") != 0) return 60;\n" +
        "    if (fegetround() != FE_TONEAREST) return 61;\n" +
        "    atomic_int ai = 10;\n" +
        "    if (atomic_fetch_add(&ai, 5) != 10 || atomic_load(&ai) != 15) return 62;\n" +
        "    time_t t0 = 1700000000LL;\n" +
        "    struct tm *gtm = gmtime(&t0);\n" +
        "    if (mktime(gtm) != t0) return 63;\n" +
        "    char tstr[32];\n" +
        "    strftime(tstr, sizeof(tstr), \"%Y-%m-%d\", gtm);\n" +
        "    if (strcmp(tstr, \"2023-11-14\") != 0) return 64;\n" +
        "    wchar_t wcs[8];\n" +
        "    if (mbstowcs(wcs, \"A\", 8) != 1 || wcs[0] != 'A') return 65;\n" +
        "    if (!iswalpha('A') || towlower('Z') != 'z') return 66;\n" +
        "\n" +
        "    /* 8. wasm_mem.h */\n" +
        "    if (wasm_mem_pages() < 2u || wasm_mem_heap_base() < wasm_mem_data_end()) return 70;\n" +
        "    uint8_t abuf[64];\n" +
        "    wasm_mem_arena ar;\n" +
        "    wasm_mem_arena_init(&ar, abuf, sizeof(abuf));\n" +
        "    if (wasm_mem_arena_alloc(&ar, 16, 8) == NULL) return 71;\n" +
        "\n" +
        "    return 0;\n" +
        "}\n"
    );

    const rc = spawnSync(WASMICC, ["-I", libcInc, "-I", envInc, testC, ...objs, "-o", testWasm], { encoding: "utf8" });
    if (rc.status !== 0) {
        fail(`libc_suite compile/link failed: ${rc.stderr}`);
    } else {
        const val = spawnSync("wasm-tools", ["validate", `--features=${FEATURES}`, testWasm], { encoding: "utf8" });
        if (val.status !== 0) {
            fail(`libc_suite validate failed: ${val.stderr}`);
        } else {
            let stdoutChunks = [];
            let mem = null;
            const { instance } = await WebAssembly.instantiate(fs.readFileSync(testWasm), {
                env: {
                    wasmicc_write_fd: (fd, ptr, len) => {
                        if (fd === 1 && mem) {
                            const bytes = new Uint8Array(mem.buffer, ptr, len);
                            stdoutChunks.push(Buffer.from(bytes).toString("utf8"));
                        }
                        return len;
                    },
                },
            });
            mem = instance.exports.memory;
            const ret = instance.exports.entry();
            if (ret !== 0) {
                fail(`libc_suite failed with code ${ret}`);
            }
            if (stdoutChunks.join("") !== "line1\n") {
                fail(`libc_suite stdout mismatch: expected "line1\\n", got ${JSON.stringify(stdoutChunks.join(""))}`);
            }
        }
    }

    // 9. complex.h must error (FR-CDEC-03)
    const cmpC = path.join(outDir, "test_complex.c");
    fs.writeFileSync(cmpC, "#include <complex.h>\nint main(void) { return 0; }\n");
    const rCmp = spawnSync(WASMICC, ["-I", libcInc, cmpC, "-o", path.join(outDir, "test_complex.wasm")], { encoding: "utf8" });
    if (rCmp.status === 0 || !rCmp.stderr.includes("#error")) {
        fail(`libc complex.h did not fail cleanly: status=${rCmp.status}, stderr=${rCmp.stderr}`);
    }

    // 10. setjmp.h must fail at link time (FR-CDEC-04)
    const sjC = path.join(outDir, "test_setjmp.c");
    fs.writeFileSync(sjC, "#include <setjmp.h>\nint main(void) { jmp_buf b; return setjmp(b); }\n");
    const rSj = spawnSync(WASMICC, ["-I", libcInc, sjC, "-o", path.join(outDir, "test_setjmp.wasm")], { encoding: "utf8" });
    if (rSj.status === 0 || !rSj.stderr.includes("__wasmicc_setjmp_unsupported")) {
        fail(`libc setjmp.h did not fail at link time: status=${rSj.status}, stderr=${rSj.stderr}`);
    }

    // 11. D-04 / LIB-NFR-SIZE-01: libc pack size <= 80 KB gzipped
    let libcRawParts = [];
    for (const h of fs.readdirSync(libcInc)) {
        libcRawParts.push(fs.readFileSync(path.join(libcInc, h)));
    }
    for (const o of objs.slice(0, 7)) {
        libcRawParts.push(fs.readFileSync(o));
    }
    const libcGz = zlib.gzipSync(Buffer.concat(libcRawParts)).length;
    console.log(`[libc] pack gzipped size: ${(libcGz / 1024).toFixed(2)} KB (D-04 limit <= 80 KB)`);
    if (libcGz > 80 * 1024) {
        fail(`libc pack size ${libcGz} exceeds 80 KB gzipped`);
    }
}
