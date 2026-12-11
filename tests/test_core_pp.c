#include "c_lex_tables.h"
#include "pp/lexer.h"
#include "pp/pp.h"
#include "source/arena.h"
#include "source/diag.h"
#include "source/source.h"

#include <stdio.h>
#include <string.h>

static int g_failures = 0;

#define TEST_ASSERT(cond) \
    do { \
        if (!(cond)) { \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            g_failures++; \
        } \
    } while (0)

typedef struct vfs_entry {
    const char *path;
    const char *content;
} vfs_entry;

static int vfs_read_file(void *user_data, const char *path, const char **out_data, size_t *out_len)
{
    const vfs_entry *entries = (const vfs_entry *)user_data;
    size_t i;
    for (i = 0u; entries[i].path != NULL; ++i) {
        if (strcmp(entries[i].path, path) == 0) {
            *out_data = entries[i].content;
            *out_len = strlen(entries[i].content);
            return 0;
        }
    }
    return -1;
}

typedef struct dump_buf {
    char data[4096];
    size_t len;
} dump_buf;

static void dump_write(void *user_data, int is_error, const char *text, size_t len)
{
    dump_buf *b = (dump_buf *)user_data;
    (void)is_error;
    if (b->len + len < sizeof(b->data)) {
        memcpy(b->data + b->len, text, len);
        b->len += len;
        b->data[b->len] = '\0';
    }
}

static void test_lexer_tables_and_splices(void)
{
    wasmicc_arena arena;
    wasmicc_diag_list diags;
    wasmicc_tok *toks = NULL;
    size_t count;
    const char src[] =
        "/* block\ncomment */ int x = 1\\\n+ 2;\n"
        "a::b\n";

    wasmicc_arena_init(&arena, 0u);
    wasmicc_diag_init(&diags, &arena, 0u);

    count = wasmicc_lex_buffer(
        &arena, &diags, 1u, src, sizeof(src) - 1u, wasmicc_c_lex_tables(), &toks);
    TEST_ASSERT(wasmicc_diag_error_count(&diags) == 0u);
    TEST_ASSERT(count > 8u);
    /* 'int' is lexed as IDENT before PP keyword pass */
    TEST_ASSERT(toks[0].kind == WASMICC_TOK_IDENT);
    TEST_ASSERT(strcmp(toks[0].text, "int") == 0);
    /* '::' must lex as two ':' punctuators in C mode (FR-PP-06) */
    TEST_ASSERT(strcmp(toks[6].text, ";") == 0);
    TEST_ASSERT(strcmp(toks[7].text, "a") == 0);
    TEST_ASSERT(strcmp(toks[8].text, ":") == 0);
    TEST_ASSERT(strcmp(toks[9].text, ":") == 0);
    TEST_ASSERT(strcmp(toks[10].text, "b") == 0);

    wasmicc_arena_destroy(&arena);
}

static void test_macros_and_dump(void)
{
    wasmicc_arena arena;
    wasmicc_source_mgr src;
    wasmicc_diag_list diags;
    wasmicc_pp pp;
    wasmicc_pp_opts opts;
    wasmicc_file_id fid;
    wasmicc_tok *toks = NULL;
    size_t count = 0u;
    dump_buf out;
    const char code[] =
        "#define ADD(a, b) ((a) + (b))\n"
        "#define STR(x) #x\n"
        "#define CAT(a, b) a##b\n"
        "#define SELF SELF\n"
        "#define VARI(fmt, ...) call(fmt, __VA_ARGS__)\n"
        "int CAT(my, var) = ADD(1, 2);\n"
        "const char *s = STR(hello world);\n"
        "int y = SELF;\n"
        "int z = VARI(\"%d\", 42);\n"
        "#undef SELF\n"
        "#ifdef SELF\n"
        "int bad = 1;\n"
        "#endif\n";

    wasmicc_arena_init(&arena, 0u);
    wasmicc_source_init(&src, &arena, NULL);
    wasmicc_diag_init(&diags, &arena, 0u);

    memset(&opts, 0, sizeof(opts));
    opts.tables = wasmicc_c_lex_tables();
    wasmicc_pp_init(&pp, &arena, &src, &diags, &opts);

    fid = wasmicc_source_add_buffer(&src, "macros.c", code, sizeof(code) - 1u);
    TEST_ASSERT(wasmicc_pp_process_file(&pp, fid, &toks, &count) == 1);
    TEST_ASSERT(wasmicc_diag_error_count(&diags) == 0u);

    /* First token 'int' must be classified as KEYWORD with WASMICC_CKW_INT */
    TEST_ASSERT(toks[0].kind == WASMICC_TOK_KEYWORD);
    TEST_ASSERT(toks[0].subkind == WASMICC_CKW_INT);

    out.len = 0u;
    out.data[0] = '\0';
    wasmicc_pp_dump(toks, count, dump_write, &out);

    TEST_ASSERT(strstr(out.data, "int myvar = ((1) + (2));") != NULL);
    TEST_ASSERT(strstr(out.data, "\"hello world\"") != NULL);
    TEST_ASSERT(strstr(out.data, "int y = SELF;") != NULL);
    TEST_ASSERT(strstr(out.data, "call(\"%d\", 42)") != NULL);
    TEST_ASSERT(strstr(out.data, "bad") == NULL);

    wasmicc_arena_destroy(&arena);
}

