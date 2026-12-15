#include "pp/pp.h"
#include "driver/driver.h"
#include "pp/lexer.h"

#include <stdint.h>
#include <string.h>

struct wasmicc_macro {
    const char *name;
    int is_func;
    int is_variadic;
    const char **params;
    size_t param_count;
    const wasmicc_tok *body;
    size_t body_count;
    int is_active;
    int defined;
};

typedef struct wasmicc_tok_buf {
    wasmicc_arena *arena;
    wasmicc_tok *items;
    size_t count;
    size_t cap;
} wasmicc_tok_buf;

static int wasmicc_tok_buf_push(wasmicc_tok_buf *buf, const wasmicc_tok *tok)
{
    if (buf->count == buf->cap) {
        size_t new_cap = buf->cap == 0u ? 128u : buf->cap * 2u;
        wasmicc_tok *new_items = (wasmicc_tok *)wasmicc_arena_alloc(
            buf->arena, new_cap * sizeof(wasmicc_tok));
        if (new_items == NULL) {
            return 0;
        }
        if (buf->count > 0u) {
            memcpy(new_items, buf->items, buf->count * sizeof(wasmicc_tok));
        }
        buf->items = new_items;
        buf->cap = new_cap;
    }
    buf->items[buf->count++] = *tok;
    return 1;
}

static int wasmicc_tok_is_punct(const wasmicc_tok *tok, const char *s)
{
    size_t slen;
    if (tok == NULL || tok->kind != WASMICC_TOK_PUNCT || tok->text == NULL) {
        return 0;
    }
    slen = strlen(s);
    return tok->text_len == slen && memcmp(tok->text, s, slen) == 0;
}

static int wasmicc_tok_is_ident_str(const wasmicc_tok *tok, const char *s)
{
    size_t slen;
    if (tok == NULL || tok->kind != WASMICC_TOK_IDENT || tok->text == NULL) {
        return 0;
    }
    slen = strlen(s);
    return tok->text_len == slen && memcmp(tok->text, s, slen) == 0;
}

static wasmicc_macro *wasmicc_pp_find_macro(wasmicc_pp *pp, const char *name, size_t len)
{
    size_t i;
    for (i = 0u; i < pp->macro_count; ++i) {
        if (pp->macros[i].defined &&
            strlen(pp->macros[i].name) == len &&
            memcmp(pp->macros[i].name, name, len) == 0) {
            return &pp->macros[i];
        }
    }
    return NULL;
}

static wasmicc_macro *wasmicc_pp_alloc_macro(wasmicc_pp *pp, const char *name, size_t len)
{
    wasmicc_macro *existing = wasmicc_pp_find_macro(pp, name, len);
    if (existing != NULL) {
        return existing;
    }
    /* Reuse an undefined slot if available. */
    {
        size_t i;
        for (i = 0u; i < pp->macro_count; ++i) {
            if (!pp->macros[i].defined) {
                memset(&pp->macros[i], 0, sizeof(wasmicc_macro));
                pp->macros[i].name = wasmicc_arena_strndup(pp->arena, name, len);
                pp->macros[i].defined = 1;
                return &pp->macros[i];
            }
        }
    }
    if (pp->macro_count == pp->macro_cap) {
        size_t new_cap = pp->macro_cap == 0u ? 64u : pp->macro_cap * 2u;
        wasmicc_macro *new_arr = (wasmicc_macro *)wasmicc_arena_alloc(
            pp->arena, new_cap * sizeof(wasmicc_macro));
        if (new_arr == NULL) {
            return NULL;
        }
        if (pp->macro_count > 0u) {
            memcpy(new_arr, pp->macros, pp->macro_count * sizeof(wasmicc_macro));
        }
        pp->macros = new_arr;
        pp->macro_cap = new_cap;
    }
    {
        wasmicc_macro *m = &pp->macros[pp->macro_count++];
        memset(m, 0, sizeof(*m));
        m->name = wasmicc_arena_strndup(pp->arena, name, len);
        m->defined = 1;
        return m;
    }
}

static size_t wasmicc_fmt_u32_str(uint32_t v, char *buf)
{
    char tmp[16];
    size_t n = 0u;
    size_t i = 0u;
    if (v == 0u) {
        buf[0] = '0';
        buf[1] = '\0';
        return 1u;
    }
    while (v > 0u) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (n > 0u) {
        buf[i++] = tmp[--n];
    }
    buf[i] = '\0';
    return i;
}

static void wasmicc_pp_define_int(wasmicc_pp *pp, const char *name, uint32_t val)
{
    char buf[16];
    wasmicc_fmt_u32_str(val, buf);
    wasmicc_pp_define(pp, name, buf);
}

void wasmicc_pp_init(
    wasmicc_pp *pp,
    wasmicc_arena *arena,
    wasmicc_source_mgr *src,
    wasmicc_diag_list *diags,
    const wasmicc_pp_opts *opts
)
{
    if (pp == NULL) {
        return;
    }
    memset(pp, 0, sizeof(*pp));
    pp->arena = arena;
    pp->src = src;
    pp->diags = diags;
    if (opts != NULL) {
        pp->opts = *opts;
    }

    /* Target and compiler predefined macros (FR-PP-04). */
    wasmicc_pp_define(pp, "__wasm__", "1");
    wasmicc_pp_define(pp, "__wasm32__", "1");
    wasmicc_pp_define(pp, "__WASMICC__", "1");
    wasmicc_pp_define(pp, "WASMICC", "1");
    wasmicc_pp_define_int(pp, "WASMICC_VERSION_MAJOR", WASMICC_VERSION_MAJOR);
    wasmicc_pp_define_int(pp, "WASMICC_VERSION_MINOR", WASMICC_VERSION_MINOR);
    wasmicc_pp_define_int(pp, "WASMICC_VERSION_PATCH", WASMICC_VERSION_PATCH);
    wasmicc_pp_define(pp, "__STDC__", "1");
    if (pp->opts.debug_info) {
        wasmicc_pp_define(pp, "__WASMICC_DEBUG__", "1");
    }
    wasmicc_pp_define(pp, "__STDC_HOSTED__", "0");
    {
        const char *stdc_ver = "201710L";
        if (pp->opts.std_name != NULL) {
            if (strcmp(pp->opts.std_name, "c99") == 0 || strcmp(pp->opts.std_name, "gnu99") == 0) {
                stdc_ver = "199901L";
            } else if (strcmp(pp->opts.std_name, "c11") == 0 || strcmp(pp->opts.std_name, "gnu11") == 0) {
                stdc_ver = "201112L";
            } else if (strcmp(pp->opts.std_name, "c23") == 0 || strcmp(pp->opts.std_name, "gnu23") == 0) {
                stdc_ver = "202311L";
            }
        }
        wasmicc_pp_define(pp, "__STDC_VERSION__", stdc_ver);
    }
    wasmicc_pp_define(pp, "__STDC_EMBED_NOT_FOUND__", "0");
    wasmicc_pp_define(pp, "__STDC_EMBED_FOUND__", "1");
    wasmicc_pp_define(pp, "__STDC_EMBED_EMPTY__", "2");
    if (pp->opts.debug_info) {
        wasmicc_pp_define(pp, "__WASMICC_DEBUG__", "1");
    }
    wasmicc_pp_define(pp, "__BYTE_ORDER__", "1234");
    wasmicc_pp_define(pp, "__ORDER_LITTLE_ENDIAN__", "1234");
    wasmicc_pp_define(pp, "__ORDER_BIG_ENDIAN__", "4321");
    wasmicc_pp_define(pp, "__CHAR_BIT__", "8");
    wasmicc_pp_define(pp, "__SIZEOF_POINTER__", "4");
    wasmicc_pp_define(pp, "__SIZEOF_INT__", "4");
    wasmicc_pp_define(pp, "__SIZEOF_LONG__", "4");
    wasmicc_pp_define(pp, "__SIZEOF_LONG_LONG__", "8");
    wasmicc_pp_define(pp, "__SIZEOF_SHORT__", "2");
    wasmicc_pp_define(pp, "__SIZEOF_FLOAT__", "4");
    wasmicc_pp_define(pp, "__SIZEOF_DOUBLE__", "8");
    wasmicc_pp_define(pp, "__SIZEOF_LONG_DOUBLE__", "8");
    wasmicc_pp_define(pp, "__SIZEOF_SIZE_T__", "4");
    {
        /* Further target macros with Clang's wasm32 values. */
        static const char *const extra[][2] = {
            { "__wasm", "1" }, { "__ILP32__", "1" }, { "_ILP32", "1" }, { "__LITTLE_ENDIAN__", "1" },
            { "__ORDER_PDP_ENDIAN__", "3412" }, { "__SIZEOF_WCHAR_T__", "4" }, { "__SIZEOF_WINT_T__", "4" },
            { "__SIZEOF_PTRDIFF_T__", "4" }, { "__BIGGEST_ALIGNMENT__", "16" }, { "__FLT_EVAL_METHOD__", "0" },
            { "__SCHAR_MAX__", "127" }, { "__SHRT_MAX__", "32767" }, { "__INT_MAX__", "2147483647" },
            { "__LONG_MAX__", "2147483647L" }, { "__LONG_LONG_MAX__", "9223372036854775807LL" },
            { "__WCHAR_MAX__", "2147483647" }, { "__WCHAR_MIN__", "(-2147483647-1)" },
            { "__INTMAX_MAX__", "9223372036854775807LL" }, { "__UINTMAX_MAX__", "18446744073709551615ULL" },
            { "__SIZE_MAX__", "4294967295UL" }, { "__PTRDIFF_MAX__", "2147483647L" },
            { "__INTPTR_MAX__", "2147483647L" }, { "__UINTPTR_MAX__", "4294967295UL" },
            { "__SIZE_TYPE__", "long unsigned int" }, { "__PTRDIFF_TYPE__", "long int" },
            { "__INTPTR_TYPE__", "long int" }, { "__UINTPTR_TYPE__", "long unsigned int" },
            { "__INTMAX_TYPE__", "long long int" }, { "__UINTMAX_TYPE__", "long long unsigned int" },
            { "__WCHAR_TYPE__", "int" }, { "__WINT_TYPE__", "int" },
            { "__CHAR16_TYPE__", "unsigned short" }, { "__CHAR32_TYPE__", "unsigned int" },
            { "__INT8_TYPE__", "signed char" }, { "__INT16_TYPE__", "short" }, { "__INT32_TYPE__", "int" },
            { "__INT64_TYPE__", "long long int" }, { "__UINT8_TYPE__", "unsigned char" },
            { "__UINT16_TYPE__", "unsigned short" }, { "__UINT32_TYPE__", "unsigned int" },
            { "__UINT64_TYPE__", "long long unsigned int" }, { "__INT8_MAX__", "127" },
            { "__INT16_MAX__", "32767" }, { "__INT32_MAX__", "2147483647" },
            { "__INT64_MAX__", "9223372036854775807LL" }, { "__UINT8_MAX__", "255" },
            { "__UINT16_MAX__", "65535" }, { "__UINT32_MAX__", "4294967295U" },
            { "__UINT64_MAX__", "18446744073709551615ULL" }, { "__STDC_UTF_16__", "1" },
            { "__STDC_UTF_32__", "1" }, { "__USER_LABEL_PREFIX__", "" },
            { "__FLT_MANT_DIG__", "24" }, { "__DBL_MANT_DIG__", "53" }, { "__FLT_DIG__", "6" },
            { "__DBL_DIG__", "15" }, { "__FLT_RADIX__", "2" }
        };
        size_t k;
        for (k = 0u; k < sizeof(extra) / sizeof(extra[0]); ++k) {
            wasmicc_pp_define(pp, extra[k][0], extra[k][1]);
        }
    }
}

