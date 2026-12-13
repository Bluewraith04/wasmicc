import assert from "node:assert/strict";
import fs from "node:fs";
import http from "node:http";
import path from "node:path";
import { spawnSync } from "node:child_process";
import { chromium } from "./browser_deps/node_modules/playwright/index.mjs";
import { buildPacks } from "../scripts/build_packs.mjs";

const ROOT = process.cwd();
const WASMICC = path.join(ROOT, "build", "windows", "x64", "release", "wasmicc.exe");
const WASMICCPP = path.join(ROOT, "build", "windows", "x64", "release", "wasmicc++.exe");
const OUT_DIR = path.join(ROOT, "build", "test_out", "gpu");
const MIME = {
    ".html": "text/html; charset=utf-8",
    ".mjs": "text/javascript; charset=utf-8",
    ".js": "text/javascript; charset=utf-8",
    ".wasm": "application/wasm",
    ".json": "application/json; charset=utf-8",
};

function startServer() {
    return new Promise((resolve) => {
        const server = http.createServer((req, res) => {
            const urlPath = (req.url || "/").split("?")[0];
            if (urlPath === "/gpu_test.html") {
                res.writeHead(200, { "Content-Type": "text/html; charset=utf-8" });
                res.end(`<!doctype html><html><body><canvas id="cv1" width="64" height="64"></canvas><canvas id="cv2" width="64" height="64"></canvas></body></html>`);
                return;
            }
            const full = path.resolve(ROOT, urlPath.replace(/^\/+/, ""));
            if (!full.startsWith(ROOT) || !fs.existsSync(full) || fs.statSync(full).isDirectory()) {
                res.writeHead(404);
                res.end("not found");
                return;
            }
            res.writeHead(200, { "Content-Type": MIME[path.extname(full)] || "application/octet-stream" });
            fs.createReadStream(full).pipe(res);
        });
        server.listen(0, "127.0.0.1", () => {
            const addr = server.address();
            resolve({ server, baseUrl: `http://127.0.0.1:${addr.port}` });
        });
    });
}

