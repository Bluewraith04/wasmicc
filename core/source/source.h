#ifndef WASMICC_SOURCE_H
#define WASMICC_SOURCE_H

#include "source/arena.h"

#include <stddef.h>
#include <stdint.h>

typedef uint32_t wasmicc_file_id;

#define WASMICC_FILE_INVALID ((wasmicc_file_id)0u)

typedef struct wasmicc_span {
    wasmicc_file_id file_id;
    uint32_t offset;
    uint32_t length;
} wasmicc_span;

typedef struct wasmicc_loc {
    const char *filename;
    uint32_t line;
    uint32_t col;
} wasmicc_loc;

typedef struct wasmicc_loader {
    int (*read_file)(void *user_data, const char *path, const char **out_data, size_t *out_len);
    void *user_data;
} wasmicc_loader;

typedef struct wasmicc_source_file {
    wasmicc_file_id id;
    const char *filename;
    const char *data;
    size_t len;
    uint32_t *line_offsets;
    uint32_t line_count;
} wasmicc_source_file;

typedef struct wasmicc_source_mgr {
    wasmicc_arena *arena;
    wasmicc_loader loader;
    wasmicc_source_file *files;
    size_t file_count;
    size_t file_cap;
} wasmicc_source_mgr;

void wasmicc_source_init(wasmicc_source_mgr *mgr, wasmicc_arena *arena, const wasmicc_loader *loader);
wasmicc_file_id wasmicc_source_add_buffer(wasmicc_source_mgr *mgr, const char *filename, const char *data, size_t len);
wasmicc_file_id wasmicc_source_load_embedded(wasmicc_source_mgr *mgr, const char *name);
wasmicc_file_id wasmicc_source_load(wasmicc_source_mgr *mgr, const char *path);
const wasmicc_source_file *wasmicc_source_get_file(const wasmicc_source_mgr *mgr, wasmicc_file_id id);
wasmicc_loc wasmicc_source_locate(const wasmicc_source_mgr *mgr, wasmicc_span span);

#endif /* WASMICC_SOURCE_H */