static void test_conditionals_and_predefined(void)
{
    wasmicc_arena arena;
    wasmicc_source_mgr src;
    wasmicc_diag_list diags;
    wasmicc_pp pp;
    wasmicc_pp_opts opts;
    wasmicc_file_id fid;
    wasmicc_tok *toks = NULL;
    size_t count = 0u;
    dump_buf out;
    const char code[] =
        "#if defined(__wasm32__) && WASMICC == 1 && (__SIZEOF_POINTER__ << 1) == 8\n"
        "int ok_wasm = 1;\n"
        "#else\n"
        "int ok_wasm = 0;\n"
        "#endif\n"
        "#if 0\n"
        "  #if 1\n"
        "  int skipped = 1;\n"
        "  #endif\n"
        "#elif 2 + 3 * 4 == 14\n"
        "int line_num = __LINE__;\n"
        "const char *fname = __FILE__;\n"
        "#endif\n";

    wasmicc_arena_init(&arena, 0u);
    wasmicc_source_init(&src, &arena, NULL);
    wasmicc_diag_init(&diags, &arena, 0u);

    memset(&opts, 0, sizeof(opts));
    opts.tables = wasmicc_c_lex_tables();
    wasmicc_pp_init(&pp, &arena, &src, &diags, &opts);

    fid = wasmicc_source_add_buffer(&src, "cond.c", code, sizeof(code) - 1u);
    TEST_ASSERT(wasmicc_pp_process_file(&pp, fid, &toks, &count) == 1);

    out.len = 0u;
    out.data[0] = '\0';
    wasmicc_pp_dump(toks, count, dump_write, &out);

    TEST_ASSERT(strstr(out.data, "int ok_wasm = 1;") != NULL);
    TEST_ASSERT(strstr(out.data, "skipped") == NULL);
    TEST_ASSERT(strstr(out.data, "int line_num = 11;") != NULL);
    TEST_ASSERT(strstr(out.data, "\"cond.c\"") != NULL);

    wasmicc_arena_destroy(&arena);
}

static void test_includes_once_and_limits(void)
{
    static const vfs_entry files[] = {
        {"inc/once.h", "#pragma once\nint once_val = 7;\n"},
        {"inc/loop.h", "#include \"loop.h\"\n"},
        {NULL, NULL}
    };
    wasmicc_arena arena;
    wasmicc_source_mgr src;
    wasmicc_diag_list diags;
    wasmicc_loader loader;
    wasmicc_pp pp;
    wasmicc_pp_opts opts;
    wasmicc_file_id fid;
    wasmicc_tok *toks = NULL;
    size_t count = 0u;
    dump_buf out;
    const char main_code[] =
        "#include <stdint.h>\n"
        "#include \"inc/once.h\"\n"
        "#include \"inc/once.h\"\n"
        "uint32_t g = 1;\n";

    loader.read_file = vfs_read_file;
    loader.user_data = (void *)files;

    wasmicc_arena_init(&arena, 0u);
    wasmicc_source_init(&src, &arena, &loader);
    wasmicc_diag_init(&diags, &arena, 0u);

    memset(&opts, 0, sizeof(opts));
    opts.tables = wasmicc_c_lex_tables();
    wasmicc_pp_init(&pp, &arena, &src, &diags, &opts);

    fid = wasmicc_source_add_buffer(&src, "main.c", main_code, sizeof(main_code) - 1u);
    TEST_ASSERT(wasmicc_pp_process_file(&pp, fid, &toks, &count) == 1);

    out.len = 0u;
    out.data[0] = '\0';
    wasmicc_pp_dump(toks, count, dump_write, &out);
    TEST_ASSERT(strstr(out.data, "typedef unsigned int uint32_t;") != NULL);
    /* once.h must appear only once */
    {
        char *first = strstr(out.data, "int once_val = 7;");
        TEST_ASSERT(first != NULL);
        TEST_ASSERT(strstr(first + 1, "int once_val = 7;") == NULL);
    }
    wasmicc_arena_destroy(&arena);

    /* Test #include recursion limit (NFR-ROB-02) & #error */
    wasmicc_arena_init(&arena, 0u);
    wasmicc_source_init(&src, &arena, &loader);
    wasmicc_diag_init(&diags, &arena, 0u);
    wasmicc_pp_init(&pp, &arena, &src, &diags, &opts);

    fid = wasmicc_source_add_buffer(&src, "bad.c", "#include \"inc/loop.h\"\n#error stop\n", 35u);
    TEST_ASSERT(wasmicc_pp_process_file(&pp, fid, &toks, &count) == 0);
    TEST_ASSERT(wasmicc_diag_error_count(&diags) >= 2u);

    wasmicc_arena_destroy(&arena);
}

