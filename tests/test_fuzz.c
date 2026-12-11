#include "c_lex_tables.h"
#include "c_lower.h"
#include "c_parser.h"
#include "ir/ir.h"
#include "pp/pp.h"
#include "source/arena.h"
#include "source/diag.h"
#include "source/source.h"
#include "wasm_emit/wasm_emit.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t g_rng = 0x9e3779b9u;

static uint32_t next_u32(void)
{
    uint32_t x = g_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng = x;
    return x;
}

static const char *const k_seeds[] = {
    "int f(int x) { return x + 1; }",
    "#define M(a,b) ((a)+(b))\nint f(void) { return M(1, 2); }",
    "struct S { int a; char b; }; int g(struct S *p) { return p->a; }",
    "int sw(int x) { switch (x) { case 1: return 2; default: return 0; } }",
    "#if 1\nint x = 0b1010'0101;\n#else\nint y = 0;\n#endif",
    "typedef int (*fp_t)(int); int call(fp_t fn, int v) { return fn(v); }",
    "int arr[4] = { [2] = 9 }; int f(void) { return arr[2]; }",
    "static_assert(sizeof(int) == 4); constexpr int N = 3; int a[N] = {};",
    "#if __has_include(<stdint.h>)\n#include <stdint.h>\nuint32_t u = 1u;\n#endif",
    "double d = 1.5; float f(void) { return (float)(d * 2.0); }"
};

static const char *const k_tokens[] = {
    "int ", "void ", "char ", "long ", "double ", "struct ", "union ", "enum ",
    "typedef ", "static ", "extern ", "return ", "if ", "else ", "while ", "for ",
    "switch ", "case ", "default ", "break ", "continue ", "goto ", "sizeof ",
    "_Generic ", "_Static_assert ", "_Alignas ", "constexpr ", "typeof ", "nullptr ",
    "x ", "y ", "S ", "f ", "p ", "0 ", "1 ", "0xFF ", "0b101 ", "1.5f ", "'a' ", "\"s\" ",
    "u8\"ab\" ", "{ ", "} ", "( ", ") ", "[ ", "] ", "; ", ", ", ": ", "= ", "+ ", "- ",
    "* ", "/ ", "% ", "& ", "| ", "^ ", "~ ", "! ", "? ", "-> ", ". ", "<< ", ">> ",
    "#define ", "#ifdef ", "#if ", "#elif ", "#else ", "#endif ", "#undef ", "#embed ",
    "## ", "\\\n", "/* ", " */ ", "// comment\n"
};

static int g_trace_stages = 0;

static void fuzz_one(const char *buf, size_t len)
{
    wasmicc_arena arena;
    wasmicc_source_mgr src;
    wasmicc_diag_list diags;
    wasmicc_pp pp;
    wasmicc_pp_opts opts;
    wasmicc_file_id fid;
    wasmicc_tok *toks = NULL;
    size_t tok_count = 0u;
    wasmicc_c_tu tu;

    wasmicc_arena_init(&arena, 0u);
    wasmicc_source_init(&src, &arena, NULL);
    wasmicc_diag_init(&diags, &arena, 20u);
    memset(&opts, 0, sizeof(opts));
    opts.tables = wasmicc_c_lex_tables();
    wasmicc_pp_init(&pp, &arena, &src, &diags, &opts);

    fid = wasmicc_source_add_buffer(&src, "fuzz.c", buf, len);
    if (g_trace_stages) { fprintf(stderr, "  [stage pp]\n"); fflush(stderr); }
    if (wasmicc_pp_process_file(&pp, fid, &toks, &tok_count)) {
        if (g_trace_stages) { fprintf(stderr, "  [stage parse]\n"); fflush(stderr); }
        if (wasmicc_c_parse(&arena, &diags, toks, tok_count, NULL, &tu)) {
            wasmicc_ir_module mod;
            if (g_trace_stages) { fprintf(stderr, "  [stage lower]\n"); fflush(stderr); }
            if (wasmicc_c_lower(&arena, &diags, &tu, 0, 0, &mod)) {
                uint8_t *bytes = NULL;
                size_t out_len = 0u;
                if (g_trace_stages) { fprintf(stderr, "  [stage emit]\n"); fflush(stderr); }
                (void)wasmicc_wasm_emit(&arena, &mod, &bytes, &out_len);
            }
        }
    }
    if (g_trace_stages) { fprintf(stderr, "  [stage done]\n"); fflush(stderr); }
    wasmicc_arena_destroy(&arena);
}

