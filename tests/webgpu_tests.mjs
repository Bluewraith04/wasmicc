import assert from "node:assert/strict";
import fs from "node:fs";
import http from "node:http";
import path from "node:path";
import { spawnSync } from "node:child_process";
import { chromium } from "./browser_deps/node_modules/playwright/index.mjs";
import { buildPacks } from "../scripts/build_packs.mjs";
import { wasmiccCreateWebGpuHost } from "../platform/host_abi/wasmicc_webgpu.mjs";

const ROOT = process.cwd();
const WASMICC = path.join(ROOT, "build", "windows", "x64", "release", "wasmicc.exe");
const WASMICCPP = path.join(ROOT, "build", "windows", "x64", "release", "wasmicc++.exe");
const OUT_DIR = path.join(ROOT, "build", "test_out", "webgpu");

function compileWgpu(srcName, code, compiler = WASMICC) {
    const srcPath = path.join(OUT_DIR, srcName);
    const wasmPath = path.join(OUT_DIR, srcName.replace(/\.(c|cpp)$/, ".wasm"));
    fs.writeFileSync(srcPath, code);
    const incWgpu = path.join(ROOT, "runtime", "webgpu");
    const incLibc = path.join(ROOT, "runtime", "libc", "include");
    const r = spawnSync(compiler, [
        "-I", incWgpu, "-I", incLibc, "-o", wasmPath, srcPath,
        path.join(ROOT, "runtime", "webgpu", "webgpu.c"),
        path.join(ROOT, "runtime", "libc", "src", "string.c"),
        path.join(ROOT, "runtime", "libc", "src", "malloc.c"),
    ], { encoding: "utf8" });
    if (r.status !== 0) throw new Error(`compile ${srcName} failed:\n${r.stderr}`);
    const v = spawnSync("wasm-tools", ["validate", wasmPath], { encoding: "utf8" });
    if (v.status !== 0) throw new Error(`wasm-tools validate ${srcName} failed:\n${v.stderr}`);
    return fs.readFileSync(wasmPath);
}

function makeMockWebGpuEnv() {
    const ops = [];
    const mapped = new Uint32Array([42, 84, 126, 168]);
    const mkPass = (tag) => ({
        setPipeline: () => ops.push(`${tag}:pipe`),
        setBindGroup: () => ops.push(`${tag}:bg`),
        setVertexBuffer: () => ops.push(`${tag}:vb`),
        setIndexBuffer: () => ops.push(`${tag}:ib`),
        draw: (n) => ops.push(`${tag}:draw(${n})`),
        drawIndexed: (n) => ops.push(`${tag}:drawIdx(${n})`),
        dispatchWorkgroups: (x) => ops.push(`${tag}:disp(${x})`),
        end: () => ops.push(`${tag}:end`),
    });
    const device = {
        queue: {
            writeBuffer: () => ops.push("writeBuffer"),
            submit: () => ops.push("submit"),
        },
        createBuffer: ({ size }) => ({
            size,
            destroy: () => {},
            mapAsync: async () => {},
            getMappedRange: () => mapped.buffer.slice(0, Math.min(size, mapped.byteLength)),
            unmap: () => {},
        }),
        createShaderModule: () => ({}),
        createRenderPipeline: () => ({ getBindGroupLayout: () => ({}) }),
        createComputePipeline: () => ({ getBindGroupLayout: () => ({}) }),
        createBindGroup: () => ({}),
        createCommandEncoder: () => ({
            beginRenderPass: () => mkPass("rp"),
            beginComputePass: () => mkPass("cp"),
            copyBufferToBuffer: () => ops.push("copyB2B"),
            finish: () => ({}),
        }),
    };
    const canvas = {
        width: 64,
        height: 64,
        getContext: (k) => (k === "webgpu" ? {
            configure: () => ops.push("surfCfg"),
            getCurrentTexture: () => ({ createView: () => ({}) }),
        } : null),
    };
    return { ops, device, canvas };
}