int wasmicc_pp_define(wasmicc_pp *pp, const char *name, const char *value)
{
    wasmicc_macro *m;
    wasmicc_tok *body = NULL;
    size_t count = 0u;

    if (pp == NULL || name == NULL) {
        return 0;
    }
    m = wasmicc_pp_alloc_macro(pp, name, strlen(name));
    if (m == NULL) {
        return 0;
    }
    if (value != NULL && value[0] != '\0') {
        count = wasmicc_lex_buffer(
            pp->arena, pp->diags, WASMICC_FILE_INVALID, value, strlen(value), pp->opts.tables, &body);
        if (count > 0u && body[count - 1u].kind == WASMICC_TOK_EOF) {
            count--;
        }
    }
    m->is_func = 0;
    m->is_variadic = 0;
    m->params = NULL;
    m->param_count = 0u;
    m->body = body;
    m->body_count = count;
    return 1;
}

void wasmicc_pp_undef(wasmicc_pp *pp, const char *name)
{
    wasmicc_macro *m;
    if (pp == NULL || name == NULL) {
        return;
    }
    m = wasmicc_pp_find_macro(pp, name, strlen(name));
    if (m != NULL) {
        m->defined = 0;
    }
}

static int wasmicc_pp_is_once(const wasmicc_pp *pp, wasmicc_file_id id)
{
    size_t i;
    for (i = 0u; i < pp->once_count; ++i) {
        if (pp->once_files[i] == id) {
            return 1;
        }
    }
    return 0;
}

static void wasmicc_pp_mark_once(wasmicc_pp *pp, wasmicc_file_id id)
{
    if (wasmicc_pp_is_once(pp, id)) {
        return;
    }
    if (pp->once_count == pp->once_cap) {
        size_t new_cap = pp->once_cap == 0u ? 16u : pp->once_cap * 2u;
        wasmicc_file_id *arr = (wasmicc_file_id *)wasmicc_arena_alloc(
            pp->arena, new_cap * sizeof(wasmicc_file_id));
        if (arr == NULL) {
            return;
        }
        if (pp->once_count > 0u) {
            memcpy(arr, pp->once_files, pp->once_count * sizeof(wasmicc_file_id));
        }
        pp->once_files = arr;
        pp->once_cap = new_cap;
    }
    pp->once_files[pp->once_count++] = id;
}

static int wasmicc_pp_is_active(const wasmicc_pp *pp)
{
    if (pp->if_depth == 0u) {
        return 1;
    }
    return pp->if_stack[pp->if_depth - 1u].active;
}

static int wasmicc_pp_expand_range(
    wasmicc_pp *pp,
    const wasmicc_tok *in,
    size_t in_count,
    wasmicc_tok_buf *out
);

static int wasmicc_macro_find_param(const wasmicc_macro *m, const wasmicc_tok *tok)
{
    size_t i;
    if (tok->kind != WASMICC_TOK_IDENT) {
        return -1;
    }
    for (i = 0u; i < m->param_count; ++i) {
        size_t plen = strlen(m->params[i]);
        if (tok->text_len == plen && memcmp(tok->text, m->params[i], plen) == 0) {
            return (int)i;
        }
    }
    if (m->is_variadic && wasmicc_tok_is_ident_str(tok, "__VA_ARGS__")) {
        return (int)m->param_count;
    }
    return -1;
}

static wasmicc_tok wasmicc_pp_stringize(
    wasmicc_pp *pp,
    const wasmicc_tok *arg,
    size_t arg_len,
    wasmicc_span span
)
{
    size_t cap = 4u;
    size_t i;
    char *buf;
    size_t pos = 0u;
    wasmicc_tok res;

    for (i = 0u; i < arg_len; ++i) {
        cap += arg[i].text_len * 2u + 2u;
    }
    buf = (char *)wasmicc_arena_alloc(pp->arena, cap);
    if (buf == NULL) {
        memset(&res, 0, sizeof(res));
        return res;
    }

    buf[pos++] = '"';
    for (i = 0u; i < arg_len; ++i) {
        size_t j;
        if (i > 0u && (arg[i].flags & WASMICC_TOK_SPACE)) {
            buf[pos++] = ' ';
        }
        for (j = 0u; j < arg[i].text_len; ++j) {
            char ch = arg[i].text[j];
            /* Only string and character literals get their quotes and backslashes escaped. */
            int lit = arg[i].kind == WASMICC_TOK_STR_LIT || arg[i].kind == WASMICC_TOK_CHAR_LIT;
            if (lit && (ch == '"' || ch == '\\')) {
                buf[pos++] = '\\';
            }
            buf[pos++] = ch;
        }
    }
    buf[pos++] = '"';
    buf[pos] = '\0';

    memset(&res, 0, sizeof(res));
    res.kind = WASMICC_TOK_STR_LIT;
    res.span = span;
    res.text = buf;
    res.text_len = (uint32_t)pos;
    return res;
}

static wasmicc_tok wasmicc_pp_paste(
    wasmicc_pp *pp,
    const wasmicc_tok *lhs,
    const wasmicc_tok *rhs,
    wasmicc_span span
)
{
    size_t total = lhs->text_len + rhs->text_len;
    char *joined = (char *)wasmicc_arena_alloc(pp->arena, total + 1u);
    wasmicc_tok *lexed = NULL;
    size_t n;
    wasmicc_tok res;

    if (joined == NULL) {
        memset(&res, 0, sizeof(res));
        return res;
    }
    if (lhs->text_len > 0u) {
        memcpy(joined, lhs->text, lhs->text_len);
    }
    if (rhs->text_len > 0u) {
        memcpy(joined + lhs->text_len, rhs->text, rhs->text_len);
    }
    joined[total] = '\0';

    n = wasmicc_lex_buffer(
        pp->arena, pp->diags, span.file_id, joined, total, pp->opts.tables, &lexed);
    if (n > 0u && lexed[0].kind != WASMICC_TOK_EOF) {
        res = lexed[0];
        res.flags = lhs->flags;
        res.span = span;
        return res;
    }

    memset(&res, 0, sizeof(res));
    res.kind = WASMICC_TOK_IDENT;
    res.flags = lhs->flags;
    res.span = span;
    res.text = joined;
    res.text_len = (uint32_t)total;
    return res;
}