int main(int argc, char **argv)
{
    int verbose = (argc > 1 && strcmp(argv[1], "-v") == 0);
    char buf[2048];
    size_t iter;
    const size_t total_iters = 2500u;

    for (iter = 0u; iter < total_iters; ++iter) {
        size_t len = 0u;
        uint32_t mode = iter % 4u;

        if (mode == 0u) {
            /* Mutate a valid C seed */
            const char *seed = k_seeds[next_u32() % (sizeof(k_seeds) / sizeof(k_seeds[0]))];
            size_t slen = strlen(seed);
            uint32_t muts = 1u + (next_u32() % 6u);
            uint32_t m;
            if (slen >= sizeof(buf)) slen = sizeof(buf) - 1u;
            memcpy(buf, seed, slen);
            len = slen;
            for (m = 0u; m < muts && len > 0u; ++m) {
                uint32_t op = next_u32() % 3u;
                size_t pos = next_u32() % len;
                if (op == 0u) {
                    buf[pos] = (char)(32u + (next_u32() % 95u));
                } else if (op == 1u && len + 1u < sizeof(buf)) {
                    memmove(buf + pos + 1u, buf + pos, len - pos);
                    buf[pos] = (char)(32u + (next_u32() % 95u));
                    len++;
                } else if (len > 1u) {
                    memmove(buf + pos, buf + pos + 1u, len - pos - 1u);
                    len--;
                }
            }
        } else if (mode == 1u) {
            /* Random C/preprocessor token stream */
            uint32_t ntok = 4u + (next_u32() % 48u);
            uint32_t t;
            for (t = 0u; t < ntok; ++t) {
                const char *tok = k_tokens[next_u32() % (sizeof(k_tokens) / sizeof(k_tokens[0]))];
                size_t tlen = strlen(tok);
                if (len + tlen >= sizeof(buf)) break;
                memcpy(buf + len, tok, tlen);
                len += tlen;
            }
        } else if (mode == 2u) {
            /* Deeply nested #if / parens / braces stress test */
            uint32_t depth = 16u + (next_u32() % 96u);
            uint32_t d;
            for (d = 0u; d < depth && len + 8u < sizeof(buf); ++d) {
                memcpy(buf + len, "#if 1\n", 6u);
                len += 6u;
            }
            if (len + 16u < sizeof(buf)) {
                memcpy(buf + len, "int ok = 1;\n", 12u);
                len += 12u;
            }
            for (d = 0u; d < depth && len + 8u < sizeof(buf); ++d) {
                memcpy(buf + len, "#endif\n", 7u);
                len += 7u;
            }
        } else {
            /* Arbitrary byte fuzzing including control chars / escapes */
            len = next_u32() % 256u;
            {
                size_t j;
                for (j = 0u; j < len; ++j) {
                    uint8_t b = (uint8_t)(next_u32() & 0xffu);
                    buf[j] = (b == 0u) ? ' ' : (char)b;
                }
            }
        }
        buf[len] = '\0';
        if (verbose) {
            fprintf(stderr, "iter=%u mode=%u len=%u\n", (unsigned)iter, (unsigned)mode, (unsigned)len);
            if (argc > 2 && iter == (size_t)atoi(argv[2])) {
                fprintf(stderr, "INPUT:\n%.*s\n---\n", (int)len, buf);
                g_trace_stages = 1;
            } else {
                g_trace_stages = 0;
            }
            fflush(stderr);
        }
        fuzz_one(buf, len);
    }

    printf("wasmicc_fuzz: %u iterations clean (zero crashes, zero hangs)\n", (unsigned)total_iters);
    return 0;
}
