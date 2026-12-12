#ifndef WASMICC_WASM_GFX_H
#define WASMICC_WASM_GFX_H

#include <stdint.h>
#include <wasmicc.h>

WASMICC_IMPORT("wasmicc_gfx", "gfx_init")
int gfx_init(int width, int height);

WASMICC_IMPORT("wasmicc_gfx", "gfx_present")
int gfx_present(const uint32_t *fb, int width, int height);

WASMICC_IMPORT("wasmicc_gfx", "gfx_clear")
void gfx_clear(uint32_t rgba);

WASMICC_IMPORT("wasmicc_gfx", "gfx_fill_rect")
void gfx_fill_rect(int x, int y, int width, int height, uint32_t rgba);

WASMICC_IMPORT("wasmicc_gfx", "gfx_stroke_rect")
void gfx_stroke_rect(int x, int y, int width, int height, uint32_t rgba, int line_width);

WASMICC_IMPORT("wasmicc_gfx", "gfx_draw_line")
void gfx_draw_line(int x0, int y0, int x1, int y1, uint32_t rgba, int line_width);

WASMICC_IMPORT("wasmicc_gfx", "gfx_fill_circle")
void gfx_fill_circle(int cx, int cy, int radius, uint32_t rgba);

WASMICC_IMPORT("wasmicc_gfx", "gfx_draw_text")
int gfx_draw_text(const char *text, int len, int x, int y, int size, uint32_t rgba);

WASMICC_IMPORT("wasmicc_gfx", "gfx_width")
int gfx_width(void);

WASMICC_IMPORT("wasmicc_gfx", "gfx_height")
int gfx_height(void);

static inline uint32_t wasm_rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    return ((uint32_t)r << 24) | ((uint32_t)g << 16) | ((uint32_t)b << 8) | (uint32_t)a;
}

static inline uint32_t wasm_rgba_le(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    return ((uint32_t)a << 24) | ((uint32_t)b << 16) | ((uint32_t)g << 8) | (uint32_t)r;
}

#endif /* WASMICC_WASM_GFX_H */
