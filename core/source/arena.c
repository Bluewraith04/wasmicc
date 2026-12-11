#include "source/arena.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define WASMICC_ARENA_DEFAULT_BLOCK_SIZE 4096u
#define WASMICC_ARENA_ALIGN 8u

static size_t wasmicc_align_up(size_t n, size_t align)
{
    return (n + align - 1u) & ~(align - 1u);
}

static wasmicc_arena_block *wasmicc_arena_new_block(size_t cap)
{
    wasmicc_arena_block *block;
    if (cap > SIZE_MAX - sizeof(wasmicc_arena_block)) {
        return NULL;
    }
    block = (wasmicc_arena_block *)malloc(sizeof(wasmicc_arena_block) + cap);
    if (block == NULL) {
        return NULL;
    }
    block->next = NULL;
    block->cap = cap;
    block->used = 0u;
    return block;
}

void wasmicc_arena_init(wasmicc_arena *arena, size_t block_size)
{
    if (arena == NULL) {
        return;
    }
    arena->head = NULL;
    arena->current = NULL;
    arena->default_block_size = block_size != 0u ? block_size : WASMICC_ARENA_DEFAULT_BLOCK_SIZE;
}

void *wasmicc_arena_alloc(wasmicc_arena *arena, size_t size)
{
    size_t aligned;
    wasmicc_arena_block *block;
    void *ptr;

    if (arena == NULL) {
        return NULL;
    }
    if (size == 0u) {
        size = 1u;
    }
    if (size > SIZE_MAX - (WASMICC_ARENA_ALIGN - 1u)) {
        return NULL;
    }
    aligned = wasmicc_align_up(size, WASMICC_ARENA_ALIGN);

    if (arena->current != NULL) {
        /* Try current block and any already-allocated subsequent blocks (after reset). */
        block = arena->current;
        while (block != NULL) {
            if (block->cap - block->used >= aligned) {
                ptr = block->data + block->used;
                block->used += aligned;
                arena->current = block;
                return ptr;
            }
            if (block->next == NULL) {
                break;
            }
            block = block->next;
            block->used = 0u;
        }
    }

    {
        size_t new_cap = arena->default_block_size;
        if (aligned > new_cap) {
            new_cap = aligned;
        }
        block = wasmicc_arena_new_block(new_cap);
        if (block == NULL) {
            return NULL;
        }
        if (arena->head == NULL) {
            arena->head = block;
        } else if (arena->current != NULL) {
            wasmicc_arena_block *tail = arena->current;
            while (tail->next != NULL) {
                tail = tail->next;
            }
            tail->next = block;
        }
        arena->current = block;
        ptr = block->data;
        block->used = aligned;
        return ptr;
    }
}

void *wasmicc_arena_calloc(wasmicc_arena *arena, size_t count, size_t size)
{
    size_t total;
    void *ptr;

    if (count == 0u || size == 0u) {
        return wasmicc_arena_alloc(arena, 1u);
    }
    if (count > SIZE_MAX / size) {
        return NULL;
    }
    total = count * size;
    ptr = wasmicc_arena_alloc(arena, total);
    if (ptr != NULL) {
        memset(ptr, 0, total);
    }
    return ptr;
}

char *wasmicc_arena_strndup(wasmicc_arena *arena, const char *s, size_t len)
{
    char *copy;
    if (arena == NULL || s == NULL) {
        return NULL;
    }
    copy = (char *)wasmicc_arena_alloc(arena, len + 1u);
    if (copy == NULL) {
        return NULL;
    }
    if (len > 0u) {
        memcpy(copy, s, len);
    }
    copy[len] = '\0';
    return copy;
}

void wasmicc_arena_reset(wasmicc_arena *arena)
{
    wasmicc_arena_block *block;
    if (arena == NULL) {
        return;
    }
    for (block = arena->head; block != NULL; block = block->next) {
        block->used = 0u;
    }
    arena->current = arena->head;
}

void wasmicc_arena_destroy(wasmicc_arena *arena)
{
    wasmicc_arena_block *block;
    if (arena == NULL) {
        return;
    }
    block = arena->head;
    while (block != NULL) {
        wasmicc_arena_block *next = block->next;
        free(block);
        block = next;
    }
    arena->head = NULL;
    arena->current = NULL;
}
