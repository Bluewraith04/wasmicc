#ifndef WASMICC_ARENA_H
#define WASMICC_ARENA_H

#include <stddef.h>

typedef struct wasmicc_arena_block {
    struct wasmicc_arena_block *next;
    size_t cap;
    size_t used;
    unsigned char data[];
} wasmicc_arena_block;

typedef struct wasmicc_arena {
    wasmicc_arena_block *head;
    wasmicc_arena_block *current;
    size_t default_block_size;
} wasmicc_arena;

void wasmicc_arena_init(wasmicc_arena *arena, size_t block_size);
void *wasmicc_arena_alloc(wasmicc_arena *arena, size_t size);
void *wasmicc_arena_calloc(wasmicc_arena *arena, size_t count, size_t size);
char *wasmicc_arena_strndup(wasmicc_arena *arena, const char *s, size_t len);
void wasmicc_arena_reset(wasmicc_arena *arena);
void wasmicc_arena_destroy(wasmicc_arena *arena);

#endif /* WASMICC_ARENA_H */
