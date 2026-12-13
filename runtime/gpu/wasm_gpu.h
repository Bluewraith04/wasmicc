#ifndef WASMICC_WASM_GPU_H
#define WASMICC_WASM_GPU_H

#include <stddef.h>
#include <stdint.h>
#include <wasmicc.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint32_t wasm_gpu_buf_t;
typedef uint32_t wasm_gpu_tex_t;
typedef uint32_t wasm_gpu_shader_t;
typedef uint32_t wasm_gpu_pipeline_t;
typedef uint32_t wasm_gpu_compute_t;

typedef enum wasm_gpu_backend_t {
    WASM_GPU_BACKEND_NONE = 0,
    WASM_GPU_BACKEND_WEBGPU = 1,
    WASM_GPU_BACKEND_WEBGL2 = 2
} wasm_gpu_backend_t;

typedef enum wasm_gpu_buf_usage_t {
    WASM_GPU_BUF_VERTEX = 1,
    WASM_GPU_BUF_INDEX = 2,
    WASM_GPU_BUF_UNIFORM = 4,
    WASM_GPU_BUF_STORAGE = 8
} wasm_gpu_buf_usage_t;

typedef enum wasm_gpu_tex_format_t {
    WASM_GPU_TEX_RGBA8 = 0,
    WASM_GPU_TEX_R32F = 1,
    WASM_GPU_TEX_RGBA32F = 2
} wasm_gpu_tex_format_t;

typedef enum wasm_gpu_filter_t {
    WASM_GPU_FILTER_NEAREST = 0,
    WASM_GPU_FILTER_LINEAR = 1
} wasm_gpu_filter_t;

typedef enum wasm_gpu_wrap_t {
    WASM_GPU_WRAP_CLAMP = 0,
    WASM_GPU_WRAP_REPEAT = 1
} wasm_gpu_wrap_t;

typedef enum wasm_gpu_prim_t {
    WASM_GPU_PRIM_TRIANGLES = 0,
    WASM_GPU_PRIM_LINES = 1
} wasm_gpu_prim_t;

typedef enum wasm_gpu_blend_t {
    WASM_GPU_BLEND_NONE = 0,
    WASM_GPU_BLEND_ALPHA = 1,
    WASM_GPU_BLEND_ADD = 2
} wasm_gpu_blend_t;

typedef enum wasm_gpu_depth_t {
    WASM_GPU_DEPTH_NONE = 0,
    WASM_GPU_DEPTH_LESS = 1,
    WASM_GPU_DEPTH_LEQUAL = 2
} wasm_gpu_depth_t;

typedef enum wasm_gpu_shader_stage_t {
    WASM_GPU_STAGE_VERTEX = 1,
    WASM_GPU_STAGE_FRAGMENT = 2
} wasm_gpu_shader_stage_t;

typedef enum wasm_gpu_readback_status_t {
    WASM_GPU_READBACK_ERR = -1,
    WASM_GPU_READBACK_PENDING = 0,
    WASM_GPU_READBACK_DONE = 1
} wasm_gpu_readback_status_t;

typedef struct wasm_gpu_3d_vertex_t {
    float pos[3];
    float norm[3];
    float uv[2];
    uint32_t rgba;
} wasm_gpu_3d_vertex_t;

typedef void (*wasm_gpu_readback_cb_t)(uint32_t req_id, int32_t status);
typedef void (*wasm_gpu_lost_cb_t)(void);

WASMICC_IMPORT("wasmicc_gpu", "gpu_backend")
int wasm_gpu_backend(void);

WASMICC_IMPORT("wasmicc_gpu", "gpu_has_compute")
int wasm_gpu_has_compute(void);

WASMICC_IMPORT("wasmicc_gpu", "gpu_is_lost")
int wasm_gpu_is_lost(void);

WASMICC_IMPORT("wasmicc_gpu", "gpu_reinit")
int wasm_gpu_reinit(void);

WASMICC_IMPORT("wasmicc_gpu", "gpu_set_lost_cb")
void wasm_gpu_set_lost_cb(wasm_gpu_lost_cb_t cb);

WASMICC_IMPORT("wasmicc_gpu", "gpu_last_error")
int wasm_gpu_last_error(char *buf, uint32_t cap);

WASMICC_IMPORT("wasmicc_gpu", "gpu_set_debug")
void wasm_gpu_set_debug(int enabled);

WASMICC_IMPORT("wasmicc_gpu", "gpu_release_all")
void wasm_gpu_release_all(void);

WASMICC_IMPORT("wasmicc_gpu", "gpu_begin_pass")
int wasm_gpu_begin_pass(wasm_gpu_tex_t target, uint32_t clear_rgba, int clear_depth);

WASMICC_IMPORT("wasmicc_gpu", "gpu_end_pass")
int wasm_gpu_end_pass(void);

WASMICC_IMPORT("wasmicc_gpu", "gpu_viewport")
int wasm_gpu_viewport(int x, int y, int w, int h);

WASMICC_IMPORT("wasmicc_gpu", "gpu_2d_tri")
int wasm_gpu_2d_tri(float x0, float y0, float x1, float y1, float x2, float y2, uint32_t rgba);

WASMICC_IMPORT("wasmicc_gpu", "gpu_2d_rect")
int wasm_gpu_2d_rect(float x, float y, float w, float h, uint32_t rgba);

WASMICC_IMPORT("wasmicc_gpu", "gpu_2d_line")
int wasm_gpu_2d_line(float x0, float y0, float x1, float y1, float width, uint32_t rgba);