static int wasmicc_pp_expand_func_macro(
    wasmicc_pp *pp,
    wasmicc_macro *m,
    const wasmicc_tok *in,
    size_t in_count,
    size_t *idx,
    wasmicc_span call_span,
    uint8_t call_flags,
    wasmicc_tok_buf *out
)
{
    size_t pos = *idx + 1u;
    size_t arg_cap = m->param_count + (m->is_variadic ? 1u : 0u);
    const wasmicc_tok **arg_ptrs = NULL;
    size_t *arg_lens = NULL;
    size_t cur_arg = 0u;
    int depth = 1;
    size_t arg_start;
    wasmicc_tok_buf body_out;
    size_t b;
    size_t vaopt_close = (size_t)-1;
    int placemarker = 0; /* last output came from an empty argument before ## */

    if (pos >= in_count || !wasmicc_tok_is_punct(&in[pos], "(")) {
        return 0;
    }
    pos++; /* skip '(' */

    if (arg_cap > 0u) {
        arg_ptrs = (const wasmicc_tok **)wasmicc_arena_calloc(
            pp->arena, arg_cap, sizeof(const wasmicc_tok *));
        arg_lens = (size_t *)wasmicc_arena_calloc(pp->arena, arg_cap, sizeof(size_t));
        if (arg_ptrs == NULL || arg_lens == NULL) {
            return 0;
        }
    }

    arg_start = pos;
    while (pos < in_count && depth > 0) {
        if (wasmicc_tok_is_punct(&in[pos], "(")) {
            depth++;
        } else if (wasmicc_tok_is_punct(&in[pos], ")")) {
            depth--;
            if (depth == 0) {
                if (arg_cap > 0u && (pos > arg_start || cur_arg > 0u)) {
                    size_t target = cur_arg < arg_cap ? cur_arg : arg_cap - 1u;
                    if (arg_ptrs[target] == NULL) {
                        arg_ptrs[target] = &in[arg_start];
                        arg_lens[target] = pos - arg_start;
                    } else {
                        arg_lens[target] = (size_t)(&in[pos] - arg_ptrs[target]);
                    }
                    cur_arg++;
                }
                pos++;
                break;
            }
        } else if (depth == 1 && wasmicc_tok_is_punct(&in[pos], ",")) {
            if (!m->is_variadic || cur_arg < m->param_count) {
                if (cur_arg < arg_cap) {
                    arg_ptrs[cur_arg] = &in[arg_start];
                    arg_lens[cur_arg] = pos - arg_start;
                }
                cur_arg++;
                arg_start = pos + 1u;
            }
        }
        pos++;
    }

    *idx = pos;

    body_out.arena = pp->arena;
    body_out.items = NULL;
    body_out.count = 0u;
    body_out.cap = 0u;

    for (b = 0u; b < m->body_count; ++b) {
        const wasmicc_tok *bt = &m->body[b];

        /* C23 __VA_OPT__(content): content when the variable arguments are non-empty, else nothing. */
        if (b == vaopt_close) {
            vaopt_close = (size_t)-1;
            continue;
        }
        if (m->is_variadic && wasmicc_tok_is_ident_str(bt, "__VA_OPT__") &&
            b + 1u < m->body_count && wasmicc_tok_is_punct(&m->body[b + 1u], "(")) {
            size_t close = b + 2u;
            int d = 1;
            int has_va = arg_cap > 0u && arg_lens[arg_cap - 1u] > 0u;
            for (; close < m->body_count; ++close) {
                if (wasmicc_tok_is_punct(&m->body[close], "(")) d++;
                else if (wasmicc_tok_is_punct(&m->body[close], ")") && --d == 0) break;
            }
            if (has_va) {
                vaopt_close = close;
                b++; /* skip '('; the loop continues with the content */
            } else {
                b = close;
            }
            continue;
        }

        /* Stringize: #param */
        if (wasmicc_tok_is_punct(bt, "#") && b + 1u < m->body_count) {
            int p_idx = wasmicc_macro_find_param(m, &m->body[b + 1u]);
            if (p_idx >= 0) {
                const wasmicc_tok *ap = (size_t)p_idx < arg_cap ? arg_ptrs[p_idx] : NULL;
                size_t al = (size_t)p_idx < arg_cap ? arg_lens[p_idx] : 0u;
                wasmicc_tok str_tok = wasmicc_pp_stringize(pp, ap, al, call_span);
                if (body_out.count == 0u) {
                    str_tok.flags = call_flags;
                } else {
                    str_tok.flags = bt->flags;
                }
                wasmicc_tok_buf_push(&body_out, &str_tok);
                placemarker = 0;
                b++;
                continue;
            }
        }

        /* Token paste with an empty left operand (placemarker): the right operand stands alone. */
        if (wasmicc_tok_is_punct(bt, "##") && placemarker && b + 1u < m->body_count) {
            const wasmicc_tok *rhs_bt = &m->body[b + 1u];
            int p_idx = wasmicc_macro_find_param(m, rhs_bt);
            if (p_idx >= 0) {
                const wasmicc_tok *ap = (size_t)p_idx < arg_cap ? arg_ptrs[p_idx] : NULL;
                size_t al = (size_t)p_idx < arg_cap ? arg_lens[p_idx] : 0u;
                size_t k;
                for (k = 0u; k < al; ++k) {
                    wasmicc_tok t = ap[k];
                    t.span = call_span;
                    if (body_out.count == 0u) t.flags = call_flags;
                    wasmicc_tok_buf_push(&body_out, &t);
                }
                placemarker = (al == 0u);
            } else {
                wasmicc_tok t = *rhs_bt;
                t.span = call_span;
                if (body_out.count == 0u) t.flags = call_flags;
                wasmicc_tok_buf_push(&body_out, &t);
                placemarker = 0;
            }
            b++;
            continue;
        }

        /* Token paste: lhs ## rhs */
        if (wasmicc_tok_is_punct(bt, "##") && body_out.count > 0u && b + 1u < m->body_count) {
            const wasmicc_tok *rhs_bt = &m->body[b + 1u];
            int p_idx = wasmicc_macro_find_param(m, rhs_bt);
            wasmicc_tok rhs_tok = *rhs_bt;
            if (p_idx >= 0) {
                const wasmicc_tok *ap = (size_t)p_idx < arg_cap ? arg_ptrs[p_idx] : NULL;
                size_t al = (size_t)p_idx < arg_cap ? arg_lens[p_idx] : 0u;
                if (al > 0u && ap != NULL) {
                    rhs_tok = ap[0];
                    body_out.items[body_out.count - 1u] = wasmicc_pp_paste(
                        pp, &body_out.items[body_out.count - 1u], &rhs_tok, call_span);
                    {
                        size_t k;
                        for (k = 1u; k < al; ++k) {
                            wasmicc_tok extra = ap[k];
                            extra.span = call_span;
                            wasmicc_tok_buf_push(&body_out, &extra);
                        }
                    }
                }
            } else {
                body_out.items[body_out.count - 1u] = wasmicc_pp_paste(
                    pp, &body_out.items[body_out.count - 1u], &rhs_tok, call_span);
            }
            b++;
            continue;
        }

        /* Parameter substitution */
        {
            int p_idx = wasmicc_macro_find_param(m, bt);
            if (p_idx >= 0) {
                const wasmicc_tok *ap = (size_t)p_idx < arg_cap ? arg_ptrs[p_idx] : NULL;
                size_t al = (size_t)p_idx < arg_cap ? arg_lens[p_idx] : 0u;
                int next_is_paste = (b + 1u < m->body_count && wasmicc_tok_is_punct(&m->body[b + 1u], "##"));
                if (next_is_paste) {
                    size_t k;
                    for (k = 0u; k < al; ++k) {
                        wasmicc_tok t = ap[k];
                        t.span = call_span;
                        if (body_out.count == 0u) {
                            t.flags = call_flags;
                        }
                        wasmicc_tok_buf_push(&body_out, &t);
                    }
                    placemarker = (al == 0u);
                } else if (al > 0u && ap != NULL) {
                    size_t before = body_out.count;
                    placemarker = 0;
                    wasmicc_pp_expand_range(pp, ap, al, &body_out);
                    if (body_out.count > before) {
                        body_out.items[before].flags = (uint8_t)(((before == 0u) ? call_flags : bt->flags) |
                            (body_out.items[before].flags & (WASMICC_TOK_FROM_MACRO | WASMICC_TOK_NOEXPAND)));
                    }
                }
                continue;
            }
        }

        {
            wasmicc_tok t = *bt;
            if (!(t.flags & WASMICC_TOK_FROM_MACRO)) {
                t.macro_def_span = t.span;
                t.flags |= WASMICC_TOK_FROM_MACRO;
            }
            t.span = call_span;
            if (body_out.count == 0u) {
                t.flags = (uint8_t)(call_flags | (t.flags & WASMICC_TOK_FROM_MACRO));
            }
            wasmicc_tok_buf_push(&body_out, &t);
            placemarker = 0;
        }
    }

    if (body_out.count > 0u) {
        m->is_active = 1;
        pp->macro_depth++;
        wasmicc_pp_expand_range(pp, body_out.items, body_out.count, out);
        pp->macro_depth--;
        m->is_active = 0;
    }
    return 1;
}

static int wasmicc_pp_expand_range(
    wasmicc_pp *pp,
    const wasmicc_tok *in,
    size_t in_count,
    wasmicc_tok_buf *out
)
{
    size_t i = 0u;

    if (pp->macro_depth >= WASMICC_PP_MAX_MACRO_DEPTH) {
        if (pp->diags != NULL && in_count > 0u) {
            wasmicc_diag_add(
                pp->diags,
                WASMICC_DIAG_ERROR,
                in[0].span,
                "macro expansion depth limit exceeded",
                NULL
            );
        }
        return 0;
    }

    while (i < in_count) {
        const wasmicc_tok *tok = &in[i];
        if (tok->kind == WASMICC_TOK_IDENT) {
            if (wasmicc_tok_is_ident_str(tok, "_Pragma") &&
                i + 1u < in_count && wasmicc_tok_is_punct(&in[i + 1u], "(")) {
                /* _Pragma("...") is the operator form of #pragma; like unknown #pragma lines it is dropped. */
                size_t j = i + 2u;
                while (j < in_count && !wasmicc_tok_is_punct(&in[j], ")")) j++;
                if (j < in_count) {
                    i = j + 1u;
                    continue;
                }
            }
            if (wasmicc_tok_is_ident_str(tok, "__LINE__")) {
                wasmicc_loc loc = wasmicc_source_locate(pp->src, tok->span);
                int32_t adj = (int32_t)loc.line + pp->line_bias;
                uint32_t line_num = adj > 0 ? (uint32_t)adj : 1u;
                char buf[16];
                size_t len = wasmicc_fmt_u32_str(line_num, buf);
                wasmicc_tok t = *tok;
                t.kind = WASMICC_TOK_INT_LIT;
                t.text = wasmicc_arena_strndup(pp->arena, buf, len);
                t.text_len = (uint32_t)len;
                wasmicc_tok_buf_push(out, &t);
                i++;
                continue;
            }
            if (wasmicc_tok_is_ident_str(tok, "__FILE__")) {
                wasmicc_loc loc = wasmicc_source_locate(pp->src, tok->span);
                const char *fname = (pp->file_override != NULL && tok->span.file_id == pp->file_override_fid)
                    ? pp->file_override : loc.filename;
                size_t flen = strlen(fname), k, q = 0u;
                /* Escape backslashes (Windows paths) and quotes so the literal spells the path. */
                char *quoted = (char *)wasmicc_arena_alloc(pp->arena, flen * 2u + 3u);
                wasmicc_tok t = *tok;
                if (quoted != NULL) {
                    quoted[q++] = '"';
                    for (k = 0u; k < flen; ++k) {
                        if (fname[k] == '\\' || fname[k] == '"') quoted[q++] = '\\';
                        quoted[q++] = fname[k];
                    }
                    quoted[q++] = '"';
                    quoted[q] = '\0';
                    t.kind = WASMICC_TOK_STR_LIT;
                    t.text = quoted;
                    t.text_len = (uint32_t)q;
                }
                wasmicc_tok_buf_push(out, &t);
                i++;
                continue;
            }

            {
                wasmicc_macro *m = (tok->flags & WASMICC_TOK_NOEXPAND)
                    ? NULL : wasmicc_pp_find_macro(pp, tok->text, tok->text_len);
                if (m != NULL && m->is_active) {
                    /* Self-reference inside its own expansion: paint it so later rescans skip it too. */
                    wasmicc_tok painted = *tok;
                    painted.flags |= WASMICC_TOK_NOEXPAND;
                    wasmicc_tok_buf_push(out, &painted);
                    i++;
                    continue;
                }
                if (m != NULL && !m->is_active) {
                    if (m->is_func) {
                        if (i + 1u < in_count && wasmicc_tok_is_punct(&in[i + 1u], "(")) {
                            if (wasmicc_pp_expand_func_macro(
                                    pp, m, in, in_count, &i, tok->span, tok->flags, out)) {
                                continue;
                            }
                        }
                    } else {
                        size_t before = out->count;
                        size_t k;
                        const wasmicc_tok *body = m->body;
                        size_t body_count = m->body_count;
                        size_t bi;
                        for (bi = 1u; bi + 1u < m->body_count; ++bi) {
                            if (wasmicc_tok_is_punct(&m->body[bi], "##")) break;
                        }
                        if (bi + 1u < m->body_count) {
                            /* Object-like body with ## (e.g. # ## #): paste before rescanning. */
                            wasmicc_tok_buf pasted;
                            memset(&pasted, 0, sizeof(pasted));
                            pasted.arena = pp->arena;
                            for (bi = 0u; bi < m->body_count; ++bi) {
                                if (wasmicc_tok_is_punct(&m->body[bi], "##") && pasted.count > 0u &&
                                    bi + 1u < m->body_count) {
                                    pasted.items[pasted.count - 1u] = wasmicc_pp_paste(
                                        pp, &pasted.items[pasted.count - 1u], &m->body[bi + 1u], tok->span);
                                    bi++;
                                } else {
                                    wasmicc_tok_buf_push(&pasted, &m->body[bi]);
                                }
                            }
                            body = pasted.items;
                            body_count = pasted.count;
                        }
                        m->is_active = 1;
                        pp->macro_depth++;
                        if (body_count > 0u) {
                            wasmicc_pp_expand_range(pp, body, body_count, out);
                        }
                        pp->macro_depth--;
                        m->is_active = 0;
                        for (k = before; k < out->count; ++k) {
                            if (!(out->items[k].flags & WASMICC_TOK_FROM_MACRO)) {
                                out->items[k].macro_def_span = out->items[k].span;
                                out->items[k].flags |= WASMICC_TOK_FROM_MACRO;
                            }
                            out->items[k].span = tok->span;
                        }
                        if (out->count > before) {
                            out->items[before].flags = (uint8_t)(tok->flags |
                                (out->items[before].flags & (WASMICC_TOK_FROM_MACRO | WASMICC_TOK_NOEXPAND)));
                        }
                        i++;
                        continue;
                    }
                }
            }
        }

        wasmicc_tok_buf_push(out, tok);
        i++;
    }
    return 1;
}

