#include "source/arena.h"
#include "source/diag.h"
#include "source/embedded_headers.h"
#include "source/source.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures = 0;

#define TEST_ASSERT(cond) \
    do { \
        if (!(cond)) { \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            g_failures++; \
        } \
    } while (0)

typedef struct mock_loader_ctx {
    int calls;
} mock_loader_ctx;

static int mock_read_file(void *user_data, const char *path, const char **out_data, size_t *out_len)
{
    mock_loader_ctx *ctx = (mock_loader_ctx *)user_data;
    ctx->calls++;
    if (strcmp(path, "hello.c") == 0) {
        static const char content[] = "int main(void) {\n    return 0;\n}\n";
        *out_data = content;
        *out_len = sizeof(content) - 1u;
        return 0;
    }
    return -1;
}

static void test_arena(void)
{
    wasmicc_arena arena;
    void *p1;
    void *p2;
    void *big;
    char *s;

    wasmicc_arena_init(&arena, 64u);
    p1 = wasmicc_arena_alloc(&arena, 3u);
    p2 = wasmicc_arena_alloc(&arena, 16u);
    TEST_ASSERT(p1 != NULL);
    TEST_ASSERT(p2 != NULL);
    TEST_ASSERT(((uintptr_t)p1 % 8u) == 0u);
    TEST_ASSERT(((uintptr_t)p2 % 8u) == 0u);

    big = wasmicc_arena_calloc(&arena, 32u, 8u);
    TEST_ASSERT(big != NULL);
    TEST_ASSERT(((unsigned char *)big)[0] == 0u);
    TEST_ASSERT(((unsigned char *)big)[255] == 0u);

    s = wasmicc_arena_strndup(&arena, "wasmicc", 7u);
    TEST_ASSERT(s != NULL);
    TEST_ASSERT(strcmp(s, "wasmicc") == 0);

    wasmicc_arena_reset(&arena);
    p1 = wasmicc_arena_alloc(&arena, 16u);
    TEST_ASSERT(p1 != NULL);

    wasmicc_arena_destroy(&arena);
}

static void test_source_locate_and_loader(void)
{
    wasmicc_arena arena;
    mock_loader_ctx ctx;
    wasmicc_loader loader;
    wasmicc_source_mgr src;
    wasmicc_file_id fid;
    wasmicc_file_id fid2;
    wasmicc_file_id missing;
    wasmicc_file_id crlf_id;
    wasmicc_loc loc;
    wasmicc_span span;
    const char crlf_src[] = "int a;\r\nint b;\r\n";

    ctx.calls = 0;
    loader.read_file = mock_read_file;
    loader.user_data = &ctx;

    wasmicc_arena_init(&arena, 0u);
    wasmicc_source_init(&src, &arena, &loader);

    fid = wasmicc_source_load(&src, "hello.c");
    TEST_ASSERT(fid != WASMICC_FILE_INVALID);
    TEST_ASSERT(ctx.calls == 1);

    /* Cached repeat load must not call loader again. */
    fid2 = wasmicc_source_load(&src, "hello.c");
    TEST_ASSERT(fid2 == fid);
    TEST_ASSERT(ctx.calls == 1);

    missing = wasmicc_source_load(&src, "does_not_exist.c");
    TEST_ASSERT(missing == WASMICC_FILE_INVALID);
    TEST_ASSERT(ctx.calls == 2);

    /* "int main(void) {\n    return 0;\n}\n" -> 'r' of return is at offset 21 (line 2, col 5). */
    span.file_id = fid;
    span.offset = 0u;
    span.length = 3u;
    loc = wasmicc_source_locate(&src, span);
    TEST_ASSERT(strcmp(loc.filename, "hello.c") == 0);
    TEST_ASSERT(loc.line == 1u && loc.col == 1u);

    span.offset = 21u;
    span.length = 6u;
    loc = wasmicc_source_locate(&src, span);
    TEST_ASSERT(loc.line == 2u && loc.col == 5u);

    /* CRLF handling: "int a;\r\n" is 8 bytes, 'i' of "int b;" is at offset 8 (line 2, col 1). */
    crlf_id = wasmicc_source_add_buffer(&src, "crlf.c", crlf_src, sizeof(crlf_src) - 1u);
    TEST_ASSERT(crlf_id != WASMICC_FILE_INVALID);
    span.file_id = crlf_id;
    span.offset = 8u;
    span.length = 3u;
    loc = wasmicc_source_locate(&src, span);
    TEST_ASSERT(loc.line == 2u && loc.col == 1u);

    wasmicc_arena_destroy(&arena);
}

