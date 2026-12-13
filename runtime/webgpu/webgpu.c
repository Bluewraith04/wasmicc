#include "webgpu.h"
#include <string.h>

WASMICC_IMPORT("wasmicc_webgpu", "wgpu_create_instance")
static uint32_t _wgpu_create_instance(void);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_process_events")
static void _wgpu_process_events(void);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_future_done")
static int _wgpu_future_done(uint32_t id);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_request_adapter")
static uint32_t _wgpu_request_adapter(uint32_t inst, uint32_t pwr, uint32_t cb, uint32_t u1, uint32_t u2);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_create_surface")
static uint32_t _wgpu_create_surface(uint32_t inst, const char *sel, uint32_t sel_len);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_request_device")
static uint32_t _wgpu_request_device(uint32_t adapter, uint32_t cb, uint32_t u1, uint32_t u2);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_get_queue")
static uint32_t _wgpu_get_queue(uint32_t dev);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_create_buffer")
static uint32_t _wgpu_create_buffer(uint32_t dev, uint32_t usage, uint32_t size, uint32_t mapped);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_create_shader")
static uint32_t _wgpu_create_shader(uint32_t dev, const char *code, uint32_t len);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_create_rpipe")
static uint32_t _wgpu_create_rpipe(
    uint32_t dev, uint32_t vs, const char *ve, uint32_t vel,
    uint32_t fs, const char *fe, uint32_t fel,
    uint32_t stride, const void *attrs, uint32_t attr_cnt,
    uint32_t fmt, uint32_t topo, uint32_t has_blend
);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_create_cpipe")
static uint32_t _wgpu_create_cpipe(uint32_t dev, uint32_t cs, const char *ep, uint32_t epl);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_get_bgl")
static uint32_t _wgpu_get_bgl(uint32_t pipe, uint32_t idx);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_create_bg")
static uint32_t _wgpu_create_bg(uint32_t dev, uint32_t bgl, const void *entries, uint32_t cnt);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_create_enc")
static uint32_t _wgpu_create_enc(uint32_t dev);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_write_buf")
static void _wgpu_write_buf(uint32_t q, uint32_t buf, uint32_t off, const void *data, uint32_t sz);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_submit")
static void _wgpu_submit(uint32_t q, const uint32_t *cmds, uint32_t cnt);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_surf_cfg")
static void _wgpu_surf_cfg(uint32_t surf, uint32_t dev, uint32_t fmt, uint32_t w, uint32_t h);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_surf_tex")
static uint32_t _wgpu_surf_tex(uint32_t surf, uint32_t *out_status);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_surf_present")
static uint32_t _wgpu_surf_present(uint32_t surf);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_tex_view")
static uint32_t _wgpu_tex_view(uint32_t tex);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_begin_rp")
static uint32_t _wgpu_begin_rp(uint32_t enc, uint32_t view, uint32_t load, uint32_t store, float r, float g, float b, float a);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_begin_cp")
static uint32_t _wgpu_begin_cp(uint32_t enc);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_copy_b2b")
static void _wgpu_copy_b2b(uint32_t enc, uint32_t src, uint32_t soff, uint32_t dst, uint32_t doff, uint32_t sz);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_enc_finish")
static uint32_t _wgpu_enc_finish(uint32_t enc);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_rp_pipe")
static void _wgpu_rp_pipe(uint32_t rp, uint32_t pipe);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_rp_vb")
static void _wgpu_rp_vb(uint32_t rp, uint32_t slot, uint32_t buf, uint32_t off, uint32_t sz);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_rp_ib")
static void _wgpu_rp_ib(uint32_t rp, uint32_t buf, uint32_t fmt, uint32_t off, uint32_t sz);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_rp_bg")
static void _wgpu_rp_bg(uint32_t rp, uint32_t idx, uint32_t bg);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_rp_draw")
static void _wgpu_rp_draw(uint32_t rp, uint32_t vc, uint32_t ic, uint32_t fv, uint32_t fi);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_rp_draw_idx")
static void _wgpu_rp_draw_idx(uint32_t rp, uint32_t ic, uint32_t inc, uint32_t fi, int32_t bv, uint32_t finst);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_rp_end")
static void _wgpu_rp_end(uint32_t rp);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_cp_pipe")
static void _wgpu_cp_pipe(uint32_t cp, uint32_t pipe);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_cp_bg")
static void _wgpu_cp_bg(uint32_t cp, uint32_t idx, uint32_t bg);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_cp_disp")
static void _wgpu_cp_disp(uint32_t cp, uint32_t x, uint32_t y, uint32_t z);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_cp_end")
static void _wgpu_cp_end(uint32_t cp);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_buf_map")
static uint32_t _wgpu_buf_map(uint32_t buf, uint32_t mode, uint32_t off, uint32_t sz, uint32_t cb, uint32_t u1, uint32_t u2);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_buf_mapped")
static uint32_t _wgpu_buf_mapped(uint32_t buf, uint32_t off, uint32_t sz);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_buf_unmap")
static void _wgpu_buf_unmap(uint32_t buf);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_release")
static void _wgpu_release(uint32_t h);
WASMICC_IMPORT("wasmicc_webgpu", "wgpu_next_event")
static int _wgpu_next_event(uint32_t *kind, uint32_t *cb, uint32_t *st, uint32_t *h, uint32_t *u1, uint32_t *u2);

