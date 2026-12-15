import fs from "node:fs";
import path from "node:path";
import { spawnSync } from "node:child_process";
import { performance } from "node:perf_hooks";
import { EXE_EXT } from "../scripts/paths.mjs";

const WORKLOADS = [
    {
        name: "int_numeric",
        code: `#ifdef NATIVE_BENCH
#include <stdio.h>
#include <time.h>
#else
#include <wasmicc.h>
#endif
#include <stdint.h>

static uint32_t sieve_sum(void) {
    uint8_t flags[4096];
    uint32_t sum = 0u;
    for (int rep = 0; rep < 300; rep++) {
        for (int i = 0; i < 4096; i++) flags[i] = 1;
        flags[0] = 0; flags[1] = 0;
        for (int i = 2; i * i < 4096; i++) {
            if (flags[i]) {
                for (int j = i * i; j < 4096; j += i) flags[j] = 0;
            }
        }
        for (int i = 0; i < 4096; i++) {
            if (flags[i]) sum += (uint32_t)i;
        }
    }
    return sum;
}

#ifndef NATIVE_BENCH
WASMICC_EXPORT("bench_run")
#endif
uint32_t bench_run(void) {
    return sieve_sum();
}

#ifdef NATIVE_BENCH
int main(void) {
    clock_t t0 = clock();
    volatile uint32_t r = bench_run();
    clock_t t1 = clock();
    double ms = (double)(t1 - t0) * 1000.0 / (double)CLOCKS_PER_SEC;
    printf("%.3f %u\\n", ms > 0.1 ? ms : 0.1, (unsigned)r);
    return 0;
}
#endif
`,
    },
    {
        name: "float_numeric",
        code: `#ifdef NATIVE_BENCH
#include <stdio.h>
#include <time.h>
#else
#include <wasmicc.h>
#endif

#ifndef NATIVE_BENCH
WASMICC_EXPORT("bench_run")
#endif
int bench_run(void) {
    int total = 0;
    for (int py = 0; py < 120; py++) {
        double cy = ((double)py / 60.0) - 1.0;
        for (int px = 0; px < 120; px++) {
            double cx = ((double)px / 60.0) - 1.5;
            double x = 0.0, y = 0.0;
            int it = 0;
            while (x * x + y * y <= 4.0 && it < 128) {
                double nx = x * x - y * y + cx;
                y = 2.0 * x * y + cy;
                x = nx;
                it++;
            }
            total += it;
        }
    }
    return total;
}

#ifdef NATIVE_BENCH
int main(void) {
    clock_t t0 = clock();
    volatile int r = bench_run();
    clock_t t1 = clock();
    double ms = (double)(t1 - t0) * 1000.0 / (double)CLOCKS_PER_SEC;
    printf("%.3f %d\\n", ms > 0.1 ? ms : 0.1, r);
    return 0;
}
#endif
`,
    },
    {
        name: "pointer_heavy",
        code: `#ifdef NATIVE_BENCH
#include <stdio.h>
#include <time.h>
#else
#include <wasmicc.h>
#endif

struct Node {
    int val;
    struct Node *next;
};

static struct Node nodes[2048];

#ifndef NATIVE_BENCH
WASMICC_EXPORT("bench_run")
#endif
int bench_run(void) {
    for (int i = 0; i < 2048; i++) {
        nodes[i].val = (i * 7 + 3) & 255;
        nodes[i].next = &nodes[(i + 17) & 2047];
    }
    int sum = 0;
    struct Node *cur = &nodes[0];
    for (int step = 0; step < 2000000; step++) {
        sum += cur->val;
        cur = cur->next;
    }
    return sum;
}

#ifdef NATIVE_BENCH
int main(void) {
    clock_t t0 = clock();
    volatile int r = bench_run();
    clock_t t1 = clock();
    double ms = (double)(t1 - t0) * 1000.0 / (double)CLOCKS_PER_SEC;
    printf("%.3f %d\\n", ms > 0.1 ? ms : 0.1, r);
    return 0;
}
#endif
`,
    },
    {
        name: "memory_copy",
        code: `#ifdef NATIVE_BENCH
#include <stdio.h>
#include <time.h>
#include <string.h>
#else
#include <wasmicc.h>
#include <string.h>
#endif
#include <stdint.h>

static uint8_t src_buf[16384];
static uint8_t dst_buf[16384];

#ifndef NATIVE_BENCH
WASMICC_EXPORT("bench_run")
#endif
int bench_run(void) {
    for (int i = 0; i < 16384; i++) src_buf[i] = (uint8_t)(i & 255);
    int acc = 0;
    for (int r = 0; r < 1500; r++) {
        memcpy(dst_buf, src_buf, 16384);
        acc += dst_buf[r & 16383];
        src_buf[r & 16383] = (uint8_t)acc;
    }
    return acc;
}

#ifdef NATIVE_BENCH
int main(void) {
    clock_t t0 = clock();
    volatile int r = bench_run();
    clock_t t1 = clock();
    double ms = (double)(t1 - t0) * 1000.0 / (double)CLOCKS_PER_SEC;
    printf("%.3f %d\\n", ms > 0.1 ? ms : 0.1, r);
    return 0;
}
#endif
`,
    },
];

