#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>

extern uint8_t __heap_base[];

#define WASM_PAGE_BYTES 65536u
#define ALLOC_ALIGN     16u
#ifdef __WASMICC_DEBUG__
#define WASMICC_HEAP_MAGIC 0x5741534Du
#endif

typedef struct wasmicc_blk_hdr {
    size_t size; /* payload bytes */
    int free;
#ifdef __WASMICC_DEBUG__
    uint32_t magic;
#endif
    struct wasmicc_blk_hdr *next;
    struct wasmicc_blk_hdr *prev;
} wasmicc_blk_hdr;

/* 32-byte aligned header size (multiple of 16) */
#define HDR_SIZE ((sizeof(wasmicc_blk_hdr) + (ALLOC_ALIGN - 1u)) & ~(size_t)(ALLOC_ALIGN - 1u))

static wasmicc_blk_hdr *g_heap_head = NULL;
static wasmicc_blk_hdr *g_heap_tail = NULL;
static uintptr_t g_heap_end = 0u;

static size_t align_up_sz(size_t n, size_t al)
{
    return (n + (al - 1u)) & ~(al - 1u);
}

static void heap_init_if_needed(void)
{
    uintptr_t base;
    uintptr_t mem_end;
    if (g_heap_end != 0u) return;
    base = align_up_sz((uintptr_t)__heap_base, ALLOC_ALIGN);
    mem_end = (uintptr_t)__builtin_wasm_memory_size(0) * WASM_PAGE_BYTES;
    if (mem_end <= base + HDR_SIZE) {
        size_t need_pages = ((base + HDR_SIZE + WASM_PAGE_BYTES - 1u) / WASM_PAGE_BYTES);
        size_t cur_pages = (size_t)__builtin_wasm_memory_size(0);
        if (need_pages > cur_pages) {
            if (__builtin_wasm_memory_grow(0, (int)(need_pages - cur_pages)) < 0) {
                return;
            }
            mem_end = (uintptr_t)__builtin_wasm_memory_size(0) * WASM_PAGE_BYTES;
        }
    }
    g_heap_head = (wasmicc_blk_hdr *)base;
    g_heap_head->size = (size_t)(mem_end - base - HDR_SIZE);
    g_heap_head->free = 1;
#ifdef __WASMICC_DEBUG__
    g_heap_head->magic = WASMICC_HEAP_MAGIC;
#endif
    g_heap_head->next = NULL;
    g_heap_head->prev = NULL;
    g_heap_tail = g_heap_head;
    g_heap_end = mem_end;
}

static int heap_grow(size_t min_payload)
{
    size_t need = HDR_SIZE + min_payload;
    size_t pages = (need + WASM_PAGE_BYTES - 1u) / WASM_PAGE_BYTES;
    int prev_pages;
    uintptr_t new_start;
    uintptr_t new_end;
    wasmicc_blk_hdr *blk;

    if (pages == 0u) pages = 1u;
    prev_pages = __builtin_wasm_memory_grow(0, (int)pages);
    if (prev_pages < 0) {
        errno = ENOMEM;
        return 0;
    }
    new_start = (uintptr_t)prev_pages * WASM_PAGE_BYTES;
    new_end = (uintptr_t)__builtin_wasm_memory_size(0) * WASM_PAGE_BYTES;
    if (g_heap_tail != NULL && g_heap_tail->free &&
        (uintptr_t)g_heap_tail + HDR_SIZE + g_heap_tail->size == new_start) {
        g_heap_tail->size += (size_t)(new_end - new_start);
    } else {
        blk = (wasmicc_blk_hdr *)new_start;
        blk->size = (size_t)(new_end - new_start - HDR_SIZE);
        blk->free = 1;
#ifdef __WASMICC_DEBUG__
        blk->magic = WASMICC_HEAP_MAGIC;
#endif
        blk->next = NULL;
        blk->prev = g_heap_tail;
        if (g_heap_tail != NULL) {
            g_heap_tail->next = blk;
        } else {
            g_heap_head = blk;
        }
        g_heap_tail = blk;
    }
    g_heap_end = new_end;
    return 1;
}

static void split_block(wasmicc_blk_hdr *blk, size_t req_size)
{
    if (blk->size >= req_size + HDR_SIZE + ALLOC_ALIGN) {
        wasmicc_blk_hdr *rem = (wasmicc_blk_hdr *)((uint8_t *)blk + HDR_SIZE + req_size);
        rem->size = blk->size - req_size - HDR_SIZE;
        rem->free = 1;
#ifdef __WASMICC_DEBUG__
        rem->magic = WASMICC_HEAP_MAGIC;
#endif
        rem->next = blk->next;
        rem->prev = blk;
        if (blk->next != NULL) {
            blk->next->prev = rem;
        } else {
            g_heap_tail = rem;
        }
        blk->next = rem;
        blk->size = req_size;
    }
}

