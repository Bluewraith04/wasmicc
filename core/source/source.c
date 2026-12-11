#include "source/source.h"
#include "source/embedded_headers.h"

#include <string.h>

static wasmicc_file_id wasmicc_source_find(const wasmicc_source_mgr *mgr, const char *filename)
{
    size_t i;
    if (mgr == NULL || filename == NULL) {
        return WASMICC_FILE_INVALID;
    }
    for (i = 0u; i < mgr->file_count; ++i) {
        if (strcmp(mgr->files[i].filename, filename) == 0) {
            return mgr->files[i].id;
        }
    }
    return WASMICC_FILE_INVALID;
}

static int wasmicc_source_build_lines(wasmicc_arena *arena, const char *data, size_t len, uint32_t **out_offsets, uint32_t *out_count)
{
    uint32_t count = 1u;
    size_t i;
    uint32_t *offsets;
    uint32_t idx = 1u;

    for (i = 0u; i < len; ++i) {
        if (data[i] == '\n') {
            ++count;
        }
    }

    offsets = (uint32_t *)wasmicc_arena_alloc(arena, (size_t)count * sizeof(uint32_t));
    if (offsets == NULL) {
        return 0;
    }
    offsets[0] = 0u;
    for (i = 0u; i < len; ++i) {
        if (data[i] == '\n') {
            offsets[idx++] = (uint32_t)(i + 1u);
        }
    }
    *out_offsets = offsets;
    *out_count = count;
    return 1;
}

void wasmicc_source_init(wasmicc_source_mgr *mgr, wasmicc_arena *arena, const wasmicc_loader *loader)
{
    if (mgr == NULL) {
        return;
    }
    mgr->arena = arena;
    if (loader != NULL) {
        mgr->loader = *loader;
    } else {
        mgr->loader.read_file = NULL;
        mgr->loader.user_data = NULL;
    }
    mgr->files = NULL;
    mgr->file_count = 0u;
    mgr->file_cap = 0u;
}

wasmicc_file_id wasmicc_source_add_buffer(wasmicc_source_mgr *mgr, const char *filename, const char *data, size_t len)
{
    wasmicc_file_id existing;
    char *name_copy;
    char *data_copy;
    uint32_t *line_offsets = NULL;
    uint32_t line_count = 0u;
    wasmicc_source_file *file;

    if (mgr == NULL || mgr->arena == NULL || filename == NULL) {
        return WASMICC_FILE_INVALID;
    }
    existing = wasmicc_source_find(mgr, filename);
    if (existing != WASMICC_FILE_INVALID) {
        return existing;
    }
    if (data == NULL) {
        data = "";
        len = 0u;
    }

    name_copy = wasmicc_arena_strndup(mgr->arena, filename, strlen(filename));
    data_copy = wasmicc_arena_strndup(mgr->arena, data, len);
    if (name_copy == NULL || data_copy == NULL) {
        return WASMICC_FILE_INVALID;
    }
    if (!wasmicc_source_build_lines(mgr->arena, data_copy, len, &line_offsets, &line_count)) {
        return WASMICC_FILE_INVALID;
    }

    if (mgr->file_count == mgr->file_cap) {
        size_t new_cap = mgr->file_cap == 0u ? 16u : mgr->file_cap * 2u;
        wasmicc_source_file *new_files = (wasmicc_source_file *)wasmicc_arena_alloc(
            mgr->arena, new_cap * sizeof(wasmicc_source_file));
        if (new_files == NULL) {
            return WASMICC_FILE_INVALID;
        }
        if (mgr->file_count > 0u) {
            memcpy(new_files, mgr->files, mgr->file_count * sizeof(wasmicc_source_file));
        }
        mgr->files = new_files;
        mgr->file_cap = new_cap;
    }

    file = &mgr->files[mgr->file_count];
    file->id = (wasmicc_file_id)(mgr->file_count + 1u);
    file->filename = name_copy;
    file->data = data_copy;
    file->len = len;
    file->line_offsets = line_offsets;
    file->line_count = line_count;
    mgr->file_count++;
    return file->id;
}

wasmicc_file_id wasmicc_source_load_embedded(wasmicc_source_mgr *mgr, const char *name)
{
    wasmicc_file_id existing;
    const char *content;
    size_t len = 0u;

    if (mgr == NULL || name == NULL) {
        return WASMICC_FILE_INVALID;
    }
    existing = wasmicc_source_find(mgr, name);
    if (existing != WASMICC_FILE_INVALID) {
        return existing;
    }
    content = wasmicc_embedded_header_lookup(name, &len);
    if (content == NULL) {
        return WASMICC_FILE_INVALID;
    }
    return wasmicc_source_add_buffer(mgr, name, content, len);
}

wasmicc_file_id wasmicc_source_load(wasmicc_source_mgr *mgr, const char *path)
{
    wasmicc_file_id existing;
    const char *data = NULL;
    size_t len = 0u;

    if (mgr == NULL || path == NULL) {
        return WASMICC_FILE_INVALID;
    }
    existing = wasmicc_source_find(mgr, path);
    if (existing != WASMICC_FILE_INVALID) {
        return existing;
    }
    if (mgr->loader.read_file == NULL) {
        return WASMICC_FILE_INVALID;
    }
    if (mgr->loader.read_file(mgr->loader.user_data, path, &data, &len) != 0 || data == NULL) {
        return WASMICC_FILE_INVALID;
    }
    return wasmicc_source_add_buffer(mgr, path, data, len);
}

const wasmicc_source_file *wasmicc_source_get_file(const wasmicc_source_mgr *mgr, wasmicc_file_id id)
{
    if (mgr == NULL || id == WASMICC_FILE_INVALID || (size_t)id > mgr->file_count) {
        return NULL;
    }
    return &mgr->files[(size_t)id - 1u];
}

wasmicc_loc wasmicc_source_locate(const wasmicc_source_mgr *mgr, wasmicc_span span)
{
    wasmicc_loc loc;
    const wasmicc_source_file *file;
    uint32_t offset;
    uint32_t lo;
    uint32_t hi;
    uint32_t line_idx;

    loc.filename = "<unknown>";
    loc.line = 1u;
    loc.col = 1u;

    file = wasmicc_source_get_file(mgr, span.file_id);
    if (file == NULL) {
        return loc;
    }
    loc.filename = file->filename;

    offset = span.offset;
    if ((size_t)offset > file->len) {
        offset = (uint32_t)file->len;
    }

    lo = 0u;
    hi = file->line_count;
    while (lo + 1u < hi) {
        uint32_t mid = lo + (hi - lo) / 2u;
        if (file->line_offsets[mid] <= offset) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    line_idx = lo;
    loc.line = line_idx + 1u;
    loc.col = (offset - file->line_offsets[line_idx]) + 1u;
    return loc;
}
