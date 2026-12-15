// The playground's example programs. Each one is a small project: its files and the flags it needs.
// Files listed in `fetch` are loaded from the site when the example opens.

const HELLO = String.raw`#include <stdio.h>

int main(void) {
    puts("hello, world");
    return 0;
}
`;

const INPUT = String.raw`#include <stdio.h>
#include <string.h>

/* Press Run, then answer in the Output panel: type a line and press Enter. */
int main(void) {
    char name[64];
    printf("What is your name? ");
    if (!fgets(name, sizeof name, stdin)) {
        puts("(no input)");
        return 1;
    }
    name[strcspn(name, "\n")] = '\0';
    printf("Hello, %s.\n", name);

    int a, b;
    printf("Two numbers: ");
    if (scanf("%d %d", &a, &b) == 2)
        printf("%d + %d = %d\n", a, b, a + b);
    else
        puts("(expected two numbers)");
    return 0;
}
`;

const STRUCTS = String.raw`#include <stdio.h>
#include <stdlib.h>

struct node {
    int value;
    struct node *next;
};

/* Puts a new node at the front of the list and returns the new head. */
static struct node *push(struct node *head, int value) {
    struct node *n = malloc(sizeof *n);
    if (!n) {
        fputs("out of memory\n", stderr);
        exit(1);
    }
    n->value = value;
    n->next = head;
    return n;
}

/* Reverses the list in place through a pointer to the head pointer. */
static void reverse(struct node **head) {
    struct node *prev = NULL, *cur = *head;
    while (cur) {
        struct node *next = cur->next;
        cur->next = prev;
        prev = cur;
        cur = next;
    }
    *head = prev;
}

static void print(const struct node *n) {
    for (; n; n = n->next)
        printf("%d%s", n->value, n->next ? " -> " : "\n");
}

int main(void) {
    struct node *list = NULL;
    for (int i = 1; i <= 5; i++)
        list = push(list, i * i);

    print(list);
    reverse(&list);
    print(list);

    printf("sizeof(struct node) = %zu bytes\n", sizeof(struct node));

    while (list) {
        struct node *next = list->next;
        free(list);
        list = next;
    }
    return 0;
}
`;

// A project split into modules and folders: each .c file is compiled, then linked together.
const MODULES_MAIN = String.raw`#include <stdio.h>
#include "geom/vec.h"      /* paths are relative to the project folder... */
#include "util/stats.h"

int main(void) {
    vec2 pts[] = { { 0, 0 }, { 3, 4 }, { 6, 0 }, { 3, -4 } };
    int n = sizeof pts / sizeof pts[0];
    double lens[4];
    for (int i = 0; i < n; i++) {
        lens[i] = vec2_dist(pts[i], pts[(i + 1) % n]);
        printf("side %d: %.1f\n", i + 1, lens[i]);
    }
    printf("perimeter %.1f, longest side %.1f\n", sum(lens, n), max_of(lens, n));
    return 0;
}
`;

const MODULES_VEC_H = String.raw`#ifndef VEC_H
#define VEC_H

typedef struct { double x, y; } vec2;

double vec2_dist(vec2 a, vec2 b);

#endif
`;

const MODULES_VEC_C = String.raw`#include <math.h>
#include "vec.h"           /* ...or to the file doing the including */

double vec2_dist(vec2 a, vec2 b) {
    return sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y));
}
`;

const MODULES_STATS_H = String.raw`#ifndef STATS_H
#define STATS_H

double sum(const double *v, int n);
double max_of(const double *v, int n);

#endif
`;

const MODULES_STATS_C = String.raw`#include "stats.h"

double sum(const double *v, int n) {
    double s = 0;
    for (int i = 0; i < n; i++) s += v[i];
    return s;
}

double max_of(const double *v, int n) {
    double m = v[0];
    for (int i = 1; i < n; i++) if (v[i] > m) m = v[i];
    return m;
}
`;

const BALL = String.raw`#include <wasm_gfx.h>
#include <wasm_sys.h>

#define W 320
#define H 200
#define R 12

static float x = 40, y = 30, vx = 2.4f, vy = 1.7f;

/* Called once per display frame with the milliseconds since start. */
static void frame(double ms) {
    (void)ms;
    x += vx;
    y += vy;
    if (x < R) { x = R; vx = -vx; }
    if (x > W - R) { x = W - R; vx = -vx; }
    if (y < R) { y = R; vy = -vy; }
    if (y > H - R) { y = H - R; vy = -vy; }

    gfx_clear(wasm_rgba(250, 250, 249, 255));
    gfx_fill_circle((int)x, (int)y, R, wasm_rgba(10, 10, 10, 255));
}

int main(void) {
    gfx_init(W, H);
    sys_on_frame(frame); /* main returns; the page keeps calling frame() */
    return 0;
}
`;

