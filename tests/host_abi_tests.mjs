import fs from "node:fs";
import path from "node:path";
import { spawnSync } from "node:child_process";
import {
    WASMICC_HOST_ABI_VERSION,
    wasmiccCreateHost,
    validateModuleImports,
} from "../platform/host_abi/wasmicc_host.mjs";

export async function runHostAbiTests({ WASMICC, OUT_DIR, FEATURES, fail }) {
    const ROOT = process.cwd();
    const outDir = path.join(OUT_DIR, "host_abi_tests");
    fs.mkdirSync(outDir, { recursive: true });
    const libcInc = path.join(ROOT, "runtime", "libc", "include");
    const libcOutDir = path.join(OUT_DIR, "libc_tests");
    const libcObjs = ["malloc", "string", "ctype", "stdlib", "math", "stdio", "misc"].map(
        (n) => path.join(libcOutDir, `${n}.o`)
    );

    const appC = path.join(outDir, "host_app.c");
    const appW = path.join(outDir, "host_app.wasm");
    fs.writeFileSync(
        appC,
        `#include <stdint.h>
#include <stdio.h>
#include <wasmicc.h>

WASMICC_IMPORT("wasmicc_gfx", "gfx_init") int gfx_init(int w, int h);
WASMICC_IMPORT("wasmicc_gfx", "gfx_clear") void gfx_clear(uint32_t rgba);
WASMICC_IMPORT("wasmicc_gfx", "gfx_fill_rect") void gfx_fill_rect(int x, int y, int w, int h, uint32_t rgba);
WASMICC_IMPORT("wasmicc_gfx", "gfx_present") int gfx_present(const uint32_t *fb, int w, int h);
WASMICC_IMPORT("wasmicc_input", "input_key_down") int input_key_down(int code);
WASMICC_IMPORT("wasmicc_input", "input_poll_events") int input_poll_events(void *out, int max_ev);
WASMICC_IMPORT("wasmicc_audio", "audio_init") int audio_init(int rate, int ch, int frames);
WASMICC_IMPORT("wasmicc_audio", "audio_submit_pcm") int audio_submit_pcm(const float *pcm, int frames);
WASMICC_IMPORT("wasmicc_sys", "sys_abi_version") int sys_abi_version(void);
WASMICC_IMPORT("wasmicc_sys", "sys_monotonic_ms") double sys_monotonic_ms(void);
WASMICC_IMPORT("wasmicc_sys", "sys_wall_time_sec") int64_t sys_wall_time_sec(void);
WASMICC_IMPORT("wasmicc_sys", "sys_kv_get") int sys_kv_get(const char *k, int kl, char *v, int vc);
WASMICC_IMPORT("wasmicc_sys", "sys_kv_set") int sys_kv_set(const char *k, int kl, const char *v, int vl);

WASMICC_EXPORT("run_all")
int run_all(void) {
    if (sys_abi_version() != ${WASMICC_HOST_ABI_VERSION}) return 1;
    if (gfx_init(16, 16) != 0) return 2;
    gfx_clear(0x112233ffu);
    gfx_fill_rect(2, 2, 4, 4, 0xff0000ffu);

    uint32_t fb[16];
    for (int i = 0; i < 16; i++) fb[i] = 0xff00ff00u;
    if (gfx_present(fb, 4, 4) != 0) return 3;

    int32_t evs[16];
    int n_ev = input_poll_events(evs, 4);
    if (n_ev < 0) return 4;
    (void)input_key_down(65);

    if (audio_init(44100, 2, 128) != 0) return 5;
    float pcm[8] = { 0.1f, -0.1f, 0.2f, -0.2f, 0.0f, 0.0f, 0.5f, -0.5f };
    if (audio_submit_pcm(pcm, 4) != 4) return 6;

    double t = sys_monotonic_ms();
    int64_t wall = sys_wall_time_sec();
    if (t < 0.0 || wall < 1700000000LL) return 7;

    char prev[16];
    int got = sys_kv_get("runs", 4, prev, 15);
    int next_val = (got > 0 && prev[0] >= '0' && prev[0] <= '8') ? (prev[0] - '0' + 1) : 1;
    char outc = (char)('0' + next_val);
    if (sys_kv_set("runs", 4, &outc, 1) != 0) return 8;

    printf("abi=%d runs=%d\\n", sys_abi_version(), next_val);
    return 0;
}
`,
        "utf8"
    );

    const comp = spawnSync(WASMICC, ["-I", libcInc, appC, ...libcObjs, "-o", appW], { encoding: "utf8" });
    if (comp.status !== 0) {
        fail(`host_abi host_app compile failed:\n${comp.stderr}`);
        return;
    }
    const val = spawnSync("wasm-tools", ["validate", `--features=${FEATURES}`, appW], { encoding: "utf8" });
    if (val.status !== 0) {
        fail(`host_abi host_app validate failed:\n${val.stderr}`);
        return;
    }

    const appBytes = fs.readFileSync(appW);
    const appMod = await WebAssembly.compile(appBytes);
    validateModuleImports(appMod, { allowJs: false, extensions: [] });

    // 1. Run in browser shim
    let stdoutText = "";
    const browserHost = wasmiccCreateHost({
        onStdout: (s) => { stdoutText += s; },
        onStderr: () => {},
    });
    browserHost.pushEvent(1, 65, 1);
    const inst = await WebAssembly.instantiate(appMod, browserHost.importObject);
    browserHost.bindMemory(inst.exports.memory);
    const rcBrowser = inst.exports.run_all();
    if (rcBrowser !== 0) {
        fail(`host_abi browser shim run_all returned ${rcBrowser}`);
    }
    const fbInfo = browserHost.getFramebuffer();
    if (fbInfo.width !== 4 || fbInfo.height !== 4 || fbInfo.data[1] !== 255) {
        fail(`host_abi framebuffer mismatch: ${fbInfo.width}x${fbInfo.height} g=${fbInfo.data[1]}`);
    }
    if (browserHost.getAudioStats().queuedFrames !== 4) {
        fail(`host_abi audio queuedFrames expected 4, got ${browserHost.getAudioStats().queuedFrames}`);
    }
    if (!stdoutText.includes(`abi=${WASMICC_HOST_ABI_VERSION} runs=1`)) {
        fail(`host_abi stdout mismatch: ${JSON.stringify(stdoutText)}`);
    }

    // 2. Run identical .wasm in native runner twice (FR-HOST-06 + persistent KV)
    const kvFile = path.join(outDir, "runner_kv.json");
    if (fs.existsSync(kvFile)) fs.unlinkSync(kvFile);
    const runnerScript = path.join(ROOT, "platform", "host_abi", "wasmicc_run.mjs");
    const r1 = spawnSync("node", [runnerScript, `--kv=${kvFile}`, "--entry=run_all", appW], { encoding: "utf8" });
    if (r1.status !== 0 || !r1.stdout.includes("runs=1")) {
        fail(`host_abi native runner run 1 failed (status=${r1.status}):\n${r1.stdout}\n${r1.stderr}`);
    }
    const r2 = spawnSync("node", [runnerScript, `--kv=${kvFile}`, "--entry=run_all", appW], { encoding: "utf8" });
    if (r2.status !== 0 || !r2.stdout.includes("runs=2")) {
        fail(`host_abi native runner run 2 failed (status=${r2.status}):\n${r2.stdout}\n${r2.stderr}`);
    }

    // 3. Refusal checks: unsupported extension group (wasmicc_gpu) and wasmicc_js (LIB-ENV-16)
    const gpuC = path.join(outDir, "need_gpu.c");
    const gpuW = path.join(outDir, "need_gpu.wasm");
    fs.writeFileSync(
        gpuC,
        `#include <wasmicc.h>\nWASMICC_IMPORT("wasmicc_gpu", "gpu_init") int gpu_init(void);\nWASMICC_EXPORT("main") int main(void) { return gpu_init(); }\n`,
        "utf8"
    );
    spawnSync(WASMICC, [gpuC, "-o", gpuW], { encoding: "utf8" });
    const gpuRun = spawnSync("node", [runnerScript, gpuW], { encoding: "utf8" });
    if (gpuRun.status === 0 || !gpuRun.stderr.includes("wasmicc_gpu")) {
        fail(`host_abi expected refusal naming wasmicc_gpu, got status=${gpuRun.status} stderr=${gpuRun.stderr}`);
    }

    const jsC = path.join(outDir, "need_js.c");
    const jsW = path.join(outDir, "need_js.wasm");
    fs.writeFileSync(
        jsC,
        `#include <wasmicc.h>\nWASMICC_IMPORT("wasmicc_js", "alert_msg") void alert_msg(int x);\nWASMICC_EXPORT("main") int main(void) { alert_msg(1); return 0; }\n`,
        "utf8"
    );
    spawnSync(WASMICC, [jsC, "-o", jsW], { encoding: "utf8" });
    const jsRun = spawnSync("node", [runnerScript, jsW], { encoding: "utf8" });
    if (jsRun.status === 0 || !jsRun.stderr.includes("wasmicc_js")) {
        fail(`LIB-ENV-16 expected refusal naming wasmicc_js, got status=${jsRun.status} stderr=${jsRun.stderr}`);
    }

    // 4. LIB-HOST-07: Fuzz all host shim functions with 5,000 adversarial calls
    const fuzzMem = new WebAssembly.Memory({ initial: 1 });
    const fuzzHost = wasmiccCreateHost({ memory: fuzzMem, onStdout: () => {}, onStderr: () => {} });
    const fns = [];
    for (const grp of ["wasmicc_gfx", "wasmicc_input", "wasmicc_audio", "wasmicc_sys", "env"]) {
        for (const [name, fn] of Object.entries(fuzzHost.importObject[grp])) {
            if (grp === "env" && name === "wasmicc_exit") continue; // throws by design to end the program
            fns.push({ name: `${grp}.${name}`, fn });
        }
    }
    let rng = 0x12345678;
    const nextInt = () => {
        rng ^= rng << 13;
        rng ^= rng >>> 17;
        rng ^= rng << 5;
        return rng | 0;
    };
    const vals = [0, 1, -1, 4, 16, 65536, 65535, 0x7fffffff, -0x80000000, 0xffffffff, NaN, Infinity, -Infinity];
    for (let i = 0; i < 5000; i++) {
        const entry = fns[(nextInt() >>> 0) % fns.length];
        const args = [];
        for (let a = 0; a < 6; a++) {
            args.push(((nextInt() & 1) === 0) ? vals[(nextInt() >>> 0) % vals.length] : nextInt());
        }
        try {
            entry.fn(...args);
        } catch (err) {
            fail(`LIB-HOST-07: ${entry.name} threw uncaught exception: ${err}`);
            break;
        }
    }
}