WASMICC_IMPORT("wasmicc_gpu", "gpu_2d_tex_rect")
int wasm_gpu_2d_tex_rect(
    wasm_gpu_tex_t tex,
    float x, float y, float w, float h,
    float u0, float v0, float u1, float v1,
    uint32_t tint_rgba
);

WASMICC_IMPORT("wasmicc_gpu", "gpu_3d_set_view_proj")
int wasm_gpu_3d_set_view_proj(const float *mat4x4);

WASMICC_IMPORT("wasmicc_gpu", "gpu_3d_set_light")
int wasm_gpu_3d_set_light(
    float dx, float dy, float dz,
    uint32_t dir_rgba,
    uint32_t ambient_rgba
);

WASMICC_IMPORT("wasmicc_gpu", "gpu_3d_draw_mesh")
int wasm_gpu_3d_draw_mesh(
    const wasm_gpu_3d_vertex_t *verts, uint32_t vert_count,
    const uint32_t *indices, uint32_t index_count,
    const float *model_mat4x4,
    wasm_gpu_tex_t tex
);

WASMICC_IMPORT("wasmicc_gpu", "gpu_buf_create")
wasm_gpu_buf_t wasm_gpu_buf_create(uint32_t usage, uint32_t size, const void *init_data);

WASMICC_IMPORT("wasmicc_gpu", "gpu_buf_update")
int wasm_gpu_buf_update(wasm_gpu_buf_t buf, uint32_t offset, uint32_t size, const void *data);

WASMICC_IMPORT("wasmicc_gpu", "gpu_buf_destroy")
int wasm_gpu_buf_destroy(wasm_gpu_buf_t buf);

WASMICC_IMPORT("wasmicc_gpu", "gpu_tex_create")
wasm_gpu_tex_t wasm_gpu_tex_create(uint32_t w, uint32_t h, uint32_t format, const void *rgba_or_float);

WASMICC_IMPORT("wasmicc_gpu", "gpu_tex_update")
int wasm_gpu_tex_update(
    wasm_gpu_tex_t tex,
    uint32_t x, uint32_t y, uint32_t w, uint32_t h,
    const void *data
);

WASMICC_IMPORT("wasmicc_gpu", "gpu_tex_destroy")
int wasm_gpu_tex_destroy(wasm_gpu_tex_t tex);

WASMICC_IMPORT("wasmicc_gpu", "gpu_shader_create")
wasm_gpu_shader_t wasm_gpu_shader_create(uint32_t stage, const char *wgsl, uint32_t len);

WASMICC_IMPORT("wasmicc_gpu", "gpu_shader_destroy")
int wasm_gpu_shader_destroy(wasm_gpu_shader_t shader);

WASMICC_IMPORT("wasmicc_gpu", "gpu_pipeline_create")
wasm_gpu_pipeline_t wasm_gpu_pipeline_create(
    wasm_gpu_shader_t vs,
    wasm_gpu_shader_t fs,
    uint32_t vertex_stride,
    const uint32_t *attr_formats,
    uint32_t attr_count,
    uint32_t prim,
    uint32_t blend,
    uint32_t depth
);

WASMICC_IMPORT("wasmicc_gpu", "gpu_pipeline_destroy")
int wasm_gpu_pipeline_destroy(wasm_gpu_pipeline_t pipe);

WASMICC_IMPORT("wasmicc_gpu", "gpu_bind_buffer")
int wasm_gpu_bind_buffer(uint32_t slot, wasm_gpu_buf_t buf, uint32_t offset);

WASMICC_IMPORT("wasmicc_gpu", "gpu_bind_texture")
int wasm_gpu_bind_texture(uint32_t slot, wasm_gpu_tex_t tex, uint32_t filter, uint32_t wrap);

WASMICC_IMPORT("wasmicc_gpu", "gpu_draw")
int wasm_gpu_draw(wasm_gpu_pipeline_t pipe, uint32_t vert_count, uint32_t index_count, wasm_gpu_buf_t index_buf);

WASMICC_IMPORT("wasmicc_gpu", "gpu_compute_create")
wasm_gpu_compute_t wasm_gpu_compute_create(const char *wgsl, uint32_t len, uint32_t wg_x, uint32_t wg_y, uint32_t wg_z);

WASMICC_IMPORT("wasmicc_gpu", "gpu_compute_destroy")
int wasm_gpu_compute_destroy(wasm_gpu_compute_t comp);

WASMICC_IMPORT("wasmicc_gpu", "gpu_compute_dispatch")
int wasm_gpu_compute_dispatch(wasm_gpu_compute_t comp, uint32_t gx, uint32_t gy, uint32_t gz);

WASMICC_IMPORT("wasmicc_gpu", "gpu_readback_buf")
uint32_t wasm_gpu_readback_buf(wasm_gpu_buf_t buf, uint32_t offset, uint32_t size, void *dst, wasm_gpu_readback_cb_t cb);

WASMICC_IMPORT("wasmicc_gpu", "gpu_readback_tex")
uint32_t wasm_gpu_readback_tex(wasm_gpu_tex_t tex, uint32_t x, uint32_t y, uint32_t w, uint32_t h, void *dst, wasm_gpu_readback_cb_t cb);

WASMICC_IMPORT("wasmicc_gpu", "gpu_readback_poll")
int wasm_gpu_readback_poll(uint32_t req_id);

#ifdef __cplusplus
}
#endif

#endif /* WASMICC_WASM_GPU_H */