/* ---------- #if integer constant expression evaluator ---------- */
/* Values are intmax_t / uintmax_t (64-bit); e->u marks the last result as unsigned (C11 6.10.1p4). */

typedef struct wasmicc_if_eval {
    const wasmicc_tok *toks;
    size_t count;
    size_t pos;
    int u;
} wasmicc_if_eval;

static int64_t wasmicc_eval_ternary(wasmicc_if_eval *e);

static int64_t wasmicc_parse_int_lit(const char *s, size_t len, int *is_unsigned)
{
    uint64_t val = 0u;
    size_t i = 0u;
    int base = 10;

    if (len >= 2u && s[0] == '0') {
        if (s[1] == 'x' || s[1] == 'X') {
            base = 16;
            i = 2u;
        } else if (s[1] == 'b' || s[1] == 'B') {
            base = 2;
            i = 2u;
        } else {
            base = 8;
            i = 1u;
        }
    }
    for (; i < len; ++i) {
        unsigned char c = (unsigned char)s[i];
        int d = -1;
        if (c == '\'') {
            continue;
        }
        if (c >= '0' && c <= '9') {
            d = c - '0';
        } else if (c >= 'a' && c <= 'f') {
            d = 10 + (c - 'a');
        } else if (c >= 'A' && c <= 'F') {
            d = 10 + (c - 'A');
        } else {
            break;
        }
        if (d >= base) {
            break;
        }
        val = val * (uint64_t)base + (uint64_t)d;
    }
    *is_unsigned = val > 0x7fffffffffffffffULL;
    for (; i < len; ++i) {
        if (s[i] == 'u' || s[i] == 'U') *is_unsigned = 1;
    }
    return (int64_t)val;
}

/** Character constant value with escapes; plain char is signed (like Clang on wasm32). */
static int64_t wasmicc_parse_char_lit(const char *s, size_t len)
{
    size_t i = 0u;
    int wide = 0;
    uint32_t v = 0u;
    while (i < len && s[i] != '\'') { wide = 1; i++; }
    i++;
    if (i >= len) return 0;
    if (s[i] == '\\' && i + 1u < len) {
        char c = s[i + 1u];
        i += 2u;
        switch (c) {
        case 'n': v = '\n'; break;
        case 'r': v = '\r'; break;
        case 't': v = '\t'; break;
        case 'a': v = 7u; break;
        case 'b': v = 8u; break;
        case 'f': v = 12u; break;
        case 'v': v = 11u; break;
        case 'x':
            while (i < len) {
                char h = s[i];
                int d = (h >= '0' && h <= '9') ? h - '0' : (h >= 'a' && h <= 'f') ? h - 'a' + 10 :
                        (h >= 'A' && h <= 'F') ? h - 'A' + 10 : -1;
                if (d < 0) break;
                v = v * 16u + (uint32_t)d;
                i++;
            }
            break;
        default:
            if (c >= '0' && c <= '7') {
                int k;
                v = (uint32_t)(c - '0');
                for (k = 0; k < 2 && i < len && s[i] >= '0' && s[i] <= '7'; ++k, ++i) v = v * 8u + (uint32_t)(s[i] - '0');
            } else {
                v = (unsigned char)c;
            }
            break;
        }
    } else {
        v = (unsigned char)s[i];
    }
    return wide ? (int64_t)v : (int64_t)(signed char)(unsigned char)v;
}

static int64_t wasmicc_eval_primary(wasmicc_if_eval *e)
{
    const wasmicc_tok *t;
    e->u = 0;
    if (e->pos >= e->count) {
        return 0;
    }
    t = &e->toks[e->pos];
    if (wasmicc_tok_is_punct(t, "(")) {
        int64_t v;
        e->pos++;
        v = wasmicc_eval_ternary(e);
        if (e->pos < e->count && wasmicc_tok_is_punct(&e->toks[e->pos], ")")) {
            e->pos++;
        }
        return v;
    }
    if (t->kind == WASMICC_TOK_INT_LIT) {
        e->pos++;
        return wasmicc_parse_int_lit(t->text, t->text_len, &e->u);
    }
    if (t->kind == WASMICC_TOK_CHAR_LIT) {
        e->pos++;
        return wasmicc_parse_char_lit(t->text, t->text_len);
    }
    if (t->kind == WASMICC_TOK_IDENT) {
        e->pos++;
        if (wasmicc_tok_is_ident_str(t, "true")) {
            return 1;
        }
        return 0;
    }
    e->pos++;
    return 0;
}

static int64_t wasmicc_eval_unary(wasmicc_if_eval *e)
{
    if (e->pos < e->count) {
        const wasmicc_tok *t = &e->toks[e->pos];
        int64_t v;
        if (wasmicc_tok_is_punct(t, "+")) {
            e->pos++;
            return wasmicc_eval_unary(e);
        }
        if (wasmicc_tok_is_punct(t, "-")) {
            e->pos++;
            v = wasmicc_eval_unary(e);
            return (int64_t)(0u - (uint64_t)v);
        }
        if (wasmicc_tok_is_punct(t, "!")) {
            e->pos++;
            v = wasmicc_eval_unary(e);
            e->u = 0;
            return !v;
        }
        if (wasmicc_tok_is_punct(t, "~")) {
            e->pos++;
            return ~wasmicc_eval_unary(e);
        }
    }
    return wasmicc_eval_primary(e);
}

/** Apply a binary operator with the usual arithmetic conversions; sets e->u for the result. */
static int64_t wasmicc_eval_apply(wasmicc_if_eval *e, const char *op, int64_t l, int lu, int64_t r, int ru)
{
    int u = lu || ru;
    uint64_t a = (uint64_t)l, b = (uint64_t)r;
    e->u = u;
    if (strcmp(op, "*") == 0) return (int64_t)(a * b);
    if (strcmp(op, "/") == 0) {
        if (r == 0) return 0;
        if (u) return (int64_t)(a / b);
        return (l == INT64_MIN && r == -1) ? l : l / r;
    }
    if (strcmp(op, "%") == 0) {
        if (r == 0) return 0;
        if (u) return (int64_t)(a % b);
        return (l == INT64_MIN && r == -1) ? 0 : l % r;
    }
    if (strcmp(op, "+") == 0) return (int64_t)(a + b);
    if (strcmp(op, "-") == 0) return (int64_t)(a - b);
    if (strcmp(op, "<<") == 0) { e->u = lu; return (r >= 0 && r < 64) ? (int64_t)(a << (unsigned)r) : 0; }
    if (strcmp(op, ">>") == 0) {
        e->u = lu;
        if (r < 0 || r >= 64) return 0;
        return lu ? (int64_t)(a >> (unsigned)r) : (l >> (unsigned)r);
    }
    e->u = 0;
    if (strcmp(op, "<") == 0) return u ? a < b : l < r;
    if (strcmp(op, "<=") == 0) return u ? a <= b : l <= r;
    if (strcmp(op, ">") == 0) return u ? a > b : l > r;
    if (strcmp(op, ">=") == 0) return u ? a >= b : l >= r;
    if (strcmp(op, "==") == 0) return a == b;
    if (strcmp(op, "!=") == 0) return a != b;
    e->u = u;
    if (strcmp(op, "&") == 0) return (int64_t)(a & b);
    if (strcmp(op, "^") == 0) return (int64_t)(a ^ b);
    if (strcmp(op, "|") == 0) return (int64_t)(a | b);
    return 0;
}