static void _tramp_adapter(uint32_t fn, uint32_t st, uint32_t ad, uint32_t u1, uint32_t u2) {
    WGPUStringView sv;
    sv.data = NULL;
    sv.length = 0u;
    ((WGPURequestAdapterCallback)(uintptr_t)fn)(
        (WGPURequestAdapterStatus)st, (WGPUAdapter)(uintptr_t)ad, sv,
        (void *)(uintptr_t)u1, (void *)(uintptr_t)u2);
}

static void _tramp_device(uint32_t fn, uint32_t st, uint32_t dv, uint32_t u1, uint32_t u2) {
    WGPUStringView sv;
    sv.data = NULL;
    sv.length = 0u;
    ((WGPURequestDeviceCallback)(uintptr_t)fn)(
        (WGPURequestDeviceStatus)st, (WGPUDevice)(uintptr_t)dv, sv,
        (void *)(uintptr_t)u1, (void *)(uintptr_t)u2);
}

static void _tramp_map(uint32_t fn, uint32_t st, uint32_t u1, uint32_t u2) {
    WGPUStringView sv;
    sv.data = NULL;
    sv.length = 0u;
    ((WGPUBufferMapCallback)(uintptr_t)fn)(
        (WGPUMapAsyncStatus)st, sv, (void *)(uintptr_t)u1, (void *)(uintptr_t)u2);
}

static uint32_t _sv_len(WGPUStringView sv) {
    if (sv.data == NULL) return 0u;
    return (sv.length == WGPU_STRLEN) ? (uint32_t)strlen(sv.data) : (uint32_t)sv.length;
}

WGPUInstance wgpuCreateInstance(const WGPUInstanceDescriptor *descriptor) {
    (void)descriptor;
    return (WGPUInstance)(uintptr_t)_wgpu_create_instance();
}
void wgpuInstanceRelease(WGPUInstance instance) { _wgpu_release((uint32_t)(uintptr_t)instance); }
void wgpuInstanceProcessEvents(WGPUInstance instance) {
    uint32_t kind = 0u, cb = 0u, st = 0u, h = 0u, u1 = 0u, u2 = 0u;
    (void)instance;
    _wgpu_process_events();
    while (_wgpu_next_event(&kind, &cb, &st, &h, &u1, &u2)) {
        if (kind == 1u) _tramp_adapter(cb, st, h, u1, u2);
        else if (kind == 2u) _tramp_device(cb, st, h, u1, u2);
        else if (kind == 3u) _tramp_map(cb, st, u1, u2);
    }
}