async function runMockWebGpuCheck(uc2Wasm, uc3Wasm) {
    const { wasmiccCreateGpuHost } = await import("../platform/host_abi/wasmicc_gpu.mjs");
    const ops = [];
    const mockBufData = new Uint8Array(2048);
    mockBufData.set([255, 0, 0, 255]);
    const mkPass = () => ({
        setPipeline: (p) => ops.push(["setPipeline", p]),
        setBindGroup: () => ops.push(["setBindGroup"]),
        setVertexBuffer: () => ops.push(["setVertexBuffer"]),
        setIndexBuffer: () => ops.push(["setIndexBuffer"]),
        setViewport: () => {},
        draw: (n) => ops.push(["draw", n]),
        drawIndexed: (n) => ops.push(["drawIndexed", n]),
        dispatchWorkgroups: (x, y, z) => ops.push(["dispatch", x, y, z]),
        end: () => ops.push(["endPass"]),
    });
    const mockDevice = {
        lost: new Promise(() => {}),
        queue: {
            writeBuffer: () => ops.push(["writeBuffer"]),
            writeTexture: () => ops.push(["writeTexture"]),
            submit: () => ops.push(["submit"]),
        },
        createSampler: () => ({}),
        createTexture: () => ({ createView: () => ({}), destroy: () => {} }),
        createBuffer: ({ size }) => ({ size, destroy: () => {}, mapAsync: async () => {}, getMappedRange: () => mockBufData.buffer.slice(0, size), unmap: () => {} }),
        createShaderModule: ({ code }) => ({ code, getCompilationInfo: async () => ({ messages: [] }) }),
        createBindGroupLayout: () => ({}),
        createPipelineLayout: () => ({}),
        createBindGroup: () => ({}),
        createRenderPipeline: () => ({ getBindGroupLayout: () => ({}) }),
        createComputePipeline: () => ({ getBindGroupLayout: () => ({}) }),
        createCommandEncoder: () => ({
            beginRenderPass: mkPass,
            beginComputePass: mkPass,
            copyBufferToBuffer: () => ops.push(["copyB2B"]),
            copyTextureToBuffer: () => ops.push(["copyT2B"]),
            finish: () => ({}),
        }),
    };
    const prevNavDesc = Object.getOwnPropertyDescriptor(globalThis, "navigator");
    Object.defineProperty(globalThis, "navigator", {
        value: {
            gpu: {
                getPreferredCanvasFormat: () => "bgra8unorm",
                requestAdapter: async () => ({ requestDevice: async () => mockDevice }),
            },
        },
        configurable: true,
    });
    const mockCanvas = {
        width: 64,
        height: 64,
        getContext: (kind) => (kind === "webgpu" ? { configure: () => {}, getCurrentTexture: () => ({ createView: () => ({}) }) } : null),
    };
    let mem = null;
    const gpu = wasmiccCreateGpuHost({
        canvas: mockCanvas,
        preferredBackend: "webgpu",
        getMemory: () => mem,
    });
    const be = await gpu.init();
    assert.equal(be, 1, "mock WebGPU backend must be 1");

    const inst2 = (await WebAssembly.instantiate(uc2Wasm, { wasmicc_gpu: gpu.imports })).instance;
    mem = inst2.exports.memory;
    const r2 = inst2.exports.run_frame();
    assert.equal(r2, 1, "UC2 on mock WebGPU must return 1");
    await Promise.resolve();
    gpu.beginFrame();
    assert.equal(inst2.exports.check_readback(), 1, "UC2 readback on mock WebGPU must complete on next frame");

    const inst3 = (await WebAssembly.instantiate(uc3Wasm, { wasmicc_gpu: gpu.imports })).instance;
    mem = inst3.exports.memory;
    const r3 = inst3.exports.run_uc3();
    assert.equal(r3, 1, "UC3 custom WGSL + compute on mock WebGPU must return 1");
    assert.ok(ops.some((o) => o[0] === "dispatch" && o[1] === 4), "compute dispatch recorded");
    assert.ok(ops.some((o) => o[0] === "draw"), "custom render draw recorded");
    gpu.releaseAll();
    if (prevNavDesc) Object.defineProperty(globalThis, "navigator", prevNavDesc);
}

