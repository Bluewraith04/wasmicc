#ifndef WASMICC_WASM_MEM_H
#define WASMICC_WASM_MEM_H

#include <stddef.h>
#include <stdint.h>

#define WASM_PAGE_SIZE 65536u

extern uint8_t __data_end[];
extern uint8_t __heap_base[];

static inline uint32_t wasm_mem_pages(void)
{
    return (uint32_t)__builtin_wasm_memory_size(0);
}

static inline int32_t wasm_mem_grow(uint32_t delta)
{
    return (int32_t)__builtin_wasm_memory_grow(0, (int32_t)delta);
}

static inline uintptr_t wasm_mem_data_end(void)
{
    return (uintptr_t)__data_end;
}

static inline uintptr_t wasm_mem_heap_base(void)
{
    return (uintptr_t)__heap_base;
}

static inline uintptr_t wasm_mem_stack_low(void)
{
#ifdef __WASMICC__
    return (uintptr_t)49152u;
#else
    return (uintptr_t)0u;
#endif
}

static inline uintptr_t wasm_mem_stack_high(void)
{
#ifdef __WASMICC__
    return (uintptr_t)65536u;
#else
    return (uintptr_t)__heap_base;
#endif
}

typedef struct wasm_mem_arena {
    uint8_t *base;
    size_t cap;
    size_t offset;
} wasm_mem_arena;

static inline void wasm_mem_arena_init(wasm_mem_arena *a, void *buf, size_t cap)
{
    if (a == NULL) return;
    a->base = (uint8_t *)buf;
    a->cap = cap;
    a->offset = 0u;
}

static inline void wasm_mem_arena_reset(wasm_mem_arena *a)
{
    if (a != NULL) a->offset = 0u;
}

static inline void *wasm_mem_arena_alloc(wasm_mem_arena *a, size_t size, size_t align)
{
    size_t mask;
    size_t aligned;
    if (a == NULL || a->base == NULL || size == 0u) return NULL;
    if (align == 0u) align = 1u;
    mask = align - 1u;
    aligned = (a->offset + mask) & ~mask;
    if (aligned > a->cap || size > a->cap - aligned) return NULL;
    a->offset = aligned + size;
    return (void *)(a->base + aligned);
}

#endif /* WASMICC_WASM_MEM_H */