WGPUWaitStatus wgpuInstanceWaitAny(
    WGPUInstance instance, size_t futureCount, WGPUFutureWaitInfo *futures, uint64_t timeoutNS
) {
    size_t i;
    int all_done = 1;
    if (timeoutNS != 0ULL) return WGPUWaitStatus_UnsupportedTimeout;
    wgpuInstanceProcessEvents(instance);
    for (i = 0u; i < futureCount; ++i) {
        int d = _wgpu_future_done((uint32_t)futures[i].future.id);
        futures[i].completed = d ? 1u : 0u;
        if (!d) all_done = 0;
    }
    return all_done ? WGPUWaitStatus_Success : WGPUWaitStatus_TimedOut;
}

WGPUFuture wgpuInstanceRequestAdapter(
    WGPUInstance instance, const WGPURequestAdapterOptions *options, WGPURequestAdapterCallbackInfo callbackInfo
) {
    WGPUFuture f;
    uint32_t pwr = options ? (uint32_t)options->powerPreference : 0u;
    f.id = (uint64_t)_wgpu_request_adapter(
        (uint32_t)(uintptr_t)instance, pwr,
        (uint32_t)(uintptr_t)callbackInfo.callback,
        (uint32_t)(uintptr_t)callbackInfo.userdata1,
        (uint32_t)(uintptr_t)callbackInfo.userdata2
    );
    return f;
}

WGPUSurface wgpuInstanceCreateSurface(WGPUInstance instance, const WGPUSurfaceDescriptor *descriptor) {
    const char *sel = NULL;
    uint32_t slen = 0u;
    const WGPUChainedStruct *c = descriptor ? descriptor->nextInChain : NULL;
    while (c != NULL) {
        if (c->sType == WGPUSType_SurfaceSourceCanvasHTMLSelector) {
            const WGPUSurfaceSourceCanvasHTMLSelector *hs = (const WGPUSurfaceSourceCanvasHTMLSelector *)c;
            sel = hs->selector.data;
            slen = _sv_len(hs->selector);
            break;
        }
        c = c->next;
    }
    return (WGPUSurface)(uintptr_t)_wgpu_create_surface((uint32_t)(uintptr_t)instance, sel, slen);
}

WGPUFuture wgpuAdapterRequestDevice(
    WGPUAdapter adapter, const WGPUDeviceDescriptor *descriptor, WGPURequestDeviceCallbackInfo callbackInfo
) {
    WGPUFuture f;
    (void)descriptor;
    f.id = (uint64_t)_wgpu_request_device(
        (uint32_t)(uintptr_t)adapter,
        (uint32_t)(uintptr_t)callbackInfo.callback,
        (uint32_t)(uintptr_t)callbackInfo.userdata1,
        (uint32_t)(uintptr_t)callbackInfo.userdata2
    );
    return f;
}
void wgpuAdapterRelease(WGPUAdapter adapter) { _wgpu_release((uint32_t)(uintptr_t)adapter); }