/* Binary precedence levels, loosest last; each level lists its operators. */
static const char *const wasmicc_if_levels[][5] = {
    { "*", "/", "%", NULL, NULL },
    { "+", "-", NULL, NULL, NULL },
    { "<<", ">>", NULL, NULL, NULL },
    { "<", "<=", ">", ">=", NULL },
    { "==", "!=", NULL, NULL, NULL },
    { "&", NULL, NULL, NULL, NULL },
    { "^", NULL, NULL, NULL, NULL },
    { "|", NULL, NULL, NULL, NULL }
};

static int64_t wasmicc_eval_level(wasmicc_if_eval *e, int level)
{
    int64_t v = level == 0 ? wasmicc_eval_unary(e) : wasmicc_eval_level(e, level - 1);
    for (;;) {
        const char *op = NULL;
        int k, lu = e->u;
        int64_t r;
        if (e->pos >= e->count) break;
        for (k = 0; k < 5 && wasmicc_if_levels[level][k] != NULL; ++k) {
            if (wasmicc_tok_is_punct(&e->toks[e->pos], wasmicc_if_levels[level][k])) {
                op = wasmicc_if_levels[level][k];
                break;
            }
        }
        if (op == NULL) break;
        e->pos++;
        r = level == 0 ? wasmicc_eval_unary(e) : wasmicc_eval_level(e, level - 1);
        v = wasmicc_eval_apply(e, op, v, lu, r, e->u);
    }
    return v;
}

static int64_t wasmicc_eval_logand(wasmicc_if_eval *e)
{
    int64_t v = wasmicc_eval_level(e, 7);
    while (e->pos < e->count && wasmicc_tok_is_punct(&e->toks[e->pos], "&&")) {
        int64_t r;
        e->pos++;
        r = wasmicc_eval_level(e, 7);
        v = (v != 0) && (r != 0);
        e->u = 0;
    }
    return v;
}

static int64_t wasmicc_eval_logor(wasmicc_if_eval *e)
{
    int64_t v = wasmicc_eval_logand(e);
    while (e->pos < e->count && wasmicc_tok_is_punct(&e->toks[e->pos], "||")) {
        int64_t r;
        e->pos++;
        r = wasmicc_eval_logand(e);
        v = (v != 0) || (r != 0);
        e->u = 0;
    }
    return v;
}

static int64_t wasmicc_eval_ternary(wasmicc_if_eval *e)
{
    int64_t cond = wasmicc_eval_logor(e);
    if (e->pos < e->count && wasmicc_tok_is_punct(&e->toks[e->pos], "?")) {
        int64_t tval;
        int64_t fval;
        int tu;
        e->pos++;
        tval = wasmicc_eval_ternary(e);
        tu = e->u;
        if (e->pos < e->count && wasmicc_tok_is_punct(&e->toks[e->pos], ":")) {
            e->pos++;
        }
        fval = wasmicc_eval_ternary(e);
        e->u = e->u || tu;
        return cond ? tval : fval;
    }
    return cond;
}

static wasmicc_file_id wasmicc_pp_resolve_include(
    wasmicc_pp *pp,
    wasmicc_file_id including_file,
    const char *name,
    int is_angled
);

static int64_t wasmicc_pp_eval_if_expr(
    wasmicc_pp *pp,
    wasmicc_file_id cur_file,
    const wasmicc_tok *toks,
    size_t count
);

static const char *wasmicc_pp_parse_header_arg(
    wasmicc_pp *pp,
    const wasmicc_tok *toks,
    size_t count,
    size_t *pos,
    int *out_angled
)
{
    size_t p = *pos;
    if (p < count && toks[p].kind == WASMICC_TOK_STR_LIT && toks[p].text_len >= 2u) {
        *out_angled = 0;
        *pos = p + 1u;
        return wasmicc_arena_strndup(pp->arena, toks[p].text + 1u, toks[p].text_len - 2u);
    }
    if (p < count && wasmicc_tok_is_punct(&toks[p], "<")) {
        size_t total = 0u;
        size_t k;
        char *buf;
        size_t bpos = 0u;
        for (k = p + 1u; k < count && !wasmicc_tok_is_punct(&toks[k], ">"); ++k) {
            total += toks[k].text_len;
        }
        buf = (char *)wasmicc_arena_alloc(pp->arena, total + 1u);
        if (buf != NULL) {
            for (k = p + 1u; k < count && !wasmicc_tok_is_punct(&toks[k], ">"); ++k) {
                memcpy(buf + bpos, toks[k].text, toks[k].text_len);
                bpos += toks[k].text_len;
            }
            buf[bpos] = '\0';
        }
        if (k < count && wasmicc_tok_is_punct(&toks[k], ">")) {
            k++;
        }
        *out_angled = 1;
        *pos = k;
        return buf;
    }
    return NULL;
}

static size_t wasmicc_pp_find_matching_rparen(
    const wasmicc_tok *toks,
    size_t count,
    size_t open_idx
)
{
    size_t depth = 0u;
    size_t k = open_idx;
    while (k < count) {
        if (wasmicc_tok_is_punct(&toks[k], "(")) {
            depth++;
        } else if (wasmicc_tok_is_punct(&toks[k], ")")) {
            if (depth <= 1u) {
                return k;
            }
            depth--;
        }
        k++;
    }
    return count;
}

static const char *wasmicc_pp_has_c_attribute_val(const char *s, size_t len)
{
    if (len > 4u && s[0] == '_' && s[1] == '_' && s[len - 2u] == '_' && s[len - 1u] == '_') {
        s += 2u;
        len -= 4u;
    }
    if ((len == 10u && memcmp(s, "deprecated", 10u) == 0) ||
        (len == 11u && memcmp(s, "fallthrough", 11u) == 0) ||
        (len == 12u && memcmp(s, "maybe_unused", 12u) == 0)) {
        return "201904L";
    }
    if (len == 9u && memcmp(s, "nodiscard", 9u) == 0) {
        return "202003L";
    }
    if ((len == 8u && memcmp(s, "noreturn", 8u) == 0) ||
        (len == 9u && memcmp(s, "_Noreturn", 9u) == 0)) {
        return "202202L";
    }
    return "0";
}

static int64_t wasmicc_pp_eval_if_expr(
    wasmicc_pp *pp,
    wasmicc_file_id cur_file,
    const wasmicc_tok *toks,
    size_t count
)
{
    wasmicc_tok_buf pre;
    wasmicc_tok_buf expanded;
    size_t i = 0u;
    wasmicc_if_eval ev;

    pre.arena = pp->arena;
    pre.items = NULL;
    pre.count = 0u;
    pre.cap = 0u;

    /* Resolve defined, __has_include, __has_embed, __has_c_attribute before macro expansion. */
    while (i < count) {
        if (wasmicc_tok_is_ident_str(&toks[i], "defined")) {
            int is_def = 0;
            wasmicc_tok lit;
            size_t next = i + 1u;
            if (next < count && wasmicc_tok_is_punct(&toks[next], "(")) {
                next++;
                if (next < count && toks[next].kind == WASMICC_TOK_IDENT) {
                    is_def = wasmicc_pp_find_macro(pp, toks[next].text, toks[next].text_len) != NULL;
                    next++;
                }
                if (next < count && wasmicc_tok_is_punct(&toks[next], ")")) {
                    next++;
                }
            } else if (next < count && toks[next].kind == WASMICC_TOK_IDENT) {
                is_def = wasmicc_pp_find_macro(pp, toks[next].text, toks[next].text_len) != NULL;
                next++;
            }
            memset(&lit, 0, sizeof(lit));
            lit.kind = WASMICC_TOK_INT_LIT;
            lit.span = toks[i].span;
            lit.text = is_def ? "1" : "0";
            lit.text_len = 1u;
            wasmicc_tok_buf_push(&pre, &lit);
            i = next;
            continue;
        }
        if (wasmicc_tok_is_ident_str(&toks[i], "__has_include") &&
            i + 1u < count && wasmicc_tok_is_punct(&toks[i + 1u], "(")) {
            size_t rp = wasmicc_pp_find_matching_rparen(toks, count, i + 1u);
            size_t inner = i + 2u;
            int angled = 0;
            const char *hname = wasmicc_pp_parse_header_arg(pp, toks, rp, &inner, &angled);
            int found = 0;
            if (hname != NULL) {
                found = wasmicc_pp_resolve_include(pp, cur_file, hname, angled) != WASMICC_FILE_INVALID;
            }
            {
                wasmicc_tok lit;
                memset(&lit, 0, sizeof(lit));
                lit.kind = WASMICC_TOK_INT_LIT;
                lit.span = toks[i].span;
                lit.text = found ? "1" : "0";
                lit.text_len = 1u;
                wasmicc_tok_buf_push(&pre, &lit);
            }
            i = (rp < count) ? (rp + 1u) : count;
            continue;
        }
        if (wasmicc_tok_is_ident_str(&toks[i], "__has_embed") &&
            i + 1u < count && wasmicc_tok_is_punct(&toks[i + 1u], "(")) {
            size_t rp = wasmicc_pp_find_matching_rparen(toks, count, i + 1u);
            size_t inner = i + 2u;
            int angled = 0;
            const char *hname = wasmicc_pp_parse_header_arg(pp, toks, rp, &inner, &angled);
            int has_limit = 0;
            int64_t limit_val = 0;
            const char *res_str = "0";
            while (inner < rp) {
                if (wasmicc_tok_is_ident_str(&toks[inner], "limit") &&
                    inner + 1u < rp && wasmicc_tok_is_punct(&toks[inner + 1u], "(")) {
                    size_t prp = wasmicc_pp_find_matching_rparen(toks, rp, inner + 1u);
                    limit_val = wasmicc_pp_eval_if_expr(
                        pp, cur_file, &toks[inner + 2u], prp > inner + 2u ? prp - (inner + 2u) : 0u);
                    has_limit = 1;
                    inner = (prp < rp) ? (prp + 1u) : rp;
                } else {
                    inner++;
                }
            }
            if (hname != NULL) {
                wasmicc_file_id fid = wasmicc_pp_resolve_include(pp, cur_file, hname, angled);
                if (fid != WASMICC_FILE_INVALID) {
                    const wasmicc_source_file *sf = wasmicc_source_get_file(pp->src, fid);
                    size_t eff_len = sf != NULL ? sf->len : 0u;
                    if (has_limit) {
                        if (limit_val <= 0) {
                            eff_len = 0u;
                        } else if ((size_t)limit_val < eff_len) {
                            eff_len = (size_t)limit_val;
                        }
                    }
                    res_str = (eff_len == 0u) ? "2" : "1";
                }
            }
            {
                wasmicc_tok lit;
                memset(&lit, 0, sizeof(lit));
                lit.kind = WASMICC_TOK_INT_LIT;
                lit.span = toks[i].span;
                lit.text = res_str;
                lit.text_len = 1u;
                wasmicc_tok_buf_push(&pre, &lit);
            }
            i = (rp < count) ? (rp + 1u) : count;
            continue;
        }
        if (wasmicc_tok_is_ident_str(&toks[i], "__has_c_attribute") &&
            i + 1u < count && wasmicc_tok_is_punct(&toks[i + 1u], "(")) {
            size_t rp = wasmicc_pp_find_matching_rparen(toks, count, i + 1u);
            size_t inner = i + 2u;
            const char *val_str = "0";
            /* Skip optional vendor:: prefix if present */
            if (inner + 2u < rp && wasmicc_tok_is_punct(&toks[inner + 1u], ":") &&
                wasmicc_tok_is_punct(&toks[inner + 2u], ":")) {
                inner += 3u;
            }
            if (inner < rp && toks[inner].kind == WASMICC_TOK_IDENT) {
                val_str = wasmicc_pp_has_c_attribute_val(toks[inner].text, toks[inner].text_len);
            }
            {
                wasmicc_tok lit;
                memset(&lit, 0, sizeof(lit));
                lit.kind = WASMICC_TOK_INT_LIT;
                lit.span = toks[i].span;
                lit.text = val_str;
                lit.text_len = (uint32_t)strlen(val_str);
                wasmicc_tok_buf_push(&pre, &lit);
            }
            i = (rp < count) ? (rp + 1u) : count;
            continue;
        }
        wasmicc_tok_buf_push(&pre, &toks[i]);
        i++;
    }

    expanded.arena = pp->arena;
    expanded.items = NULL;
    expanded.count = 0u;
    expanded.cap = 0u;
    wasmicc_pp_expand_range(pp, pre.items, pre.count, &expanded);

    ev.toks = expanded.items;
    ev.count = expanded.count;
    ev.pos = 0u;
    ev.u = 0;
    return wasmicc_eval_ternary(&ev);
}