export async function runPerfBench({ WASMICC, OUT_DIR, fail }) {
    const ROOT = process.cwd();
    const outDir = path.join(OUT_DIR, "perf_bench");
    fs.mkdirSync(outDir, { recursive: true });

    const libcInc = path.join(ROOT, "runtime", "libc", "include");
    const libcSrcDir = path.join(ROOT, "runtime", "libc", "src");
    const libcObjs = [];
    for (const f of ["malloc.c", "string.c", "ctype.c", "stdlib.c", "math.c", "stdio.c", "misc.c"]) {
        const obj = path.join(outDir, `libc_${f}.o`);
        {
            const r = spawnSync(WASMICC, ["-c", "-I", libcInc, path.join(libcSrcDir, f), "-o", obj], { encoding: "utf8" });
            if (r.status !== 0) {
                fail(`perf_bench libc -c ${f} failed:\n${r.stderr}`);
                return;
            }
        }
        libcObjs.push(obj);
    }

    // Add stb_image decode workload (NFR-PERF-07)
    const stbPath = path.join(ROOT, "tests", "fixtures", "stb_image.h").replace(/\\/g, "/");
    const allWorkloads = [
        ...WORKLOADS,
        {
            name: "stb_image",
            extraFlags: [`-I${libcInc}`],
            code: `#ifdef NATIVE_BENCH
#include <stdio.h>
#include <time.h>
#else
#include <wasmicc.h>
#endif
#define STBI_NO_STDIO
#define STBI_NO_THREAD_LOCALS
#define STB_IMAGE_IMPLEMENTATION
#include "${stbPath}"

static const unsigned char k_bmp[70] = {
    0x42,0x4D, 0x46,0x00,0x00,0x00, 0x00,0x00, 0x00,0x00, 0x36,0x00,0x00,0x00,
    0x28,0x00,0x00,0x00, 0x02,0x00,0x00,0x00, 0x02,0x00,0x00,0x00,
    0x01,0x00, 0x18,0x00, 0x00,0x00,0x00,0x00, 0x10,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,
    0x00,0x00,0xFF, 0x00,0xFF,0x00, 0x00,0x00,
    0xFF,0x00,0x00, 0xFF,0xFF,0xFF, 0x00,0x00
};

#ifndef NATIVE_BENCH
WASMICC_EXPORT("bench_run")
#endif
int bench_run(void) {
    int sum = 0;
    for (int i = 0; i < 400; i++) {
        int w = 0, h = 0, c = 0;
        unsigned char *px = stbi_load_from_memory(k_bmp, sizeof(k_bmp), &w, &h, &c, 4);
        if (px) {
            sum += px[0] + px[4];
            stbi_image_free(px);
        }
    }
    return sum;
}

#ifdef NATIVE_BENCH
int main(void) {
    clock_t t0 = clock();
    volatile int r = bench_run();
    clock_t t1 = clock();
    double ms = (double)(t1 - t0) * 1000.0 / (double)CLOCKS_PER_SEC;
    printf("%.3f %d\\n", ms > 0.1 ? ms : 0.1, r);
    return 0;
}
#endif
`,
        },
    ];

    const ratios = [];
    for (const wl of allWorkloads) {
        const cPath = path.join(outDir, `${wl.name}.c`);
        const wPath = path.join(outDir, `${wl.name}.wasm`);
        const exePath = path.join(outDir, `${wl.name}_native${EXE_EXT}`);
        fs.writeFileSync(cPath, wl.code, "utf8");

        const compW = spawnSync(
            WASMICC,
            ["-I", libcInc, cPath, ...libcObjs, "-o", wPath],
            { encoding: "utf8" }
        );
        if (compW.status !== 0) {
            fail(`perf_bench ${wl.name} wasmicc compile failed:\n${compW.stderr}`);
            continue;
        }
        const compN = spawnSync(
            "zig",
            ["cc", "-O2", "-DNATIVE_BENCH", cPath, "-o", exePath],
            { encoding: "utf8" }
        );
        if (compN.status !== 0) {
            fail(`perf_bench ${wl.name} native zig cc failed:\n${compN.stderr}`);
            continue;
        }

        const { instance } = await WebAssembly.instantiate(fs.readFileSync(wPath), {
            env: {
                wasmicc_read_fd: () => 0, wasmicc_write_fd: () => 0,
                wasmicc_exit: (code) => { throw new Error(`exit(${code})`); },
            },
        });
        // Warmup + 3 timed runs
        instance.exports.bench_run();
        const wTimes = [];
        let wRes = 0;
        for (let i = 0; i < 3; i++) {
            const t0 = performance.now();
            wRes = instance.exports.bench_run();
            wTimes.push(performance.now() - t0);
        }
        wTimes.sort((a, b) => a - b);
        const wMs = wTimes[1];

        const nTimes = [];
        let nRes = 0;
        for (let i = 0; i < 3; i++) {
            const runN = spawnSync(exePath, [], { encoding: "utf8" });
            const parts = runN.stdout.trim().split(/\s+/);
            nTimes.push(parseFloat(parts[0] || "1"));
            nRes = parseInt(parts[1] || "0", 10);
        }
        nTimes.sort((a, b) => a - b);
        const nMs = nTimes[1];

        if ((wRes | 0) !== (nRes | 0)) {
            fail(`perf_bench ${wl.name} result mismatch: wasm=${wRes} native=${nRes}`);
        }
        const ratio = wMs / Math.max(nMs, 0.1);
        ratios.push(ratio);
        console.log(`[perf] ${wl.name}: wasmicc=${wMs.toFixed(2)}ms, native-O2=${nMs.toFixed(2)}ms, ratio=${ratio.toFixed(2)}x`);
    }

    if (ratios.length > 0) {
        const geomean = Math.exp(ratios.reduce((a, r) => a + Math.log(r), 0) / ratios.length);
        console.log(`[perf] geometric mean ratio (NFR-PERF-05 limit <= 5.00x): ${geomean.toFixed(2)}x`);
        return { geomean, ratios };
    }
    return null;
}