static void test_c23_pp_and_std(void)
{
    static const vfs_entry files[] = {
        {"inc/blob.bin", "ABC"},
        {"inc/empty.bin", ""},
        {NULL, NULL}
    };
    wasmicc_arena arena;
    wasmicc_source_mgr src;
    wasmicc_diag_list diags;
    wasmicc_loader loader;
    wasmicc_pp pp;
    wasmicc_pp_opts opts;
    wasmicc_file_id fid;
    wasmicc_tok *toks = NULL;
    size_t count = 0u;
    dump_buf out;
    const char code[] =
        "#if __has_include(<stdint.h>) && !__has_include(\"missing.h\")\n"
        "int has_inc = 1;\n"
        "#endif\n"
        "#if __has_embed(\"inc/blob.bin\") == 1 && __has_embed(\"inc/empty.bin\") == 2 && __has_embed(\"none.bin\") == 0\n"
        "int has_emb = 1;\n"
        "#endif\n"
        "#if __has_c_attribute(deprecated) >= 201904L && __has_c_attribute(nodiscard) >= 202003L && !__has_c_attribute(nonexistent)\n"
        "int has_attr = 1;\n"
        "#endif\n"
        "#if true && !false && (0b1010 == 10) && (1'000 == 1000)\n"
        "int c23_if = 1;\n"
        "#endif\n"
        "const unsigned char data[] = {\n"
        "#embed \"inc/blob.bin\" limit(2) prefix(99,) suffix(, 0)\n"
        "};\n"
        "const unsigned char emp[] = {\n"
        "#embed \"inc/empty.bin\" if_empty(42)\n"
        "};\n"
        "long ver = __STDC_VERSION__;\n";

    loader.read_file = vfs_read_file;
    loader.user_data = (void *)files;

    wasmicc_arena_init(&arena, 0u);
    wasmicc_source_init(&src, &arena, &loader);
    wasmicc_diag_init(&diags, &arena, 0u);
    memset(&opts, 0, sizeof(opts));
    opts.tables = wasmicc_c_lex_tables();
    opts.std_name = "c23";
    wasmicc_pp_init(&pp, &arena, &src, &diags, &opts);

    fid = wasmicc_source_add_buffer(&src, "c23pp.c", code, sizeof(code) - 1u);
    TEST_ASSERT(wasmicc_pp_process_file(&pp, fid, &toks, &count) == 1);

    out.len = 0u;
    out.data[0] = '\0';
    wasmicc_pp_dump(toks, count, dump_write, &out);

    TEST_ASSERT(strstr(out.data, "int has_inc = 1;") != NULL);
    TEST_ASSERT(strstr(out.data, "int has_emb = 1;") != NULL);
    TEST_ASSERT(strstr(out.data, "int has_attr = 1;") != NULL);
    TEST_ASSERT(strstr(out.data, "int c23_if = 1;") != NULL);
    TEST_ASSERT(strstr(out.data, "99, 65, 66, 0") != NULL);
    TEST_ASSERT(strstr(out.data, "42") != NULL);
    TEST_ASSERT(strstr(out.data, "202311L") != NULL);

    wasmicc_arena_destroy(&arena);
}

int main(void)
{
    test_lexer_tables_and_splices();
    test_macros_and_dump();
    test_conditionals_and_predefined();
    test_includes_once_and_limits();
    test_c23_pp_and_std();

    if (g_failures != 0) {
        fprintf(stderr, "wasmicc_pp_tests: %d failure(s)\n", g_failures);
        return 1;
    }
    printf("wasmicc_pp_tests: all CP 1.2 checks passed\n");
    return 0;
}