/* ---------- Directive handling & file processing ---------- */

static int wasmicc_pp_process_file_internal(
    wasmicc_pp *pp,
    wasmicc_file_id file_id,
    wasmicc_tok_buf *out
);

static char *wasmicc_join_dir(wasmicc_arena *arena, const char *dir, const char *name)
{
    size_t dlen = strlen(dir);
    size_t nlen = strlen(name);
    int need_slash = (dlen > 0u && dir[dlen - 1u] != '/' && dir[dlen - 1u] != '\\');
    char *res = (char *)wasmicc_arena_alloc(arena, dlen + (need_slash ? 1u : 0u) + nlen + 1u);
    if (res == NULL) {
        return NULL;
    }
    memcpy(res, dir, dlen);
    if (need_slash) {
        res[dlen++] = '/';
    }
    memcpy(res + dlen, name, nlen);
    res[dlen + nlen] = '\0';
    return res;
}

static wasmicc_file_id wasmicc_pp_resolve_include(
    wasmicc_pp *pp,
    wasmicc_file_id including_file,
    const char *name,
    int is_angled
)
{
    wasmicc_file_id fid = WASMICC_FILE_INVALID;
    size_t i;

    if (!is_angled) {
        const wasmicc_source_file *cur = wasmicc_source_get_file(pp->src, including_file);
        if (cur != NULL && cur->filename != NULL) {
            const char *slash = strrchr(cur->filename, '/');
            const char *bslash = strrchr(cur->filename, '\\');
            const char *sep = slash > bslash ? slash : bslash;
            if (sep != NULL) {
                size_t dlen = (size_t)(sep - cur->filename);
                char *dir = wasmicc_arena_strndup(pp->arena, cur->filename, dlen);
                char *path = dir != NULL ? wasmicc_join_dir(pp->arena, dir, name) : NULL;
                if (path != NULL) {
                    fid = wasmicc_source_load(pp->src, path);
                    if (fid != WASMICC_FILE_INVALID) {
                        return fid;
                    }
                }
            } else {
                fid = wasmicc_source_load(pp->src, name);
                if (fid != WASMICC_FILE_INVALID) {
                    return fid;
                }
            }
        }
    }

    for (i = 0u; i < pp->opts.include_dir_count; ++i) {
        char *path = wasmicc_join_dir(pp->arena, pp->opts.include_dirs[i], name);
        if (path != NULL) {
            fid = wasmicc_source_load(pp->src, path);
            if (fid != WASMICC_FILE_INVALID) {
                return fid;
            }
        }
    }

    if (pp->opts.extra_header_lookup != NULL) {
        size_t ehlen = 0u;
        const char *eh = pp->opts.extra_header_lookup(name, &ehlen);
        if (eh != NULL) {
            return wasmicc_source_add_buffer(pp->src, name, eh, ehlen);
        }
    }

    fid = wasmicc_source_load_embedded(pp->src, name);
    if (fid != WASMICC_FILE_INVALID) {
        return fid;
    }

    return wasmicc_source_load(pp->src, name);
}

static void wasmicc_pp_handle_define(
    wasmicc_pp *pp,
    const wasmicc_tok *line,
    size_t count
)
{
    wasmicc_macro *m;
    size_t pos = 0u;
    const char **params = NULL;
    size_t param_count = 0u;
    size_t param_cap = 0u;
    int is_func = 0;
    int is_variadic = 0;

    if (count == 0u || line[0].kind != WASMICC_TOK_IDENT) {
        return;
    }
    pos = 1u;

    /* Function-like macro iff '(' immediately follows name with no space. */
    if (pos < count && wasmicc_tok_is_punct(&line[pos], "(") && !(line[pos].flags & WASMICC_TOK_SPACE)) {
        is_func = 1;
        pos++;
        while (pos < count && !wasmicc_tok_is_punct(&line[pos], ")")) {
            if (wasmicc_tok_is_punct(&line[pos], "...")) {
                is_variadic = 1;
                pos++;
                break;
            }
            if (line[pos].kind == WASMICC_TOK_IDENT) {
                if (param_count == param_cap) {
                    size_t nc = param_cap == 0u ? 8u : param_cap * 2u;
                    const char **np = (const char **)wasmicc_arena_alloc(
                        pp->arena, nc * sizeof(const char *));
                    if (np == NULL) {
                        return;
                    }
                    if (param_count > 0u) {
                        memcpy(np, params, param_count * sizeof(const char *));
                    }
                    params = np;
                    param_cap = nc;
                }
                params[param_count++] = wasmicc_arena_strndup(
                    pp->arena, line[pos].text, line[pos].text_len);
                pos++;
                if (pos < count && wasmicc_tok_is_punct(&line[pos], ",")) {
                    pos++;
                }
            } else {
                pos++;
            }
        }
        if (pos < count && wasmicc_tok_is_punct(&line[pos], ")")) {
            pos++;
        }
    }

    m = wasmicc_pp_alloc_macro(pp, line[0].text, line[0].text_len);
    if (m == NULL) {
        return;
    }
    m->is_func = is_func;
    m->is_variadic = is_variadic;
    m->params = params;
    m->param_count = param_count;
    if (pos < count) {
        size_t bcount = count - pos;
        wasmicc_tok *body = (wasmicc_tok *)wasmicc_arena_alloc(
            pp->arena, bcount * sizeof(wasmicc_tok));
        if (body != NULL) {
            memcpy(body, &line[pos], bcount * sizeof(wasmicc_tok));
            body[0].flags &= (uint8_t)~WASMICC_TOK_SPACE;
            m->body = body;
            m->body_count = bcount;
        }
    } else {
        m->body = NULL;
        m->body_count = 0u;
    }
}

static void wasmicc_pp_handle_include(
    wasmicc_pp *pp,
    wasmicc_file_id file_id,
    const wasmicc_tok *line,
    size_t count,
    wasmicc_tok_buf *out
)
{
    const char *header_name = NULL;
    int is_angled = 0;
    wasmicc_file_id target_fid;

    if (count == 0u) {
        return;
    }

    if (line[0].kind == WASMICC_TOK_STR_LIT && line[0].text_len >= 2u) {
        header_name = wasmicc_arena_strndup(pp->arena, line[0].text + 1u, line[0].text_len - 2u);
        is_angled = 0;
    } else if (wasmicc_tok_is_punct(&line[0], "<")) {
        size_t total = 0u;
        size_t i;
        char *buf;
        size_t pos = 0u;
        for (i = 1u; i < count && !wasmicc_tok_is_punct(&line[i], ">"); ++i) {
            total += line[i].text_len;
        }
        buf = (char *)wasmicc_arena_alloc(pp->arena, total + 1u);
        if (buf != NULL) {
            for (i = 1u; i < count && !wasmicc_tok_is_punct(&line[i], ">"); ++i) {
                memcpy(buf + pos, line[i].text, line[i].text_len);
                pos += line[i].text_len;
            }
            buf[pos] = '\0';
            header_name = buf;
            is_angled = 1;
        }
    }

    if (header_name == NULL) {
        if (pp->diags != NULL) {
            wasmicc_diag_add(pp->diags, WASMICC_DIAG_ERROR, line[0].span, "invalid #include syntax", NULL);
        }
        return;
    }

    target_fid = wasmicc_pp_resolve_include(pp, file_id, header_name, is_angled);
    if (target_fid == WASMICC_FILE_INVALID) {
        if (pp->diags != NULL) {
            wasmicc_diag_add(pp->diags, WASMICC_DIAG_ERROR, line[0].span, "included file not found", NULL);
        }
        return;
    }

    wasmicc_pp_process_file_internal(pp, target_fid, out);
}