static void test_embedded_headers(void)
{
    static const char *const names[] = {
        "stdint.h", "stddef.h", "stdbool.h", "stdarg.h", "stdalign.h",
        "stdnoreturn.h", "float.h", "iso646.h", "limits.h", "wasmicc.h"
    };
    wasmicc_arena arena;
    mock_loader_ctx ctx;
    wasmicc_loader loader;
    wasmicc_source_mgr src;
    size_t i;

    ctx.calls = 0;
    loader.read_file = mock_read_file;
    loader.user_data = &ctx;

    wasmicc_arena_init(&arena, 0u);
    wasmicc_source_init(&src, &arena, &loader);

    TEST_ASSERT(wasmicc_embedded_header_count() == 10u);
    for (i = 0u; i < sizeof(names) / sizeof(names[0]); ++i) {
        wasmicc_file_id fid = wasmicc_source_load_embedded(&src, names[i]);
        const wasmicc_source_file *f = wasmicc_source_get_file(&src, fid);
        TEST_ASSERT(fid != WASMICC_FILE_INVALID);
        TEST_ASSERT(f != NULL && f->len > 0u);
    }
    TEST_ASSERT(ctx.calls == 0);
    TEST_ASSERT(wasmicc_source_load_embedded(&src, "stdio.h") == WASMICC_FILE_INVALID);

    wasmicc_arena_destroy(&arena);
}

static void test_diagnostics(void)
{
    wasmicc_arena arena;
    wasmicc_source_mgr src;
    wasmicc_diag_list diags;
    wasmicc_file_id fid;
    wasmicc_span span;
    char buf[256];
    const char code[] = "int x = 1\n    return 0;\n";
    uint32_t i;

    wasmicc_arena_init(&arena, 0u);
    wasmicc_source_init(&src, &arena, NULL);
    fid = wasmicc_source_add_buffer(&src, "main.c", code, sizeof(code) - 1u);
    wasmicc_diag_init(&diags, &arena, 0u);

    span.file_id = fid;
    span.offset = 14u;
    span.length = 1u;
    TEST_ASSERT(wasmicc_diag_add(&diags, WASMICC_DIAG_ERROR, span, "expected ';'", NULL) == 1);
    TEST_ASSERT(wasmicc_diag_count(&diags) == 1u);
    TEST_ASSERT(wasmicc_diag_error_count(&diags) == 1u);

    wasmicc_diag_format_one(&src, wasmicc_diag_get(&diags, 0u), buf, sizeof(buf));
    TEST_ASSERT(strcmp(buf, "main.c:2:5: error: expected ';'\n") == 0);

    /* Default cap is 20 errors (FR-DIAG-04). */
    for (i = 1u; i < 25u; ++i) {
        int added = wasmicc_diag_add(&diags, WASMICC_DIAG_ERROR, span, "extra error", NULL);
        if (i < 20u) {
            TEST_ASSERT(added == 1);
        } else {
            TEST_ASSERT(added == 0);
        }
    }
    TEST_ASSERT(wasmicc_diag_error_count(&diags) == 20u);

    /* Warnings still allowed even after error cap if desired. */
    TEST_ASSERT(wasmicc_diag_add(&diags, WASMICC_DIAG_WARNING, span, "unused", "remove") == 1);

    wasmicc_arena_destroy(&arena);
}

int main(void)
{
    test_arena();
    test_source_locate_and_loader();
    test_embedded_headers();
    test_diagnostics();

    if (g_failures != 0) {
        fprintf(stderr, "wasmicc_tests: %d failure(s)\n", g_failures);
        return 1;
    }
    printf("wasmicc_tests: all CP 1.1 checks passed\n");
    return 0;
}