WGPUQueue wgpuDeviceGetQueue(WGPUDevice device) {
    return (WGPUQueue)(uintptr_t)_wgpu_get_queue((uint32_t)(uintptr_t)device);
}
WGPUBuffer wgpuDeviceCreateBuffer(WGPUDevice device, const WGPUBufferDescriptor *descriptor) {
    if (!descriptor) return NULL;
    return (WGPUBuffer)(uintptr_t)_wgpu_create_buffer(
        (uint32_t)(uintptr_t)device, (uint32_t)descriptor->usage,
        (uint32_t)descriptor->size, descriptor->mappedAtCreation ? 1u : 0u
    );
}
WGPUShaderModule wgpuDeviceCreateShaderModule(WGPUDevice device, const WGPUShaderModuleDescriptor *descriptor) {
    const WGPUChainedStruct *c = descriptor ? descriptor->nextInChain : NULL;
    while (c != NULL) {
        if (c->sType == WGPUSType_ShaderSourceWGSL) {
            const WGPUShaderSourceWGSL *wg = (const WGPUShaderSourceWGSL *)c;
            return (WGPUShaderModule)(uintptr_t)_wgpu_create_shader(
                (uint32_t)(uintptr_t)device, wg->code.data, _sv_len(wg->code)
            );
        }
        c = c->next;
    }
    return NULL;
}
WGPURenderPipeline wgpuDeviceCreateRenderPipeline(WGPUDevice device, const WGPURenderPipelineDescriptor *desc) {
    uint32_t attr_pack[16 * 3];
    uint32_t acnt = 0u, stride = 0u, fmt = WGPUTextureFormat_BGRA8Unorm, blend = 0u;
    if (!desc) return NULL;
    if (desc->vertex.bufferCount > 0u && desc->vertex.buffers != NULL) {
        size_t i;
        stride = (uint32_t)desc->vertex.buffers[0].arrayStride;
        acnt = (uint32_t)desc->vertex.buffers[0].attributeCount;
        if (acnt > 16u) acnt = 16u;
        for (i = 0u; i < acnt; ++i) {
            attr_pack[i * 3u + 0u] = desc->vertex.buffers[0].attributes[i].shaderLocation;
            attr_pack[i * 3u + 1u] = (uint32_t)desc->vertex.buffers[0].attributes[i].offset;
            attr_pack[i * 3u + 2u] = (uint32_t)desc->vertex.buffers[0].attributes[i].format;
        }
    }
    if (desc->fragment != NULL && desc->fragment->targetCount > 0u && desc->fragment->targets != NULL) {
        fmt = (uint32_t)desc->fragment->targets[0].format;
        blend = desc->fragment->targets[0].blend != NULL ? 1u : 0u;
    }
    return (WGPURenderPipeline)(uintptr_t)_wgpu_create_rpipe(
        (uint32_t)(uintptr_t)device,
        (uint32_t)(uintptr_t)desc->vertex.module, desc->vertex.entryPoint.data, _sv_len(desc->vertex.entryPoint),
        desc->fragment ? (uint32_t)(uintptr_t)desc->fragment->module : 0u,
        desc->fragment ? desc->fragment->entryPoint.data : NULL,
        desc->fragment ? _sv_len(desc->fragment->entryPoint) : 0u,
        stride, attr_pack, acnt, fmt, (uint32_t)desc->primitive.topology, blend
    );
}
WGPUComputePipeline wgpuDeviceCreateComputePipeline(WGPUDevice device, const WGPUComputePipelineDescriptor *desc) {
    if (!desc) return NULL;
    return (WGPUComputePipeline)(uintptr_t)_wgpu_create_cpipe(
        (uint32_t)(uintptr_t)device,
        (uint32_t)(uintptr_t)desc->compute.module,
        desc->compute.entryPoint.data, _sv_len(desc->compute.entryPoint)
    );
}
WGPUBindGroup wgpuDeviceCreateBindGroup(WGPUDevice device, const WGPUBindGroupDescriptor *desc) {
    uint32_t pack[16 * 4];
    uint32_t i, cnt;
    if (!desc) return NULL;
    cnt = (uint32_t)desc->entryCount;
    if (cnt > 16u) cnt = 16u;
    for (i = 0u; i < cnt; ++i) {
        pack[i * 4u + 0u] = desc->entries[i].binding;
        pack[i * 4u + 1u] = (uint32_t)(uintptr_t)desc->entries[i].buffer;
        pack[i * 4u + 2u] = (uint32_t)desc->entries[i].offset;
        pack[i * 4u + 3u] = (desc->entries[i].size == WGPU_WHOLE_SIZE) ? 0xffffffffu : (uint32_t)desc->entries[i].size;
    }
    return (WGPUBindGroup)(uintptr_t)_wgpu_create_bg(
        (uint32_t)(uintptr_t)device, (uint32_t)(uintptr_t)desc->layout, pack, cnt
    );
}
WGPUCommandEncoder wgpuDeviceCreateCommandEncoder(WGPUDevice device, const WGPUCommandEncoderDescriptor *descriptor) {
    (void)descriptor;
    return (WGPUCommandEncoder)(uintptr_t)_wgpu_create_enc((uint32_t)(uintptr_t)device);
}
void wgpuDeviceRelease(WGPUDevice device) { _wgpu_release((uint32_t)(uintptr_t)device); }