void *malloc(size_t size)
{
    size_t req;
    wasmicc_blk_hdr *cur;

    if (size == 0u) size = 1u;
    req = align_up_sz(size, ALLOC_ALIGN);
    heap_init_if_needed();
    if (g_heap_end == 0u) {
        errno = ENOMEM;
        return NULL;
    }

    for (;;) {
        for (cur = g_heap_head; cur != NULL; cur = cur->next) {
            if (cur->free && cur->size >= req) {
                split_block(cur, req);
                cur->free = 0;
                return (void *)((uint8_t *)cur + HDR_SIZE);
            }
        }
        if (!heap_grow(req)) {
            return NULL;
        }
    }
}

void free(void *ptr)
{
    wasmicc_blk_hdr *blk;
    if (ptr == NULL) return;
#ifdef __WASMICC_DEBUG__
    if (g_heap_head == NULL ||
        (uintptr_t)ptr < (uintptr_t)g_heap_head + HDR_SIZE ||
        (uintptr_t)ptr >= g_heap_end ||
        (((uintptr_t)ptr) & (ALLOC_ALIGN - 1u)) != 0u) {
        __builtin_trap();
    }
#endif
    blk = (wasmicc_blk_hdr *)((uint8_t *)ptr - HDR_SIZE);
#ifdef __WASMICC_DEBUG__
    if (blk->magic != WASMICC_HEAP_MAGIC || blk->free != 0) {
        __builtin_trap();
    }
#endif
    blk->free = 1;

    if (blk->next != NULL && blk->next->free &&
        (uint8_t *)blk + HDR_SIZE + blk->size == (uint8_t *)blk->next) {
        wasmicc_blk_hdr *nx = blk->next;
#ifdef __WASMICC_DEBUG__
        nx->magic = 0u;
#endif
        blk->size += HDR_SIZE + nx->size;
        blk->next = nx->next;
        if (nx->next != NULL) {
            nx->next->prev = blk;
        } else {
            g_heap_tail = blk;
        }
    }
    if (blk->prev != NULL && blk->prev->free &&
        (uint8_t *)blk->prev + HDR_SIZE + blk->prev->size == (uint8_t *)blk) {
        wasmicc_blk_hdr *pv = blk->prev;
#ifdef __WASMICC_DEBUG__
        blk->magic = 0u;
#endif
        pv->size += HDR_SIZE + blk->size;
        pv->next = blk->next;
        if (blk->next != NULL) {
            blk->next->prev = pv;
        } else {
            g_heap_tail = pv;
        }
    }
}

void *calloc(size_t nmemb, size_t size)
{
    size_t total;
    void *p;
    if (nmemb != 0u && size > (size_t)-1 / nmemb) {
        errno = ENOMEM;
        return NULL;
    }
    total = nmemb * size;
    p = malloc(total);
    if (p != NULL && total > 0u) {
        memset(p, 0, total);
    }
    return p;
}

void *realloc(void *ptr, size_t size)
{
    wasmicc_blk_hdr *blk;
    size_t req;
    void *np;

    if (ptr == NULL) return malloc(size);
    if (size == 0u) {
        free(ptr);
        return NULL;
    }
    blk = (wasmicc_blk_hdr *)((uint8_t *)ptr - HDR_SIZE);
    req = align_up_sz(size, ALLOC_ALIGN);
    if (blk->size >= req) {
        split_block(blk, req);
        return ptr;
    }
    if (blk->next != NULL && blk->next->free &&
        (uint8_t *)blk + HDR_SIZE + blk->size == (uint8_t *)blk->next &&
        blk->size + HDR_SIZE + blk->next->size >= req) {
        wasmicc_blk_hdr *nx = blk->next;
        blk->size += HDR_SIZE + nx->size;
        blk->next = nx->next;
        if (nx->next != NULL) {
            nx->next->prev = blk;
        } else {
            g_heap_tail = blk;
        }
        split_block(blk, req);
        return ptr;
    }
    np = malloc(size);
    if (np == NULL) return NULL;
    memcpy(np, ptr, blk->size < size ? blk->size : size);
    free(ptr);
    return np;
}

void *aligned_alloc(size_t alignment, size_t size)
{
    uintptr_t raw;
    uintptr_t aligned;
    void *p;
    if (alignment <= ALLOC_ALIGN) {
        return malloc(size);
    }
    if ((alignment & (alignment - 1u)) != 0u) {
        errno = EINVAL;
        return NULL;
    }
    p = malloc(size + alignment + sizeof(void *));
    if (p == NULL) return NULL;
    raw = (uintptr_t)p + sizeof(void *);
    aligned = (raw + (alignment - 1u)) & ~(alignment - 1u);
    ((void **)aligned)[-1] = p;
    return (void *)aligned;
}

#ifdef __WASMICC_DEBUG__
size_t __wasmicc_heap_live_blocks(void)
{
    size_t count = 0u;
    wasmicc_blk_hdr *cur;
    for (cur = g_heap_head; cur != NULL; cur = cur->next) {
        if (!cur->free) {
            count++;
        }
    }
    return count;
}

size_t __wasmicc_heap_live_bytes(void)
{
    size_t bytes = 0u;
    wasmicc_blk_hdr *cur;
    for (cur = g_heap_head; cur != NULL; cur = cur->next) {
        if (!cur->free) {
            bytes += cur->size;
        }
    }
    return bytes;
}
#endif
