#include "c_ast.h"
#include "c_lex_tables.h"
#include "c_parser.h"
#include "c_type.h"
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

static void test_wasm32_abi_layout(void)
{
    wasmicc_arena arena;
    wasmicc_c_type *st;
    wasmicc_c_field fields[3];
    wasmicc_c_type *un;
    wasmicc_c_field ufields[2];

    wasmicc_arena_init(&arena, 0u);

    /* struct { char a; int b; char c; } -> size 12, align 4, offsets 0, 4, 8 */
    st = wasmicc_c_type_struct(&arena, "S");
    memset(fields, 0, sizeof(fields));
    fields[0].name = "a"; fields[0].type = wasmicc_c_type_prim(WASMICC_CTYPE_CHAR);
    fields[1].name = "b"; fields[1].type = wasmicc_c_type_prim(WASMICC_CTYPE_INT);
    fields[2].name = "c"; fields[2].type = wasmicc_c_type_prim(WASMICC_CTYPE_CHAR);
    wasmicc_c_type_layout_struct(st, fields, 3u);

    TEST_ASSERT(st->size == 12u);
    TEST_ASSERT(st->align == 4u);
    TEST_ASSERT(fields[0].offset == 0u);
    TEST_ASSERT(fields[1].offset == 4u);
    TEST_ASSERT(fields[2].offset == 8u);

    /* union { char a; long long b; } -> size 8, align 8 */
    un = wasmicc_c_type_union(&arena, "U");
    memset(ufields, 0, sizeof(ufields));
    ufields[0].name = "a"; ufields[0].type = wasmicc_c_type_prim(WASMICC_CTYPE_CHAR);
    ufields[1].name = "b"; ufields[1].type = wasmicc_c_type_prim(WASMICC_CTYPE_LLONG);
    wasmicc_c_type_layout_union(un, ufields, 2u);

    TEST_ASSERT(un->size == 8u);
    TEST_ASSERT(un->align == 8u);
    TEST_ASSERT(ufields[0].offset == 0u);
    TEST_ASSERT(ufields[1].offset == 0u);

    wasmicc_arena_destroy(&arena);
}

static void test_parse_c_subset_and_escape(void)
{
    wasmicc_arena arena;
    wasmicc_source_mgr src;
    wasmicc_diag_list diags;
    wasmicc_pp pp;
    wasmicc_pp_opts opts;
    wasmicc_file_id fid;
    wasmicc_tok *toks = NULL;
    size_t count = 0u;
    wasmicc_c_tu tu;
    const char code[] =
        "#include <stdint.h>\n"
        "#include <wasmicc.h>\n"
        "struct Point { int32_t x; int32_t y; };\n"
        "WASMICC_IMPORT(\"env\", \"log_i32\")\n"
        "void log_i32(int32_t v);\n"
        "WASMICC_EXPORT(\"sum_pts\")\n"
        "int32_t sum_pts(int32_t n) {\n"
        "    struct Point p;\n"
        "    struct Point *pp_ptr = &p;\n"
        "    int32_t scalar = 0;\n"
        "    int32_t arr[4];\n"
        "    p.x = 3;\n"
        "    pp_ptr->y = 4;\n"
        "    arr[0] = pp_ptr->x + pp_ptr->y;\n"
        "    for (int32_t i = 0; i < n; i = i + 1) {\n"
        "        scalar += arr[0];\n"
        "    }\n"
        "    if (sizeof(struct Point) == 8) {\n"
        "        log_i32(scalar);\n"
        "    }\n"
        "    return scalar;\n"
        "}\n";

    wasmicc_arena_init(&arena, 0u);
    wasmicc_source_init(&src, &arena, NULL);
    wasmicc_diag_init(&diags, &arena, 0u);
    memset(&opts, 0, sizeof(opts));
    opts.tables = wasmicc_c_lex_tables();
    wasmicc_pp_init(&pp, &arena, &src, &diags, &opts);

    fid = wasmicc_source_add_buffer(&src, "prog.c", code, sizeof(code) - 1u);
    TEST_ASSERT(wasmicc_pp_process_file(&pp, fid, &toks, &count) == 1);
    TEST_ASSERT(wasmicc_c_parse(&arena, &diags, toks, count, NULL, &tu) == 1);
    TEST_ASSERT(wasmicc_diag_error_count(&diags) == 0u);

    /* Expect 2 decls: imported log_i32 and exported sum_pts */
    TEST_ASSERT(tu.decl_count == 2u);
    TEST_ASSERT(strcmp(tu.decls[0]->import_module, "env") == 0);
    TEST_ASSERT(strcmp(tu.decls[0]->import_name, "log_i32") == 0);
    TEST_ASSERT(strcmp(tu.decls[1]->export_name, "sum_pts") == 0);

    /* Escape analysis: 'p' (&p) and 'arr' (decayed) must have addr_taken == 1; 'scalar' == 0 */
    {
        wasmicc_c_stmt *body = tu.decls[1]->body;
        wasmicc_c_stmt *s_p = body->as.block.stmts[0];
        wasmicc_c_stmt *s_scalar = body->as.block.stmts[2];
        wasmicc_c_stmt *s_arr = body->as.block.stmts[3];
        TEST_ASSERT(s_p->as.var_decl.sym->addr_taken == 1);
        TEST_ASSERT(s_scalar->as.var_decl.sym->addr_taken == 0);
        TEST_ASSERT(s_arr->as.var_decl.sym->addr_taken == 1);
    }

    wasmicc_arena_destroy(&arena);
}

static void test_semantic_errors(void)
{
    wasmicc_arena arena;
    wasmicc_source_mgr src;
    wasmicc_diag_list diags;
    wasmicc_pp pp;
    wasmicc_pp_opts opts;
    wasmicc_file_id fid;
    wasmicc_tok *toks = NULL;
    size_t count = 0u;
    wasmicc_c_tu tu;
    const char bad_code[] =
        "struct A { int x; };\n"
        "int f(void) {\n"
        "    struct A a;\n"
        "    return a.missing + unknown_var;\n"
        "}\n";

    wasmicc_arena_init(&arena, 0u);
    wasmicc_source_init(&src, &arena, NULL);
    wasmicc_diag_init(&diags, &arena, 0u);
    memset(&opts, 0, sizeof(opts));
    opts.tables = wasmicc_c_lex_tables();
    wasmicc_pp_init(&pp, &arena, &src, &diags, &opts);

    fid = wasmicc_source_add_buffer(&src, "bad.c", bad_code, sizeof(bad_code) - 1u);
    TEST_ASSERT(wasmicc_pp_process_file(&pp, fid, &toks, &count) == 1);
    TEST_ASSERT(wasmicc_c_parse(&arena, &diags, toks, count, NULL, &tu) == 0);
    TEST_ASSERT(wasmicc_diag_error_count(&diags) == 2u);

    wasmicc_arena_destroy(&arena);
}

int main(void)
{
    test_wasm32_abi_layout();
    test_parse_c_subset_and_escape();
    test_semantic_errors();

    if (g_failures != 0) {
        fprintf(stderr, "wasmicc_c_tests: %d failure(s)\n", g_failures);
        return 1;
    }
    printf("wasmicc_c_tests: all CP 1.3 checks passed\n");
    return 0;
}