void wgpuQueueWriteBuffer(WGPUQueue queue, WGPUBuffer buffer, uint64_t bufferOffset, const void *data, size_t size) {
    _wgpu_write_buf((uint32_t)(uintptr_t)queue, (uint32_t)(uintptr_t)buffer, (uint32_t)bufferOffset, data, (uint32_t)size);
}
void wgpuQueueSubmit(WGPUQueue queue, size_t commandCount, const WGPUCommandBuffer *commands) {
    uint32_t ids[16];
    size_t i, n = commandCount > 16u ? 16u : commandCount;
    for (i = 0u; i < n; ++i) ids[i] = (uint32_t)(uintptr_t)commands[i];
    _wgpu_submit((uint32_t)(uintptr_t)queue, ids, (uint32_t)n);
}
void wgpuQueueRelease(WGPUQueue queue) { _wgpu_release((uint32_t)(uintptr_t)queue); }

void wgpuSurfaceConfigure(WGPUSurface surface, const WGPUSurfaceConfiguration *config) {
    if (!config) return;
    _wgpu_surf_cfg((uint32_t)(uintptr_t)surface, (uint32_t)(uintptr_t)config->device, (uint32_t)config->format, config->width, config->height);
}
void wgpuSurfaceGetCurrentTexture(WGPUSurface surface, WGPUSurfaceTexture *surfaceTexture) {
    uint32_t st = 0u, tex;
    if (!surfaceTexture) return;
    tex = _wgpu_surf_tex((uint32_t)(uintptr_t)surface, &st);
    surfaceTexture->texture = (WGPUTexture)(uintptr_t)tex;
    surfaceTexture->status = (WGPUSurfaceGetCurrentTextureStatus)st;
}
WGPUStatus wgpuSurfacePresent(WGPUSurface surface) {
    return (WGPUStatus)_wgpu_surf_present((uint32_t)(uintptr_t)surface);
}
void wgpuSurfaceRelease(WGPUSurface surface) { _wgpu_release((uint32_t)(uintptr_t)surface); }

WGPUTextureView wgpuTextureCreateView(WGPUTexture texture, const WGPUTextureViewDescriptor *descriptor) {
    (void)descriptor;
    return (WGPUTextureView)(uintptr_t)_wgpu_tex_view((uint32_t)(uintptr_t)texture);
}
void wgpuTextureRelease(WGPUTexture texture) { _wgpu_release((uint32_t)(uintptr_t)texture); }
void wgpuTextureViewRelease(WGPUTextureView view) { _wgpu_release((uint32_t)(uintptr_t)view); }

