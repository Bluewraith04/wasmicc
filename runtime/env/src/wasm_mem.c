#include <wasm_mem.h>

extern uint8_t __heap_base[];
extern uint8_t __data_end[];

size_t wasm_mem_pages(void)
{
    return (size_t)__builtin_wasm_memory_size(0);
}

size_t wasm_mem_bytes(void)
{
    return (size_t)__builtin_wasm_memory_size(0) * WASM_PAGE_SIZE;
}

int32_t wasm_mem_grow(size_t delta_pages)
{
    return __builtin_wasm_memory_grow(0, (int)delta_pages);
}

void *wasm_mem_heap_base(void)
{
    return (void *)__heap_base;
}

void *wasm_mem_data_end(void)
{
    return (void *)__data_end;
}

void wasm_mem_arena_init(wasm_mem_arena *arena, void *buf, size_t capacity)
{
    if (arena == NULL) return;
    arena->base = (uint8_t *)buf;
    arena->offset = 0u;
    arena->capacity = capacity;
}

void *wasm_mem_arena_alloc(wasm_mem_arena *arena, size_t size, size_t align)
{
    size_t al;
    size_t off;
    if (arena == NULL || arena->base == NULL) return NULL;
    al = align > 0u ? align : 1u;
    off = (arena->offset + (al - 1u)) & ~(al - 1u);
    if (off + size > arena->capacity) {
        return NULL;
    }
    arena->offset = off + size;
    return arena->base + off;
}

void wasm_mem_arena_reset(wasm_mem_arena *arena)
{
    if (arena != NULL) {
        arena->offset = 0u;
    }
}