static void wasmicc_pp_handle_embed(
    wasmicc_pp *pp,
    wasmicc_file_id file_id,
    const wasmicc_tok *line,
    size_t count,
    wasmicc_tok_buf *out
)
{
    size_t pos = 0u;
    int angled = 0;
    const char *header_name = NULL;
    int has_limit = 0;
    int64_t limit_val = 0;
    const wasmicc_tok *prefix_toks = NULL;
    size_t prefix_len = 0u;
    const wasmicc_tok *suffix_toks = NULL;
    size_t suffix_len = 0u;
    const wasmicc_tok *if_empty_toks = NULL;
    size_t if_empty_len = 0u;
    wasmicc_file_id target_fid;
    const wasmicc_source_file *sf;
    size_t eff_len;
    size_t b;
    wasmicc_span ref_span;

    if (count == 0u) {
        return;
    }
    ref_span = line[0].span;
    if (line[0].kind != WASMICC_TOK_STR_LIT && !wasmicc_tok_is_punct(&line[0], "<")) {
        wasmicc_tok_buf exp;
        exp.arena = pp->arena;
        exp.items = NULL;
        exp.count = 0u;
        exp.cap = 0u;
        wasmicc_pp_expand_range(pp, line, count, &exp);
        line = exp.items;
        count = exp.count;
        if (count == 0u) {
            return;
        }
    }

    header_name = wasmicc_pp_parse_header_arg(pp, line, count, &pos, &angled);
    if (header_name == NULL) {
        if (pp->diags != NULL) {
            wasmicc_diag_add(pp->diags, WASMICC_DIAG_ERROR, ref_span, "invalid #embed syntax", NULL);
        }
        return;
    }

    while (pos < count) {
        if (line[pos].kind == WASMICC_TOK_IDENT &&
            pos + 1u < count && wasmicc_tok_is_punct(&line[pos + 1u], "(")) {
            size_t rp = wasmicc_pp_find_matching_rparen(line, count, pos + 1u);
            const wasmicc_tok *inner = &line[pos + 2u];
            size_t inner_len = rp > pos + 2u ? rp - (pos + 2u) : 0u;
            if (wasmicc_tok_is_ident_str(&line[pos], "limit")) {
                has_limit = 1;
                limit_val = wasmicc_pp_eval_if_expr(pp, file_id, inner, inner_len);
                if (limit_val < 0) {
                    if (pp->diags != NULL) {
                        wasmicc_diag_add(pp->diags, WASMICC_DIAG_ERROR, line[pos].span, "negative #embed limit", NULL);
                    }
                    limit_val = 0;
                }
            } else if (wasmicc_tok_is_ident_str(&line[pos], "prefix")) {
                prefix_toks = inner;
                prefix_len = inner_len;
            } else if (wasmicc_tok_is_ident_str(&line[pos], "suffix")) {
                suffix_toks = inner;
                suffix_len = inner_len;
            } else if (wasmicc_tok_is_ident_str(&line[pos], "if_empty")) {
                if_empty_toks = inner;
                if_empty_len = inner_len;
            }
            pos = (rp < count) ? (rp + 1u) : count;
        } else {
            pos++;
        }
    }

    target_fid = wasmicc_pp_resolve_include(pp, file_id, header_name, angled);
    if (target_fid == WASMICC_FILE_INVALID) {
        if (pp->diags != NULL) {
            wasmicc_diag_add(pp->diags, WASMICC_DIAG_ERROR, ref_span, "#embed file not found", NULL);
        }
        return;
    }

    sf = wasmicc_source_get_file(pp->src, target_fid);
    eff_len = sf != NULL ? sf->len : 0u;
    if (has_limit && (size_t)limit_val < eff_len) {
        eff_len = (size_t)limit_val;
    }

    if (eff_len == 0u) {
        if (if_empty_toks != NULL && if_empty_len > 0u) {
            wasmicc_pp_expand_range(pp, if_empty_toks, if_empty_len, out);
        }
        return;
    }

    if (prefix_toks != NULL && prefix_len > 0u) {
        wasmicc_pp_expand_range(pp, prefix_toks, prefix_len, out);
    }

    for (b = 0u; b < eff_len; ++b) {
        wasmicc_tok tok;
        char *nbuf;
        size_t nlen;
        if (b > 0u) {
            wasmicc_tok comma;
            uint16_t comma_id = 0u;
            if (pp->opts.tables != NULL) {
                size_t k;
                for (k = 0u; k < pp->opts.tables->punctuator_count; ++k) {
                    if (pp->opts.tables->punctuators[k].text != NULL &&
                        strcmp(pp->opts.tables->punctuators[k].text, ",") == 0) {
                        comma_id = pp->opts.tables->punctuators[k].id;
                        break;
                    }
                }
            }
            memset(&comma, 0, sizeof(comma));
            comma.kind = WASMICC_TOK_PUNCT;
            comma.subkind = comma_id;
            comma.span = ref_span;
            comma.text = ",";
            comma.text_len = 1u;
            wasmicc_tok_buf_push(out, &comma);
        }
        nbuf = (char *)wasmicc_arena_alloc(pp->arena, 4u);
        nlen = wasmicc_fmt_u32_str((uint8_t)sf->data[b], nbuf != NULL ? nbuf : "");
        memset(&tok, 0, sizeof(tok));
        tok.kind = WASMICC_TOK_INT_LIT;
        tok.flags = WASMICC_TOK_SPACE;
        tok.span = ref_span;
        tok.text = nbuf != NULL ? nbuf : "0";
        tok.text_len = (uint32_t)nlen;
        wasmicc_tok_buf_push(out, &tok);
    }

    if (suffix_toks != NULL && suffix_len > 0u) {
        wasmicc_pp_expand_range(pp, suffix_toks, suffix_len, out);
    }
}