WGPURenderPassEncoder wgpuCommandEncoderBeginRenderPass(WGPUCommandEncoder encoder, const WGPURenderPassDescriptor *desc) {
    const WGPURenderPassColorAttachment *ca;
    if (!desc || desc->colorAttachmentCount == 0u || !desc->colorAttachments) return NULL;
    ca = &desc->colorAttachments[0];
    return (WGPURenderPassEncoder)(uintptr_t)_wgpu_begin_rp(
        (uint32_t)(uintptr_t)encoder, (uint32_t)(uintptr_t)ca->view,
        (uint32_t)ca->loadOp, (uint32_t)ca->storeOp,
        (float)ca->clearValue.r, (float)ca->clearValue.g, (float)ca->clearValue.b, (float)ca->clearValue.a
    );
}
WGPUComputePassEncoder wgpuCommandEncoderBeginComputePass(WGPUCommandEncoder encoder, const WGPUComputePassDescriptor *descriptor) {
    (void)descriptor;
    return (WGPUComputePassEncoder)(uintptr_t)_wgpu_begin_cp((uint32_t)(uintptr_t)encoder);
}
void wgpuCommandEncoderCopyBufferToBuffer(
    WGPUCommandEncoder encoder, WGPUBuffer source, uint64_t sourceOffset,
    WGPUBuffer destination, uint64_t destinationOffset, uint64_t size
) {
    _wgpu_copy_b2b(
        (uint32_t)(uintptr_t)encoder, (uint32_t)(uintptr_t)source, (uint32_t)sourceOffset,
        (uint32_t)(uintptr_t)destination, (uint32_t)destinationOffset, (uint32_t)size
    );
}
WGPUCommandBuffer wgpuCommandEncoderFinish(WGPUCommandEncoder encoder, const WGPUCommandBufferDescriptor *descriptor) {
    (void)descriptor;
    return (WGPUCommandBuffer)(uintptr_t)_wgpu_enc_finish((uint32_t)(uintptr_t)encoder);
}
void wgpuCommandEncoderRelease(WGPUCommandEncoder encoder) { _wgpu_release((uint32_t)(uintptr_t)encoder); }
void wgpuCommandBufferRelease(WGPUCommandBuffer cmd) { _wgpu_release((uint32_t)(uintptr_t)cmd); }

void wgpuRenderPassEncoderSetPipeline(WGPURenderPassEncoder pass, WGPURenderPipeline pipeline) {
    _wgpu_rp_pipe((uint32_t)(uintptr_t)pass, (uint32_t)(uintptr_t)pipeline);
}
void wgpuRenderPassEncoderSetVertexBuffer(WGPURenderPassEncoder pass, uint32_t slot, WGPUBuffer buffer, uint64_t offset, uint64_t size) {
    _wgpu_rp_vb((uint32_t)(uintptr_t)pass, slot, (uint32_t)(uintptr_t)buffer, (uint32_t)offset,
                size == WGPU_WHOLE_SIZE ? 0xffffffffu : (uint32_t)size);
}
void wgpuRenderPassEncoderSetIndexBuffer(WGPURenderPassEncoder pass, WGPUBuffer buffer, WGPUIndexFormat format, uint64_t offset, uint64_t size) {
    _wgpu_rp_ib((uint32_t)(uintptr_t)pass, (uint32_t)(uintptr_t)buffer, (uint32_t)format, (uint32_t)offset,
                size == WGPU_WHOLE_SIZE ? 0xffffffffu : (uint32_t)size);
}
void wgpuRenderPassEncoderSetBindGroup(WGPURenderPassEncoder pass, uint32_t groupIndex, WGPUBindGroup group, size_t dynamicOffsetCount, const uint32_t *dynamicOffsets) {
    (void)dynamicOffsetCount; (void)dynamicOffsets;
    _wgpu_rp_bg((uint32_t)(uintptr_t)pass, groupIndex, (uint32_t)(uintptr_t)group);
}
void wgpuRenderPassEncoderDraw(WGPURenderPassEncoder pass, uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance) {
    _wgpu_rp_draw((uint32_t)(uintptr_t)pass, vertexCount, instanceCount, firstVertex, firstInstance);
}
void wgpuRenderPassEncoderDrawIndexed(WGPURenderPassEncoder pass, uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, int32_t baseVertex, uint32_t firstInstance) {
    _wgpu_rp_draw_idx((uint32_t)(uintptr_t)pass, indexCount, instanceCount, firstIndex, baseVertex, firstInstance);
}
void wgpuRenderPassEncoderEnd(WGPURenderPassEncoder pass) { _wgpu_rp_end((uint32_t)(uintptr_t)pass); }
void wgpuRenderPassEncoderRelease(WGPURenderPassEncoder pass) { _wgpu_release((uint32_t)(uintptr_t)pass); }