export async function runGpuTests() {
    fs.mkdirSync(OUT_DIR, { recursive: true });
    buildPacks();

    // 1. Static checks: LIB-GPU-02, LIB-NFR-SIZE-08, LIB-NFR-SIZE-06
    const hdrText = fs.readFileSync(path.join(ROOT, "runtime", "gpu", "wasm_gpu.h"), "utf8");
    const fnCount = (hdrText.match(/WASMICC_IMPORT\("wasmicc_gpu"/g) || []).length;
    assert.ok(fnCount > 0 && fnCount <= 64, `LIB-GPU-02: fnCount=${fnCount} > 64`);
    const shimBytes = fs.statSync(path.join(ROOT, "platform", "host_abi", "wasmicc_gpu.mjs")).size;
    assert.ok(shimBytes <= 16384, `LIB-NFR-SIZE-08: wasmicc_gpu.mjs=${shimBytes} B > 16384 B`);
    const manifest = JSON.parse(fs.readFileSync(path.join(ROOT, "build", "dist", "packs", "manifest.json"), "utf8"));
    assert.ok(manifest.packs.gpu && manifest.packs.gpu.gzBytes <= 48 * 1024, "LIB-NFR-SIZE-06: gpu pack <= 48 KB gz");
    console.log(`[gpu] static: fns=${fnCount}/64, shim=${shimBytes} B <= 16384 B, pack=${(manifest.packs.gpu.gzBytes / 1024).toFixed(2)} KB gz`);

    // 2. Compile UC2 (C + C++) and UC3 (C)
    const uc2C = path.join(OUT_DIR, "uc2.c");
    const uc2WasmPath = path.join(OUT_DIR, "uc2.wasm");
    const uc2Cpp = path.join(OUT_DIR, "uc2_cpp.cpp");
    const uc2CppWasm = path.join(OUT_DIR, "uc2_cpp.wasm");
    const uc3C = path.join(OUT_DIR, "uc3.c");
    const uc3WasmPath = path.join(OUT_DIR, "uc3.wasm");

    fs.writeFileSync(uc2C, `#include <wasm_gpu.h>
#include <string.h>

static uint32_t g_tex = 0;
static uint32_t g_rb = 0;
static uint8_t g_rb_px[16];
static char g_err[128];

__attribute__((export_name("run_frame")))
int run_frame(void) {
    uint32_t px[4] = { 0xff00ffffu, 0xff00ffffu, 0xff00ffffu, 0xff00ffffu };
    wasm_gpu_tex_t t = wasm_gpu_tex_create(2, 2, WASM_GPU_TEX_RGBA8, px);
    if (!t) return -10;
    g_tex = t;

    wasm_gpu_tex_t rt = wasm_gpu_tex_create(64, 64, WASM_GPU_TEX_RGBA8, 0);
    if (!rt) return -11;

    float vp[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    wasm_gpu_3d_set_view_proj(vp);
    wasm_gpu_3d_set_light(0.0f, 0.0f, -1.0f, 0xffffffffu, 0x333333ffu);

    wasm_gpu_3d_vertex_t verts[3] = {
        {{ -0.5f, -0.5f, 0.2f }, { 0, 0, 1 }, { 0, 0 }, 0xff0000ffu},
        {{  0.5f, -0.5f, 0.2f }, { 0, 0, 1 }, { 1, 0 }, 0x00ff00ffu},
        {{  0.0f,  0.5f, 0.2f }, { 0, 0, 1 }, { 0.5f, 1 }, 0x0000ffffu},
    };
    uint32_t idx[3] = { 0, 1, 2 };

    // Render to offscreen RGBA8 texture (for deterministic readback) + display canvas
    if (wasm_gpu_begin_pass(rt, 0x102030ffu, 1) != 0) return -12;
    wasm_gpu_2d_rect(4.0f, 4.0f, 20.0f, 20.0f, 0xff0000ffu);
    wasm_gpu_2d_tri(36.0f, 4.0f, 56.0f, 4.0f, 46.0f, 24.0f, 0x00ff00ffu);
    wasm_gpu_2d_tex_rect(t, 4.0f, 36.0f, 16.0f, 16.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0xffffffffu);
    wasm_gpu_3d_draw_mesh(verts, 3, idx, 3, 0, 0);
    wasm_gpu_end_pass();

    if (wasm_gpu_begin_pass(0, 0x102030ffu, 1) != 0) return -13;
    wasm_gpu_2d_rect(4.0f, 4.0f, 20.0f, 20.0f, 0xff0000ffu);
    wasm_gpu_2d_tri(36.0f, 4.0f, 56.0f, 4.0f, 46.0f, 24.0f, 0x00ff00ffu);
    wasm_gpu_2d_tex_rect(t, 4.0f, 36.0f, 16.0f, 16.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0xffffffffu);
    wasm_gpu_3d_draw_mesh(verts, 3, idx, 3, 0, 0);
    wasm_gpu_end_pass();

    memset(g_rb_px, 0, sizeof(g_rb_px));
    g_rb = wasm_gpu_readback_tex(rt, 10, 10, 2, 2, g_rb_px, 0);
    if (!g_rb) return -14;
    // Before next frame starts, readback must still be pending
    if (wasm_gpu_readback_poll(g_rb) != WASM_GPU_READBACK_PENDING) return -15;
    return 1;
}

__attribute__((export_name("check_readback")))
int check_readback(void) {
    if (wasm_gpu_readback_poll(g_rb) != WASM_GPU_READBACK_DONE) return -20;
    return (g_rb_px[0] > 200 && g_rb_px[1] < 20) ? 1 : -21;
}

__attribute__((export_name("test_errors")))
int test_errors(void) {
    // Zero/invalid handle error (LIB-GPU-03)
    if (wasm_gpu_buf_destroy(0) == 0) return -30;
    wasm_gpu_last_error(g_err, sizeof(g_err));
    if (g_err[0] == 0) return -31;

    if (wasm_gpu_backend() == WASM_GPU_BACKEND_WEBGL2) {
        const char *wgsl = "@vertex fn vs() -> @builtin(position) vec4f { return vec4f(0.0); }";
        if (wasm_gpu_shader_create(WASM_GPU_STAGE_VERTEX, wgsl, (uint32_t)strlen(wgsl)) != 0) return -32;
        wasm_gpu_last_error(g_err, sizeof(g_err));
        if (!strstr(g_err, "custom shaders need WebGPU")) return -33;
        if (wasm_gpu_compute_create(wgsl, (uint32_t)strlen(wgsl), 1, 1, 1) != 0) return -34;
        wasm_gpu_last_error(g_err, sizeof(g_err));
        if (!strstr(g_err, "compute is unavailable")) return -35;
    }
    return 1;
}
`);

    fs.writeFileSync(uc2Cpp, `#include <wasm_gpu.h>
extern "C" __attribute__((export_name("be"))) int be(void) { return wasm_gpu_backend(); }
`);

    fs.writeFileSync(uc3C, `#include <wasm_gpu.h>
#include <string.h>

__attribute__((export_name("run_uc3")))
int run_uc3(void) {
    if (!wasm_gpu_has_compute()) return -1;
    const char *cs = "@group(0) @binding(0) var<storage, read_write> d: array<vec4f>; @compute @workgroup_size(1) fn main(@builtin(global_invocation_id) id: vec3u) { d[id.x] = vec4f(0.0, 0.0, 0.0, 1.0); }";
    const char *vs = "struct O { @builtin(position) p: vec4f } @vertex fn vs(@location(0) pos: vec4f) -> O { var o: O; o.p = pos; return o; }";
    const char *fs = "@fragment fn fs() -> @location(0) vec4f { return vec4f(1.0, 0.0, 1.0, 1.0); }";
    wasm_gpu_buf_t sb = wasm_gpu_buf_create(WASM_GPU_BUF_STORAGE | WASM_GPU_BUF_VERTEX, 64, 0);
    wasm_gpu_compute_t cp = wasm_gpu_compute_create(cs, (uint32_t)strlen(cs), 1, 1, 1);
    wasm_gpu_bind_buffer(0, sb, 0);
    wasm_gpu_compute_dispatch(cp, 4, 1, 1);
    wasm_gpu_shader_t vsh = wasm_gpu_shader_create(WASM_GPU_STAGE_VERTEX, vs, (uint32_t)strlen(vs));
    wasm_gpu_shader_t fsh = wasm_gpu_shader_create(WASM_GPU_STAGE_FRAGMENT, fs, (uint32_t)strlen(fs));
    uint32_t attrs[3] = { 0, 0, 2 };
    wasm_gpu_pipeline_t pipe = wasm_gpu_pipeline_create(vsh, fsh, 16, attrs, 1, WASM_GPU_PRIM_TRIANGLES, WASM_GPU_BLEND_NONE, WASM_GPU_DEPTH_NONE);
    wasm_gpu_begin_pass(0, 0x000000ffu, 0);
    wasm_gpu_bind_buffer(0, sb, 0);
    wasm_gpu_draw(pipe, 3, 0, 0);
    wasm_gpu_end_pass();
    wasm_gpu_release_all();
    return 1;
}
`);

    const incGpu = path.join(ROOT, "runtime", "gpu");
    const incLibc = path.join(ROOT, "runtime", "libc", "include");
    const stringC = path.join(ROOT, "runtime", "libc", "src", "string.c");

    for (const [cmd, args, label] of [
        [WASMICC, ["-I", incGpu, "-I", incLibc, "-o", uc2WasmPath, uc2C, stringC], "uc2.c"],
        [WASMICCPP, ["-I", incGpu, "-I", incLibc, "-o", uc2CppWasm, uc2Cpp], "uc2_cpp.cpp"],
        [WASMICC, ["-I", incGpu, "-I", incLibc, "-o", uc3WasmPath, uc3C, stringC], "uc3.c"],
    ]) {
        const r = spawnSync(cmd, args, { encoding: "utf8" });
        if (r.status !== 0) {
            throw new Error(`compile ${label} failed:\n${r.stderr}`);
        }
    }

    // 3. LIB-GPU-26: Native runner refuses wasmicc_gpu with message naming gpu
    const rNative = spawnSync("node", [path.join(ROOT, "platform", "host_abi", "wasmicc_run.mjs"), uc2WasmPath], { encoding: "utf8" });
    assert.notEqual(rNative.status, 0, "LIB-GPU-26: native runner must refuse wasmicc_gpu");
    assert.ok(/gpu/i.test(rNative.stderr), `LIB-GPU-26: expected message naming gpu, got: ${rNative.stderr}`);

    // 4. Playwright Chrome/Chromium verification (WebGL2 + live Chrome WebGPU)
    const { server, baseUrl } = await startServer();
    let browser;
    try {
        browser = await chromium.launch({ channel: "chrome", headless: true });
    } catch {
        browser = await chromium.launch({ headless: true, args: ["--enable-unsafe-webgpu", "--use-gl=angle"] });
    }
    let webgpuInChrome = false;
    try {
        const page = await browser.newPage();
        await page.goto(`${baseUrl}/gpu_test.html`);
        const res = await page.evaluate(async () => {
            const { wasmiccCreateGpuHost } = await import("/platform/host_abi/wasmicc_gpu.mjs");
            const uc2Bytes = new Uint8Array(await (await fetch("/build/test_out/gpu/uc2.wasm")).arrayBuffer());
            const uc3Bytes = new Uint8Array(await (await fetch("/build/test_out/gpu/uc3.wasm")).arrayBuffer());

            const runGl = async () => {
                const cv = document.getElementById("cv1");
                let mem = null;
                const gpu = wasmiccCreateGpuHost({ canvas: cv, preferredBackend: "webgl2", getMemory: () => mem });
                const be = await gpu.init();
                if (be !== 2) return { ok: false, reason: `expected webgl2 (2), got ${be}` };
                const inst = (await WebAssembly.instantiate(uc2Bytes, { wasmicc_gpu: gpu.imports })).instance;
                mem = inst.exports.memory;
                const r1 = inst.exports.run_frame();
                await Promise.resolve();
                gpu.beginFrame();
                const r2 = inst.exports.check_readback();
                const r3 = inst.exports.test_errors();
                const gl = cv.getContext("webgl2");
                const px = new Uint8Array(64 * 64 * 4);
                gl.readPixels(0, 0, 64, 64, gl.RGBA, gl.UNSIGNED_BYTE, px);
                // WebGL readPixels is bottom-up: row = 63 - y
                const at = (x, y) => {
                    const i = ((63 - y) * 64 + x) * 4;
                    return [px[i], px[i + 1], px[i + 2], px[i + 3]];
                };
                gpu.releaseAll();
                return { ok: true, be, r1, r2, r3, redBox: at(10, 10), greenTri: at(46, 14), texBox: at(10, 42), px };
            };

            const glRes = await runGl();
            let wgpuRes = { available: false, error: null };
            if (navigator.gpu) {
                try {
                    const ad = await navigator.gpu.requestAdapter();
                    if (ad) {
                        const cv2 = document.getElementById("cv2");
                        let mem2 = null;
                        const gpu2 = wasmiccCreateGpuHost({ canvas: cv2, preferredBackend: "webgpu", getMemory: () => mem2 });
                        const be2 = await gpu2.init();
                        if (be2 === 1) {
                            const inst2 = (await WebAssembly.instantiate(uc2Bytes, { wasmicc_gpu: gpu2.imports })).instance;
                            mem2 = inst2.exports.memory;
                            const r1 = inst2.exports.run_frame();
                            const inst3 = (await WebAssembly.instantiate(uc3Bytes, { wasmicc_gpu: gpu2.imports })).instance;
                            mem2 = inst3.exports.memory;
                            const r3 = inst3.exports.run_uc3();
                            gpu2.releaseAll();
                            wgpuRes = { available: true, be2, r1, r3, error: null };
                        } else {
                            wgpuRes = { available: false, error: `init returned backend=${be2}` };
                        }
                    }
                } catch (e) {
                    wgpuRes = { available: false, error: String(e && e.stack ? e.stack : e) };
                }
            }
            return { glRes, wgpuRes };
        });

        assert.ok(res.glRes.ok, `WebGL2 init failed: ${res.glRes.reason}`);
        assert.equal(res.glRes.r1, 1, "UC2 WebGL2 run_frame");
        assert.equal(res.glRes.r2, 1, "UC2 WebGL2 async readback");
        assert.equal(res.glRes.r3, 1, "UC2 WebGL2 error/handle checks");
        assert.ok(res.glRes.redBox[0] > 200 && res.glRes.redBox[1] < 20, `WebGL2 redBox=${res.glRes.redBox}`);
        assert.ok(res.glRes.greenTri[1] > 200 && res.glRes.greenTri[0] < 20, `WebGL2 greenTri=${res.glRes.greenTri}`);
        assert.ok(res.glRes.texBox[0] > 200 && res.glRes.texBox[1] > 200 && res.glRes.texBox[2] < 20, `WebGL2 texBox=${res.glRes.texBox}`);
        webgpuInChrome = Boolean(res.wgpuRes.available);
        if (res.wgpuRes.error) {
            throw new Error(`Live Chrome WebGPU failed: ${res.wgpuRes.error}`);
        }
        assert.ok(webgpuInChrome, "Live Chrome WebGPU adapter must be available");
        assert.equal(res.wgpuRes.be2, 1, "Live Chrome WebGPU backend == 1");
        assert.equal(res.wgpuRes.r1, 1, "UC2 live Chrome WebGPU run_frame");
        assert.equal(res.wgpuRes.r3, 1, "UC3 live Chrome WebGPU run_uc3");
        console.log(`[gpu] Chromium WebGL2 PASSED (red=${res.glRes.redBox}, green=${res.glRes.greenTri}, tex=${res.glRes.texBox}), Chrome WebGPU adapter=${webgpuInChrome} (UC2=${res.wgpuRes.r1}, UC3=${res.wgpuRes.r3})`);
    } finally {
        await browser.close();
        server.close();
    }

    // 5. Mock WebGPU check (always run so WebGPU JS shim code paths are exercised even when headless Chromium has no GPU adapter)
    await runMockWebGpuCheck(fs.readFileSync(uc2WasmPath), fs.readFileSync(uc3WasmPath));
    console.log(`[gpu] Mock WebGPU UC2+UC3 PASSED`);

    return { webgpuInChrome };
}

if (import.meta.url === `file://${process.argv[1].replace(/\\/g, "/")}` ||
    process.argv[1]?.endsWith("gpu_tests.mjs")) {
    runGpuTests().catch((err) => {
        console.error(err);
        process.exit(1);
    });
}