static int wasmicc_pp_process_file_internal(
    wasmicc_pp *pp,
    wasmicc_file_id file_id,
    wasmicc_tok_buf *out
)
{
    wasmicc_tok *toks = NULL;
    size_t count;
    size_t i = 0u;
    size_t base_if_depth = pp->if_depth;

    if (wasmicc_pp_is_once(pp, file_id)) {
        return 1;
    }
    if (pp->include_depth >= WASMICC_PP_MAX_INCLUDE_DEPTH) {
        if (pp->diags != NULL) {
            wasmicc_span sp;
            sp.file_id = file_id;
            sp.offset = 0u;
            sp.length = 0u;
            wasmicc_diag_add(pp->diags, WASMICC_DIAG_ERROR, sp, "#include nesting depth limit exceeded", NULL);
        }
        return 0;
    }

    count = wasmicc_lex_file(pp->arena, pp->src, pp->diags, file_id, pp->opts.tables, &toks);
    if (toks == NULL || count == 0u) {
        return 0;
    }

    pp->include_depth++;

    while (i < count && toks[i].kind != WASMICC_TOK_EOF) {
        if ((toks[i].flags & WASMICC_TOK_BOL) && wasmicc_tok_is_punct(&toks[i], "#")) {
            size_t line_start = i + 1u;
            size_t line_end = line_start;
            while (line_end < count &&
                   toks[line_end].kind != WASMICC_TOK_EOF &&
                   !(toks[line_end].flags & WASMICC_TOK_BOL)) {
                line_end++;
            }
            i = line_end;

            if (line_start == line_end) {
                continue; /* Null directive '#' */
            }

            {
                const wasmicc_tok *dir = &toks[line_start];
                const wasmicc_tok *rest = &toks[line_start + 1u];
                size_t rest_count = line_end - (line_start + 1u);
                int active = wasmicc_pp_is_active(pp);

                if (wasmicc_tok_is_ident_str(dir, "if")) {
                    if (pp->if_depth >= WASMICC_PP_MAX_IF_DEPTH) {
                        if (pp->diags != NULL) {
                            wasmicc_diag_add(pp->diags, WASMICC_DIAG_ERROR, dir->span, "#if nesting depth limit exceeded", NULL);
                        }
                        break;
                    }
                    {
                        int cond = active ? (wasmicc_pp_eval_if_expr(pp, file_id, rest, rest_count) != 0) : 0;
                        wasmicc_if_frame *f = &pp->if_stack[pp->if_depth++];
                        f->parent_active = active;
                        f->active = active && cond;
                        f->any_taken = cond;
                    }
                    continue;
                }
                if (wasmicc_tok_is_ident_str(dir, "ifdef") || wasmicc_tok_is_ident_str(dir, "ifndef")) {
                    int is_neg = wasmicc_tok_is_ident_str(dir, "ifndef");
                    if (pp->if_depth >= WASMICC_PP_MAX_IF_DEPTH) {
                        if (pp->diags != NULL) {
                            wasmicc_diag_add(pp->diags, WASMICC_DIAG_ERROR, dir->span, "#if nesting depth limit exceeded", NULL);
                        }
                        break;
                    }
                    {
                        int is_def = (rest_count > 0u && rest[0].kind == WASMICC_TOK_IDENT &&
                            wasmicc_pp_find_macro(pp, rest[0].text, rest[0].text_len) != NULL);
                        int cond = is_neg ? !is_def : is_def;
                        wasmicc_if_frame *f = &pp->if_stack[pp->if_depth++];
                        f->parent_active = active;
                        f->active = active && cond;
                        f->any_taken = cond;
                    }
                    continue;
                }
                if (wasmicc_tok_is_ident_str(dir, "elif")) {
                    if (pp->if_depth > base_if_depth) {
                        wasmicc_if_frame *f = &pp->if_stack[pp->if_depth - 1u];
                        if (f->parent_active && !f->any_taken) {
                            int cond = wasmicc_pp_eval_if_expr(pp, file_id, rest, rest_count) != 0;
                            f->active = cond;
                            f->any_taken = cond;
                        } else {
                            f->active = 0;
                        }
                    }
                    continue;
                }
                if (wasmicc_tok_is_ident_str(dir, "elifdef") || wasmicc_tok_is_ident_str(dir, "elifndef")) {
                    /* C23 */
                    if (pp->if_depth > base_if_depth) {
                        wasmicc_if_frame *f = &pp->if_stack[pp->if_depth - 1u];
                        if (f->parent_active && !f->any_taken) {
                            int is_def = (rest_count > 0u && rest[0].kind == WASMICC_TOK_IDENT &&
                                wasmicc_pp_find_macro(pp, rest[0].text, rest[0].text_len) != NULL);
                            int cond = wasmicc_tok_is_ident_str(dir, "elifndef") ? !is_def : is_def;
                            f->active = cond;
                            f->any_taken = cond;
                        } else {
                            f->active = 0;
                        }
                    }
                    continue;
                }
                if (wasmicc_tok_is_ident_str(dir, "else")) {
                    if (pp->if_depth > base_if_depth) {
                        wasmicc_if_frame *f = &pp->if_stack[pp->if_depth - 1u];
                        f->active = f->parent_active && !f->any_taken;
                        f->any_taken = 1;
                    }
                    continue;
                }
                if (wasmicc_tok_is_ident_str(dir, "endif")) {
                    if (pp->if_depth > base_if_depth) {
                        pp->if_depth--;
                    }
                    continue;
                }

                if (!active) {
                    continue;
                }

                if (wasmicc_tok_is_ident_str(dir, "define")) {
                    wasmicc_pp_handle_define(pp, rest, rest_count);
                } else if (wasmicc_tok_is_ident_str(dir, "undef")) {
                    if (rest_count > 0u && rest[0].kind == WASMICC_TOK_IDENT) {
                        wasmicc_macro *m = wasmicc_pp_find_macro(pp, rest[0].text, rest[0].text_len);
                        if (m != NULL) {
                            m->defined = 0;
                        }
                    }
                } else if (wasmicc_tok_is_ident_str(dir, "include")) {
                    wasmicc_pp_handle_include(pp, file_id, rest, rest_count, out);
                } else if (wasmicc_tok_is_ident_str(dir, "embed")) {
                    wasmicc_pp_handle_embed(pp, file_id, rest, rest_count, out);
                } else if (wasmicc_tok_is_ident_str(dir, "pragma")) {
                    if (rest_count > 0u && wasmicc_tok_is_ident_str(&rest[0], "once")) {
                        wasmicc_pp_mark_once(pp, file_id);
                    }
                } else if (wasmicc_tok_is_ident_str(dir, "error") || wasmicc_tok_is_ident_str(dir, "warning")) {
                    if (pp->diags != NULL) {
                        int is_warn = wasmicc_tok_is_ident_str(dir, "warning");
                        char ebuf[256];
                        const char *prefix = is_warn ? "#warning: " : "#error directive: ";
                        size_t plen = strlen(prefix);
                        size_t pos = plen, k;
                        memcpy(ebuf, prefix, plen);
                        for (k = 0u; k < rest_count && pos + 2u < sizeof(ebuf); ++k) {
                            size_t tl = rest[k].text_len;
                            if (k > 0u && pos + 1u < sizeof(ebuf)) ebuf[pos++] = ' ';
                            if (pos + tl >= sizeof(ebuf)) tl = sizeof(ebuf) - 1u - pos;
                            if (tl > 0u && rest[k].text != NULL) {
                                memcpy(ebuf + pos, rest[k].text, tl);
                                pos += tl;
                            }
                        }
                        ebuf[pos] = '\0';
                        wasmicc_diag_add(pp->diags, is_warn ? WASMICC_DIAG_WARNING : WASMICC_DIAG_ERROR, dir->span,
                            pos > plen ? ebuf : (is_warn ? "#warning" : "#error directive"), NULL);
                    }
                } else if (wasmicc_tok_is_ident_str(dir, "line")) {
                    wasmicc_tok_buf line_exp;
                    memset(&line_exp, 0, sizeof(line_exp));
                    line_exp.arena = pp->arena;
                    if (wasmicc_pp_expand_range(pp, rest, rest_count, &line_exp) &&
                        line_exp.count > 0u &&
                        line_exp.items[0].kind == WASMICC_TOK_INT_LIT) {
                        int32_t target = 0;
                        uint32_t k;
                        for (k = 0u; k < line_exp.items[0].text_len; ++k) {
                            char ch = line_exp.items[0].text[k];
                            if (ch < '0' || ch > '9') break;
                            target = target * 10 + (int32_t)(ch - '0');
                        }
                        if (target > 0) {
                            wasmicc_loc dir_loc = wasmicc_source_locate(pp->src, dir->span);
                            pp->line_bias = target - (int32_t)(dir_loc.line + 1u);
                        }
                        if (line_exp.count > 1u && line_exp.items[1].kind == WASMICC_TOK_STR_LIT &&
                            line_exp.items[1].text_len >= 2u) {
                            /* #line N "name": later __FILE__ in this file spells name. */
                            pp->file_override = wasmicc_arena_strndup(
                                pp->arena, line_exp.items[1].text + 1, line_exp.items[1].text_len - 2u);
                            pp->file_override_fid = dir->span.file_id;
                        }
                    }
                }
                /* unknown pragmas ignored for now. */
            }
            continue;
        }

        /* Non-directive tokens: collect until next BOL directive or EOF. */
        {
            size_t chunk_start = i;
            while (i < count && toks[i].kind != WASMICC_TOK_EOF) {
                if ((toks[i].flags & WASMICC_TOK_BOL) && wasmicc_tok_is_punct(&toks[i], "#")) {
                    break;
                }
                i++;
            }
            if (wasmicc_pp_is_active(pp) && i > chunk_start) {
                wasmicc_pp_expand_range(pp, &toks[chunk_start], i - chunk_start, out);
            }
        }
    }

    pp->include_depth--;
    return 1;
}

static void wasmicc_pp_classify_keywords(wasmicc_pp *pp, wasmicc_tok_buf *out)
{
    size_t i;
    size_t k;
    if (pp->opts.tables == NULL || pp->opts.tables->keywords == NULL) {
        return;
    }
    for (i = 0u; i < out->count; ++i) {
        wasmicc_tok *t = &out->items[i];
        if (t->kind != WASMICC_TOK_IDENT) {
            continue;
        }
        for (k = 0u; k < pp->opts.tables->keyword_count; ++k) {
            const wasmicc_kw_entry *kw = &pp->opts.tables->keywords[k];
            size_t kwlen = strlen(kw->text);
            if (t->text_len == kwlen && memcmp(t->text, kw->text, kwlen) == 0) {
                t->kind = WASMICC_TOK_KEYWORD;
                t->subkind = kw->id;
                break;
            }
        }
    }
}

int wasmicc_pp_process_file(
    wasmicc_pp *pp,
    wasmicc_file_id file_id,
    wasmicc_tok **out_tokens,
    size_t *out_count
)
{
    wasmicc_tok_buf out;
    wasmicc_tok eof_tok;
    int ok;

    if (pp == NULL || out_tokens == NULL || out_count == NULL) {
        return 0;
    }

    out.arena = pp->arena;
    out.items = NULL;
    out.count = 0u;
    out.cap = 0u;

    ok = 1;
    if (pp->prelude_file != WASMICC_FILE_INVALID) {
        ok = wasmicc_pp_process_file_internal(pp, pp->prelude_file, &out);
    }
    ok = wasmicc_pp_process_file_internal(pp, file_id, &out) && ok;
    wasmicc_pp_classify_keywords(pp, &out);

    memset(&eof_tok, 0, sizeof(eof_tok));
    eof_tok.kind = WASMICC_TOK_EOF;
    eof_tok.span.file_id = file_id;
    eof_tok.text = "";
    eof_tok.text_len = 0u;
    wasmicc_tok_buf_push(&out, &eof_tok);

    *out_tokens = out.items;
    *out_count = out.count;
    return ok && (pp->diags == NULL || wasmicc_diag_error_count(pp->diags) == 0u);
}

void wasmicc_pp_dump(
    const wasmicc_tok *tokens,
    size_t count,
    wasmicc_write_fn write_fn,
    void *user_data
)
{
    size_t i;
    int first = 1;

    if (tokens == NULL || write_fn == NULL) {
        return;
    }
    for (i = 0u; i < count; ++i) {
        const wasmicc_tok *t = &tokens[i];
        if (t->kind == WASMICC_TOK_EOF) {
            break;
        }
        if (!first && (t->flags & WASMICC_TOK_BOL)) {
            write_fn(user_data, 0, "\n", 1u);
        } else if (!first && (t->flags & WASMICC_TOK_SPACE)) {
            write_fn(user_data, 0, " ", 1u);
        }
        if (t->text != NULL && t->text_len > 0u) {
            write_fn(user_data, 0, t->text, t->text_len);
        }
        first = 0;
    }
    if (!first) {
        write_fn(user_data, 0, "\n", 1u);
    }
}

void wasmicc_pp_dump_macros(const wasmicc_pp *pp, wasmicc_write_fn write_fn, void *user_data)
{
    size_t i, k;
    if (pp == NULL || write_fn == NULL) {
        return;
    }
    for (i = 0u; i < pp->macro_count; ++i) {
        const wasmicc_macro *m = &pp->macros[i];
        if (!m->defined || m->name == NULL) continue;
        write_fn(user_data, 0, "#define ", 8u);
        write_fn(user_data, 0, m->name, strlen(m->name));
        if (m->is_func) {
            write_fn(user_data, 0, "(", 1u);
            for (k = 0u; k < m->param_count; ++k) {
                if (k > 0u) write_fn(user_data, 0, ",", 1u);
                write_fn(user_data, 0, m->params[k], strlen(m->params[k]));
            }
            if (m->is_variadic) {
                write_fn(user_data, 0, m->param_count > 0u ? ",..." : "...", m->param_count > 0u ? 4u : 3u);
            }
            write_fn(user_data, 0, ")", 1u);
        }
        for (k = 0u; k < m->body_count; ++k) {
            const wasmicc_tok *t = &m->body[k];
            if (k == 0u || (t->flags & WASMICC_TOK_SPACE)) write_fn(user_data, 0, " ", 1u);
            if (t->text != NULL && t->text_len > 0u) write_fn(user_data, 0, t->text, t->text_len);
        }
        write_fn(user_data, 0, "\n", 1u);
    }
}

void wasmicc_pp_set_prelude(wasmicc_pp *pp, const char *text)
{
    if (pp == NULL || text == NULL || text[0] == '\0') {
        return;
    }
    pp->prelude_file = wasmicc_source_add_buffer(pp->src, "<command line>", text, strlen(text));
}