void wgpuComputePassEncoderSetPipeline(WGPUComputePassEncoder pass, WGPUComputePipeline pipeline) {
    _wgpu_cp_pipe((uint32_t)(uintptr_t)pass, (uint32_t)(uintptr_t)pipeline);
}
void wgpuComputePassEncoderSetBindGroup(WGPUComputePassEncoder pass, uint32_t groupIndex, WGPUBindGroup group, size_t dynamicOffsetCount, const uint32_t *dynamicOffsets) {
    (void)dynamicOffsetCount; (void)dynamicOffsets;
    _wgpu_cp_bg((uint32_t)(uintptr_t)pass, groupIndex, (uint32_t)(uintptr_t)group);
}
void wgpuComputePassEncoderDispatchWorkgroups(WGPUComputePassEncoder pass, uint32_t x, uint32_t y, uint32_t z) {
    _wgpu_cp_disp((uint32_t)(uintptr_t)pass, x, y, z);
}
void wgpuComputePassEncoderEnd(WGPUComputePassEncoder pass) { _wgpu_cp_end((uint32_t)(uintptr_t)pass); }
void wgpuComputePassEncoderRelease(WGPUComputePassEncoder pass) { _wgpu_release((uint32_t)(uintptr_t)pass); }

WGPUBindGroupLayout wgpuRenderPipelineGetBindGroupLayout(WGPURenderPipeline pipeline, uint32_t groupIndex) {
    return (WGPUBindGroupLayout)(uintptr_t)_wgpu_get_bgl((uint32_t)(uintptr_t)pipeline, groupIndex);
}
WGPUBindGroupLayout wgpuComputePipelineGetBindGroupLayout(WGPUComputePipeline pipeline, uint32_t groupIndex) {
    return (WGPUBindGroupLayout)(uintptr_t)_wgpu_get_bgl((uint32_t)(uintptr_t)pipeline, groupIndex);
}
void wgpuBindGroupLayoutRelease(WGPUBindGroupLayout layout) { _wgpu_release((uint32_t)(uintptr_t)layout); }
void wgpuBindGroupRelease(WGPUBindGroup group) { _wgpu_release((uint32_t)(uintptr_t)group); }
void wgpuRenderPipelineRelease(WGPURenderPipeline pipeline) { _wgpu_release((uint32_t)(uintptr_t)pipeline); }
void wgpuComputePipelineRelease(WGPUComputePipeline pipeline) { _wgpu_release((uint32_t)(uintptr_t)pipeline); }
void wgpuShaderModuleRelease(WGPUShaderModule shader) { _wgpu_release((uint32_t)(uintptr_t)shader); }

WGPUFuture wgpuBufferMapAsync(WGPUBuffer buffer, WGPUFlags mode, size_t offset, size_t size, WGPUBufferMapCallbackInfo callbackInfo) {
    WGPUFuture f;
    f.id = (uint64_t)_wgpu_buf_map(
        (uint32_t)(uintptr_t)buffer, (uint32_t)mode, (uint32_t)offset,
        size == WGPU_WHOLE_MAP_SIZE ? 0xffffffffu : (uint32_t)size,
        (uint32_t)(uintptr_t)callbackInfo.callback,
        (uint32_t)(uintptr_t)callbackInfo.userdata1,
        (uint32_t)(uintptr_t)callbackInfo.userdata2
    );
    return f;
}
const void *wgpuBufferGetConstMappedRange(WGPUBuffer buffer, size_t offset, size_t size) {
    return (const void *)(uintptr_t)_wgpu_buf_mapped(
        (uint32_t)(uintptr_t)buffer, (uint32_t)offset,
        size == WGPU_WHOLE_MAP_SIZE ? 0xffffffffu : (uint32_t)size
    );
}
void wgpuBufferUnmap(WGPUBuffer buffer) { _wgpu_buf_unmap((uint32_t)(uintptr_t)buffer); }
void wgpuBufferRelease(WGPUBuffer buffer) { _wgpu_release((uint32_t)(uintptr_t)buffer); }