const STB = String.raw`#include <stdio.h>
#include <wasm_gfx.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_NO_THREAD_LOCALS
#include "stb_image.h" /* the unmodified single-file library */
#include "image.h"     /* a 16x12 PNG as a byte array */

int main(void) {
    int w, h, channels;
    unsigned char *px = stbi_load_from_memory(image_png, (int)sizeof image_png, &w, &h, &channels, 4);
    if (!px) {
        printf("decode failed: %s\n", stbi_failure_reason());
        return 1;
    }
    printf("decoded %d x %d, %d channels in the file\n", w, h, channels);

    /* Print the image as text, darkest pixels first in the ramp. */
    const char *ramp = "@%#*+=-:. ";
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            const unsigned char *p = px + 4 * (j * w + i);
            int lum = (p[0] * 3 + p[1] * 6 + p[2]) / 10;
            putchar(ramp[lum * 9 / 255]);
        }
        putchar('\n');
    }

    /* And draw it on the canvas, 16 times larger. */
    const int s = 16;
    gfx_init(w * s, h * s);
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            const unsigned char *p = px + 4 * (j * w + i);
            gfx_fill_rect(i * s, j * s, s, s, wasm_rgba(p[0], p[1], p[2], 255));
        }
    stbi_image_free(px);
    return 0;
}
`;

const IMAGE_H = String.raw`/* A 16x12 RGB PNG (364 bytes): a gradient with a dark circle. */
static const unsigned char image_png[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52,
    0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x0c, 0x08, 0x02, 0x00, 0x00, 0x00, 0xe4, 0x85, 0xaa,
    0xd6, 0x00, 0x00, 0x01, 0x33, 0x49, 0x44, 0x41, 0x54, 0x78, 0xda, 0x75, 0x90, 0x21, 0xce, 0x24,
    0x21, 0x18, 0x05, 0x39, 0xc4, 0xe8, 0xff, 0x24, 0x1c, 0x80, 0x03, 0x70, 0x00, 0x0e, 0xc0, 0x01,
    0x3e, 0x4d, 0x5a, 0x22, 0x46, 0xa1, 0x46, 0xb4, 0xec, 0xb4, 0x46, 0x93, 0x96, 0x25, 0x50, 0x28,
    0x04, 0x92, 0xa0, 0x39, 0xc2, 0x8a, 0xdd, 0x4d, 0x56, 0xcc, 0x26, 0x25, 0xab, 0x92, 0x97, 0xa7,
    0xb4, 0x60, 0x04, 0x2b, 0x38, 0xc1, 0x0b, 0x22, 0x1c, 0xc2, 0x5b, 0xf8, 0x08, 0x97, 0x90, 0x85,
    0x47, 0xa8, 0x42, 0x17, 0xa6, 0xb0, 0x05, 0xa5, 0x03, 0x26, 0x60, 0x03, 0x2e, 0xe0, 0x03, 0x12,
    0x38, 0x02, 0xef, 0xc0, 0x27, 0x70, 0x05, 0x72, 0xe0, 0x09, 0xd4, 0x40, 0x0f, 0xcc, 0xc0, 0x0e,
    0x28, 0x1d, 0x31, 0x11, 0x1b, 0x71, 0x11, 0x1f, 0x91, 0xc8, 0x11, 0x79, 0xbd, 0x7e, 0x5e, 0xaf,
    0x9f, 0x2b, 0x92, 0x23, 0x4f, 0xa4, 0x46, 0x7a, 0x64, 0x46, 0x76, 0x44, 0xe9, 0x84, 0x49, 0xd8,
    0x84, 0x4b, 0xf8, 0xf4, 0x47, 0xfd, 0x97, 0x27, 0x51, 0x13, 0x3d, 0x31, 0x13, 0x3b, 0xa1, 0xf4,
    0x89, 0x39, 0xb1, 0x27, 0xee, 0xc4, 0x9f, 0xdf, 0x82, 0x93, 0x7a, 0xd2, 0x4f, 0xe6, 0xc9, 0x3e,
    0x51, 0xfa, 0xc6, 0xdc, 0xd8, 0x1b, 0x77, 0x7f, 0xb1, 0x7f, 0x53, 0x6f, 0xfa, 0xcd, 0xbc, 0xd9,
    0x37, 0x4a, 0x67, 0x4c, 0xc6, 0x66, 0x5c, 0xfe, 0x7f, 0x90, 0xe9, 0x99, 0x99, 0xd9, 0x19, 0xa5,
    0x0b, 0xa6, 0x60, 0x0b, 0xae, 0xe0, 0xcb, 0xb7, 0x49, 0x85, 0x5a, 0xe8, 0x85, 0x59, 0xd8, 0x05,
    0xa5, 0xc1, 0x80, 0x05, 0x07, 0x9e, 0x6f, 0x01, 0x54, 0xe8, 0x30, 0x61, 0x83, 0xd2, 0x0d, 0xd3,
    0xb0, 0x0d, 0xd7, 0xf0, 0x0d, 0x69, 0x1c, 0xed, 0xef, 0xad, 0x8d, 0xdc, 0x78, 0x1a, 0xb5, 0xd1,
    0x1b, 0xb3, 0xb1, 0x1b, 0x4a, 0x0f, 0xcc, 0xc0, 0x0e, 0xdc, 0xc0, 0x0f, 0x64, 0x70, 0x0c, 0xde,
    0x83, 0xcf, 0xe0, 0x1a, 0xe4, 0xc1, 0x33, 0xa8, 0x83, 0x3e, 0x98, 0x83, 0x3d, 0x50, 0x7a, 0x61,
    0x16, 0x76, 0xe1, 0x16, 0x7e, 0x21, 0x8b, 0x63, 0xf1, 0x5e, 0x7c, 0x16, 0xd7, 0x22, 0x2f, 0x9e,
    0x45, 0x5d, 0xf4, 0xc5, 0x5c, 0xec, 0xc5, 0x2f, 0x3f, 0xf6, 0x3b, 0x9c, 0x75, 0xa6, 0x2e, 0xf3,
    0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
};
`;