export async function runWebGpuTests() {
    fs.mkdirSync(OUT_DIR, { recursive: true });
    buildPacks();

    const manifest = JSON.parse(fs.readFileSync(path.join(ROOT, "build", "dist", "packs", "manifest.json"), "utf8"));
    assert.ok(manifest.packs.webgpu && manifest.packs.webgpu.gzBytes <= 64 * 1024, "LIB-NFR-SIZE-06: webgpu pack <= 64 KB gz");
    console.log(`[webgpu] pack=${(manifest.packs.webgpu.gzBytes / 1024).toFixed(2)} KB gz <= 64 KB`);

    const commonSetup = `#include <webgpu.h>
#include <stdlib.h>
static WGPUInstance g_inst;
static WGPUSurface g_surf;
static WGPUAdapter g_ad;
static WGPUDevice g_dev;
static WGPUQueue g_q;
static int g_ad_status = 0;

static void on_dev(WGPURequestDeviceStatus st, WGPUDevice d, WGPUStringView m, void *u1, void *u2) {
    (void)m; (void)u1; (void)u2;
    if (st == WGPURequestDeviceStatus_Success) { g_dev = d; g_q = wgpuDeviceGetQueue(d); }
}
static void on_ad(WGPURequestAdapterStatus st, WGPUAdapter a, WGPUStringView m, void *u1, void *u2) {
    (void)m; (void)u1; (void)u2;
    g_ad_status = (int)st;
    if (st == WGPURequestAdapterStatus_Success) {
        g_ad = a;
        WGPURequestDeviceCallbackInfo ci = { 0, WGPUCallbackMode_AllowProcessEvents, on_dev, 0, 0 };
        wgpuAdapterRequestDevice(a, 0, ci);
    }
}
static int init_wgpu(void) {
    g_inst = wgpuCreateInstance(0);
    WGPUSurfaceSourceCanvasHTMLSelector hs;
    hs.chain.next = 0;
    hs.chain.sType = WGPUSType_SurfaceSourceCanvasHTMLSelector;
    hs.selector.data = "#canvas";
    hs.selector.length = WGPU_STRLEN;
    WGPUSurfaceDescriptor sd = { &hs.chain, { 0, 0 } };
    g_surf = wgpuInstanceCreateSurface(g_inst, &sd);
    WGPURequestAdapterCallbackInfo ai = { 0, WGPUCallbackMode_AllowProcessEvents, on_ad, 0, 0 };
    wgpuInstanceRequestAdapter(g_inst, 0, ai);
    return 1;
}
__attribute__((export_name("pump"))) void pump(void) { wgpuInstanceProcessEvents(g_inst); }
`;

    // Sample 1: Clear + Present (LIB-WGPU-04, LIB-WGPU-08)
    const s1 = compileWgpu("wgpu_01_clear.c", commonSetup + `
__attribute__((export_name("step1"))) int step1(void) { return init_wgpu(); }
__attribute__((export_name("step2"))) int step2(void) {
    wgpuInstanceProcessEvents(g_inst);
    if (!g_dev) return g_ad_status == WGPURequestAdapterStatus_Unavailable ? -99 : -1;
    WGPUSurfaceConfiguration cfg = { 0, g_dev, WGPUTextureFormat_BGRA8Unorm, WGPUTextureUsage_RenderAttachment, 64, 64, 0, 0, WGPUCompositeAlphaMode_Premultiplied, WGPUPresentMode_Fifo };
    wgpuSurfaceConfigure(g_surf, &cfg);
    WGPUSurfaceTexture st;
    wgpuSurfaceGetCurrentTexture(g_surf, &st);
    WGPUTextureView tv = wgpuTextureCreateView(st.texture, 0);
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(g_dev, 0);
    WGPURenderPassColorAttachment ca = { 0, tv, 0, 0, WGPULoadOp_Clear, WGPUStoreOp_Store, { 0.1, 0.2, 0.3, 1.0 } };
    WGPURenderPassDescriptor rpd = { 0, { 0, 0 }, 1, &ca, 0 };
    WGPURenderPassEncoder rp = wgpuCommandEncoderBeginRenderPass(enc, &rpd);
    wgpuRenderPassEncoderEnd(rp);
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, 0);
    wgpuQueueSubmit(g_q, 1, &cmd);
    return wgpuSurfacePresent(g_surf) == WGPUStatus_Success ? 1 : -2;
}
`);

    // Sample 2: Render Pipeline Triangle
    const s2 = compileWgpu("wgpu_02_triangle.c", commonSetup + `
__attribute__((export_name("init"))) int do_init(void) { return init_wgpu(); }
__attribute__((export_name("run"))) int run(void) {
    if (!g_dev) return -1;
    WGPUShaderSourceWGSL wg = { { 0, WGPUSType_ShaderSourceWGSL }, { "@vertex fn vs_main() -> @builtin(position) vec4f { return vec4f(0.0); } @fragment fn fs_main() -> @location(0) vec4f { return vec4f(1.0); }", WGPU_STRLEN } };
    WGPUShaderModuleDescriptor smd = { &wg.chain, { 0, 0 } };
    WGPUShaderModule sm = wgpuDeviceCreateShaderModule(g_dev, &smd);
    WGPUColorTargetState cts = { 0, WGPUTextureFormat_BGRA8Unorm, 0, WGPUColorWriteMask_All };
    WGPUFragmentState fs = { 0, sm, { "fs_main", WGPU_STRLEN }, 0, 0, 1, &cts };
    WGPURenderPipelineDescriptor rpd = { 0, { 0, 0 }, 0, { 0, sm, { "vs_main", WGPU_STRLEN }, 0, 0, 0, 0 }, { 0, WGPUPrimitiveTopology_TriangleList, 0, 0, 0 }, 0, { 0, 1, 0xffffffffu, 0 }, &fs };
    WGPURenderPipeline pipe = wgpuDeviceCreateRenderPipeline(g_dev, &rpd);
    WGPUSurfaceTexture st; wgpuSurfaceGetCurrentTexture(g_surf, &st);
    WGPUTextureView tv = wgpuTextureCreateView(st.texture, 0);
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(g_dev, 0);
    WGPURenderPassColorAttachment ca = { 0, tv, 0, 0, WGPULoadOp_Clear, WGPUStoreOp_Store, { 0, 0, 0, 1 } };
    WGPURenderPassDescriptor rpdesc = { 0, { 0, 0 }, 1, &ca, 0 };
    WGPURenderPassEncoder rp = wgpuCommandEncoderBeginRenderPass(enc, &rpdesc);
    wgpuRenderPassEncoderSetPipeline(rp, pipe);
    wgpuRenderPassEncoderDraw(rp, 3, 1, 0, 0);
    wgpuRenderPassEncoderEnd(rp);
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, 0);
    wgpuQueueSubmit(g_q, 1, &cmd);
    return 1;
}
`);

    // Sample 3: Vertex + Index Buffer
    const s3 = compileWgpu("wgpu_03_vertex_buf.c", commonSetup + `
__attribute__((export_name("init"))) int do_init(void) { return init_wgpu(); }
__attribute__((export_name("run"))) int run(void) {
    if (!g_dev) return -1;
    float verts[6] = { 0, 0.5f, -0.5f, -0.5f, 0.5f, -0.5f };
    uint32_t idx[3] = { 0, 1, 2 };
    WGPUBufferDescriptor vbd = { 0, { 0, 0 }, WGPUBufferUsage_Vertex | WGPUBufferUsage_CopyDst, sizeof(verts), 0 };
    WGPUBufferDescriptor ibd = { 0, { 0, 0 }, WGPUBufferUsage_Index | WGPUBufferUsage_CopyDst, sizeof(idx), 0 };
    WGPUBuffer vb = wgpuDeviceCreateBuffer(g_dev, &vbd);
    WGPUBuffer ib = wgpuDeviceCreateBuffer(g_dev, &ibd);
    wgpuQueueWriteBuffer(g_q, vb, 0, verts, sizeof(verts));
    wgpuQueueWriteBuffer(g_q, ib, 0, idx, sizeof(idx));
    WGPUShaderSourceWGSL wg = { { 0, WGPUSType_ShaderSourceWGSL }, { "@vertex fn vs_main(@location(0) p: vec2f) -> @builtin(position) vec4f { return vec4f(p,0.0,1.0); } @fragment fn fs_main() -> @location(0) vec4f { return vec4f(0.0,1.0,0.0,1.0); }", WGPU_STRLEN } };
    WGPUShaderModuleDescriptor smd = { &wg.chain, { 0, 0 } };
    WGPUShaderModule sm = wgpuDeviceCreateShaderModule(g_dev, &smd);
    WGPUVertexAttribute va = { WGPUVertexFormat_Float32x2, 0, 0 };
    WGPUVertexBufferLayout vbl = { WGPUVertexStepMode_Vertex, 8, 1, &va };
    WGPUColorTargetState cts = { 0, WGPUTextureFormat_BGRA8Unorm, 0, WGPUColorWriteMask_All };
    WGPUFragmentState fs = { 0, sm, { "fs_main", WGPU_STRLEN }, 0, 0, 1, &cts };
    WGPURenderPipelineDescriptor rpd = { 0, { 0, 0 }, 0, { 0, sm, { "vs_main", WGPU_STRLEN }, 0, 0, 1, &vbl }, { 0, WGPUPrimitiveTopology_TriangleList, 0, 0, 0 }, 0, { 0, 1, 0xffffffffu, 0 }, &fs };
    WGPURenderPipeline pipe = wgpuDeviceCreateRenderPipeline(g_dev, &rpd);
    WGPUSurfaceTexture st; wgpuSurfaceGetCurrentTexture(g_surf, &st);
    WGPUTextureView tv = wgpuTextureCreateView(st.texture, 0);
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(g_dev, 0);
    WGPURenderPassColorAttachment ca = { 0, tv, 0, 0, WGPULoadOp_Clear, WGPUStoreOp_Store, { 0, 0, 0, 1 } };
    WGPURenderPassDescriptor rpdesc = { 0, { 0, 0 }, 1, &ca, 0 };
    WGPURenderPassEncoder rp = wgpuCommandEncoderBeginRenderPass(enc, &rpdesc);
    wgpuRenderPassEncoderSetPipeline(rp, pipe);
    wgpuRenderPassEncoderSetVertexBuffer(rp, 0, vb, 0, WGPU_WHOLE_SIZE);
    wgpuRenderPassEncoderSetIndexBuffer(rp, ib, WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE);
    wgpuRenderPassEncoderDrawIndexed(rp, 3, 1, 0, 0, 0);
    wgpuRenderPassEncoderEnd(rp);
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, 0);
    wgpuQueueSubmit(g_q, 1, &cmd);
    return 1;
}
`);

    // Sample 4: Uniform Buffer + Bind Group
    const s4 = compileWgpu("wgpu_04_uniform.c", commonSetup + `
__attribute__((export_name("init"))) int do_init(void) { return init_wgpu(); }
__attribute__((export_name("run"))) int run(void) {
    if (!g_dev) return -1;
    float col[4] = { 1, 0.5f, 0, 1 };
    WGPUBufferDescriptor ubd = { 0, { 0, 0 }, WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst, 16, 0 };
    WGPUBuffer ub = wgpuDeviceCreateBuffer(g_dev, &ubd);
    wgpuQueueWriteBuffer(g_q, ub, 0, col, 16);
    WGPUShaderSourceWGSL wg = { { 0, WGPUSType_ShaderSourceWGSL }, { "@group(0) @binding(0) var<uniform> c: vec4f; @vertex fn vs_main() -> @builtin(position) vec4f { return vec4f(0.0); } @fragment fn fs_main() -> @location(0) vec4f { return c; }", WGPU_STRLEN } };
    WGPUShaderModuleDescriptor smd = { &wg.chain, { 0, 0 } };
    WGPUShaderModule sm = wgpuDeviceCreateShaderModule(g_dev, &smd);
    WGPUColorTargetState cts = { 0, WGPUTextureFormat_BGRA8Unorm, 0, WGPUColorWriteMask_All };
    WGPUFragmentState fs = { 0, sm, { "fs_main", WGPU_STRLEN }, 0, 0, 1, &cts };
    WGPURenderPipelineDescriptor rpd = { 0, { 0, 0 }, 0, { 0, sm, { "vs_main", WGPU_STRLEN }, 0, 0, 0, 0 }, { 0, WGPUPrimitiveTopology_TriangleList, 0, 0, 0 }, 0, { 0, 1, 0xffffffffu, 0 }, &fs };
    WGPURenderPipeline pipe = wgpuDeviceCreateRenderPipeline(g_dev, &rpd);
    WGPUBindGroupLayout bgl = wgpuRenderPipelineGetBindGroupLayout(pipe, 0);
    WGPUBindGroupEntry bge = { 0, 0, ub, 0, 16, 0, 0 };
    WGPUBindGroupDescriptor bgd = { 0, { 0, 0 }, bgl, 1, &bge };
    WGPUBindGroup bg = wgpuDeviceCreateBindGroup(g_dev, &bgd);
    WGPUSurfaceTexture st; wgpuSurfaceGetCurrentTexture(g_surf, &st);
    WGPUTextureView tv = wgpuTextureCreateView(st.texture, 0);
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(g_dev, 0);
    WGPURenderPassColorAttachment ca = { 0, tv, 0, 0, WGPULoadOp_Clear, WGPUStoreOp_Store, { 0, 0, 0, 1 } };
    WGPURenderPassDescriptor rpdesc = { 0, { 0, 0 }, 1, &ca, 0 };
    WGPURenderPassEncoder rp = wgpuCommandEncoderBeginRenderPass(enc, &rpdesc);
    wgpuRenderPassEncoderSetPipeline(rp, pipe);
    wgpuRenderPassEncoderSetBindGroup(rp, 0, bg, 0, 0);
    wgpuRenderPassEncoderDraw(rp, 3, 1, 0, 0);
    wgpuRenderPassEncoderEnd(rp);
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, 0);
    wgpuQueueSubmit(g_q, 1, &cmd);
    return 1;
}
`);

    // Sample 5: Compute + MapAsync + ProcessEvents + WaitAny (LIB-WGPU-03)
    const s5 = compileWgpu("wgpu_05_compute.c", commonSetup + `
static int g_mapped = 0;
static void on_map(WGPUMapAsyncStatus st, WGPUStringView m, void *u1, void *u2) {
    (void)m; (void)u1; (void)u2;
    if (st == WGPUMapAsyncStatus_Success) g_mapped = 1;
}
__attribute__((export_name("init"))) int do_init(void) {
    init_wgpu();
    WGPUFutureWaitInfo wi = { { 1 }, 0 };
    if (wgpuInstanceWaitAny(g_inst, 1, &wi, 1000ULL) != WGPUWaitStatus_UnsupportedTimeout) return -10;
    return 1;
}
__attribute__((export_name("run"))) int run(void) {
    if (!g_dev) return -1;
    WGPUFutureWaitInfo wi = { { 1 }, 0 };
    WGPUBufferDescriptor sbd = { 0, { 0, 0 }, WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc, 16, 0 };
    WGPUBufferDescriptor rbd = { 0, { 0, 0 }, WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst, 16, 0 };
    WGPUBuffer sb = wgpuDeviceCreateBuffer(g_dev, &sbd);
    WGPUBuffer rb = wgpuDeviceCreateBuffer(g_dev, &rbd);
    WGPUShaderSourceWGSL wg = { { 0, WGPUSType_ShaderSourceWGSL }, { "@group(0) @binding(0) var<storage, read_write> d: array<u32>; @compute @workgroup_size(1) fn main(@builtin(global_invocation_id) id: vec3u) { d[id.x] = 42u; }", WGPU_STRLEN } };
    WGPUShaderModuleDescriptor smd = { &wg.chain, { 0, 0 } };
    WGPUShaderModule sm = wgpuDeviceCreateShaderModule(g_dev, &smd);
    WGPUComputePipelineDescriptor cpd = { 0, { 0, 0 }, 0, { 0, sm, { "main", WGPU_STRLEN }, 0, 0 } };
    WGPUComputePipeline cp = wgpuDeviceCreateComputePipeline(g_dev, &cpd);
    WGPUBindGroupLayout bgl = wgpuComputePipelineGetBindGroupLayout(cp, 0);
    WGPUBindGroupEntry bge = { 0, 0, sb, 0, 16, 0, 0 };
    WGPUBindGroupDescriptor bgd = { 0, { 0, 0 }, bgl, 1, &bge };
    WGPUBindGroup bg = wgpuDeviceCreateBindGroup(g_dev, &bgd);
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(g_dev, 0);
    WGPUComputePassEncoder cpe = wgpuCommandEncoderBeginComputePass(enc, 0);
    wgpuComputePassEncoderSetPipeline(cpe, cp);
    wgpuComputePassEncoderSetBindGroup(cpe, 0, bg, 0, 0);
    wgpuComputePassEncoderDispatchWorkgroups(cpe, 4, 1, 1);
    wgpuComputePassEncoderEnd(cpe);
    wgpuCommandEncoderCopyBufferToBuffer(enc, sb, 0, rb, 0, 16);
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, 0);
    wgpuQueueSubmit(g_q, 1, &cmd);
    WGPUBufferMapCallbackInfo mci = { 0, WGPUCallbackMode_AllowProcessEvents, on_map, 0, 0 };
    WGPUFuture mf = wgpuBufferMapAsync(rb, WGPUMapMode_Read, 0, 16, mci);
    wi.future = mf; wi.completed = 0;
    if (wgpuInstanceWaitAny(g_inst, 1, &wi, 0) != WGPUWaitStatus_TimedOut) { /* wait microtask */ }
    return (int)mf.id;
}
__attribute__((export_name("check_map"))) int check_map(uint32_t fid, WGPUBuffer rb_ignored) {
    (void)rb_ignored;
    WGPUFutureWaitInfo wi = { { (uint64_t)fid }, 0 };
    if (wgpuInstanceWaitAny(g_inst, 1, &wi, 0) != WGPUWaitStatus_Success) return -20;
    return g_mapped ? 1 : -21;
}
`);

    // C++ compile check (LIB-WGPU-01 header usable from C++)
    compileWgpu("wgpu_cpp.cpp", `#include <webgpu.h>\nextern "C" int ok(void) { return (int)WGPUStatus_Success; }\n`, WASMICCPP);

    // LIB-WGPU-09: Native runner refuses wasmicc_webgpu with message naming webgpu
    const rNative = spawnSync("node", [path.join(ROOT, "platform", "host_abi", "wasmicc_run.mjs"), path.join(OUT_DIR, "wgpu_01_clear.wasm")], { encoding: "utf8" });
    assert.notEqual(rNative.status, 0, "LIB-WGPU-09: native runner must refuse wasmicc_webgpu");
    assert.ok(/webgpu/i.test(rNative.stderr), `LIB-WGPU-09: expected message naming webgpu, got: ${rNative.stderr}`);

    // Run all 5 samples against wasmicc_webgpu.mjs (mock WebGPU + unavailable-adapter check)
    const prevNav = Object.getOwnPropertyDescriptor(globalThis, "navigator");
    try {
        // Check LIB-WGPU-05: absent navigator.gpu completes with Unavailable (-99)
        Object.defineProperty(globalThis, "navigator", { value: {}, configurable: true });
        {
            const { canvas } = makeMockWebGpuEnv();
            let mem = null, tbl = null;
            const wh = wasmiccCreateWebGpuHost({ canvas, getMemory: () => mem, getTable: () => tbl });
            const inst = (await WebAssembly.instantiate(s1, { wasmicc_webgpu: wh.imports })).instance;
            mem = inst.exports.memory; tbl = inst.exports.__indirect_function_table;
            assert.equal(inst.exports.step1(), 1);
            assert.equal(inst.exports.step2(), -99, "LIB-WGPU-05: expected Unavailable status");
        }

        // Check all 5 samples with mock WebGPU adapter+device
        const env = makeMockWebGpuEnv();
        Object.defineProperty(globalThis, "navigator", {
            value: { gpu: { requestAdapter: async () => ({ requestDevice: async () => env.device }) } },
            configurable: true,
        });
        for (const [name, bytes, isS1, isS5] of [
            ["wgpu_01_clear", s1, true, false],
            ["wgpu_02_triangle", s2, false, false],
            ["wgpu_03_vertex_buf", s3, false, false],
            ["wgpu_04_uniform", s4, false, false],
            ["wgpu_05_compute", s5, false, true],
        ]) {
            let mem = null, tbl = null;
            const wh = wasmiccCreateWebGpuHost({ canvas: env.canvas, getMemory: () => mem, getTable: () => tbl });
            const inst = (await WebAssembly.instantiate(bytes, { wasmicc_webgpu: wh.imports })).instance;
            mem = inst.exports.memory; tbl = inst.exports.__indirect_function_table;
            if (isS1) {
                assert.equal(inst.exports.step1(), 1);
                await new Promise((r) => setTimeout(r, 5));
                inst.exports.pump();
                await new Promise((r) => setTimeout(r, 5));
                assert.equal(inst.exports.step2(), 1, `${name} step2`);
            } else if (isS5) {
                assert.equal(inst.exports.init(), 1, `${name} init`);
                await new Promise((r) => setTimeout(r, 5));
                inst.exports.pump();
                await new Promise((r) => setTimeout(r, 5));
                inst.exports.pump();
                const fid = inst.exports.run();
                assert.ok(fid > 0, `${name} fid`);
                await new Promise((r) => setTimeout(r, 5));
                assert.equal(inst.exports.check_map(fid, 0), 1, `${name} mapAsync`);
            } else {
                assert.equal(inst.exports.init(), 1, `${name} init`);
                await new Promise((r) => setTimeout(r, 5));
                inst.exports.pump();
                await new Promise((r) => setTimeout(r, 5));
                inst.exports.pump();
                assert.equal(inst.exports.run(), 1, `${name} run`);
            }
        }
        assert.ok(env.ops.includes("rp:draw(3)") && env.ops.includes("rp:drawIdx(3)") && env.ops.includes("cp:disp(4)"));
        console.log("[webgpu] All 5 webgpu.h samples + C++ header + LIB-WGPU-05 + LIB-WGPU-09 PASSED");

        // Live Chrome WebGPU verification of all 5 samples
        const MIME = { ".html": "text/html; charset=utf-8", ".mjs": "text/javascript; charset=utf-8", ".wasm": "application/wasm" };
        const server = http.createServer((req, res) => {
            const urlPath = (req.url || "/").split("?")[0];
            if (urlPath === "/wgpu_test.html") {
                res.writeHead(200, { "Content-Type": "text/html; charset=utf-8" });
                res.end('<!doctype html><html><body><canvas id="cv" width="64" height="64"></canvas></body></html>');
                return;
            }
            const full = path.resolve(ROOT, urlPath.replace(/^\/+/, ""));
            if (!full.startsWith(ROOT) || !fs.existsSync(full) || fs.statSync(full).isDirectory()) {
                res.writeHead(404); res.end("not found"); return;
            }
            res.writeHead(200, { "Content-Type": MIME[path.extname(full)] || "application/octet-stream" });
            fs.createReadStream(full).pipe(res);
        });
        await new Promise((r) => server.listen(0, "127.0.0.1", r));
        const baseUrl = `http://127.0.0.1:${server.address().port}`;
        let browser;
        try {
            browser = await chromium.launch({ channel: "chrome", headless: true });
            const page = await browser.newPage();
            await page.goto(`${baseUrl}/wgpu_test.html`);
            const liveRes = await page.evaluate(async () => {
                const { wasmiccCreateWebGpuHost } = await import("/platform/host_abi/wasmicc_webgpu.mjs");
                const cv = document.getElementById("cv");
                const delay = (ms) => new Promise((r) => setTimeout(r, ms));
                const samples = [
                    ["wgpu_01_clear", "/build/test_out/webgpu/wgpu_01_clear.wasm", true, false],
                    ["wgpu_02_triangle", "/build/test_out/webgpu/wgpu_02_triangle.wasm", false, false],
                    ["wgpu_03_vertex_buf", "/build/test_out/webgpu/wgpu_03_vertex_buf.wasm", false, false],
                    ["wgpu_04_uniform", "/build/test_out/webgpu/wgpu_04_uniform.wasm", false, false],
                    ["wgpu_05_compute", "/build/test_out/webgpu/wgpu_05_compute.wasm", false, true],
                ];
                const results = [];
                for (const [name, url, isS1, isS5] of samples) {
                    const bytes = new Uint8Array(await (await fetch(url)).arrayBuffer());
                    let mem = null, tbl = null;
                    const wh = wasmiccCreateWebGpuHost({ canvas: cv, getMemory: () => mem, getTable: () => tbl });
                    const inst = (await WebAssembly.instantiate(bytes, { wasmicc_webgpu: wh.imports })).instance;
                    mem = inst.exports.memory; tbl = inst.exports.__indirect_function_table;
                    if (isS1) {
                        const r1 = inst.exports.step1();
                        let r2 = -1;
                        for (let i = 0; i < 100; i++) {
                            await delay(15);
                            inst.exports.pump();
                            r2 = inst.exports.step2();
                            if (r2 !== -1) break;
                        }
                        results.push({ name, ok: r1 === 1 && r2 === 1, r1, r2 });
                    } else if (isS5) {
                        const ri = inst.exports.init();
                        for (let i = 0; i < 60; i++) { await delay(15); inst.exports.pump(); }
                        const fid = inst.exports.run();
                        for (let i = 0; i < 60; i++) { await delay(15); inst.exports.pump(); }
                        const rm = inst.exports.check_map(fid, 0);
                        results.push({ name, ok: ri === 1 && fid > 0 && rm === 1, ri, fid, rm });
                    } else {
                        const ri = inst.exports.init();
                        for (let i = 0; i < 60; i++) { await delay(15); inst.exports.pump(); }
                        const rr = inst.exports.run();
                        results.push({ name, ok: ri === 1 && rr === 1, ri, rr });
                    }
                }
                return results;
            });
            for (const r of liveRes) {
                assert.ok(r.ok, `Live Chrome WebGPU ${r.name} failed: ${JSON.stringify(r)}`);
            }
            console.log(`[webgpu] Live Chrome WebGPU PASSED (${liveRes.map((r) => r.name).join(", ")})`);
        } finally {
            if (browser) await browser.close();
            server.close();
        }
    } finally {
        if (prevNav) Object.defineProperty(globalThis, "navigator", prevNav);
    }
}

if (import.meta.url === `file://${process.argv[1].replace(/\\/g, "/")}` ||
    process.argv[1]?.endsWith("webgpu_tests.mjs")) {
    runWebGpuTests().catch((err) => {
        console.error(err);
        process.exit(1);
    });
}
