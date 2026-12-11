#ifndef _WASMICC_WASM_MEM_H
#define _WASMICC_WASM_MEM_H

#include <stddef.h>
#include <stdint.h>

#define WASM_PAGE_SIZE 65536u

typedef struct wasm_mem_arena {
    uint8_t *base;
    size_t offset;
    size_t capacity;
} wasm_mem_arena;

size_t wasm_mem_pages(void);
size_t wasm_mem_bytes(void);
int32_t wasm_mem_grow(size_t delta_pages);
void *wasm_mem_heap_base(void);
void *wasm_mem_data_end(void);

void wasm_mem_arena_init(wasm_mem_arena *arena, void *buf, size_t capacity);
void *wasm_mem_arena_alloc(wasm_mem_arena *arena, size_t size, size_t align);
void wasm_mem_arena_reset(wasm_mem_arena *arena);

#endif /* _WASMICC_WASM_MEM_H */