const SIMD = String.raw`#include <stdio.h>
#include <wasm_simd128.h> /* needs -msimd128 */

#define N 1024
static float a[N], b[N], out[N];

int main(void) {
    for (int i = 0; i < N; i++) {
        a[i] = (float)i * 0.5f;
        b[i] = 2.0f;
    }

    /* Four floats per instruction: out = a * b + 1 */
    v128_t one = wasm_f32x4_splat(1.0f);
    for (int i = 0; i < N; i += 4) {
        v128_t va = wasm_v128_load(&a[i]);
        v128_t vb = wasm_v128_load(&b[i]);
        wasm_v128_store(&out[i], wasm_f32x4_add(wasm_f32x4_mul(va, vb), one));
    }

    /* Sum with four running lanes, then add the lanes together. */
    v128_t acc = wasm_f32x4_splat(0.0f);
    for (int i = 0; i < N; i += 4)
        acc = wasm_f32x4_add(acc, wasm_v128_load(&out[i]));
    float sum = wasm_f32x4_extract_lane(acc, 0) + wasm_f32x4_extract_lane(acc, 1)
              + wasm_f32x4_extract_lane(acc, 2) + wasm_f32x4_extract_lane(acc, 3);

    printf("out[10] = %.1f\n", out[10]);
    printf("sum     = %.1f\n", sum);
    return 0;
}
`;

const TRIANGLE = String.raw`#include <stdio.h>
#include <webgpu.h>   /* the standard C WebGPU header; link with -lwebgpu */
#include <wasm_sys.h>

static WGPUInstance instance;
static WGPUSurface surface;
static WGPUDevice device;
static WGPUQueue queue;
static WGPURenderPipeline pipeline;
static int failed;

static const char *shader =
    "@vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f {\n"
    "  var p = array<vec2f, 3>(vec2f(0.0, 0.6), vec2f(-0.6, -0.5), vec2f(0.6, -0.5));\n"
    "  return vec4f(p[i], 0.0, 1.0);\n"
    "}\n"
    "@fragment fn fs() -> @location(0) vec4f { return vec4f(0.95, 0.95, 0.93, 1.0); }\n";

static void on_device(WGPURequestDeviceStatus st, WGPUDevice d, WGPUStringView msg, void *u1, void *u2) {
    (void)msg; (void)u1; (void)u2;
    if (st != WGPURequestDeviceStatus_Success) { failed = 1; return; }
    device = d;
    queue = wgpuDeviceGetQueue(d);
}

static void on_adapter(WGPURequestAdapterStatus st, WGPUAdapter a, WGPUStringView msg, void *u1, void *u2) {
    (void)msg; (void)u1; (void)u2;
    if (st != WGPURequestAdapterStatus_Success) { failed = 1; return; }
    WGPURequestDeviceCallbackInfo cb = { 0, WGPUCallbackMode_AllowProcessEvents, on_device, 0, 0 };
    wgpuAdapterRequestDevice(a, 0, cb);
}

static void setup(void) {
    WGPUSurfaceConfiguration cfg = { 0, device, WGPUTextureFormat_BGRA8Unorm, WGPUTextureUsage_RenderAttachment,
                                     320, 240, 0, 0, WGPUCompositeAlphaMode_Premultiplied, WGPUPresentMode_Fifo };
    wgpuSurfaceConfigure(surface, &cfg);

    WGPUShaderSourceWGSL wgsl = { { 0, WGPUSType_ShaderSourceWGSL }, { shader, WGPU_STRLEN } };
    WGPUShaderModuleDescriptor smd = { &wgsl.chain, { 0, 0 } };
    WGPUShaderModule sm = wgpuDeviceCreateShaderModule(device, &smd);
    WGPUColorTargetState target = { 0, WGPUTextureFormat_BGRA8Unorm, 0, WGPUColorWriteMask_All };
    WGPUFragmentState fs = { 0, sm, { "fs", WGPU_STRLEN }, 0, 0, 1, &target };
    WGPURenderPipelineDescriptor rpd = { 0, { 0, 0 }, 0, { 0, sm, { "vs", WGPU_STRLEN }, 0, 0, 0, 0 },
                                         { 0, WGPUPrimitiveTopology_TriangleList, 0, 0, 0 }, 0,
                                         { 0, 1, 0xffffffffu, 0 }, &fs };
    pipeline = wgpuDeviceCreateRenderPipeline(device, &rpd);
    puts("WebGPU device ready");
}

static void draw(void) {
    WGPUSurfaceTexture st;
    wgpuSurfaceGetCurrentTexture(surface, &st);
    WGPUTextureView view = wgpuTextureCreateView(st.texture, 0);
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(device, 0);
    WGPURenderPassColorAttachment ca = { 0, view, 0, 0, WGPULoadOp_Clear, WGPUStoreOp_Store, { 0.04, 0.04, 0.04, 1.0 } };
    WGPURenderPassDescriptor pass = { 0, { 0, 0 }, 1, &ca, 0 };
    WGPURenderPassEncoder rp = wgpuCommandEncoderBeginRenderPass(enc, &pass);
    wgpuRenderPassEncoderSetPipeline(rp, pipeline);
    wgpuRenderPassEncoderDraw(rp, 3, 1, 0, 0);
    wgpuRenderPassEncoderEnd(rp);
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, 0);
    wgpuQueueSubmit(queue, 1, &cmd);
    wgpuSurfacePresent(surface);
}

/* The adapter and device arrive through callbacks, so the work happens one frame at a time. */
static void frame(double ms) {
    (void)ms;
    wgpuInstanceProcessEvents(instance);
    if (failed) {
        puts("WebGPU is not available in this browser.");
        sys_on_frame(NULL);
        return;
    }
    if (!device) return;
    if (!pipeline) setup();
    draw();
}

int main(void) {
    instance = wgpuCreateInstance(0);
    WGPUSurfaceSourceCanvasHTMLSelector canvas;
    canvas.chain.next = 0;
    canvas.chain.sType = WGPUSType_SurfaceSourceCanvasHTMLSelector;
    canvas.selector.data = "#canvas";
    canvas.selector.length = WGPU_STRLEN;
    WGPUSurfaceDescriptor sd = { &canvas.chain, { 0, 0 } };
    surface = wgpuInstanceCreateSurface(instance, &sd);

    WGPURequestAdapterCallbackInfo cb = { 0, WGPUCallbackMode_AllowProcessEvents, on_adapter, 0, 0 };
    wgpuInstanceRequestAdapter(instance, 0, cb);
    sys_on_frame(frame);
    return 0;
}
`;

/** The examples, in the order the Examples list shows them. */
export const EXAMPLES = [
    { id: "hello", title: "Hello world", flags: "-std=c17", files: { "main.c": HELLO } },
    { id: "input", title: "Reading input", flags: "-std=c17", files: { "main.c": INPUT } },
    { id: "structs", title: "Structs and pointers", flags: "-std=c17", files: { "main.c": STRUCTS } },
    {
        id: "modules", title: "Modules and folders", flags: "-std=c17",
        files: { "main.c": MODULES_MAIN, "geom/vec.h": MODULES_VEC_H, "geom/vec.c": MODULES_VEC_C, "util/stats.h": MODULES_STATS_H, "util/stats.c": MODULES_STATS_C },
    },
    { id: "ball", title: "Bouncing ball", flags: "-std=c17", files: { "main.c": BALL } },
    {
        id: "stb", title: "Decode an image (stb_image)", flags: "-std=c17",
        files: { "main.c": STB, "image.h": IMAGE_H }, fetch: { "stb_image.h": "examples/stb_image.h" },
    },
    { id: "simd", title: "A SIMD loop", flags: "-std=c17 -msimd128", files: { "main.c": SIMD } },
    { id: "webgpu", title: "A WebGPU triangle", flags: "-std=c17 -lwebgpu", files: { "main.c": TRIANGLE } },
];
