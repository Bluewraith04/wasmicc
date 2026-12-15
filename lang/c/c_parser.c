#include "c_parser.h"
#include "c_lex_tables.h"

#include <stdlib.h>
#include <string.h>

typedef struct wasmicc_c_sym_node {
    wasmicc_c_sym *sym;
    struct wasmicc_c_sym_node *next;
} wasmicc_c_sym_node;

typedef struct wasmicc_c_tag_node {
    const char *name;
    wasmicc_c_type *type;
    struct wasmicc_c_tag_node *next;
} wasmicc_c_tag_node;

typedef struct wasmicc_c_scope {
    wasmicc_c_sym_node *syms;
    wasmicc_c_tag_node *tags;
    struct wasmicc_c_scope *parent;
} wasmicc_c_scope;

typedef struct wasmicc_c_attrs {
    const char *export_name;
    const char *import_module;
    const char *import_name;
} wasmicc_c_attrs;

typedef struct wasmicc_c_parser {
    wasmicc_arena *arena;
    wasmicc_diag_list *diags;
    const wasmicc_tok *tokens;
    size_t count;
    size_t pos;
    wasmicc_c_scope *scope;
    const wasmicc_c_type *cur_ret_type;
    const char *cur_func_name;
    uint32_t next_local_idx;
    int loop_depth;
    int break_depth;
    int c23_keywords;
    int cur_is_constexpr;
    int cur_is_noreturn;
    uint32_t cur_explicit_align;
    size_t last_error_pos;
    int has_last_error;
    int param_depth;  /* > 0 while parsing a parameter list */
    int suffix_depth; /* > 0 while parsing inner array dimensions */
    int last_spec_const; /* last specifier list contained 'const' */
    int last_spec_auto;  /* C23 auto with no type specifier */
} wasmicc_c_parser;

/* ---------- Token helpers ---------- */

static const wasmicc_tok *peek(const wasmicc_c_parser *p)
{
    if (p->pos >= p->count) {
        return &p->tokens[p->count - 1u];
    }
    return &p->tokens[p->pos];
}

static const wasmicc_tok *peek_at(const wasmicc_c_parser *p, size_t offset)
{
    if (p->pos + offset >= p->count) {
        return &p->tokens[p->count - 1u];
    }
    return &p->tokens[p->pos + offset];
}

static const wasmicc_tok *advance(wasmicc_c_parser *p)
{
    const wasmicc_tok *t = peek(p);
    if (t->kind != WASMICC_TOK_EOF) {
        p->pos++;
    }
    return t;
}

static int at_eof(const wasmicc_c_parser *p)
{
    return peek(p)->kind == WASMICC_TOK_EOF;
}

static int at_kw(const wasmicc_c_parser *p, uint16_t kw)
{
    const wasmicc_tok *t = peek(p);
    return t->kind == WASMICC_TOK_KEYWORD && t->subkind == kw;
}

static int at_punct(const wasmicc_c_parser *p, uint16_t punct)
{
    const wasmicc_tok *t = peek(p);
    return t->kind == WASMICC_TOK_PUNCT && t->subkind == punct;
}

static int match_kw(wasmicc_c_parser *p, uint16_t kw)
{
    if (at_kw(p, kw)) {
        advance(p);
        return 1;
    }
    return 0;
}

static int match_punct(wasmicc_c_parser *p, uint16_t punct)
{
    if (at_punct(p, punct)) {
        advance(p);
        return 1;
    }
    return 0;
}

static void error_at(wasmicc_c_parser *p, wasmicc_span span, const char *msg, const char *fix)
{
    if (p->diags != NULL) {
        wasmicc_diag_add(p->diags, WASMICC_DIAG_ERROR, span, msg, fix);
    }
    p->last_error_pos = p->pos;
    p->has_last_error = 1;
}

static void error_at_tok(wasmicc_c_parser *p, const wasmicc_tok *tok, const char *msg, const char *fix)
{
    wasmicc_span sp = tok != NULL ? tok->span : peek(p)->span;
    if (p->diags != NULL) {
        if (wasmicc_diag_add(p->diags, WASMICC_DIAG_ERROR, sp, msg, fix) &&
            tok != NULL && (tok->flags & WASMICC_TOK_FROM_MACRO)) {
            wasmicc_diag_add(
                p->diags,
                WASMICC_DIAG_NOTE,
                tok->macro_def_span,
                "expanded from macro defined here",
                NULL
            );
        }
    }
    p->last_error_pos = p->pos;
    p->has_last_error = 1;
}

static int expect_punct(wasmicc_c_parser *p, uint16_t punct, const char *msg, const char *fix)
{
    const wasmicc_tok *cur;
    if (match_punct(p, punct)) {
        return 1;
    }
    if (p->has_last_error && p->last_error_pos == p->pos) {
        return 0;
    }
    cur = peek(p);
    if ((punct == WASMICC_CPUNCT_SEMI || punct == WASMICC_CPUNCT_RPAREN ||
         punct == WASMICC_CPUNCT_RBRACKET || punct == WASMICC_CPUNCT_RBRACE) &&
        p->pos > 0u) {
        const wasmicc_tok *prev = &p->tokens[p->pos - 1u];
        wasmicc_span sp = prev->span;
        sp.offset = prev->span.offset + prev->span.length;
        sp.length = 1u;
        error_at(p, sp, msg, fix);
        if ((prev->flags & WASMICC_TOK_FROM_MACRO) && p->diags != NULL) {
            wasmicc_diag_add(
                p->diags,
                WASMICC_DIAG_NOTE,
                prev->macro_def_span,
                "expanded from macro defined here",
                NULL
            );
        }
        return 0;
    }
    error_at_tok(p, cur, msg, fix);
    return 0;
}

static void sync_to_stmt_end(wasmicc_c_parser *p)
{
    int brace_depth = 0;
    while (!at_eof(p)) {
        if (at_punct(p, WASMICC_CPUNCT_LBRACE)) {
            brace_depth++;
            advance(p);
            continue;
        }
        if (at_punct(p, WASMICC_CPUNCT_RBRACE)) {
            if (brace_depth == 0) {
                break;
            }
            brace_depth--;
            advance(p);
            if (brace_depth == 0) {
                break;
            }
            continue;
        }
        if (brace_depth == 0 && at_punct(p, WASMICC_CPUNCT_SEMI)) {
            advance(p);
            break;
        }
        advance(p);
    }
}

/* ---------- Scope helpers ---------- */

static void push_scope(wasmicc_c_parser *p)
{
    wasmicc_c_scope *s = (wasmicc_c_scope *)wasmicc_arena_calloc(p->arena, 1u, sizeof(wasmicc_c_scope));
    if (s != NULL) {
        s->parent = p->scope;
        p->scope = s;
    }
}

static void pop_scope(wasmicc_c_parser *p)
{
    if (p->scope != NULL && p->scope->parent != NULL) {
        p->scope = p->scope->parent;
    }
}

static wasmicc_c_sym *lookup_sym(const wasmicc_c_parser *p, const char *name)
{
    wasmicc_c_scope *s;
    if (name == NULL) {
        return NULL;
    }
    for (s = p->scope; s != NULL; s = s->parent) {
        wasmicc_c_sym_node *n;
        for (n = s->syms; n != NULL; n = n->next) {
            if (n->sym != NULL && n->sym->name != NULL && strcmp(n->sym->name, name) == 0) {
                return n->sym;
            }
        }
    }
    return NULL;
}

/* Edit distance between a and b (a swap of two neighbours counts as one edit), or limit + 1 if larger. */
static size_t name_distance(const char *a, const char *b, size_t limit)
{
    size_t la = strlen(a), lb = strlen(b), i, j;
    size_t rows[3][33];
    if (la > 32u || lb > 32u) return limit + 1u;
    if ((la > lb ? la - lb : lb - la) > limit) return limit + 1u;
    for (j = 0u; j <= lb; ++j) rows[0][j] = j;
    for (i = 1u; i <= la; ++i) {
        size_t *cur = rows[i % 3u], *prev = rows[(i - 1u) % 3u], *prev2 = rows[(i + 1u) % 3u];
        size_t best;
        cur[0] = i;
        best = i;
        for (j = 1u; j <= lb; ++j) {
            size_t v = prev[j - 1u] + (a[i - 1u] == b[j - 1u] ? 0u : 1u);
            if (prev[j] + 1u < v) v = prev[j] + 1u;
            if (cur[j - 1u] + 1u < v) v = cur[j - 1u] + 1u;
            if (i > 1u && j > 1u && a[i - 1u] == b[j - 2u] && a[i - 2u] == b[j - 1u] && prev2[j - 2u] + 1u < v) {
                v = prev2[j - 2u] + 1u;
            }
            cur[j] = v;
            if (v < best) best = v;
        }
        if (best > limit) return limit + 1u;
    }
    return rows[la % 3u][lb];
}

/* The visible name closest to name (at most 2 edits, fewer for short names), or NULL. */
static const char *similar_sym_name(const wasmicc_c_parser *p, const char *name)
{
    const wasmicc_c_scope *s;
    const char *best = NULL;
    size_t len = strlen(name);
    size_t limit = len <= 2u ? 0u : len <= 5u ? 1u : 2u;
    size_t best_d = limit + 1u;
    if (limit == 0u) return NULL;
    for (s = p->scope; s != NULL; s = s->parent) {
        const wasmicc_c_sym_node *n;
        for (n = s->syms; n != NULL; n = n->next) {
            size_t d;
            if (n->sym == NULL || n->sym->name == NULL || n->sym->name[0] == '_') continue;
            d = name_distance(name, n->sym->name, limit);
            if (d < best_d) {
                best_d = d;
                best = n->sym->name;
            }
        }
    }
    return best;
}

/* The standard header that declares a common library name, or NULL. */
static const char *header_for_name(const char *name)
{
    static const char *const table[][2] = {
        { "printf", "stdio.h" }, { "puts", "stdio.h" }, { "putchar", "stdio.h" }, { "scanf", "stdio.h" },
        { "fprintf", "stdio.h" }, { "sprintf", "stdio.h" }, { "snprintf", "stdio.h" }, { "sscanf", "stdio.h" },
        { "fgets", "stdio.h" }, { "fputs", "stdio.h" }, { "getchar", "stdio.h" }, { "fopen", "stdio.h" },
        { "fclose", "stdio.h" }, { "fread", "stdio.h" }, { "fwrite", "stdio.h" }, { "stdin", "stdio.h" },
        { "stdout", "stdio.h" }, { "stderr", "stdio.h" }, { "EOF", "stdio.h" }, { "FILE", "stdio.h" },
        { "malloc", "stdlib.h" }, { "calloc", "stdlib.h" }, { "realloc", "stdlib.h" }, { "free", "stdlib.h" },
        { "exit", "stdlib.h" }, { "atoi", "stdlib.h" }, { "strtol", "stdlib.h" }, { "strtod", "stdlib.h" },
        { "rand", "stdlib.h" }, { "srand", "stdlib.h" }, { "qsort", "stdlib.h" }, { "abs", "stdlib.h" },
        { "EXIT_SUCCESS", "stdlib.h" }, { "EXIT_FAILURE", "stdlib.h" },
        { "strlen", "string.h" }, { "strcpy", "string.h" }, { "strncpy", "string.h" }, { "strcmp", "string.h" },
        { "strncmp", "string.h" }, { "strcat", "string.h" }, { "strchr", "string.h" }, { "strstr", "string.h" },
        { "memcpy", "string.h" }, { "memset", "string.h" }, { "memmove", "string.h" }, { "memcmp", "string.h" },
        { "sqrt", "math.h" }, { "pow", "math.h" }, { "sin", "math.h" }, { "cos", "math.h" }, { "tan", "math.h" },
        { "fabs", "math.h" }, { "floor", "math.h" }, { "ceil", "math.h" }, { "round", "math.h" },
        { "exp", "math.h" }, { "log", "math.h" }, { "M_PI", "math.h" },
        { "isdigit", "ctype.h" }, { "isalpha", "ctype.h" }, { "isspace", "ctype.h" }, { "toupper", "ctype.h" },
        { "tolower", "ctype.h" }, { "assert", "assert.h" }, { "time", "time.h" }, { "clock", "time.h" },
        { "bool", "stdbool.h" }, { "true", "stdbool.h" }, { "false", "stdbool.h" }, { "NULL", "stddef.h" },
        { "size_t", "stddef.h" }, { "INT_MAX", "limits.h" }, { "INT_MIN", "limits.h" },
    };
    size_t i;
    for (i = 0u; i < sizeof(table) / sizeof(table[0]); ++i) {
        if (strcmp(table[i][0], name) == 0) return table[i][1];
    }
    return NULL;
}

/* Appends src to the fixed buffer dst (cap bytes); always NUL-terminated. */
static void buf_append(char *dst, size_t cap, const char *src)
{
    size_t len = strlen(dst), n = strlen(src);
    if (len + 1u >= cap) return;
    if (n > cap - 1u - len) n = cap - 1u - len;
    memcpy(dst + len, src, n);
    dst[len + n] = '\0';
}

/* Reports an undeclared identifier by name, with a likely fix when there is one. */
static void error_undeclared(wasmicc_c_parser *p, const wasmicc_tok *t)
{
    char msg[160] = "use of undeclared identifier '";
    char fix[160] = "";
    const char *hdr = header_for_name(t->text);
    const char *near = hdr == NULL ? similar_sym_name(p, t->text) : NULL;
    buf_append(msg, sizeof msg, t->text);
    buf_append(msg, sizeof msg, "'");
    if (hdr != NULL) {
        buf_append(fix, sizeof fix, "#include <");
        buf_append(fix, sizeof fix, hdr);
        buf_append(fix, sizeof fix, "> declares it");
    } else if (near != NULL) {
        buf_append(fix, sizeof fix, "did you mean '");
        buf_append(fix, sizeof fix, near);
        buf_append(fix, sizeof fix, "'?");
    }
    error_at_tok(p, t, msg, fix[0] ? fix : NULL);
}

static wasmicc_c_sym *lookup_sym_local(const wasmicc_c_parser *p, const char *name)
{
    wasmicc_c_sym_node *n;
    if (p->scope == NULL || name == NULL) {
        return NULL;
    }
    for (n = p->scope->syms; n != NULL; n = n->next) {
        if (n->sym != NULL && n->sym->name != NULL && strcmp(n->sym->name, name) == 0) {
            return n->sym;
        }
    }
    return NULL;
}

static wasmicc_c_sym *insert_sym(
    wasmicc_c_parser *p,
    const char *name,
    const wasmicc_c_type *type,
    wasmicc_c_sym_kind kind,
    int is_static,
    int is_extern,
    wasmicc_span span
)
{
    wasmicc_c_sym *sym = (wasmicc_c_sym *)wasmicc_arena_calloc(p->arena, 1u, sizeof(wasmicc_c_sym));
    wasmicc_c_sym_node *node = (wasmicc_c_sym_node *)wasmicc_arena_alloc(p->arena, sizeof(wasmicc_c_sym_node));
    if (sym == NULL || node == NULL) {
        return NULL;
    }
    sym->name = name;
    sym->type = type;
    sym->kind = kind;
    sym->is_static = is_static;
    sym->is_extern = is_extern;
    sym->span = span;
    if (kind == WASMICC_CSYM_LOCAL || kind == WASMICC_CSYM_PARAM) {
        sym->local_index = p->next_local_idx++;
    }
    node->sym = sym;
    node->next = p->scope->syms;
    p->scope->syms = node;
    return sym;
}

static wasmicc_c_type *lookup_tag_local(const wasmicc_c_parser *p, const char *name)
{
    wasmicc_c_tag_node *n;
    if (p->scope == NULL || name == NULL) {
        return NULL;
    }
    for (n = p->scope->tags; n != NULL; n = n->next) {
        if (n->name != NULL && strcmp(n->name, name) == 0) {
            return n->type;
        }
    }
    return NULL;
}

static wasmicc_c_type *lookup_tag(const wasmicc_c_parser *p, const char *name)
{
    wasmicc_c_scope *s;
    if (name == NULL) {
        return NULL;
    }
    for (s = p->scope; s != NULL; s = s->parent) {
        wasmicc_c_tag_node *n;
        for (n = s->tags; n != NULL; n = n->next) {
            if (n->name != NULL && strcmp(n->name, name) == 0) {
                return n->type;
            }
        }
    }
    return NULL;
}

static void insert_tag(wasmicc_c_parser *p, const char *name, wasmicc_c_type *ty)
{
    wasmicc_c_tag_node *n = (wasmicc_c_tag_node *)wasmicc_arena_alloc(p->arena, sizeof(wasmicc_c_tag_node));
    if (n == NULL) {
        return;
    }
    n->name = name;
    n->type = ty;
    n->next = p->scope->tags;
    p->scope->tags = n;
}

/* ---------- Forward declarations ---------- */

static const wasmicc_c_type *parse_type_specifiers(
    wasmicc_c_parser *p,
    int *out_is_static,
    int *out_is_extern,
    int *out_is_typedef
);
static const wasmicc_c_type *parse_declarator(
    wasmicc_c_parser *p,
    const wasmicc_c_type *base,
    const char **out_name,
    wasmicc_span *out_span,
    wasmicc_c_sym ***out_params,
    size_t *out_param_count
);
static const wasmicc_c_type *parse_declarator_vla(
    wasmicc_c_parser *p,
    const wasmicc_c_type *base,
    const char **out_name,
    wasmicc_span *out_span,
    wasmicc_c_sym ***out_params,
    size_t *out_param_count,
    wasmicc_c_expr **out_vla
);
static wasmicc_c_expr *parse_initializer(wasmicc_c_parser *p, const wasmicc_c_type **inout_ty);
static const wasmicc_c_type *parse_typename(wasmicc_c_parser *p);
static wasmicc_c_expr *parse_expr(wasmicc_c_parser *p);
static wasmicc_c_expr *parse_assign(wasmicc_c_parser *p);
static wasmicc_c_stmt *parse_stmt(wasmicc_c_parser *p);

static int at_cxx_attr(const wasmicc_c_parser *p)
{
    return at_punct(p, WASMICC_CPUNCT_LBRACKET) &&
           peek_at(p, 1u)->kind == WASMICC_TOK_PUNCT &&
           peek_at(p, 1u)->subkind == WASMICC_CPUNCT_LBRACKET;
}

static void parse_static_assert(wasmicc_c_parser *p);

static int is_type_start(const wasmicc_c_parser *p)
{
    const wasmicc_tok *t = peek(p);
    if (at_cxx_attr(p)) {
        return 1;
    }
    if (t->kind == WASMICC_TOK_KEYWORD) {
        switch (t->subkind) {
        case WASMICC_CKW_VOID:
        case WASMICC_CKW_CHAR:
        case WASMICC_CKW_SHORT:
        case WASMICC_CKW_INT:
        case WASMICC_CKW_LONG:
        case WASMICC_CKW_FLOAT:
        case WASMICC_CKW_DOUBLE:
        case WASMICC_CKW_SIGNED:
        case WASMICC_CKW_UNSIGNED:
        case WASMICC_CKW_BOOL_KW:
        case WASMICC_CKW_C23_BOOL:
        case WASMICC_CKW_STRUCT:
        case WASMICC_CKW_UNION:
        case WASMICC_CKW_ENUM:
        case WASMICC_CKW_CONST:
        case WASMICC_CKW_VOLATILE:
        case WASMICC_CKW_RESTRICT:
        case WASMICC_CKW_STATIC:
        case WASMICC_CKW_EXTERN:
        case WASMICC_CKW_TYPEDEF:
        case WASMICC_CKW_INLINE:
        case WASMICC_CKW_AUTO:
        case WASMICC_CKW_REGISTER:
        case WASMICC_CKW_ALIGNAS:
        case WASMICC_CKW_C23_ALIGNAS:
        case WASMICC_CKW_NORETURN:
        case WASMICC_CKW_ATOMIC:
        case WASMICC_CKW_COMPLEX:
        case WASMICC_CKW_THREAD_LOCAL:
        case WASMICC_CKW_C23_CONSTEXPR:
        case WASMICC_CKW_C23_TYPEOF:
        case WASMICC_CKW_C23_TYPEOF_UNQUAL:
            return 1;
        default:
            return 0;
        }
    }
    if (t->kind == WASMICC_TOK_IDENT) {
        wasmicc_c_sym *sym = lookup_sym(p, t->text);
        return sym != NULL && sym->kind == WASMICC_CSYM_TYPEDEF;
    }
    return 0;
}

/* ---------- __attribute__((...)) and [[...]] parsing ---------- */

static char *unquote_str(wasmicc_arena *arena, const wasmicc_tok *t)
{
    if (t == NULL || t->kind != WASMICC_TOK_STR_LIT || t->text_len < 2u) {
        return NULL;
    }
    return wasmicc_arena_strndup(arena, t->text + 1u, t->text_len - 2u);
}

static void parse_attributes(wasmicc_c_parser *p, wasmicc_c_attrs *attrs)
{
    for (;;) {
        if (peek(p)->kind == WASMICC_TOK_IDENT && strcmp(peek(p)->text, "__attribute__") == 0) {
            advance(p);
            if (!match_punct(p, WASMICC_CPUNCT_LPAREN)) {
                continue;
            }
            if (!match_punct(p, WASMICC_CPUNCT_LPAREN)) {
                continue;
            }
            while (!at_eof(p) && !at_punct(p, WASMICC_CPUNCT_RPAREN)) {
                const wasmicc_tok *attr_name = advance(p);
                if (match_punct(p, WASMICC_CPUNCT_LPAREN)) {
                    const wasmicc_tok *arg = peek(p);
                    if (attrs != NULL && attr_name->kind == WASMICC_TOK_IDENT && arg->kind == WASMICC_TOK_STR_LIT) {
                        if (strcmp(attr_name->text, "export_name") == 0) {
                            attrs->export_name = unquote_str(p->arena, arg);
                        } else if (strcmp(attr_name->text, "import_module") == 0) {
                            attrs->import_module = unquote_str(p->arena, arg);
                        } else if (strcmp(attr_name->text, "import_name") == 0) {
                            attrs->import_name = unquote_str(p->arena, arg);
                        }
                    }
                    while (!at_eof(p) && !at_punct(p, WASMICC_CPUNCT_RPAREN)) {
                        advance(p);
                    }
                    match_punct(p, WASMICC_CPUNCT_RPAREN);
                }
                match_punct(p, WASMICC_CPUNCT_COMMA);
            }
            match_punct(p, WASMICC_CPUNCT_RPAREN);
            match_punct(p, WASMICC_CPUNCT_RPAREN);
            continue;
        }
        if (at_cxx_attr(p)) {
            int depth = 0;
            advance(p); /* '[' */
            advance(p); /* '[' */
            while (!at_eof(p)) {
                if (at_punct(p, WASMICC_CPUNCT_LPAREN)) {
                    depth++;
                } else if (at_punct(p, WASMICC_CPUNCT_RPAREN)) {
                    if (depth > 0) depth--;
                } else if (depth == 0 && at_punct(p, WASMICC_CPUNCT_RBRACKET) &&
                           peek_at(p, 1u)->kind == WASMICC_TOK_PUNCT &&
                           peek_at(p, 1u)->subkind == WASMICC_CPUNCT_RBRACKET) {
                    advance(p);
                    advance(p);
                    break;
                }
                if (peek(p)->kind == WASMICC_TOK_IDENT &&
                    (strcmp(peek(p)->text, "noreturn") == 0 ||
                     strcmp(peek(p)->text, "_Noreturn") == 0)) {
                    p->cur_is_noreturn = 1;
                }
                advance(p);
            }
            continue;
        }
        break;
    }
}

/* ---------- Constant integer folding for array bounds ---------- */

static int eval_const_expr(const wasmicc_c_expr *e, int64_t *out)
{
    int64_t l, r;
    if (e == NULL) {
        return 0;
    }
    switch (e->kind) {
    case WASMICC_CEXPR_INT_LIT:
        *out = e->as.int_lit.val;
        return 1;
    case WASMICC_CEXPR_SIZEOF_TYPE:
        *out = e->as.sizeof_op.target_type != NULL ? (int64_t)e->as.sizeof_op.target_type->size : 0;
        return 1;
    case WASMICC_CEXPR_SIZEOF_EXPR:
        *out = (e->as.sizeof_op.expr != NULL && e->as.sizeof_op.expr->type != NULL)
            ? (int64_t)e->as.sizeof_op.expr->type->size : 0;
        return 1;
    case WASMICC_CEXPR_UNARY:
        if (!eval_const_expr(e->as.unary.operand, &l)) {
            return 0;
        }
        if (e->as.unary.op == WASMICC_CUNOP_POS) { *out = l; return 1; }
        if (e->as.unary.op == WASMICC_CUNOP_NEG) { *out = -l; return 1; }
        if (e->as.unary.op == WASMICC_CUNOP_NOT) { *out = !l; return 1; }
        if (e->as.unary.op == WASMICC_CUNOP_BITNOT) { *out = ~l; return 1; }
        return 0;
    case WASMICC_CEXPR_CAST:
        return eval_const_expr(e->as.cast.expr, out);
    case WASMICC_CEXPR_TERNARY: {
        int64_t cond = 0;
        if (!eval_const_expr(e->as.ternary.cond, &cond)) {
            return 0;
        }
        return eval_const_expr(cond ? e->as.ternary.then_expr : e->as.ternary.else_expr, out);
    }
    case WASMICC_CEXPR_BINARY:
        if (!eval_const_expr(e->as.binary.lhs, &l) || !eval_const_expr(e->as.binary.rhs, &r)) {
            return 0;
        }
        switch (e->as.binary.op) {
        case WASMICC_CBIN_ADD: *out = l + r; return 1;
        case WASMICC_CBIN_SUB: *out = l - r; return 1;
        case WASMICC_CBIN_MUL: *out = l * r; return 1;
        case WASMICC_CBIN_DIV: *out = r != 0 ? l / r : 0; return 1;
        case WASMICC_CBIN_MOD: *out = r != 0 ? l % r : 0; return 1;
        case WASMICC_CBIN_SHL: *out = l << r; return 1;
        case WASMICC_CBIN_SHR: *out = l >> r; return 1;
        case WASMICC_CBIN_LT:  *out = l < r; return 1;
        case WASMICC_CBIN_LE:  *out = l <= r; return 1;
        case WASMICC_CBIN_GT:  *out = l > r; return 1;
        case WASMICC_CBIN_GE:  *out = l >= r; return 1;
        case WASMICC_CBIN_EQ:  *out = l == r; return 1;
        case WASMICC_CBIN_NE:  *out = l != r; return 1;
        case WASMICC_CBIN_BITAND: *out = l & r; return 1;
        case WASMICC_CBIN_BITXOR: *out = l ^ r; return 1;
        case WASMICC_CBIN_BITOR:  *out = l | r; return 1;
        case WASMICC_CBIN_LOGAND: *out = (l != 0 && r != 0); return 1;
        case WASMICC_CBIN_LOGOR:  *out = (l != 0 || r != 0); return 1;
        default: return 0;
        }
    case WASMICC_CEXPR_IDENT:
        if (e->as.ident.sym != NULL && e->as.ident.sym->has_const_int) {
            *out = e->as.ident.sym->const_int_val;
            return 1;
        }
        return 0;
    default:
        return 0;
    }
}

static void parse_static_assert(wasmicc_c_parser *p)
{
    wasmicc_c_expr *ce;
    int64_t val = 0;
    expect_punct(p, WASMICC_CPUNCT_LPAREN, "expected '(' after 'static_assert'", "insert '('");
    ce = parse_assign(p);
    if (!eval_const_expr(ce, &val)) {
        error_at(p, ce->span, "static assertion expression is not an integer constant expression", NULL);
        val = 1;
    }
    if (match_punct(p, WASMICC_CPUNCT_COMMA)) {
        while (peek(p)->kind == WASMICC_TOK_STR_LIT) {
            advance(p);
        }
    }
    expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')' in static_assert", "insert ')'");
    expect_punct(p, WASMICC_CPUNCT_SEMI, "expected ';' after static_assert", "insert ';'");
    if (val == 0) {
        error_at(p, ce->span, "static assertion failed", NULL);
    }
}

/* ---------- Types & declarators ---------- */

static const wasmicc_c_type *parse_struct_or_union(wasmicc_c_parser *p, int is_union)
{
    const char *tag = NULL;
    wasmicc_c_type *ty = NULL;

    parse_attributes(p, NULL);
    if (peek(p)->kind == WASMICC_TOK_IDENT) {
        tag = advance(p)->text;
        ty = lookup_tag(p, tag);
    }

    if (match_punct(p, WASMICC_CPUNCT_LBRACE)) {
        wasmicc_c_field *fields = NULL;
        size_t fcount = 0u;
        size_t fcap = 0u;

        ty = (tag != NULL) ? lookup_tag_local(p, tag) : NULL;
        if (ty == NULL) {
            ty = is_union ? wasmicc_c_type_union(p->arena, tag) : wasmicc_c_type_struct(p->arena, tag);
            if (tag != NULL) {
                insert_tag(p, tag, ty);
            }
        }

        while (!at_eof(p) && !at_punct(p, WASMICC_CPUNCT_RBRACE)) {
            size_t before = p->pos;
            const wasmicc_c_type *base;
            uint32_t field_align;

            parse_attributes(p, NULL);
            if (match_kw(p, WASMICC_CKW_STATIC_ASSERT) || match_kw(p, WASMICC_CKW_C23_STATIC_ASSERT)) {
                parse_static_assert(p);
                if (p->pos == before && !at_eof(p) && !at_punct(p, WASMICC_CPUNCT_RBRACE)) {
                    advance(p);
                }
                continue;
            }
            base = parse_type_specifiers(p, NULL, NULL, NULL);
            field_align = p->cur_explicit_align;
            if (base == NULL) {
                advance(p);
                continue;
            }
            if (at_punct(p, WASMICC_CPUNCT_SEMI) &&
                (base->kind == WASMICC_CTYPE_STRUCT || base->kind == WASMICC_CTYPE_UNION)) {
                if (fcount == fcap) {
                    size_t nc = fcap == 0u ? 8u : fcap * 2u;
                    wasmicc_c_field *nf = (wasmicc_c_field *)wasmicc_arena_alloc(
                        p->arena, nc * sizeof(wasmicc_c_field));
                    if (nf != NULL) {
                        if (fcount > 0u) memcpy(nf, fields, fcount * sizeof(wasmicc_c_field));
                        fields = nf;
                        fcap = nc;
                    }
                }
                if (fields != NULL) {
                    memset(&fields[fcount], 0, sizeof(wasmicc_c_field));
                    fields[fcount].type = base;
                    fields[fcount].explicit_align = field_align;
                    fields[fcount].is_anon = 1;
                    fcount++;
                }
                advance(p); /* ';' */
                continue;
            }
            for (;;) {
                const char *fname = NULL;
                wasmicc_span fspan;
                const wasmicc_c_type *fty = parse_declarator(p, base, &fname, &fspan, NULL, NULL);
                if (fcount == fcap) {
                    size_t nc = fcap == 0u ? 8u : fcap * 2u;
                    wasmicc_c_field *nf = (wasmicc_c_field *)wasmicc_arena_alloc(
                        p->arena, nc * sizeof(wasmicc_c_field));
                    if (nf == NULL) {
                        break;
                    }
                    if (fcount > 0u) {
                        memcpy(nf, fields, fcount * sizeof(wasmicc_c_field));
                    }
                    fields = nf;
                    fcap = nc;
                }
                memset(&fields[fcount], 0, sizeof(wasmicc_c_field));
                fields[fcount].name = fname;
                fields[fcount].type = fty;
                fields[fcount].explicit_align = field_align;
                if (match_punct(p, WASMICC_CPUNCT_COLON)) {
                    wasmicc_c_expr *bw_expr = parse_assign(p);
                    int64_t bw = 0;
                    if (!eval_const_expr(bw_expr, &bw) || bw < 0 || bw > 64) {
                        error_at(p, bw_expr != NULL ? bw_expr->span : peek(p)->span, "invalid bitfield width", NULL);
                        bw = 1;
                    }
                    fields[fcount].is_bitfield = 1;
                    fields[fcount].bit_width = (uint8_t)bw;
                }
                fcount++;
                if (!match_punct(p, WASMICC_CPUNCT_COMMA)) {
                    break;
                }
                if (p->pos == before) {
                    break;
                }
            }
            expect_punct(p, WASMICC_CPUNCT_SEMI, "expected ';' after struct member", "insert ';'");
            if (p->pos == before && !at_eof(p) && !at_punct(p, WASMICC_CPUNCT_RBRACE)) {
                advance(p);
            }
        }
        expect_punct(p, WASMICC_CPUNCT_RBRACE, "expected '}'", "insert '}'");
        if (is_union) {
            wasmicc_c_type_layout_union_arena(p->arena, ty, fields, fcount);
        } else {
            wasmicc_c_type_layout_struct_arena(p->arena, ty, fields, fcount);
        }
        return ty;
    }

    if (ty == NULL) {
        ty = is_union ? wasmicc_c_type_union(p->arena, tag) : wasmicc_c_type_struct(p->arena, tag);
        if (tag != NULL) {
            insert_tag(p, tag, ty);
        }
    }
    return ty;
}

static const wasmicc_c_type *parse_type_specifiers(
    wasmicc_c_parser *p,
    int *out_is_static,
    int *out_is_extern,
    int *out_is_typedef
)
{
    int is_void = 0, is_bool = 0, is_char = 0, is_short = 0, is_int = 0;
    int long_count = 0, is_signed = 0, is_unsigned = 0, is_float = 0, is_double = 0;
    const wasmicc_c_type *user_ty = NULL;
    int saw_any = 0;
    int saw_auto = 0;

    if (out_is_static) *out_is_static = 0;
    if (out_is_extern) *out_is_extern = 0;
    if (out_is_typedef) *out_is_typedef = 0;
    p->cur_is_constexpr = 0;
    p->last_spec_const = 0;
    p->last_spec_auto = 0;
    p->cur_explicit_align = 0u;

    for (;;) {
        const wasmicc_tok *t;
        if (at_cxx_attr(p)) {
            parse_attributes(p, NULL);
            saw_any = 1;
            continue;
        }
        t = peek(p);
        if (t->kind == WASMICC_TOK_KEYWORD) {
            switch (t->subkind) {
            case WASMICC_CKW_STATIC:
                if (out_is_static) *out_is_static = 1;
                advance(p); saw_any = 1; continue;
            case WASMICC_CKW_EXTERN:
                if (out_is_extern) *out_is_extern = 1;
                advance(p); saw_any = 1; continue;
            case WASMICC_CKW_TYPEDEF:
                if (out_is_typedef) *out_is_typedef = 1;
                advance(p); saw_any = 1; continue;
            case WASMICC_CKW_C23_CONSTEXPR:
                p->cur_is_constexpr = 1;
                advance(p); saw_any = 1; continue;
            case WASMICC_CKW_NORETURN:
                p->cur_is_noreturn = 1;
                advance(p); saw_any = 1; continue;
            case WASMICC_CKW_CONST:
                p->last_spec_const = 1;
                advance(p); saw_any = 1; continue;
            case WASMICC_CKW_ATOMIC:
                /* Single-threaded target: _Atomic T and _Atomic(T) are plain T. */
                advance(p); saw_any = 1;
                if (at_punct(p, WASMICC_CPUNCT_LPAREN)) {
                    advance(p);
                    user_ty = parse_typename(p);
                    expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')' after '_Atomic('", "insert ')'");
                }
                continue;
            case WASMICC_CKW_THREAD_LOCAL:
                /* One thread: thread-local storage is ordinary static storage. */
                if (out_is_static) *out_is_static = 1;
                advance(p); saw_any = 1; continue;
            case WASMICC_CKW_VOLATILE:
            case WASMICC_CKW_RESTRICT:
            case WASMICC_CKW_INLINE:
            case WASMICC_CKW_REGISTER:
                advance(p); saw_any = 1; continue;
            case WASMICC_CKW_AUTO:
                saw_auto = 1;
                advance(p); saw_any = 1; continue;
            case WASMICC_CKW_ALIGNAS:
            case WASMICC_CKW_C23_ALIGNAS: {
                int saved_ce = p->cur_is_constexpr;
                uint32_t saved_al = p->cur_explicit_align;
                uint32_t al = 0u;
                advance(p);
                expect_punct(p, WASMICC_CPUNCT_LPAREN, "expected '(' after 'alignas'", "insert '('");
                if (is_type_start(p)) {
                    const wasmicc_c_type *aty = parse_typename(p);
                    al = aty != NULL ? aty->align : 1u;
                } else {
                    wasmicc_c_expr *ae = parse_assign(p);
                    int64_t av = 0;
                    if (!eval_const_expr(ae, &av) || av < 0) {
                        error_at(p, ae != NULL ? ae->span : peek(p)->span, "invalid alignment in 'alignas'", NULL);
                    } else {
                        al = (uint32_t)av;
                    }
                }
                expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')' after 'alignas'", "insert ')'");
                p->cur_is_constexpr = saved_ce;
                p->cur_explicit_align = al > saved_al ? al : saved_al;
                saw_any = 1;
                continue;
            }
            case WASMICC_CKW_C23_TYPEOF:
            case WASMICC_CKW_C23_TYPEOF_UNQUAL: {
                int saved_ce = p->cur_is_constexpr;
                uint32_t saved_al = p->cur_explicit_align;
                advance(p);
                expect_punct(p, WASMICC_CPUNCT_LPAREN, "expected '(' after 'typeof'", "insert '('");
                if (is_type_start(p)) {
                    user_ty = parse_typename(p);
                } else {
                    wasmicc_c_expr *te = parse_expr(p);
                    user_ty = te != NULL ? te->type : wasmicc_c_type_prim(WASMICC_CTYPE_INT);
                }
                expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')' after 'typeof'", "insert ')'");
                p->cur_is_constexpr = saved_ce;
                p->cur_explicit_align = saved_al;
                saw_any = 1;
                continue;
            }
            case WASMICC_CKW_VOID:
                is_void = 1; advance(p); saw_any = 1; continue;
            case WASMICC_CKW_BOOL_KW:
            case WASMICC_CKW_C23_BOOL:
                is_bool = 1; advance(p); saw_any = 1; continue;
            case WASMICC_CKW_CHAR:
                is_char = 1; advance(p); saw_any = 1; continue;
            case WASMICC_CKW_SHORT:
                is_short = 1; advance(p); saw_any = 1; continue;
            case WASMICC_CKW_INT:
                is_int = 1; advance(p); saw_any = 1; continue;
            case WASMICC_CKW_LONG:
                long_count++; advance(p); saw_any = 1; continue;
            case WASMICC_CKW_SIGNED:
                is_signed = 1; advance(p); saw_any = 1; continue;
            case WASMICC_CKW_UNSIGNED:
                is_unsigned = 1; advance(p); saw_any = 1; continue;
            case WASMICC_CKW_FLOAT:
                is_float = 1; advance(p); saw_any = 1; continue;
            case WASMICC_CKW_DOUBLE:
                is_double = 1; advance(p); saw_any = 1; continue;
            case WASMICC_CKW_STRUCT:
                advance(p);
                user_ty = parse_struct_or_union(p, 0);
                saw_any = 1;
                continue;
            case WASMICC_CKW_UNION:
                advance(p);
                user_ty = parse_struct_or_union(p, 1);
                saw_any = 1;
                continue;
            case WASMICC_CKW_ENUM: {
                int64_t next_val = 0;
                advance(p);
                if (peek(p)->kind == WASMICC_TOK_IDENT) {
                    advance(p);
                }
                if (match_punct(p, WASMICC_CPUNCT_LBRACE)) {
                    while (!at_eof(p) && !at_punct(p, WASMICC_CPUNCT_RBRACE)) {
                        const wasmicc_tok *ename = peek(p);
                        if (ename->kind == WASMICC_TOK_IDENT) {
                            wasmicc_c_sym *esym;
                            advance(p);
                            if (match_punct(p, WASMICC_CPUNCT_ASSIGN)) {
                                wasmicc_c_expr *ce = parse_assign(p);
                                int64_t v = 0;
                                if (eval_const_expr(ce, &v)) {
                                    next_val = v;
                                }
                            }
                            esym = insert_sym(
                                p,
                                ename->text,
                                wasmicc_c_type_prim(WASMICC_CTYPE_INT),
                                WASMICC_CSYM_ENUM_CONST,
                                0,
                                0,
                                ename->span
                            );
                            if (esym != NULL) {
                                esym->enum_val = next_val;
                            }
                            next_val++;
                        } else {
                            advance(p);
                        }
                        if (!match_punct(p, WASMICC_CPUNCT_COMMA)) {
                            break;
                        }
                    }
                    expect_punct(p, WASMICC_CPUNCT_RBRACE, "expected '}'", "insert '}'");
                }
                user_ty = wasmicc_c_type_prim(WASMICC_CTYPE_INT);
                saw_any = 1;
                continue;
            }
            case WASMICC_CKW_COMPLEX:
                error_at(p, t->span, "_Complex types are not supported", NULL);
                advance(p);
                saw_any = 1;
                continue;
            default:
                break;
            }
        } else if (t->kind == WASMICC_TOK_IDENT && user_ty == NULL &&
                   !is_void && !is_bool && !is_char && !is_short && !is_int &&
                   long_count == 0 && !is_signed && !is_unsigned && !is_float && !is_double) {
            wasmicc_c_sym *sym = lookup_sym(p, t->text);
            if (sym != NULL && sym->kind == WASMICC_CSYM_TYPEDEF) {
                user_ty = sym->type;
                advance(p);
                saw_any = 1;
                continue;
            }
        }
        break;
    }

    if (!saw_any) {
        return NULL;
    }
    if (saw_auto && user_ty == NULL && !is_void && !is_bool && !is_char && !is_short && !is_int &&
        long_count == 0 && !is_signed && !is_unsigned && !is_float && !is_double && p->c23_keywords) {
        p->last_spec_auto = 1; /* C23: type comes from the initializer */
    }
    if (user_ty != NULL) return user_ty;
    if (is_void) return wasmicc_c_type_prim(WASMICC_CTYPE_VOID);
    if (is_bool) return wasmicc_c_type_prim(WASMICC_CTYPE_BOOL);
    if (is_float) return wasmicc_c_type_prim(WASMICC_CTYPE_FLOAT);
    if (is_double) return wasmicc_c_type_prim(WASMICC_CTYPE_DOUBLE);
    if (is_char && is_signed && !is_unsigned) return wasmicc_c_type_schar();
    if (is_char) return wasmicc_c_type_prim(is_unsigned ? WASMICC_CTYPE_UCHAR : WASMICC_CTYPE_CHAR);
    if (is_short) return wasmicc_c_type_prim(is_unsigned ? WASMICC_CTYPE_USHORT : WASMICC_CTYPE_SHORT);
    if (long_count >= 2) return wasmicc_c_type_prim(is_unsigned ? WASMICC_CTYPE_ULLONG : WASMICC_CTYPE_LLONG);
    if (long_count == 1) return wasmicc_c_type_prim(is_unsigned ? WASMICC_CTYPE_ULONG : WASMICC_CTYPE_LONG);
    if (is_unsigned) return wasmicc_c_type_prim(WASMICC_CTYPE_UINT);
    (void)is_signed;
    (void)is_int;
    return wasmicc_c_type_prim(WASMICC_CTYPE_INT);
}

static const wasmicc_c_type *parse_type_suffix(
    wasmicc_c_parser *p,
    const wasmicc_c_type *base,
    wasmicc_c_sym ***out_params,
    size_t *out_param_count,
    wasmicc_c_expr **out_vla
)
{
    if (match_punct(p, WASMICC_CPUNCT_LBRACKET)) {
        uint32_t len = 0u;
        while (match_kw(p, WASMICC_CKW_STATIC) ||
               match_kw(p, WASMICC_CKW_CONST) ||
               match_kw(p, WASMICC_CKW_VOLATILE) ||
               match_kw(p, WASMICC_CKW_RESTRICT)) {
        }
        if (match_punct(p, WASMICC_CPUNCT_STAR)) {
            len = 0u;
        } else if (!at_punct(p, WASMICC_CPUNCT_RBRACKET)) {
            wasmicc_c_expr *sz_expr = parse_expr(p);
            int64_t val = 0;
            if (eval_const_expr(sz_expr, &val) && val >= 0) {
                len = (uint32_t)val;
            } else if (p->param_depth > 0 && p->suffix_depth == 0) {
                len = 0u; /* f(int n, int a[n]): the parameter becomes a plain pointer */
            } else if (out_vla != NULL && *out_vla == NULL && p->scope != NULL && p->scope->parent != NULL) {
                *out_vla = sz_expr;
            } else if (p->suffix_depth > 0 && p->scope != NULL && p->scope->parent != NULL) {
                error_at(p, sz_expr != NULL ? sz_expr->span : peek(p)->span,
                    "variable length array dimensions other than the first are not supported", NULL);
            } else {
                error_at(p, sz_expr != NULL ? sz_expr->span : peek(p)->span, "expected constant array size", NULL);
            }
        }
        expect_punct(p, WASMICC_CPUNCT_RBRACKET, "expected ']'", "insert ']'");
        p->suffix_depth++;
        base = parse_type_suffix(p, base, NULL, NULL, NULL);
        p->suffix_depth--;
        return wasmicc_c_type_array(p->arena, base, len);
    }

    if (match_punct(p, WASMICC_CPUNCT_LPAREN)) {
        const wasmicc_c_type **ptypes = NULL;
        wasmicc_c_sym **psyms = NULL;
        size_t pcount = 0u;
        size_t pcap = 0u;
        int is_variadic = 0;
        int saved_suffix = p->suffix_depth;

        /* Earlier parameters are visible in later ones (int n, int a[n]). */
        p->suffix_depth = 0;
        p->param_depth++;
        push_scope(p);
        if (at_kw(p, WASMICC_CKW_VOID) && peek_at(p, 1u)->kind == WASMICC_TOK_PUNCT &&
            peek_at(p, 1u)->subkind == WASMICC_CPUNCT_RPAREN) {
            advance(p);
        } else {
            while (!at_eof(p) && !at_punct(p, WASMICC_CPUNCT_RPAREN)) {
                size_t before = p->pos;
                if (match_punct(p, WASMICC_CPUNCT_ELLIPSIS)) {
                    is_variadic = 1;
                    break;
                }
                {
                    const wasmicc_c_type *pty;
                    const char *pname = NULL;
                    wasmicc_span pspan;
                    if (!is_type_start(p) && peek(p)->kind == WASMICC_TOK_IDENT) {
                        const wasmicc_tok *id = advance(p);
                        pname = id->text;
                        pspan = id->span;
                        pty = wasmicc_c_type_prim(WASMICC_CTYPE_INT);
                    } else {
                        const wasmicc_c_type *pbase = parse_type_specifiers(p, NULL, NULL, NULL);
                        pty = parse_declarator(p, pbase, &pname, &pspan, NULL, NULL);
                        if (pty != NULL && pty->kind == WASMICC_CTYPE_ARRAY) {
                            pty = wasmicc_c_type_ptr(p->arena, pty->elem);
                        }
                    }
                    if (pcount == pcap) {
                        size_t nc = pcap == 0u ? 8u : pcap * 2u;
                        const wasmicc_c_type **nt = (const wasmicc_c_type **)wasmicc_arena_alloc(
                            p->arena, nc * sizeof(const wasmicc_c_type *));
                        wasmicc_c_sym **ns = (wasmicc_c_sym **)wasmicc_arena_alloc(
                            p->arena, nc * sizeof(wasmicc_c_sym *));
                        if (nt == NULL || ns == NULL) {
                            break;
                        }
                        if (pcount > 0u) {
                            memcpy(nt, ptypes, pcount * sizeof(const wasmicc_c_type *));
                            memcpy(ns, psyms, pcount * sizeof(wasmicc_c_sym *));
                        }
                        ptypes = nt;
                        psyms = ns;
                        pcap = nc;
                    }
                    ptypes[pcount] = pty;
                    {
                        wasmicc_c_sym *ps = (wasmicc_c_sym *)wasmicc_arena_calloc(
                            p->arena, 1u, sizeof(wasmicc_c_sym));
                        if (ps != NULL) {
                            ps->name = pname;
                            ps->type = pty;
                            ps->kind = WASMICC_CSYM_PARAM;
                            ps->span = pspan;
                            if (pname != NULL) {
                                wasmicc_c_sym_node *pn = (wasmicc_c_sym_node *)wasmicc_arena_alloc(
                                    p->arena, sizeof(wasmicc_c_sym_node));
                                if (pn != NULL) {
                                    pn->sym = ps;
                                    pn->next = p->scope->syms;
                                    p->scope->syms = pn;
                                }
                            }
                        }
                        psyms[pcount] = ps;
                    }
                    pcount++;
                }
                if (!match_punct(p, WASMICC_CPUNCT_COMMA)) {
                    break;
                }
                if (p->pos == before) {
                    break;
                }
            }
        }
        pop_scope(p);
        p->param_depth--;
        p->suffix_depth = saved_suffix;
        expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')'", "insert ')'");
        if (out_params != NULL) *out_params = psyms;
        if (out_param_count != NULL) *out_param_count = pcount;
        return wasmicc_c_type_func(p->arena, base, ptypes, pcount, is_variadic);
    }

    return base;
}

static const wasmicc_c_type *parse_declarator_vla(
    wasmicc_c_parser *p,
    const wasmicc_c_type *base,
    const char **out_name,
    wasmicc_span *out_span,
    wasmicc_c_sym ***out_params,
    size_t *out_param_count,
    wasmicc_c_expr **out_vla
)
{
    int pointee_const = p->last_spec_const;
    while (match_punct(p, WASMICC_CPUNCT_STAR)) {
        wasmicc_c_type *pt = wasmicc_c_type_ptr(p->arena, base);
        if (pt != NULL) pt->pointee_const = pointee_const;
        pointee_const = 0;
        while (at_kw(p, WASMICC_CKW_CONST) || at_kw(p, WASMICC_CKW_VOLATILE) || at_kw(p, WASMICC_CKW_RESTRICT)) {
            if (at_kw(p, WASMICC_CKW_CONST)) pointee_const = 1;
            advance(p);
        }
        base = pt;
    }

    if (at_punct(p, WASMICC_CPUNCT_LPAREN) &&
        peek_at(p, 1u)->kind == WASMICC_TOK_PUNCT &&
        peek_at(p, 1u)->subkind == WASMICC_CPUNCT_STAR) {
        size_t ptr_count = 0u;
        size_t k;
        const wasmicc_c_type *outer;
        advance(p); /* '(' */
        while (match_punct(p, WASMICC_CPUNCT_STAR)) {
            while (match_kw(p, WASMICC_CKW_CONST) || match_kw(p, WASMICC_CKW_VOLATILE) || match_kw(p, WASMICC_CKW_RESTRICT)) {
            }
            ptr_count++;
        }
        if (peek(p)->kind == WASMICC_TOK_IDENT) {
            const wasmicc_tok *id = advance(p);
            if (out_name != NULL) *out_name = id->text;
            if (out_span != NULL) *out_span = id->span;
        } else if (out_span != NULL) {
            *out_span = peek(p)->span;
        }
        expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')'", "insert ')'");
        outer = parse_type_suffix(p, base, out_params, out_param_count, out_vla);
        for (k = 0u; k < ptr_count; ++k) {
            outer = wasmicc_c_type_ptr(p->arena, outer);
        }
        return outer;
    }

    if (peek(p)->kind == WASMICC_TOK_IDENT) {
        const wasmicc_tok *id = advance(p);
        if (out_name != NULL) *out_name = id->text;
        if (out_span != NULL) *out_span = id->span;
    } else if (out_span != NULL) {
        *out_span = peek(p)->span;
    }

    return parse_type_suffix(p, base, out_params, out_param_count, out_vla);
}

static const wasmicc_c_type *parse_declarator(
    wasmicc_c_parser *p,
    const wasmicc_c_type *base,
    const char **out_name,
    wasmicc_span *out_span,
    wasmicc_c_sym ***out_params,
    size_t *out_param_count
)
{
    return parse_declarator_vla(p, base, out_name, out_span, out_params, out_param_count, NULL);
}

static const wasmicc_c_type *parse_typename(wasmicc_c_parser *p)
{
    const wasmicc_c_type *base = parse_type_specifiers(p, NULL, NULL, NULL);
    return parse_declarator(p, base, NULL, NULL, NULL, NULL);
}

/* ---------- Expressions ---------- */

static wasmicc_c_expr *alloc_expr(wasmicc_c_parser *p, wasmicc_c_expr_kind kind, wasmicc_span span)
{
    wasmicc_c_expr *e = (wasmicc_c_expr *)wasmicc_arena_calloc(p->arena, 1u, sizeof(wasmicc_c_expr));
    if (e != NULL) {
        e->kind = kind;
        e->span = span;
    }
    return e;
}

static void mark_addr_taken(wasmicc_c_expr *e)
{
    if (e == NULL) {
        return;
    }
    if (e->kind == WASMICC_CEXPR_IDENT && e->as.ident.sym != NULL) {
        if (e->as.ident.sym->kind == WASMICC_CSYM_LOCAL || e->as.ident.sym->kind == WASMICC_CSYM_PARAM) {
            e->as.ident.sym->addr_taken = 1;
        }
    } else if (e->kind == WASMICC_CEXPR_MEMBER) {
        mark_addr_taken(e->as.member.base);
    }
}

static wasmicc_c_expr *decay_array(wasmicc_c_parser *p, wasmicc_c_expr *e)
{
    if (e != NULL && e->type != NULL && e->type->kind == WASMICC_CTYPE_ARRAY) {
        mark_addr_taken(e);
        e->type = wasmicc_c_type_ptr(p->arena, e->type->elem);
    }
    return e;
}

static int64_t parse_c_int_literal(const char *s, size_t len, const wasmicc_c_type **out_ty)
{
    uint64_t v = 0u;
    size_t i = 0u;
    int base = 10;
    int is_unsigned = 0;
    int long_count = 0;

    if (len >= 2u && s[0] == '0') {
        if (s[1] == 'x' || s[1] == 'X') { base = 16; i = 2u; }
        else if (s[1] == 'b' || s[1] == 'B') { base = 2; i = 2u; }
        else { base = 8; i = 1u; }
    }
    for (; i < len; ++i) {
        unsigned char c = (unsigned char)s[i];
        int d = -1;
        if (c == '\'') continue;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = 10 + (c - 'a');
        else if (c >= 'A' && c <= 'F') d = 10 + (c - 'A');
        else break;
        if (d >= base) break;
        v = v * (uint64_t)base + (uint64_t)d;
    }
    for (; i < len; ++i) {
        if (s[i] == 'u' || s[i] == 'U') is_unsigned = 1;
        else if (s[i] == 'l' || s[i] == 'L') long_count++;
    }
    if (out_ty != NULL) {
        /* C99 6.4.4.1: first type in the list that can represent the value (long is 32-bit). */
        static const wasmicc_c_type_kind order[6] = {
            WASMICC_CTYPE_INT, WASMICC_CTYPE_UINT, WASMICC_CTYPE_LONG,
            WASMICC_CTYPE_ULONG, WASMICC_CTYPE_LLONG, WASMICC_CTYPE_ULLONG
        };
        size_t k;
        size_t start = long_count >= 2 ? 4u : (long_count == 1 ? 2u : 0u);
        *out_ty = wasmicc_c_type_prim(WASMICC_CTYPE_ULLONG);
        for (k = start; k < 6u; ++k) {
            int uns = (k % 2u) == 1u;
            uint64_t maxv = (k >= 4u) ? (uns ? UINT64_MAX : (uint64_t)INT64_MAX) : (uns ? 0xffffffffULL : 0x7fffffffULL);
            if (uns && !is_unsigned && base == 10) continue; /* decimal: signed types only */
            if (!uns && is_unsigned) continue;
            if (v <= maxv) { *out_ty = wasmicc_c_type_prim(order[k]); break; }
        }
    }
    return (int64_t)v;
}

static int parse_c_escape_w(const char *s, size_t len, size_t *io_pos, int wide)
{
    size_t i = *io_pos;
    unsigned char ch;
    if (i >= len) return 0;
    ch = (unsigned char)s[i++];
    if (ch != '\\' || i >= len) {
        *io_pos = i;
        return (int)ch;
    }
    ch = (unsigned char)s[i++];
    switch (ch) {
    case 'a':  *io_pos = i; return '\a';
    case 'b':  *io_pos = i; return '\b';
    case 'f':  *io_pos = i; return '\f';
    case 'n':  *io_pos = i; return '\n';
    case 'r':  *io_pos = i; return '\r';
    case 't':  *io_pos = i; return '\t';
    case 'v':  *io_pos = i; return '\v';
    case '\\': *io_pos = i; return '\\';
    case '\'': *io_pos = i; return '\'';
    case '"':  *io_pos = i; return '"';
    case '?':  *io_pos = i; return '?';
    case 'x': {
        unsigned int v = 0u;
        while (i < len) {
            unsigned char c = (unsigned char)s[i];
            if (c >= '0' && c <= '9') v = (v << 4) | (unsigned int)(c - '0');
            else if (c >= 'a' && c <= 'f') v = (v << 4) | (unsigned int)(10 + c - 'a');
            else if (c >= 'A' && c <= 'F') v = (v << 4) | (unsigned int)(10 + c - 'A');
            else break;
            i++;
        }
        *io_pos = i;
        return wide ? (int)v : (int)(v & 0xffu);
    }
    case 'u':
    case 'U': {
        unsigned int digits = (ch == 'u') ? 4u : 8u;
        unsigned int v = 0u;
        unsigned int d;
        for (d = 0u; d < digits && i < len; ++d, ++i) {
            unsigned char c = (unsigned char)s[i];
            if (c >= '0' && c <= '9') v = (v << 4) | (unsigned int)(c - '0');
            else if (c >= 'a' && c <= 'f') v = (v << 4) | (unsigned int)(10 + c - 'a');
            else if (c >= 'A' && c <= 'F') v = (v << 4) | (unsigned int)(10 + c - 'A');
            else break;
        }
        *io_pos = i;
        return (int)v;
    }
    default:
        if (ch >= '0' && ch <= '7') {
            unsigned int v = (unsigned int)(ch - '0');
            int cnt = 1;
            while (cnt < 3 && i < len && s[i] >= '0' && s[i] <= '7') {
                v = (v << 3) | (unsigned int)(s[i] - '0');
                i++;
                cnt++;
            }
            *io_pos = i;
            return wide ? (int)v : (int)(v & 0xffu);
        }
        *io_pos = i;
        return (int)ch;
    }
}

static uint32_t next_literal_cp(const char *s, size_t len, size_t *io_pos, int wide)
{
    size_t i = *io_pos;
    unsigned char c;
    if (i >= len) return 0u;
    if (s[i] == '\\') {
        return (uint32_t)parse_c_escape_w(s, len, io_pos, wide);
    }
    c = (unsigned char)s[i++];
    if (c < 0x80u) {
        *io_pos = i;
        return c;
    }
    if ((c & 0xe0u) == 0xc0u && i < len) {
        uint32_t cp = ((uint32_t)(c & 0x1fu) << 6) | (uint32_t)(s[i++] & 0x3fu);
        *io_pos = i;
        return cp;
    }
    if ((c & 0xf0u) == 0xe0u && i + 1u < len) {
        uint32_t cp = ((uint32_t)(c & 0x0fu) << 12) |
                      ((uint32_t)(s[i] & 0x3fu) << 6) |
                      (uint32_t)(s[i + 1u] & 0x3fu);
        *io_pos = i + 2u;
        return cp;
    }
    if ((c & 0xf8u) == 0xf0u && i + 2u < len) {
        uint32_t cp = ((uint32_t)(c & 0x07u) << 18) |
                      ((uint32_t)(s[i] & 0x3fu) << 12) |
                      ((uint32_t)(s[i + 1u] & 0x3fu) << 6) |
                      (uint32_t)(s[i + 2u] & 0x3fu);
        *io_pos = i + 3u;
        return cp;
    }
    *io_pos = i;
    return c;
}

static size_t encode_str_unit(int kind, uint32_t cp, char *out)
{
    if (kind == 0) { /* char / u8: byte-preserving for \x / \NNN, UTF-8 for > 0xff */
        if (cp <= 0xffu) {
            out[0] = (char)(unsigned char)cp;
            return 1u;
        }
        if (cp <= 0x7ffu) {
            out[0] = (char)(unsigned char)(0xc0u | (cp >> 6));
            out[1] = (char)(unsigned char)(0x80u | (cp & 0x3fu));
            return 2u;
        }
        if (cp <= 0xffffu) {
            out[0] = (char)(unsigned char)(0xe0u | (cp >> 12));
            out[1] = (char)(unsigned char)(0x80u | ((cp >> 6) & 0x3fu));
            out[2] = (char)(unsigned char)(0x80u | (cp & 0x3fu));
            return 3u;
        }
        out[0] = (char)(unsigned char)(0xf0u | (cp >> 18));
        out[1] = (char)(unsigned char)(0x80u | ((cp >> 12) & 0x3fu));
        out[2] = (char)(unsigned char)(0x80u | ((cp >> 6) & 0x3fu));
        out[3] = (char)(unsigned char)(0x80u | (cp & 0x3fu));
        return 4u;
    }
    if (kind == 2) { /* u"..." UTF-16 LE */
        if (cp <= 0xffffu) {
            out[0] = (char)(unsigned char)(cp & 0xffu);
            out[1] = (char)(unsigned char)((cp >> 8) & 0xffu);
            return 2u;
        }
        cp -= 0x10000u;
        {
            uint32_t hi = 0xd800u + (cp >> 10);
            uint32_t lo = 0xdc00u + (cp & 0x3ffu);
            out[0] = (char)(unsigned char)(hi & 0xffu);
            out[1] = (char)(unsigned char)((hi >> 8) & 0xffu);
            out[2] = (char)(unsigned char)(lo & 0xffu);
            out[3] = (char)(unsigned char)((lo >> 8) & 0xffu);
            return 4u;
        }
    }
    /* U"..." / L"..." UTF-32 LE */
    out[0] = (char)(unsigned char)(cp & 0xffu);
    out[1] = (char)(unsigned char)((cp >> 8) & 0xffu);
    out[2] = (char)(unsigned char)((cp >> 16) & 0xffu);
    out[3] = (char)(unsigned char)((cp >> 24) & 0xffu);
    return 4u;
}

static size_t lit_prefix_len(const char *s, size_t len, unsigned char quote, int *out_kind)
{
    if (len >= 3u && s[0] == 'u' && s[1] == '8' && (unsigned char)s[2] == quote) {
        if (out_kind) *out_kind = 1; /* u8 */
        return 3u;
    }
    if (len >= 2u && (unsigned char)s[1] == quote) {
        if (s[0] == 'u') { if (out_kind) *out_kind = 2; return 2u; }
        if (s[0] == 'U') { if (out_kind) *out_kind = 3; return 2u; }
        if (s[0] == 'L') { if (out_kind) *out_kind = 4; return 2u; }
    }
    if (out_kind) *out_kind = 0;
    return 1u;
}

static wasmicc_c_expr *parse_unary(wasmicc_c_parser *p);

static int parse_simd_const_u32(wasmicc_c_parser *p, uint32_t *out, const char *err_msg)
{
    wasmicc_c_expr *e = parse_assign(p);
    int64_t v = 0;
    if (!eval_const_expr(e, &v)) {
        error_at(p, e->span, err_msg, NULL);
        *out = 0u;
        return 0;
    }
    *out = (uint32_t)v;
    return 1;
}

static wasmicc_c_expr *parse_simd_builtin(wasmicc_c_parser *p, const wasmicc_tok *t)
{
    const char *k = t->text + 15;
    wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_SIMD, t->span);
    uint32_t op = 0u, al = 0u, lane = 0u;
    advance(p);
    expect_punct(p, WASMICC_CPUNCT_LPAREN, "expected '('", "insert '('");
    if (strcmp(k, "const") == 0 || strcmp(k, "shuffle") == 0) {
        uint8_t *b16 = (uint8_t *)wasmicc_arena_alloc(p->arena, 16u);
        size_t i;
        int is_shuf = (k[0] == 's');
        e->as.simd.kind = is_shuf ? WASMICC_CSIMD_SHUFFLE : WASMICC_CSIMD_CONST16;
        e->as.simd.sub_op = is_shuf ? 0x0du : 0x0cu;
        if (is_shuf) {
            e->as.simd.a = decay_array(p, parse_assign(p));
            expect_punct(p, WASMICC_CPUNCT_COMMA, "expected ','", "insert ','");
            e->as.simd.b = decay_array(p, parse_assign(p));
            expect_punct(p, WASMICC_CPUNCT_COMMA, "expected ','", "insert ','");
        }
        for (i = 0u; i < 16u; ++i) {
            uint32_t v = 0u;
            if (i > 0u) expect_punct(p, WASMICC_CPUNCT_COMMA, "expected ','", "insert ','");
            parse_simd_const_u32(p, &v, is_shuf
                ? "shuffle lane index must be a constant integer in 0..31"
                : "SIMD constant byte must be a constant integer");
            if (is_shuf && v >= 32u) {
                error_at(p, t->span, "shuffle lane index must be in 0..31", NULL);
            }
            if (b16 != NULL) b16[i] = (uint8_t)(v & 0xffu);
        }
        e->as.simd.bytes16 = b16;
        e->type = wasmicc_c_type_prim(WASMICC_CTYPE_V128);
    } else {
        parse_simd_const_u32(p, &op, "SIMD opcode must be constant");
        e->as.simd.sub_op = (uint16_t)op;
        expect_punct(p, WASMICC_CPUNCT_COMMA, "expected ','", "insert ','");
        if (strcmp(k, "u") == 0 || strcmp(k, "u_i32") == 0) {
            e->as.simd.kind = WASMICC_CSIMD_UNARY;
            e->as.simd.a = decay_array(p, parse_assign(p));
            e->type = wasmicc_c_type_prim(k[1] == '_' ? WASMICC_CTYPE_INT : WASMICC_CTYPE_V128);
        } else if (strcmp(k, "b") == 0 || strcmp(k, "shift") == 0) {
            e->as.simd.kind = (k[0] == 's') ? WASMICC_CSIMD_SHIFT : WASMICC_CSIMD_BINARY;
            e->as.simd.a = decay_array(p, parse_assign(p));
            expect_punct(p, WASMICC_CPUNCT_COMMA, "expected ','", "insert ','");
            e->as.simd.b = decay_array(p, parse_assign(p));
            e->type = wasmicc_c_type_prim(WASMICC_CTYPE_V128);
        } else if (strcmp(k, "t") == 0) {
            e->as.simd.kind = WASMICC_CSIMD_TERNARY;
            e->as.simd.a = decay_array(p, parse_assign(p));
            expect_punct(p, WASMICC_CPUNCT_COMMA, "expected ','", "insert ','");
            e->as.simd.b = decay_array(p, parse_assign(p));
            expect_punct(p, WASMICC_CPUNCT_COMMA, "expected ','", "insert ','");
            e->as.simd.c = decay_array(p, parse_assign(p));
            e->type = wasmicc_c_type_prim(WASMICC_CTYPE_V128);
        } else if (strncmp(k, "splat_", 6) == 0) {
            e->as.simd.kind = WASMICC_CSIMD_SPLAT;
            e->as.simd.a = decay_array(p, parse_assign(p));
            e->type = wasmicc_c_type_prim(WASMICC_CTYPE_V128);
        } else if (strncmp(k, "extract_", 8) == 0) {
            const char *rt = k + 8;
            e->as.simd.kind = WASMICC_CSIMD_EXTRACT;
            e->as.simd.a = decay_array(p, parse_assign(p));
            expect_punct(p, WASMICC_CPUNCT_COMMA, "expected ','", "insert ','");
            parse_simd_const_u32(p, &lane, "lane index must be a constant integer");
            e->as.simd.lane = (uint8_t)lane;
            e->type = wasmicc_c_type_prim(
                strcmp(rt, "i64") == 0 ? WASMICC_CTYPE_LLONG :
                strcmp(rt, "f32") == 0 ? WASMICC_CTYPE_FLOAT :
                strcmp(rt, "f64") == 0 ? WASMICC_CTYPE_DOUBLE : WASMICC_CTYPE_INT);
        } else if (strncmp(k, "replace_", 8) == 0) {
            e->as.simd.kind = WASMICC_CSIMD_REPLACE;
            e->as.simd.a = decay_array(p, parse_assign(p));
            expect_punct(p, WASMICC_CPUNCT_COMMA, "expected ','", "insert ','");
            parse_simd_const_u32(p, &lane, "lane index must be a constant integer");
            e->as.simd.lane = (uint8_t)lane;
            expect_punct(p, WASMICC_CPUNCT_COMMA, "expected ','", "insert ','");
            e->as.simd.b = decay_array(p, parse_assign(p));
            e->type = wasmicc_c_type_prim(WASMICC_CTYPE_V128);
        } else if (strcmp(k, "load") == 0 || strcmp(k, "store") == 0) {
            int is_st = (k[0] == 's');
            e->as.simd.kind = is_st ? WASMICC_CSIMD_STORE : WASMICC_CSIMD_LOAD;
            parse_simd_const_u32(p, &al, "align must be constant");
            e->as.simd.align_log2 = (uint8_t)al;
            expect_punct(p, WASMICC_CPUNCT_COMMA, "expected ','", "insert ','");
            e->as.simd.a = decay_array(p, parse_assign(p));
            if (is_st) {
                expect_punct(p, WASMICC_CPUNCT_COMMA, "expected ','", "insert ','");
                e->as.simd.b = decay_array(p, parse_assign(p));
            }
            e->type = wasmicc_c_type_prim(is_st ? WASMICC_CTYPE_VOID : WASMICC_CTYPE_V128);
        } else if (strcmp(k, "load_lane") == 0 || strcmp(k, "store_lane") == 0) {
            int is_st = (k[0] == 's');
            e->as.simd.kind = is_st ? WASMICC_CSIMD_STORE_LANE : WASMICC_CSIMD_LOAD_LANE;
            parse_simd_const_u32(p, &al, "align must be constant");
            e->as.simd.align_log2 = (uint8_t)al;
            expect_punct(p, WASMICC_CPUNCT_COMMA, "expected ','", "insert ','");
            e->as.simd.a = decay_array(p, parse_assign(p));
            expect_punct(p, WASMICC_CPUNCT_COMMA, "expected ','", "insert ','");
            e->as.simd.b = decay_array(p, parse_assign(p));
            expect_punct(p, WASMICC_CPUNCT_COMMA, "expected ','", "insert ','");
            parse_simd_const_u32(p, &lane, "lane index must be a constant integer");
            e->as.simd.lane = (uint8_t)lane;
            e->type = wasmicc_c_type_prim(is_st ? WASMICC_CTYPE_VOID : WASMICC_CTYPE_V128);
        } else {
            error_at_tok(p, t, "unknown SIMD builtin", NULL);
            e->type = wasmicc_c_type_prim(WASMICC_CTYPE_V128);
        }
    }
    expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')'", "insert ')'");
    return e;
}

static wasmicc_c_expr *parse_primary(wasmicc_c_parser *p)
{
    const wasmicc_tok *t = peek(p);
    if (match_punct(p, WASMICC_CPUNCT_LPAREN)) {
        if (is_type_start(p)) {
            size_t saved = p->pos;
            const wasmicc_c_type *ty = parse_typename(p);
            if (match_punct(p, WASMICC_CPUNCT_RPAREN) && at_punct(p, WASMICC_CPUNCT_LBRACE)) {
                wasmicc_c_expr *init = parse_initializer(p, &ty);
                wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_COMPOUND_LIT, t->span);
                e->type = ty;
                e->as.compound_lit.target_type = ty;
                e->as.compound_lit.init = init;
                return e;
            }
            p->pos = saved;
        }
        {
            wasmicc_c_expr *e = parse_expr(p);
            expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')'", "insert ')'");
            return e;
        }
    }
    if (t->kind == WASMICC_TOK_INT_LIT) {
        wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_INT_LIT, t->span);
        const wasmicc_c_type *lty = NULL;
        advance(p);
        e->as.int_lit.val = parse_c_int_literal(t->text, t->text_len, &lty);
        e->type = lty;
        return e;
    }
    if (t->kind == WASMICC_TOK_FLOAT_LIT) {
        wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_FLOAT_LIT, t->span);
        int is_f32 = (t->text_len > 0u &&
            (t->text[t->text_len - 1u] == 'f' || t->text[t->text_len - 1u] == 'F'));
        char clean_buf[128];
        const char *num_str = t->text;
        advance(p);
        if (memchr(t->text, '\'', t->text_len) != NULL && t->text_len < sizeof(clean_buf)) {
            size_t k, out_k = 0u;
            for (k = 0u; k < t->text_len; ++k) {
                if (t->text[k] != '\'') clean_buf[out_k++] = t->text[k];
            }
            clean_buf[out_k] = '\0';
            num_str = clean_buf;
        }
        e->as.float_lit.val = strtod(num_str, NULL);
        e->type = wasmicc_c_type_prim(is_f32 ? WASMICC_CTYPE_FLOAT : WASMICC_CTYPE_DOUBLE);
        return e;
    }
    if (t->kind == WASMICC_TOK_CHAR_LIT) {
        wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_INT_LIT, t->span);
        int kind = 0;
        size_t pos = lit_prefix_len(t->text, t->text_len, '\'', &kind);
        advance(p);
        e->as.int_lit.val = (t->text_len > pos + 1u)
            ? (int64_t)next_literal_cp(t->text, t->text_len - 1u, &pos, kind >= 2) : 0;
        if (kind == 0) {
            /* Plain char constant: char is signed; multi-character constants pack bytes like Clang. */
            if (pos >= t->text_len - 1u && e->as.int_lit.val <= 0xff) {
                e->as.int_lit.val = (signed char)(unsigned char)e->as.int_lit.val;
            } else {
                uint32_t acc = (uint32_t)e->as.int_lit.val & 0xffu;
                while (pos < t->text_len - 1u) {
                    acc = (acc << 8) | (next_literal_cp(t->text, t->text_len - 1u, &pos, 0) & 0xffu);
                }
                e->as.int_lit.val = (int32_t)acc;
            }
        }
        if (kind == 1) {
            e->type = wasmicc_c_type_prim(WASMICC_CTYPE_UCHAR);
            e->as.int_lit.val &= 0xff;
        } else if (kind == 2) {
            e->type = wasmicc_c_type_prim(WASMICC_CTYPE_USHORT);
            e->as.int_lit.val &= 0xffff;
        } else if (kind == 3) {
            e->type = wasmicc_c_type_prim(WASMICC_CTYPE_UINT);
        } else {
            e->type = wasmicc_c_type_prim(WASMICC_CTYPE_INT);
        }
        return e;
    }
    if (t->kind == WASMICC_TOK_STR_LIT) {
        wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_STR_LIT, t->span);
        int str_kind = 0;
        size_t cap = 64u;
        size_t total_len = 0u;
        char *buf = (char *)wasmicc_arena_alloc(p->arena, cap);
        uint32_t unit_sz = 1u;
        const wasmicc_c_type *elem_ty;

        lit_prefix_len(t->text, t->text_len, '"', &str_kind);
        if (str_kind == 2) unit_sz = 2u;
        else if (str_kind == 3 || str_kind == 4) unit_sz = 4u;

        while (peek(p)->kind == WASMICC_TOK_STR_LIT) {
            const wasmicc_tok *st = advance(p);
            int cur_kind = 0;
            size_t pos = lit_prefix_len(st->text, st->text_len, '"', &cur_kind);
            if (cur_kind != 0 && str_kind == 0) {
                str_kind = cur_kind;
                if (str_kind == 2) unit_sz = 2u;
                else if (str_kind == 3 || str_kind == 4) unit_sz = 4u;
            }
            if (st->text_len > pos + 1u) {
                size_t end = st->text_len - 1u;
                while (pos < end) {
                    char tmp[4];
                    uint32_t cp = (str_kind == 0 || str_kind == 1)
                        ? (uint32_t)parse_c_escape_w(st->text, end, &pos, 0)
                        : next_literal_cp(st->text, end, &pos, 1);
                    size_t ulen = encode_str_unit((str_kind == 1) ? 0 : str_kind, cp, tmp);
                    if (total_len + ulen + 4u > cap) {
                        size_t nc = cap * 2u;
                        char *nb;
                        while (nc < total_len + ulen + 4u) nc *= 2u;
                        nb = (char *)wasmicc_arena_alloc(p->arena, nc);
                        if (nb != NULL && buf != NULL && total_len > 0u) memcpy(nb, buf, total_len);
                        buf = nb;
                        cap = nc;
                    }
                    if (buf != NULL) memcpy(buf + total_len, tmp, ulen);
                    total_len += ulen;
                }
            }
        }
        if (buf != NULL) {
            uint32_t z;
            for (z = 0u; z < unit_sz; ++z) buf[total_len + z] = '\0';
        }
        e->as.str_lit.bytes = buf != NULL ? buf : "";
        e->as.str_lit.len = total_len + (unit_sz - 1u);
        if (str_kind == 1) elem_ty = wasmicc_c_type_prim(WASMICC_CTYPE_UCHAR);
        else if (str_kind == 2) elem_ty = wasmicc_c_type_prim(WASMICC_CTYPE_USHORT);
        else if (str_kind == 3 || str_kind == 4) elem_ty = wasmicc_c_type_prim(WASMICC_CTYPE_UINT);
        else elem_ty = wasmicc_c_type_prim(WASMICC_CTYPE_CHAR);
        e->type = wasmicc_c_type_array(p->arena, elem_ty, (uint32_t)(total_len / unit_sz + 1u));
        return e;
    }
    if (match_kw(p, WASMICC_CKW_GENERIC)) {
        wasmicc_c_expr *ctrl;
        const wasmicc_c_type *ctrl_ty;
        wasmicc_c_expr *matched = NULL;
        wasmicc_c_expr *def_expr = NULL;
        expect_punct(p, WASMICC_CPUNCT_LPAREN, "expected '(' after '_Generic'", "insert '('");
        ctrl = decay_array(p, parse_assign(p));
        ctrl_ty = ctrl != NULL ? ctrl->type : NULL;
        if (ctrl_ty != NULL && ctrl_ty->kind == WASMICC_CTYPE_FUNC) {
            ctrl_ty = wasmicc_c_type_ptr(p->arena, ctrl_ty);
        }
        expect_punct(p, WASMICC_CPUNCT_COMMA, "expected ',' in '_Generic'", "insert ','");
        while (!at_eof(p) && !at_punct(p, WASMICC_CPUNCT_RPAREN)) {
            if (match_kw(p, WASMICC_CKW_DEFAULT)) {
                expect_punct(p, WASMICC_CPUNCT_COLON, "expected ':' after 'default'", "insert ':'");
                def_expr = parse_assign(p);
            } else {
                const wasmicc_c_type *aty = parse_typename(p);
                wasmicc_c_expr *aexpr;
                expect_punct(p, WASMICC_CPUNCT_COLON, "expected ':' in '_Generic'", "insert ':'");
                aexpr = parse_assign(p);
                if (matched == NULL && wasmicc_c_type_generic_match(ctrl_ty, aty)) {
                    matched = aexpr;
                }
            }
            if (!match_punct(p, WASMICC_CPUNCT_COMMA)) {
                break;
            }
        }
        expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')' after '_Generic'", "insert ')'");
        if (matched != NULL) return matched;
        if (def_expr != NULL) return def_expr;
        error_at(p, t->span, "controlling expression type not compatible with any '_Generic' association", NULL);
        {
            wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_INT_LIT, t->span);
            e->type = wasmicc_c_type_prim(WASMICC_CTYPE_INT);
            return e;
        }
    }
    if (match_kw(p, WASMICC_CKW_C23_TRUE)) {
        wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_INT_LIT, t->span);
        e->as.int_lit.val = 1;
        e->type = wasmicc_c_type_prim(WASMICC_CTYPE_BOOL);
        return e;
    }
    if (match_kw(p, WASMICC_CKW_C23_FALSE)) {
        wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_INT_LIT, t->span);
        e->as.int_lit.val = 0;
        e->type = wasmicc_c_type_prim(WASMICC_CTYPE_BOOL);
        return e;
    }
    if (match_kw(p, WASMICC_CKW_C23_NULLPTR)) {
        wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_INT_LIT, t->span);
        e->as.int_lit.val = 0;
        e->type = wasmicc_c_type_ptr(p->arena, wasmicc_c_type_prim(WASMICC_CTYPE_VOID));
        return e;
    }
    if (t->kind == WASMICC_TOK_IDENT) {
        if (strcmp(t->text, "__builtin_offsetof") == 0) {
            /* __builtin_offsetof(type, member-designator): member { .member | [const] } */
            wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_INT_LIT, t->span);
            const wasmicc_c_type *ty;
            uint64_t off = 0u;
            advance(p);
            expect_punct(p, WASMICC_CPUNCT_LPAREN, "expected '('", "insert '('");
            ty = parse_typename(p);
            expect_punct(p, WASMICC_CPUNCT_COMMA, "expected ','", "insert ','");
            for (;;) {
                const wasmicc_tok *mt = peek(p);
                const wasmicc_c_field *f;
                if (mt->kind != WASMICC_TOK_IDENT) {
                    error_at(p, mt->span, "expected member name in offsetof", NULL);
                    break;
                }
                advance(p);
                f = (ty != NULL) ? wasmicc_c_type_find_field(ty, mt->text) : NULL;
                if (f == NULL) {
                    error_at(p, mt->span, "no member with this name in offsetof type", NULL);
                    break;
                }
                off += f->offset;
                ty = f->type;
                while (match_punct(p, WASMICC_CPUNCT_LBRACKET)) {
                    wasmicc_c_expr *ix = parse_expr(p);
                    int64_t iv = 0;
                    if (!eval_const_expr(ix, &iv)) error_at(p, ix->span, "offsetof index must be a constant", NULL);
                    expect_punct(p, WASMICC_CPUNCT_RBRACKET, "expected ']'", "insert ']'");
                    if (ty != NULL && ty->kind == WASMICC_CTYPE_ARRAY && ty->elem != NULL) {
                        off += (uint64_t)iv * ty->elem->size;
                        ty = ty->elem;
                    }
                }
                if (!match_punct(p, WASMICC_CPUNCT_DOT)) break;
            }
            expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')'", "insert ')'");
            e->as.int_lit.val = (int64_t)off;
            e->type = wasmicc_c_type_prim(WASMICC_CTYPE_ULONG);
            return e;
        }
        if (strcmp(t->text, "__builtin_va_start") == 0) {
            wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_VA_START, t->span);
            advance(p);
            expect_punct(p, WASMICC_CPUNCT_LPAREN, "expected '('", "insert '('");
            e->as.va_op.ap = parse_assign(p);
            expect_punct(p, WASMICC_CPUNCT_COMMA, "expected ','", "insert ','");
            e->as.va_op.arg2 = parse_assign(p);
            expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')'", "insert ')'");
            e->type = wasmicc_c_type_prim(WASMICC_CTYPE_VOID);
            return e;
        }
        if (strcmp(t->text, "__builtin_va_arg") == 0) {
            wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_VA_ARG, t->span);
            advance(p);
            expect_punct(p, WASMICC_CPUNCT_LPAREN, "expected '('", "insert '('");
            e->as.va_op.ap = parse_assign(p);
            expect_punct(p, WASMICC_CPUNCT_COMMA, "expected ','", "insert ','");
            e->as.va_op.arg_type = parse_typename(p);
            expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')'", "insert ')'");
            e->type = e->as.va_op.arg_type;
            return e;
        }
        if (strcmp(t->text, "__builtin_va_end") == 0) {
            wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_VA_END, t->span);
            advance(p);
            expect_punct(p, WASMICC_CPUNCT_LPAREN, "expected '('", "insert '('");
            e->as.va_op.ap = parse_assign(p);
            expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')'", "insert ')'");
            e->type = wasmicc_c_type_prim(WASMICC_CTYPE_VOID);
            return e;
        }
        if (strcmp(t->text, "__builtin_va_copy") == 0) {
            wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_VA_COPY, t->span);
            advance(p);
            expect_punct(p, WASMICC_CPUNCT_LPAREN, "expected '('", "insert '('");
            e->as.va_op.ap = parse_assign(p);
            expect_punct(p, WASMICC_CPUNCT_COMMA, "expected ','", "insert ','");
            e->as.va_op.arg2 = parse_assign(p);
            expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')'", "insert ')'");
            e->type = wasmicc_c_type_prim(WASMICC_CTYPE_VOID);
            return e;
        }
        if (strcmp(t->text, "__builtin_wasm_memory_size") == 0) {
            wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_BUILTIN_MEM_SIZE, t->span);
            advance(p);
            expect_punct(p, WASMICC_CPUNCT_LPAREN, "expected '('", "insert '('");
            (void)parse_assign(p); /* memory index (0) */
            expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')'", "insert ')'");
            e->type = wasmicc_c_type_prim(WASMICC_CTYPE_UINT);
            return e;
        }
        if (strcmp(t->text, "__builtin_wasm_memory_grow") == 0) {
            wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_BUILTIN_MEM_GROW, t->span);
            advance(p);
            expect_punct(p, WASMICC_CPUNCT_LPAREN, "expected '('", "insert '('");
            (void)parse_assign(p); /* memory index (0) */
            expect_punct(p, WASMICC_CPUNCT_COMMA, "expected ','", "insert ','");
            e->as.unary.operand = decay_array(p, parse_assign(p));
            expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')'", "insert ')'");
            e->type = wasmicc_c_type_prim(WASMICC_CTYPE_INT);
            return e;
        }
        if (strcmp(t->text, "__builtin_wasm_memory_copy") == 0 ||
            strcmp(t->text, "__builtin_wasm_memory_fill") == 0) {
            int is_copy = (strcmp(t->text, "__builtin_wasm_memory_copy") == 0);
            wasmicc_c_expr *e = alloc_expr(
                p,
                is_copy ? WASMICC_CEXPR_BUILTIN_MEM_COPY : WASMICC_CEXPR_BUILTIN_MEM_FILL,
                t->span
            );
            advance(p);
            expect_punct(p, WASMICC_CPUNCT_LPAREN, "expected '('", "insert '('");
            e->as.mem_op.dst = decay_array(p, parse_assign(p));
            expect_punct(p, WASMICC_CPUNCT_COMMA, "expected ','", "insert ','");
            e->as.mem_op.src = decay_array(p, parse_assign(p));
            expect_punct(p, WASMICC_CPUNCT_COMMA, "expected ','", "insert ','");
            e->as.mem_op.len = decay_array(p, parse_assign(p));
            expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')'", "insert ')'");
            e->type = wasmicc_c_type_prim(WASMICC_CTYPE_VOID);
            return e;
        }
        if (strncmp(t->text, "__builtin_", 10) == 0) {
            /* __builtin_sqrt/floor/ceil/trunc/rint/fabs/copysign (+ f suffix): single wasm instructions. */
            static const struct { const char *name; int binary; } fp_builtins[] = {
                { "sqrt", 0 },
                { "floor", 0 },
                { "ceil", 0 },
                { "trunc", 0 },
                { "rint", 0 },
                { "nearbyint", 0 },
                { "fabs", 0 },
                { "copysign", 1 }
            };
            const char *nm = t->text + 10;
            size_t nl = strlen(nm);
            size_t bi;
            if (strcmp(nm, "nan") == 0 || strcmp(nm, "nanf") == 0 || strcmp(nm, "inf") == 0 ||
                strcmp(nm, "inff") == 0 || strcmp(nm, "huge_val") == 0 || strcmp(nm, "huge_valf") == 0) {
                /* Positive quiet NaN / +infinity built from bits, independent of the host FPU. */
                wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_FLOAT_LIT, t->span);
                uint64_t bits = (nm[0] == 'n') ? 0x7ff8000000000000ULL : 0x7ff0000000000000ULL;
                advance(p);
                expect_punct(p, WASMICC_CPUNCT_LPAREN, "expected '('", "insert '('");
                if (nm[0] == 'n') (void)parse_assign(p);
                expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')'", "insert ')'");
                memcpy(&e->as.float_lit.val, &bits, sizeof(bits));
                e->type = wasmicc_c_type_prim((strcmp(nm, "nanf") == 0 || strcmp(nm, "inff") == 0 ||
                    strcmp(nm, "huge_valf") == 0) ? WASMICC_CTYPE_FLOAT : WASMICC_CTYPE_DOUBLE);
                return e;
            }
            for (bi = 0u; bi < sizeof(fp_builtins) / sizeof(fp_builtins[0]); ++bi) {
                size_t bl = strlen(fp_builtins[bi].name);
                int is_f32 = (nl == bl + 1u && nm[bl] == 'f');
                if (strncmp(nm, fp_builtins[bi].name, bl) == 0 && (nl == bl || is_f32)) {
                    wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_BUILTIN_FP, t->span);
                    advance(p);
                    expect_punct(p, WASMICC_CPUNCT_LPAREN, "expected '('", "insert '('");
                    e->as.fp_op.a = parse_assign(p);
                    e->as.fp_op.b = NULL;
                    if (fp_builtins[bi].binary) {
                        expect_punct(p, WASMICC_CPUNCT_COMMA, "expected ','", "insert ','");
                        e->as.fp_op.b = parse_assign(p);
                    }
                    expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')'", "insert ')'");
                    e->as.fp_op.op = (int)bi;
                    e->type = wasmicc_c_type_prim(is_f32 ? WASMICC_CTYPE_FLOAT : WASMICC_CTYPE_DOUBLE);
                    return e;
                }
            }
        }
        if (strcmp(t->text, "__builtin_trap") == 0 || strcmp(t->text, "__builtin_unreachable") == 0) {
            wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_BUILTIN_TRAP, t->span);
            advance(p);
            expect_punct(p, WASMICC_CPUNCT_LPAREN, "expected '('", "insert '('");
            expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')'", "insert ')'");
            e->type = wasmicc_c_type_prim(WASMICC_CTYPE_VOID);
            return e;
        }
        if (strncmp(t->text, "__wasmicc_simd_", 15) == 0) {
            return parse_simd_builtin(p, t);
        }
        if (strcmp(t->text, "__func__") == 0) {
            wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_STR_LIT, t->span);
            const char *fn = p->cur_func_name != NULL ? p->cur_func_name : "";
            advance(p);
            e->as.str_lit.bytes = fn;
            e->as.str_lit.len = strlen(fn);
            e->type = wasmicc_c_type_ptr(p->arena, wasmicc_c_type_prim(WASMICC_CTYPE_CHAR));
            return e;
        }
        {
            wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_IDENT, t->span);
            wasmicc_c_sym *sym = lookup_sym(p, t->text);
            advance(p);
            if (sym == NULL) {
                error_undeclared(p, t);
                e->type = wasmicc_c_type_prim(WASMICC_CTYPE_INT);
            } else if (sym->kind == WASMICC_CSYM_ENUM_CONST) {
                e->kind = WASMICC_CEXPR_INT_LIT;
                e->as.int_lit.val = sym->enum_val;
                e->type = wasmicc_c_type_prim(WASMICC_CTYPE_INT);
            } else {
                e->as.ident.sym = sym;
                e->type = sym->type;
            }
            return e;
        }
    }
    if (!p->has_last_error || p->last_error_pos != p->pos) {
        error_at_tok(p, t, "expected expression", NULL);
    }
    if (t->kind != WASMICC_TOK_EOF &&
        !at_punct(p, WASMICC_CPUNCT_SEMI) &&
        !at_punct(p, WASMICC_CPUNCT_RPAREN) &&
        !at_punct(p, WASMICC_CPUNCT_RBRACKET) &&
        !at_punct(p, WASMICC_CPUNCT_RBRACE) &&
        !at_punct(p, WASMICC_CPUNCT_COMMA)) {
        advance(p);
    }
    {
        wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_INT_LIT, t->span);
        e->type = wasmicc_c_type_prim(WASMICC_CTYPE_INT);
        return e;
    }
}

static wasmicc_c_expr *parse_postfix(wasmicc_c_parser *p)
{
    wasmicc_c_expr *e = parse_primary(p);
    for (;;) {
        const wasmicc_tok *t = peek(p);
        if (match_punct(p, WASMICC_CPUNCT_LPAREN)) {
            wasmicc_c_expr **args = NULL;
            size_t argc = 0u;
            size_t argcap = 0u;
            wasmicc_c_expr *call = alloc_expr(p, WASMICC_CEXPR_CALL, t->span);

            if (!at_punct(p, WASMICC_CPUNCT_RPAREN)) {
                for (;;) {
                    wasmicc_c_expr *arg = decay_array(p, parse_assign(p));
                    if (argc == argcap) {
                        size_t nc = argcap == 0u ? 4u : argcap * 2u;
                        wasmicc_c_expr **na = (wasmicc_c_expr **)wasmicc_arena_alloc(
                            p->arena, nc * sizeof(wasmicc_c_expr *));
                        if (na == NULL) break;
                        if (argc > 0u) memcpy(na, args, argc * sizeof(wasmicc_c_expr *));
                        args = na;
                        argcap = nc;
                    }
                    args[argc++] = arg;
                    if (!match_punct(p, WASMICC_CPUNCT_COMMA)) break;
                }
            }
            expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')'", "insert ')'");
            call->as.call.callee = e;
            call->as.call.args = args;
            call->as.call.arg_count = argc;
            if (e->type != NULL && e->type->kind == WASMICC_CTYPE_FUNC) {
                call->type = e->type->ret;
            } else if (e->type != NULL && e->type->kind == WASMICC_CTYPE_PTR &&
                       e->type->pointee != NULL && e->type->pointee->kind == WASMICC_CTYPE_FUNC) {
                call->type = e->type->pointee->ret;
            } else {
                call->type = wasmicc_c_type_prim(WASMICC_CTYPE_INT);
            }
            e = call;
        } else if (match_punct(p, WASMICC_CPUNCT_LBRACKET)) {
            wasmicc_c_expr *idx = decay_array(p, parse_expr(p));
            wasmicc_c_expr *ix = alloc_expr(p, WASMICC_CEXPR_INDEX, t->span);
            expect_punct(p, WASMICC_CPUNCT_RBRACKET, "expected ']'", "insert ']'");
            e = decay_array(p, e);
            ix->as.index_op.base = e;
            ix->as.index_op.index = idx;
            if (e->type != NULL && e->type->kind == WASMICC_CTYPE_PTR) {
                ix->type = e->type->pointee;
            } else if (e->type != NULL && e->type->kind == WASMICC_CTYPE_V128) {
                error_at(p, t->span, "cannot subscript v128 value; use wasm_i32x4_extract_lane", NULL);
                ix->type = wasmicc_c_type_prim(WASMICC_CTYPE_INT);
            } else {
                error_at(p, t->span, "subscripted value is not an array or pointer", NULL);
                ix->type = wasmicc_c_type_prim(WASMICC_CTYPE_INT);
            }
            e = ix;
        } else if (match_punct(p, WASMICC_CPUNCT_DOT) || match_punct(p, WASMICC_CPUNCT_ARROW)) {
            int is_arrow = (t->subkind == WASMICC_CPUNCT_ARROW);
            const wasmicc_tok *mem = peek(p);
            const wasmicc_c_type *rec_ty = e->type;
            const wasmicc_c_field *fld = NULL;
            wasmicc_c_expr *me = alloc_expr(p, WASMICC_CEXPR_MEMBER, t->span);

            if (is_arrow && rec_ty != NULL) {
                if (rec_ty->kind == WASMICC_CTYPE_ARRAY) {
                    e = decay_array(p, e);
                    rec_ty = e->type->pointee;
                } else if (rec_ty->kind == WASMICC_CTYPE_PTR) {
                    rec_ty = rec_ty->pointee;
                }
            }
            if (mem->kind == WASMICC_TOK_IDENT) {
                advance(p);
                fld = wasmicc_c_type_find_field(rec_ty, mem->text);
                if (fld == NULL) {
                    error_at_tok(p, mem, "no member with that name in struct or union", NULL);
                }
            } else {
                error_at_tok(p, mem, "expected member name", NULL);
            }
            me->as.member.base = e;
            me->as.member.field = fld;
            me->as.member.is_arrow = is_arrow;
            me->type = fld != NULL ? fld->type : wasmicc_c_type_prim(WASMICC_CTYPE_INT);
            e = me;
        } else if (match_punct(p, WASMICC_CPUNCT_INC) || match_punct(p, WASMICC_CPUNCT_DEC)) {
            wasmicc_c_expr *ue = alloc_expr(p, WASMICC_CEXPR_UNARY, t->span);
            ue->as.unary.op = (t->subkind == WASMICC_CPUNCT_INC) ? WASMICC_CUNOP_POST_INC : WASMICC_CUNOP_POST_DEC;
            ue->as.unary.operand = e;
            ue->type = e->type;
            e = ue;
        } else {
            break;
        }
    }
    return e;
}

static wasmicc_c_expr *parse_unary(wasmicc_c_parser *p)
{
    const wasmicc_tok *t = peek(p);
    if (match_kw(p, WASMICC_CKW_SIZEOF)) {
        wasmicc_c_expr *e;
        if (at_punct(p, WASMICC_CPUNCT_LPAREN) && peek_at(p, 1u) != NULL) {
            size_t saved = p->pos;
            advance(p); /* '(' */
            if (is_type_start(p)) {
                const wasmicc_c_type *ty = parse_typename(p);
                expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')'", "insert ')'");
                e = alloc_expr(p, WASMICC_CEXPR_SIZEOF_TYPE, t->span);
                e->as.sizeof_op.target_type = ty;
                e->type = wasmicc_c_type_prim(WASMICC_CTYPE_ULONG);
                return e;
            }
            p->pos = saved;
        }
        e = alloc_expr(p, WASMICC_CEXPR_SIZEOF_EXPR, t->span);
        e->as.sizeof_op.expr = parse_unary(p);
        e->type = wasmicc_c_type_prim(WASMICC_CTYPE_ULONG);
        return e;
    }
    if (match_kw(p, WASMICC_CKW_ALIGNOF) || match_kw(p, WASMICC_CKW_C23_ALIGNOF)) {
        const wasmicc_c_type *ty;
        wasmicc_c_expr *e;
        expect_punct(p, WASMICC_CPUNCT_LPAREN, "expected '(' after 'alignof'", "insert '('");
        ty = parse_typename(p);
        expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')' after 'alignof'", "insert ')'");
        e = alloc_expr(p, WASMICC_CEXPR_INT_LIT, t->span);
        e->as.int_lit.val = ty != NULL ? (int64_t)ty->align : 1;
        e->type = wasmicc_c_type_prim(WASMICC_CTYPE_ULONG);
        return e;
    }

    if (match_punct(p, WASMICC_CPUNCT_AMP)) {
        wasmicc_c_expr *op = parse_unary(p);
        wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_UNARY, t->span);
        mark_addr_taken(op);
        e->as.unary.op = WASMICC_CUNOP_ADDR;
        e->as.unary.operand = op;
        e->type = wasmicc_c_type_ptr(p->arena, op->type);
        return e;
    }
    if (match_punct(p, WASMICC_CPUNCT_STAR)) {
        wasmicc_c_expr *op = decay_array(p, parse_unary(p));
        wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_UNARY, t->span);
        e->as.unary.op = WASMICC_CUNOP_DEREF;
        e->as.unary.operand = op;
        if (op->type != NULL && op->type->kind == WASMICC_CTYPE_PTR) {
            e->type = op->type->pointee;
        } else {
            error_at(p, t->span, "indirection requires pointer operand", NULL);
            e->type = wasmicc_c_type_prim(WASMICC_CTYPE_INT);
        }
        return e;
    }
    if (match_punct(p, WASMICC_CPUNCT_PLUS) || match_punct(p, WASMICC_CPUNCT_MINUS) ||
        match_punct(p, WASMICC_CPUNCT_BANG) || match_punct(p, WASMICC_CPUNCT_TILDE) ||
        match_punct(p, WASMICC_CPUNCT_INC) || match_punct(p, WASMICC_CPUNCT_DEC)) {
        wasmicc_c_expr *op = decay_array(p, parse_unary(p));
        wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_UNARY, t->span);
        switch (t->subkind) {
        case WASMICC_CPUNCT_PLUS:  e->as.unary.op = WASMICC_CUNOP_POS; break;
        case WASMICC_CPUNCT_MINUS: e->as.unary.op = WASMICC_CUNOP_NEG; break;
        case WASMICC_CPUNCT_BANG:  e->as.unary.op = WASMICC_CUNOP_NOT; break;
        case WASMICC_CPUNCT_TILDE: e->as.unary.op = WASMICC_CUNOP_BITNOT; break;
        case WASMICC_CPUNCT_INC:   e->as.unary.op = WASMICC_CUNOP_PRE_INC; break;
        default:                   e->as.unary.op = WASMICC_CUNOP_PRE_DEC; break;
        }
        e->as.unary.operand = op;
        if (op->type != NULL && op->type->kind == WASMICC_CTYPE_V128) {
            const char *fn = (t->subkind == WASMICC_CPUNCT_TILDE) ? "wasm_v128_not" :
                             (t->subkind == WASMICC_CPUNCT_MINUS) ? "wasm_i32x4_neg" :
                             "wasm_v128_any_true";
            error_at(p, t->span,
                t->subkind == WASMICC_CPUNCT_TILDE ? "cannot apply '~' to v128; use wasm_v128_not" :
                t->subkind == WASMICC_CPUNCT_MINUS ? "cannot apply '-' to v128; use wasm_i32x4_neg" :
                "invalid unary operator on v128; use wasm_v128_any_true", NULL);
            (void)fn;
        }
        if (t->subkind == WASMICC_CPUNCT_BANG) {
            e->type = wasmicc_c_type_prim(WASMICC_CTYPE_INT);
        } else if (t->subkind == WASMICC_CPUNCT_INC || t->subkind == WASMICC_CPUNCT_DEC) {
            e->type = op->type;
        } else {
            e->type = wasmicc_c_type_promote(op->type);
        }
        return e;
    }

    if (at_punct(p, WASMICC_CPUNCT_LPAREN)) {
        size_t saved = p->pos;
        advance(p);
        if (is_type_start(p)) {
            const wasmicc_c_type *ty = parse_typename(p);
            expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')'", "insert ')'");
            if (!at_punct(p, WASMICC_CPUNCT_LBRACE)) {
                wasmicc_c_expr *op = decay_array(p, parse_unary(p));
                wasmicc_c_expr *e = alloc_expr(p, WASMICC_CEXPR_CAST, t->span);
                e->as.cast.target_type = ty;
                e->as.cast.expr = op;
                e->type = ty;
                return e;
            }
        }
        p->pos = saved;
    }

    return parse_postfix(p);
}

static int binop_prec(uint16_t punct, wasmicc_c_binop *out_op)
{
    switch (punct) {
    case WASMICC_CPUNCT_OROR:    *out_op = WASMICC_CBIN_LOGOR;  return 1;
    case WASMICC_CPUNCT_ANDAND:  *out_op = WASMICC_CBIN_LOGAND; return 2;
    case WASMICC_CPUNCT_PIPE:    *out_op = WASMICC_CBIN_BITOR;  return 3;
    case WASMICC_CPUNCT_CARET:   *out_op = WASMICC_CBIN_BITXOR; return 4;
    case WASMICC_CPUNCT_AMP:     *out_op = WASMICC_CBIN_BITAND; return 5;
    case WASMICC_CPUNCT_EQ:      *out_op = WASMICC_CBIN_EQ;     return 6;
    case WASMICC_CPUNCT_NE:      *out_op = WASMICC_CBIN_NE;     return 6;
    case WASMICC_CPUNCT_LT:      *out_op = WASMICC_CBIN_LT;     return 7;
    case WASMICC_CPUNCT_LE:      *out_op = WASMICC_CBIN_LE;     return 7;
    case WASMICC_CPUNCT_GT:      *out_op = WASMICC_CBIN_GT;     return 7;
    case WASMICC_CPUNCT_GE:      *out_op = WASMICC_CBIN_GE;     return 7;
    case WASMICC_CPUNCT_LSHIFT:  *out_op = WASMICC_CBIN_SHL;    return 8;
    case WASMICC_CPUNCT_RSHIFT:  *out_op = WASMICC_CBIN_SHR;    return 8;
    case WASMICC_CPUNCT_PLUS:    *out_op = WASMICC_CBIN_ADD;    return 9;
    case WASMICC_CPUNCT_MINUS:   *out_op = WASMICC_CBIN_SUB;    return 9;
    case WASMICC_CPUNCT_STAR:    *out_op = WASMICC_CBIN_MUL;    return 10;
    case WASMICC_CPUNCT_SLASH:   *out_op = WASMICC_CBIN_DIV;    return 10;
    case WASMICC_CPUNCT_PERCENT: *out_op = WASMICC_CBIN_MOD;    return 10;
    default: return 0;
    }
}

static wasmicc_c_expr *parse_binop(wasmicc_c_parser *p, int min_prec)
{
    wasmicc_c_expr *lhs = parse_unary(p);
    for (;;) {
        const wasmicc_tok *t = peek(p);
        wasmicc_c_binop op;
        int prec;
        wasmicc_c_expr *rhs;
        wasmicc_c_expr *be;

        if (t->kind != WASMICC_TOK_PUNCT) break;
        prec = binop_prec(t->subkind, &op);
        if (prec < min_prec || prec == 0) break;

        advance(p);
        lhs = decay_array(p, lhs);
        rhs = decay_array(p, parse_binop(p, prec + 1));
        be = alloc_expr(p, WASMICC_CEXPR_BINARY, t->span);
        be->as.binary.op = op;
        be->as.binary.lhs = lhs;
        be->as.binary.rhs = rhs;
        if ((lhs->type != NULL && lhs->type->kind == WASMICC_CTYPE_V128) ||
            (rhs->type != NULL && rhs->type->kind == WASMICC_CTYPE_V128)) {
            const char *msg = "operator not supported on v128; use wasm_i32x4_add";
            switch (op) {
            case WASMICC_CBIN_SUB: msg = "operator '-' not supported on v128; use wasm_i32x4_sub"; break;
            case WASMICC_CBIN_MUL: msg = "operator '*' not supported on v128; use wasm_i32x4_mul"; break;
            case WASMICC_CBIN_DIV: msg = "operator '/' not supported on v128; use wasm_f32x4_div"; break;
            case WASMICC_CBIN_BITAND: msg = "operator '&' not supported on v128; use wasm_v128_and"; break;
            case WASMICC_CBIN_BITOR: msg = "operator '|' not supported on v128; use wasm_v128_or"; break;
            case WASMICC_CBIN_BITXOR: msg = "operator '^' not supported on v128; use wasm_v128_xor"; break;
            case WASMICC_CBIN_SHL: msg = "operator '<<' not supported on v128; use wasm_i32x4_shl"; break;
            case WASMICC_CBIN_SHR: msg = "operator '>>' not supported on v128; use wasm_i32x4_shr"; break;
            case WASMICC_CBIN_EQ: msg = "operator '==' not supported on v128; use wasm_i32x4_eq"; break;
            case WASMICC_CBIN_NE: msg = "operator '!=' not supported on v128; use wasm_i32x4_ne"; break;
            case WASMICC_CBIN_LT: msg = "operator '<' not supported on v128; use wasm_i32x4_lt"; break;
            case WASMICC_CBIN_LE: msg = "operator '<=' not supported on v128; use wasm_i32x4_le"; break;
            case WASMICC_CBIN_GT: msg = "operator '>' not supported on v128; use wasm_i32x4_gt"; break;
            case WASMICC_CBIN_GE: msg = "operator '>=' not supported on v128; use wasm_i32x4_ge"; break;
            default: break;
            }
            error_at(p, t->span, msg, NULL);
        }
        if ((op >= WASMICC_CBIN_LT && op <= WASMICC_CBIN_NE) ||
            op == WASMICC_CBIN_LOGAND || op == WASMICC_CBIN_LOGOR) {
            be->type = wasmicc_c_type_prim(WASMICC_CTYPE_INT);
        } else if (op == WASMICC_CBIN_SHL || op == WASMICC_CBIN_SHR) {
            be->type = lhs->type != NULL ? wasmicc_c_type_promote(lhs->type) : wasmicc_c_type_prim(WASMICC_CTYPE_INT);
        } else if (lhs->type != NULL && lhs->type->kind == WASMICC_CTYPE_PTR &&
                   (op == WASMICC_CBIN_ADD || op == WASMICC_CBIN_SUB)) {
            be->type = (rhs->type != NULL && rhs->type->kind == WASMICC_CTYPE_PTR)
                ? wasmicc_c_type_prim(WASMICC_CTYPE_LONG) : lhs->type;
        } else if (rhs->type != NULL && rhs->type->kind == WASMICC_CTYPE_PTR &&
                   op == WASMICC_CBIN_ADD) {
            be->type = rhs->type;
        } else {
            be->type = lhs->type != NULL ? wasmicc_c_type_usual_arith(lhs->type, rhs->type) : wasmicc_c_type_prim(WASMICC_CTYPE_INT);
        }
        lhs = be;
    }
    return lhs;
}

static wasmicc_c_expr *parse_conditional(wasmicc_c_parser *p)
{
    wasmicc_c_expr *cond = parse_binop(p, 1);
    if (match_punct(p, WASMICC_CPUNCT_QUESTION)) {
        wasmicc_c_expr *te = decay_array(p, parse_expr(p));
        wasmicc_c_expr *fe;
        wasmicc_c_expr *qe;
        expect_punct(p, WASMICC_CPUNCT_COLON, "expected ':'", "insert ':'");
        fe = decay_array(p, parse_conditional(p));
        qe = alloc_expr(p, WASMICC_CEXPR_TERNARY, cond->span);
        qe->as.ternary.cond = decay_array(p, cond);
        qe->as.ternary.then_expr = te;
        qe->as.ternary.else_expr = fe;
        if (te->type != NULL && fe->type != NULL &&
            (wasmicc_c_type_is_int(te->type) || wasmicc_c_type_is_float(te->type)) &&
            (wasmicc_c_type_is_int(fe->type) || wasmicc_c_type_is_float(fe->type))) {
            qe->type = wasmicc_c_type_usual_arith(te->type, fe->type);
        } else if (te->type != NULL && fe->type != NULL && wasmicc_c_type_is_int(te->type) &&
                   fe->type->kind == WASMICC_CTYPE_PTR) {
            qe->type = fe->type; /* null pointer constant : pointer */
        } else {
            qe->type = te->type;
        }
        return qe;
    }
    return cond;
}

static wasmicc_c_expr *parse_assign(wasmicc_c_parser *p)
{
    wasmicc_c_expr *lhs = parse_conditional(p);
    const wasmicc_tok *t = peek(p);
    wasmicc_c_binop op;
    int is_assign = 0;

    if (t->kind == WASMICC_TOK_PUNCT) {
        switch (t->subkind) {
        case WASMICC_CPUNCT_ASSIGN:     op = WASMICC_CBIN_ASSIGN;     is_assign = 1; break;
        case WASMICC_CPUNCT_ADD_ASSIGN: op = WASMICC_CBIN_ADD_ASSIGN; is_assign = 1; break;
        case WASMICC_CPUNCT_SUB_ASSIGN: op = WASMICC_CBIN_SUB_ASSIGN; is_assign = 1; break;
        case WASMICC_CPUNCT_MUL_ASSIGN: op = WASMICC_CBIN_MUL_ASSIGN; is_assign = 1; break;
        case WASMICC_CPUNCT_DIV_ASSIGN:    op = WASMICC_CBIN_DIV_ASSIGN; is_assign = 1; break;
        case WASMICC_CPUNCT_MOD_ASSIGN:    op = WASMICC_CBIN_MOD_ASSIGN; is_assign = 1; break;
        case WASMICC_CPUNCT_LSHIFT_ASSIGN: op = WASMICC_CBIN_SHL_ASSIGN; is_assign = 1; break;
        case WASMICC_CPUNCT_RSHIFT_ASSIGN: op = WASMICC_CBIN_SHR_ASSIGN; is_assign = 1; break;
        case WASMICC_CPUNCT_AND_ASSIGN:    op = WASMICC_CBIN_AND_ASSIGN; is_assign = 1; break;
        case WASMICC_CPUNCT_XOR_ASSIGN:    op = WASMICC_CBIN_XOR_ASSIGN; is_assign = 1; break;
        case WASMICC_CPUNCT_OR_ASSIGN:     op = WASMICC_CBIN_OR_ASSIGN;  is_assign = 1; break;
        default: break;
        }
    }
    if (is_assign) {
        wasmicc_c_expr *rhs;
        wasmicc_c_expr *ae;
        advance(p);
        rhs = decay_array(p, parse_assign(p));
        ae = alloc_expr(p, WASMICC_CEXPR_BINARY, t->span);
        ae->as.binary.op = op;
        ae->as.binary.lhs = lhs;
        ae->as.binary.rhs = rhs;
        ae->type = lhs->type;
        return ae;
    }
    return lhs;
}

static wasmicc_c_expr *parse_expr(wasmicc_c_parser *p)
{
    wasmicc_c_expr *lhs = parse_assign(p);
    while (match_punct(p, WASMICC_CPUNCT_COMMA)) {
        wasmicc_c_expr *rhs = parse_assign(p);
        wasmicc_c_expr *ce = alloc_expr(p, WASMICC_CEXPR_BINARY, lhs->span);
        ce->as.binary.op = WASMICC_CBIN_COMMA;
        ce->as.binary.lhs = lhs;
        ce->as.binary.rhs = rhs;
        ce->type = rhs->type;
        lhs = ce;
    }
    return lhs;
}

/* ---------- Statements ---------- */

static wasmicc_c_stmt *alloc_stmt(wasmicc_c_parser *p, wasmicc_c_stmt_kind kind, wasmicc_span span)
{
    wasmicc_c_stmt *s = (wasmicc_c_stmt *)wasmicc_arena_calloc(p->arena, 1u, sizeof(wasmicc_c_stmt));
    if (s != NULL) {
        s->kind = kind;
        s->span = span;
    }
    return s;
}

static wasmicc_c_stmt *parse_block(wasmicc_c_parser *p, int open_new_scope)
{
    wasmicc_span span = peek(p)->span;
    wasmicc_c_stmt **stmts = NULL;
    size_t count = 0u;
    size_t cap = 0u;
    wasmicc_c_stmt *blk;

    expect_punct(p, WASMICC_CPUNCT_LBRACE, "expected '{'", "insert '{'");
    if (open_new_scope) {
        push_scope(p);
    }

    while (!at_eof(p) && !at_punct(p, WASMICC_CPUNCT_RBRACE)) {
        size_t before = p->pos;
        wasmicc_c_stmt *s = parse_stmt(p);
        if (p->pos == before && !at_eof(p) && !at_punct(p, WASMICC_CPUNCT_RBRACE)) {
            advance(p);
        }
        if (count == cap) {
            size_t nc = cap == 0u ? 16u : cap * 2u;
            wasmicc_c_stmt **ns = (wasmicc_c_stmt **)wasmicc_arena_alloc(
                p->arena, nc * sizeof(wasmicc_c_stmt *));
            if (ns == NULL) break;
            if (count > 0u) memcpy(ns, stmts, count * sizeof(wasmicc_c_stmt *));
            stmts = ns;
            cap = nc;
        }
        stmts[count++] = s;
    }
    expect_punct(p, WASMICC_CPUNCT_RBRACE, "expected '}'", "insert '}'");
    if (open_new_scope) {
        pop_scope(p);
    }

    blk = alloc_stmt(p, WASMICC_CSTMT_BLOCK, span);
    blk->as.block.stmts = stmts;
    blk->as.block.count = count;
    return blk;
}

static void append_init_item(
    wasmicc_c_parser *p,
    wasmicc_c_init_item **items,
    size_t *count,
    size_t *cap,
    uint32_t offset,
    const wasmicc_c_field *field,
    const wasmicc_c_type *target_type,
    wasmicc_c_expr *value
)
{
    if (*count == *cap) {
        size_t nc = *cap == 0u ? 8u : *cap * 2u;
        wasmicc_c_init_item *ni = (wasmicc_c_init_item *)wasmicc_arena_alloc(
            p->arena, nc * sizeof(wasmicc_c_init_item));
        if (ni == NULL) {
            return;
        }
        if (*count > 0u) {
            memcpy(ni, *items, *count * sizeof(wasmicc_c_init_item));
        }
        *items = ni;
        *cap = nc;
    }
    (*items)[*count].offset = offset;
    (*items)[*count].field = field;
    (*items)[*count].target_type = target_type;
    (*items)[*count].value = value;
    (*count)++;
}

static void parse_init_brace(
    wasmicc_c_parser *p,
    const wasmicc_c_type *ty,
    uint32_t base_offset,
    wasmicc_c_init_item **items,
    size_t *count,
    size_t *cap,
    uint32_t *out_max_len
)
{
    size_t cur_index = 0u;
    uint32_t max_len = 0u;

    expect_punct(p, WASMICC_CPUNCT_LBRACE, "expected '{'", "insert '{'");
    while (!at_eof(p) && !at_punct(p, WASMICC_CPUNCT_RBRACE)) {
        if (at_punct(p, WASMICC_CPUNCT_DOT) || at_punct(p, WASMICC_CPUNCT_LBRACKET)) {
            const wasmicc_c_type *cur_ty = ty;
            uint32_t cur_off = base_offset;
            const wasmicc_c_field *cur_field = NULL;
            int first_desig = 1;

            while (at_punct(p, WASMICC_CPUNCT_DOT) || at_punct(p, WASMICC_CPUNCT_LBRACKET)) {
                if (match_punct(p, WASMICC_CPUNCT_DOT)) {
                    const wasmicc_tok *id = peek(p);
                    const wasmicc_c_field *f = NULL;
                    if (id->kind == WASMICC_TOK_IDENT) {
                        advance(p);
                        if (cur_ty != NULL && (cur_ty->kind == WASMICC_CTYPE_STRUCT || cur_ty->kind == WASMICC_CTYPE_UNION)) {
                            size_t fi;
                            for (fi = 0u; fi < cur_ty->field_count; ++fi) {
                                if (cur_ty->fields[fi].name != NULL &&
                                    strcmp(cur_ty->fields[fi].name, id->text) == 0) {
                                    f = &cur_ty->fields[fi];
                                    if (first_desig) {
                                        cur_index = fi;
                                    }
                                    break;
                                }
                            }
                        }
                    }
                    if (f != NULL) {
                        cur_off += f->offset;
                        cur_field = f;
                        cur_ty = f->type;
                    } else {
                        error_at(p, id->span, "unknown field in designated initializer", NULL);
                        cur_ty = NULL;
                    }
                    first_desig = 0;
                } else if (match_punct(p, WASMICC_CPUNCT_LBRACKET)) {
                    wasmicc_c_expr *idx_expr = parse_expr(p);
                    int64_t idx = 0;
                    expect_punct(p, WASMICC_CPUNCT_RBRACKET, "expected ']'", "insert ']'");
                    if (eval_const_expr(idx_expr, &idx) && idx >= 0 &&
                        cur_ty != NULL && cur_ty->kind == WASMICC_CTYPE_ARRAY && cur_ty->elem != NULL) {
                        if (first_desig) {
                            cur_index = (size_t)idx;
                            if ((uint32_t)idx + 1u > max_len) {
                                max_len = (uint32_t)idx + 1u;
                            }
                        }
                        cur_off += (uint32_t)idx * cur_ty->elem->size;
                        cur_field = NULL;
                        cur_ty = cur_ty->elem;
                    } else {
                        error_at(p, idx_expr->span, "invalid array designator", NULL);
                        cur_ty = NULL;
                    }
                    first_desig = 0;
                }
            }
            expect_punct(p, WASMICC_CPUNCT_ASSIGN, "expected '=' after designator", "insert '='");
            if (cur_ty != NULL && at_punct(p, WASMICC_CPUNCT_LBRACE) &&
                (cur_ty->kind == WASMICC_CTYPE_ARRAY || cur_ty->kind == WASMICC_CTYPE_STRUCT ||
                 cur_ty->kind == WASMICC_CTYPE_UNION)) {
                parse_init_brace(p, cur_ty, cur_off, items, count, cap, NULL);
            } else if (cur_ty != NULL && cur_ty->kind == WASMICC_CTYPE_ARRAY &&
                       cur_ty->elem != NULL &&
                       (cur_ty->elem->kind == WASMICC_CTYPE_CHAR ||
                        cur_ty->elem->kind == WASMICC_CTYPE_UCHAR ||
                        cur_ty->elem->kind == WASMICC_CTYPE_USHORT ||
                        cur_ty->elem->kind == WASMICC_CTYPE_UINT ||
                        cur_ty->elem->kind == WASMICC_CTYPE_INT) &&
                       peek(p)->kind == WASMICC_TOK_STR_LIT) {
                wasmicc_c_expr *se = parse_primary(p);
                append_init_item(p, items, count, cap, cur_off, cur_field, cur_ty, se);
            } else {
                wasmicc_c_expr *v = decay_array(p, parse_assign(p));
                append_init_item(p, items, count, cap, cur_off, cur_field, cur_ty, v);
            }
            cur_index++;
        } else {
            const wasmicc_c_type *elem_ty = NULL;
            uint32_t elem_off = base_offset;
            const wasmicc_c_field *elem_field = NULL;

            if (ty != NULL && ty->kind == WASMICC_CTYPE_ARRAY) {
                elem_ty = ty->elem;
                elem_off = base_offset + (uint32_t)cur_index * (elem_ty != NULL ? elem_ty->size : 0u);
                if ((uint32_t)cur_index + 1u > max_len) {
                    max_len = (uint32_t)cur_index + 1u;
                }
                cur_index++;
            } else if (ty != NULL && (ty->kind == WASMICC_CTYPE_STRUCT || ty->kind == WASMICC_CTYPE_UNION)) {
                while (cur_index < ty->field_count &&
                       (ty->fields[cur_index].is_promoted ||
                        (ty->kind == WASMICC_CTYPE_STRUCT &&
                         ty->fields[cur_index].is_bitfield && ty->fields[cur_index].name == NULL))) {
                    cur_index++;
                }
                if (cur_index < ty->field_count) {
                    elem_field = &ty->fields[cur_index];
                    elem_ty = elem_field->type;
                    elem_off = base_offset + elem_field->offset;
                    cur_index = (ty->kind == WASMICC_CTYPE_UNION) ? ty->field_count : (cur_index + 1u);
                }
            } else {
                elem_ty = ty;
                cur_index++;
            }

            if (at_punct(p, WASMICC_CPUNCT_LBRACE)) {
                if (elem_ty != NULL && (elem_ty->kind == WASMICC_CTYPE_ARRAY ||
                                        elem_ty->kind == WASMICC_CTYPE_STRUCT ||
                                        elem_ty->kind == WASMICC_CTYPE_UNION)) {
                    parse_init_brace(p, elem_ty, elem_off, items, count, cap, NULL);
                } else {
                    advance(p);
                    if (!at_punct(p, WASMICC_CPUNCT_RBRACE)) {
                        wasmicc_c_expr *v = decay_array(p, parse_assign(p));
                        append_init_item(p, items, count, cap, elem_off, elem_field, elem_ty, v);
                    }
                    expect_punct(p, WASMICC_CPUNCT_RBRACE, "expected '}'", "insert '}'");
                }
            } else if (elem_ty != NULL && elem_ty->kind == WASMICC_CTYPE_ARRAY &&
                       elem_ty->elem != NULL &&
                       (elem_ty->elem->kind == WASMICC_CTYPE_CHAR ||
                        elem_ty->elem->kind == WASMICC_CTYPE_UCHAR ||
                        elem_ty->elem->kind == WASMICC_CTYPE_USHORT ||
                        elem_ty->elem->kind == WASMICC_CTYPE_UINT ||
                        elem_ty->elem->kind == WASMICC_CTYPE_INT) &&
                       peek(p)->kind == WASMICC_TOK_STR_LIT) {
                wasmicc_c_expr *se = parse_primary(p);
                append_init_item(p, items, count, cap, elem_off, elem_field, elem_ty, se);
            } else if (elem_ty != NULL && elem_ty->kind == WASMICC_CTYPE_ARRAY &&
                       elem_ty->elem != NULL && elem_ty->array_len > 0u) {
                uint32_t j;
                for (j = 0u; j < elem_ty->array_len; ++j) {
                    wasmicc_c_expr *v = decay_array(p, parse_assign(p));
                    append_init_item(
                        p, items, count, cap,
                        elem_off + j * elem_ty->elem->size,
                        NULL, elem_ty->elem, v);
                    if (j + 1u < elem_ty->array_len && !match_punct(p, WASMICC_CPUNCT_COMMA)) {
                        break;
                    }
                    if (at_punct(p, WASMICC_CPUNCT_RBRACE)) {
                        break;
                    }
                }
            } else {
                wasmicc_c_expr *v = decay_array(p, parse_assign(p));
                append_init_item(p, items, count, cap, elem_off, elem_field, elem_ty, v);
            }
        }
        if (!match_punct(p, WASMICC_CPUNCT_COMMA)) {
            break;
        }
    }
    expect_punct(p, WASMICC_CPUNCT_RBRACE, "expected '}'", "insert '}'");
    if (out_max_len != NULL) {
        *out_max_len = max_len;
    }
}

static wasmicc_c_expr *parse_initializer(wasmicc_c_parser *p, const wasmicc_c_type **inout_ty)
{
    const wasmicc_c_type *ty = inout_ty != NULL ? *inout_ty : NULL;
    wasmicc_span span = peek(p)->span;

    if (at_punct(p, WASMICC_CPUNCT_LBRACE)) {
        wasmicc_c_init_item *items = NULL;
        size_t count = 0u;
        size_t cap = 0u;
        uint32_t max_len = 0u;
        wasmicc_c_expr *e;

        parse_init_brace(p, ty, 0u, &items, &count, &cap, &max_len);
        if (ty != NULL && ty->kind == WASMICC_CTYPE_ARRAY && ty->array_len == 0u) {
            ty = wasmicc_c_type_array(p->arena, ty->elem, max_len);
            if (inout_ty != NULL) {
                *inout_ty = ty;
            }
        }
        e = alloc_expr(p, WASMICC_CEXPR_INIT_LIST, span);
        e->type = ty;
        e->as.init_list.items = items;
        e->as.init_list.item_count = count;
        return e;
    }

    if (ty != NULL && ty->kind == WASMICC_CTYPE_ARRAY && ty->elem != NULL &&
        (ty->elem->kind == WASMICC_CTYPE_CHAR ||
         ty->elem->kind == WASMICC_CTYPE_UCHAR ||
         ty->elem->kind == WASMICC_CTYPE_USHORT ||
         ty->elem->kind == WASMICC_CTYPE_UINT ||
         ty->elem->kind == WASMICC_CTYPE_INT) &&
        peek(p)->kind == WASMICC_TOK_STR_LIT) {
        wasmicc_c_expr *se = parse_primary(p);
        if (ty->array_len == 0u) {
            uint32_t elem_sz = ty->elem->size > 0u ? ty->elem->size : 1u;
            uint32_t ulen = (uint32_t)((se->as.str_lit.len + 1u) / elem_sz);
            if (ulen == 0u) ulen = 1u;
            ty = wasmicc_c_type_array(p->arena, ty->elem, ulen);
            if (inout_ty != NULL) {
                *inout_ty = ty;
            }
        }
        se->type = ty;
        return se;
    }

    return decay_array(p, parse_assign(p));
}

static wasmicc_c_stmt *parse_local_decl(wasmicc_c_parser *p)
{
    wasmicc_span span = peek(p)->span;
    int is_static = 0, is_extern = 0, is_typedef = 0;
    const wasmicc_c_type *base = parse_type_specifiers(p, &is_static, &is_extern, &is_typedef);
    int infer_auto = p->last_spec_auto;
    int is_ce = p->cur_is_constexpr;
    uint32_t exp_align = p->cur_explicit_align;
    wasmicc_c_stmt **decls = NULL;
    size_t count = 0u;
    size_t cap = 0u;

    for (;;) {
        const char *name = NULL;
        wasmicc_span dspan;
        wasmicc_c_expr *vla_len = NULL;
        const wasmicc_c_type *ty = parse_declarator_vla(p, base, &name, &dspan, NULL, NULL, &vla_len);

        if (is_typedef) {
            if (name != NULL) {
                insert_sym(p, name, ty, WASMICC_CSYM_TYPEDEF, 0, 0, dspan);
            }
        } else if (ty != NULL && ty->kind == WASMICC_CTYPE_FUNC) {
            if (name != NULL && lookup_sym(p, name) == NULL) {
                insert_sym(p, name, ty, WASMICC_CSYM_FUNC, is_static, is_extern, dspan);
            }
        } else {
            wasmicc_c_stmt *st = alloc_stmt(p, WASMICC_CSTMT_VAR_DECL, dspan);
            wasmicc_c_expr *init_expr = NULL;
            if (name != NULL) {
                st->as.var_decl.sym = insert_sym(
                    p, name, ty, WASMICC_CSYM_LOCAL, is_static, is_extern, dspan);
                if (st->as.var_decl.sym != NULL) {
                    st->as.var_decl.sym->vla_len_expr = vla_len;
                    st->as.var_decl.sym->is_constexpr = is_ce;
                    st->as.var_decl.sym->explicit_align = exp_align;
                }
            }
            if (match_punct(p, WASMICC_CPUNCT_ASSIGN)) {
                init_expr = parse_initializer(p, &ty);
                if (infer_auto && ty == base && init_expr != NULL && init_expr->type != NULL) {
                    ty = init_expr->type; /* C23 auto */
                }
                if (st->as.var_decl.sym != NULL) {
                    st->as.var_decl.sym->type = ty;
                    if (is_ce) {
                        int64_t cv = 0;
                        if (eval_const_expr(init_expr, &cv)) {
                            st->as.var_decl.sym->has_const_int = 1;
                            st->as.var_decl.sym->const_int_val = cv;
                        }
                    }
                }
            }
            st->as.var_decl.init = init_expr;
            if (count == cap) {
                size_t nc = cap == 0u ? 4u : cap * 2u;
                wasmicc_c_stmt **nd = (wasmicc_c_stmt **)wasmicc_arena_alloc(
                    p->arena, nc * sizeof(wasmicc_c_stmt *));
                if (nd != NULL) {
                    if (count > 0u) memcpy(nd, decls, count * sizeof(wasmicc_c_stmt *));
                    decls = nd;
                    cap = nc;
                }
            }
            if (decls != NULL) {
                decls[count++] = st;
            }
        }
        if (!match_punct(p, WASMICC_CPUNCT_COMMA)) {
            break;
        }
    }

    expect_punct(p, WASMICC_CPUNCT_SEMI, "expected ';' after declaration", "insert ';'");
    if (is_typedef || count == 0u) {
        return alloc_stmt(p, WASMICC_CSTMT_EMPTY, span);
    }
    if (count == 1u) {
        return decls[0];
    }
    {
        wasmicc_c_stmt *blk = alloc_stmt(p, WASMICC_CSTMT_BLOCK, span);
        blk->as.block.stmts = decls;
        blk->as.block.count = count;
        return blk;
    }
}

static wasmicc_c_stmt *parse_stmt(wasmicc_c_parser *p)
{
    const wasmicc_tok *t;

    parse_attributes(p, NULL);
    t = peek(p);

    if (at_punct(p, WASMICC_CPUNCT_LBRACE)) {
        return parse_block(p, 1);
    }
    if (match_punct(p, WASMICC_CPUNCT_SEMI)) {
        return alloc_stmt(p, WASMICC_CSTMT_EMPTY, t->span);
    }
    if (match_kw(p, WASMICC_CKW_STATIC_ASSERT) || match_kw(p, WASMICC_CKW_C23_STATIC_ASSERT)) {
        parse_static_assert(p);
        return alloc_stmt(p, WASMICC_CSTMT_EMPTY, t->span);
    }
    if (is_type_start(p)) {
        return parse_local_decl(p);
    }
    if (match_kw(p, WASMICC_CKW_IF)) {
        wasmicc_c_stmt *s = alloc_stmt(p, WASMICC_CSTMT_IF, t->span);
        expect_punct(p, WASMICC_CPUNCT_LPAREN, "expected '(' after 'if'", "insert '('");
        s->as.if_stmt.cond = decay_array(p, parse_expr(p));
        expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')'", "insert ')'");
        s->as.if_stmt.then_branch = parse_stmt(p);
        if (match_kw(p, WASMICC_CKW_ELSE)) {
            s->as.if_stmt.else_branch = parse_stmt(p);
        }
        return s;
    }
    if (match_kw(p, WASMICC_CKW_WHILE)) {
        wasmicc_c_stmt *s = alloc_stmt(p, WASMICC_CSTMT_WHILE, t->span);
        expect_punct(p, WASMICC_CPUNCT_LPAREN, "expected '(' after 'while'", "insert '('");
        s->as.while_stmt.cond = decay_array(p, parse_expr(p));
        expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')'", "insert ')'");
        p->loop_depth++;
        p->break_depth++;
        s->as.while_stmt.body = parse_stmt(p);
        p->break_depth--;
        p->loop_depth--;
        return s;
    }
    if (match_kw(p, WASMICC_CKW_DO)) {
        wasmicc_c_stmt *s = alloc_stmt(p, WASMICC_CSTMT_DO_WHILE, t->span);
        p->loop_depth++;
        p->break_depth++;
        s->as.while_stmt.body = parse_stmt(p);
        p->break_depth--;
        p->loop_depth--;
        if (!match_kw(p, WASMICC_CKW_WHILE)) {
            error_at(p, peek(p)->span, "expected 'while' in do-while loop", NULL);
        }
        expect_punct(p, WASMICC_CPUNCT_LPAREN, "expected '('", "insert '('");
        s->as.while_stmt.cond = decay_array(p, parse_expr(p));
        expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')'", "insert ')'");
        expect_punct(p, WASMICC_CPUNCT_SEMI, "expected ';'", "insert ';'");
        return s;
    }
    if (match_kw(p, WASMICC_CKW_FOR)) {
        wasmicc_c_stmt *s = alloc_stmt(p, WASMICC_CSTMT_FOR, t->span);
        push_scope(p);
        expect_punct(p, WASMICC_CPUNCT_LPAREN, "expected '(' after 'for'", "insert '('");
        if (is_type_start(p)) {
            s->as.for_stmt.init = parse_local_decl(p);
        } else if (!match_punct(p, WASMICC_CPUNCT_SEMI)) {
            wasmicc_c_stmt *es = alloc_stmt(p, WASMICC_CSTMT_EXPR, peek(p)->span);
            es->as.expr_stmt.expr = parse_expr(p);
            s->as.for_stmt.init = es;
            expect_punct(p, WASMICC_CPUNCT_SEMI, "expected ';'", "insert ';'");
        }
        if (!at_punct(p, WASMICC_CPUNCT_SEMI)) {
            s->as.for_stmt.cond = decay_array(p, parse_expr(p));
        }
        expect_punct(p, WASMICC_CPUNCT_SEMI, "expected ';'", "insert ';'");
        if (!at_punct(p, WASMICC_CPUNCT_RPAREN)) {
            s->as.for_stmt.step = parse_expr(p);
        }
        expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')'", "insert ')'");
        p->loop_depth++;
        p->break_depth++;
        s->as.for_stmt.body = parse_stmt(p);
        p->break_depth--;
        p->loop_depth--;
        pop_scope(p);
        return s;
    }
    if (match_kw(p, WASMICC_CKW_SWITCH)) {
        wasmicc_c_stmt *s = alloc_stmt(p, WASMICC_CSTMT_SWITCH, t->span);
        expect_punct(p, WASMICC_CPUNCT_LPAREN, "expected '(' after 'switch'", "insert '('");
        s->as.switch_stmt.expr = decay_array(p, parse_expr(p));
        expect_punct(p, WASMICC_CPUNCT_RPAREN, "expected ')'", "insert ')'");
        p->break_depth++;
        s->as.switch_stmt.body = parse_stmt(p);
        p->break_depth--;
        return s;
    }
    if (match_kw(p, WASMICC_CKW_CASE)) {
        wasmicc_c_stmt *s = alloc_stmt(p, WASMICC_CSTMT_CASE, t->span);
        wasmicc_c_expr *ce = parse_conditional(p);
        int64_t v = 0;
        if (!eval_const_expr(ce, &v)) {
            error_at(p, t->span, "case label does not reduce to an integer constant", NULL);
        }
        s->as.case_stmt.val = v;
        s->as.case_stmt.is_default = 0;
        expect_punct(p, WASMICC_CPUNCT_COLON, "expected ':' after case label", "insert ':'");
        s->as.case_stmt.stmt = parse_stmt(p);
        return s;
    }
    if (match_kw(p, WASMICC_CKW_DEFAULT)) {
        wasmicc_c_stmt *s = alloc_stmt(p, WASMICC_CSTMT_CASE, t->span);
        s->as.case_stmt.is_default = 1;
        expect_punct(p, WASMICC_CPUNCT_COLON, "expected ':' after default", "insert ':'");
        s->as.case_stmt.stmt = parse_stmt(p);
        return s;
    }
    if (match_kw(p, WASMICC_CKW_BREAK)) {
        if (p->break_depth == 0) {
            error_at(p, t->span, "'break' statement not in loop or switch", NULL);
        }
        expect_punct(p, WASMICC_CPUNCT_SEMI, "expected ';'", "insert ';'");
        return alloc_stmt(p, WASMICC_CSTMT_BREAK, t->span);
    }
    if (match_kw(p, WASMICC_CKW_CONTINUE)) {
        if (p->loop_depth == 0) {
            error_at(p, t->span, "'continue' statement not in loop", NULL);
        }
        expect_punct(p, WASMICC_CPUNCT_SEMI, "expected ';'", "insert ';'");
        return alloc_stmt(p, WASMICC_CSTMT_CONTINUE, t->span);
    }
    if (t->kind == WASMICC_TOK_IDENT &&
        (strcmp(t->text, "asm") == 0 || strcmp(t->text, "__asm") == 0 || strcmp(t->text, "__asm__") == 0)) {
        error_at(p, t->span, "inline assembly is not supported", NULL);
        advance(p);
        while (!at_eof(p) && !at_punct(p, WASMICC_CPUNCT_SEMI)) {
            advance(p);
        }
        match_punct(p, WASMICC_CPUNCT_SEMI);
        return alloc_stmt(p, WASMICC_CSTMT_EMPTY, t->span);
    }
    if (match_kw(p, WASMICC_CKW_GOTO)) {
        wasmicc_c_stmt *s = alloc_stmt(p, WASMICC_CSTMT_GOTO, t->span);
        const wasmicc_tok *lbl = peek(p);
        if (lbl->kind == WASMICC_TOK_IDENT) {
            s->as.goto_stmt.label = lbl->text;
            advance(p);
        } else {
            error_at(p, lbl->span, "expected label identifier after 'goto'", NULL);
        }
        expect_punct(p, WASMICC_CPUNCT_SEMI, "expected ';'", "insert ';'");
        return s;
    }
    if (t->kind == WASMICC_TOK_IDENT &&
        peek_at(p, 1u)->kind == WASMICC_TOK_PUNCT &&
        peek_at(p, 1u)->subkind == WASMICC_CPUNCT_COLON) {
        wasmicc_c_stmt *s = alloc_stmt(p, WASMICC_CSTMT_LABEL, t->span);
        s->as.label_stmt.name = t->text;
        advance(p); /* ident */
        advance(p); /* ':' */
        s->as.label_stmt.stmt = parse_stmt(p);
        return s;
    }
    if (match_kw(p, WASMICC_CKW_RETURN)) {
        wasmicc_c_stmt *s = alloc_stmt(p, WASMICC_CSTMT_RETURN, t->span);
        if (!at_punct(p, WASMICC_CPUNCT_SEMI)) {
            s->as.ret_stmt.expr = decay_array(p, parse_expr(p));
        }
        expect_punct(p, WASMICC_CPUNCT_SEMI, "expected ';' after return", "insert ';'");
        return s;
    }

    {
        size_t before = p->pos;
        wasmicc_c_stmt *s = alloc_stmt(p, WASMICC_CSTMT_EXPR, t->span);
        s->as.expr_stmt.expr = parse_expr(p);
        if (s->as.expr_stmt.expr == NULL && p->pos == before &&
            !at_eof(p) && !at_punct(p, WASMICC_CPUNCT_RBRACE)) {
            sync_to_stmt_end(p);
            if (p->pos == before && !at_eof(p) && !at_punct(p, WASMICC_CPUNCT_RBRACE)) {
                advance(p);
            }
            return s;
        }
        expect_punct(p, WASMICC_CPUNCT_SEMI, "expected ';' after expression", "insert ';'");
        return s;
    }
}

/* ---------- Semantic warnings pass (FR-DIAG-06) ---------- */

static int stmt_always_returns(const wasmicc_c_tu *tu, const wasmicc_c_stmt *s);
typedef struct wasmicc_warn_ctx {
    wasmicc_diag_list *diags;
    const wasmicc_c_tu *tu;
    const wasmicc_c_sym *locals[256];
    uint8_t state[256]; /* 0 = uninit, 1 = init, 2 = warned */
    size_t count;
} wasmicc_warn_ctx;

static int warn_find_local(const wasmicc_warn_ctx *w, const wasmicc_c_sym *sym)
{
    size_t i;
    if (sym == NULL) return -1;
    for (i = 0u; i < w->count; ++i) {
        if (w->locals[i] == sym) return (int)i;
    }
    return -1;
}

static void warn_mark_all_init(wasmicc_warn_ctx *w)
{
    size_t i;
    for (i = 0u; i < w->count; ++i) {
        w->state[i] = 1u;
    }
}

static int expr_is_local_storage(const wasmicc_c_expr *e)
{
    if (e == NULL) return 0;
    if (e->kind == WASMICC_CEXPR_IDENT && e->as.ident.sym != NULL) {
        const wasmicc_c_sym *s = e->as.ident.sym;
        return (s->kind == WASMICC_CSYM_LOCAL || s->kind == WASMICC_CSYM_PARAM) && !s->is_static;
    }
    if (e->kind == WASMICC_CEXPR_MEMBER && !e->as.member.is_arrow) {
        return expr_is_local_storage(e->as.member.base);
    }
    if (e->kind == WASMICC_CEXPR_INDEX) {
        const wasmicc_c_expr *b = e->as.index_op.base;
        if (b != NULL && b->kind == WASMICC_CEXPR_IDENT && b->as.ident.sym != NULL &&
            b->as.ident.sym->type != NULL && b->as.ident.sym->type->kind == WASMICC_CTYPE_ARRAY) {
            return expr_is_local_storage(b);
        }
    }
    return 0;
}

static int expr_is_local_addr(const wasmicc_c_expr *e)
{
    if (e == NULL) return 0;
    if (e->kind == WASMICC_CEXPR_UNARY && e->as.unary.op == WASMICC_CUNOP_ADDR) {
        return expr_is_local_storage(e->as.unary.operand);
    }
    if (e->kind == WASMICC_CEXPR_IDENT && e->as.ident.sym != NULL) {
        const wasmicc_c_sym *s = e->as.ident.sym;
        if ((s->kind == WASMICC_CSYM_LOCAL || s->kind == WASMICC_CSYM_PARAM) &&
            !s->is_static && s->type != NULL && s->type->kind == WASMICC_CTYPE_ARRAY) {
            return 1;
        }
    }
    if (e->kind == WASMICC_CEXPR_CAST) {
        return expr_is_local_addr(e->as.cast.expr);
    }
    return 0;
}

static void warn_check_expr(wasmicc_warn_ctx *w, const wasmicc_c_expr *e)
{
    size_t i;
    if (e == NULL) return;
    switch (e->kind) {
    case WASMICC_CEXPR_IDENT: {
        int idx = warn_find_local(w, e->as.ident.sym);
        if (idx >= 0 && w->state[idx] == 0u) {
            char msg[160] = "variable '";
            char fix[160] = "give '";
            buf_append(msg, sizeof msg, e->as.ident.sym->name);
            buf_append(msg, sizeof msg, "' is uninitialized when used here");
            buf_append(fix, sizeof fix, e->as.ident.sym->name);
            buf_append(fix, sizeof fix, "' a value where it is declared");
            wasmicc_diag_add(w->diags, WASMICC_DIAG_WARNING, e->span, msg, fix);
            w->state[idx] = 2u;
        }
        break;
    }
    case WASMICC_CEXPR_UNARY:
        warn_check_expr(w, e->as.unary.operand);
        break;
    case WASMICC_CEXPR_BINARY:
        if (e->as.binary.op == WASMICC_CBIN_ASSIGN) {
            warn_check_expr(w, e->as.binary.rhs);
            if (e->as.binary.lhs != NULL && e->as.binary.lhs->kind == WASMICC_CEXPR_IDENT) {
                int idx = warn_find_local(w, e->as.binary.lhs->as.ident.sym);
                if (idx >= 0) w->state[idx] = 1u;
            } else {
                warn_check_expr(w, e->as.binary.lhs);
            }
        } else if (e->as.binary.op == WASMICC_CBIN_LOGAND || e->as.binary.op == WASMICC_CBIN_LOGOR) {
            uint8_t saved[256];
            warn_check_expr(w, e->as.binary.lhs);
            if (w->count > 0u) memcpy(saved, w->state, w->count);
            warn_check_expr(w, e->as.binary.rhs);
            for (i = 0u; i < w->count; ++i) {
                if (saved[i] == 0u && w->state[i] == 1u) w->state[i] = 0u;
            }
        } else {
            warn_check_expr(w, e->as.binary.lhs);
            warn_check_expr(w, e->as.binary.rhs);
        }
        break;
    case WASMICC_CEXPR_TERNARY: {
        uint8_t pre[256], after_then[256];
        warn_check_expr(w, e->as.ternary.cond);
        if (w->count > 0u) memcpy(pre, w->state, w->count);
        warn_check_expr(w, e->as.ternary.then_expr);
        if (w->count > 0u) memcpy(after_then, w->state, w->count);
        if (w->count > 0u) memcpy(w->state, pre, w->count);
        warn_check_expr(w, e->as.ternary.else_expr);
        for (i = 0u; i < w->count; ++i) {
            if (after_then[i] == 1u && w->state[i] == 1u) w->state[i] = 1u;
            else if (after_then[i] == 2u || w->state[i] == 2u) w->state[i] = 2u;
            else w->state[i] = pre[i];
        }
        break;
    }
    case WASMICC_CEXPR_CAST:
        warn_check_expr(w, e->as.cast.expr);
        break;
    case WASMICC_CEXPR_CALL:
        warn_check_expr(w, e->as.call.callee);
        for (i = 0u; i < e->as.call.arg_count; ++i) {
            warn_check_expr(w, e->as.call.args[i]);
        }
        break;
    case WASMICC_CEXPR_INDEX:
        warn_check_expr(w, e->as.index_op.base);
        warn_check_expr(w, e->as.index_op.index);
        break;
    case WASMICC_CEXPR_MEMBER:
        warn_check_expr(w, e->as.member.base);
        break;
    case WASMICC_CEXPR_INIT_LIST:
        for (i = 0u; i < e->as.init_list.item_count; ++i) {
            warn_check_expr(w, e->as.init_list.items[i].value);
        }
        break;
    case WASMICC_CEXPR_COMPOUND_LIT:
        warn_check_expr(w, e->as.compound_lit.init);
        break;
    default:
        break;
    }
}

static void warn_check_stmt(wasmicc_warn_ctx *w, const wasmicc_c_stmt *s)
{
    size_t i;
    if (s == NULL) return;
    switch (s->kind) {
    case WASMICC_CSTMT_EXPR:
        warn_check_expr(w, s->as.expr_stmt.expr);
        break;
    case WASMICC_CSTMT_BLOCK:
        for (i = 0u; i < s->as.block.count; ++i) {
            warn_check_stmt(w, s->as.block.stmts[i]);
        }
        break;
    case WASMICC_CSTMT_VAR_DECL: {
        const wasmicc_c_sym *sym = s->as.var_decl.sym;
        if (s->as.var_decl.init != NULL) {
            warn_check_expr(w, s->as.var_decl.init);
        }
        if (sym != NULL && sym->kind == WASMICC_CSYM_LOCAL &&
            !sym->is_static && !sym->is_extern && !sym->addr_taken &&
            sym->vla_len_expr == NULL && wasmicc_c_type_is_scalar(sym->type) &&
            w->count < 256u) {
            w->locals[w->count] = sym;
            w->state[w->count] = (s->as.var_decl.init != NULL) ? 1u : 0u;
            w->count++;
        }
        break;
    }
    case WASMICC_CSTMT_IF: {
        uint8_t pre[256], after_then[256];
        int then_ends;
        warn_check_expr(w, s->as.if_stmt.cond);
        if (w->count > 0u) memcpy(pre, w->state, w->count);
        warn_check_stmt(w, s->as.if_stmt.then_branch);
        if (w->count > 0u) memcpy(after_then, w->state, w->count);
        /* A branch that never falls through (return, exit, ...) does not affect the state after the if. */
        then_ends = stmt_always_returns(w->tu, s->as.if_stmt.then_branch);
        if (s->as.if_stmt.else_branch != NULL) {
            int else_ends;
            if (w->count > 0u) memcpy(w->state, pre, w->count);
            warn_check_stmt(w, s->as.if_stmt.else_branch);
            else_ends = stmt_always_returns(w->tu, s->as.if_stmt.else_branch);
            for (i = 0u; i < w->count; ++i) {
                if (after_then[i] == 2u || w->state[i] == 2u) w->state[i] = 2u;
                else if (then_ends && !else_ends) { /* keep the else state */ }
                else if (else_ends && !then_ends) w->state[i] = after_then[i];
                else if (after_then[i] == 1u && w->state[i] == 1u) w->state[i] = 1u;
                else w->state[i] = pre[i];
            }
        } else {
            for (i = 0u; i < w->count; ++i) {
                if (after_then[i] == 2u) w->state[i] = 2u;
                else w->state[i] = pre[i];
            }
        }
        break;
    }
    case WASMICC_CSTMT_WHILE: {
        uint8_t pre[256];
        warn_check_expr(w, s->as.while_stmt.cond);
        if (w->count > 0u) memcpy(pre, w->state, w->count);
        warn_check_stmt(w, s->as.while_stmt.body);
        for (i = 0u; i < w->count; ++i) {
            if (w->state[i] != 2u) w->state[i] = pre[i];
        }
        break;
    }
    case WASMICC_CSTMT_DO_WHILE:
        warn_check_stmt(w, s->as.while_stmt.body);
        warn_check_expr(w, s->as.while_stmt.cond);
        break;
    case WASMICC_CSTMT_FOR: {
        uint8_t pre[256];
        warn_check_stmt(w, s->as.for_stmt.init);
        warn_check_expr(w, s->as.for_stmt.cond);
        if (w->count > 0u) memcpy(pre, w->state, w->count);
        warn_check_stmt(w, s->as.for_stmt.body);
        warn_check_expr(w, s->as.for_stmt.step);
        for (i = 0u; i < w->count; ++i) {
            if (w->state[i] != 2u) w->state[i] = pre[i];
        }
        break;
    }
    case WASMICC_CSTMT_SWITCH:
        warn_check_expr(w, s->as.switch_stmt.expr);
        warn_mark_all_init(w);
        warn_check_stmt(w, s->as.switch_stmt.body);
        break;
    case WASMICC_CSTMT_CASE:
        warn_mark_all_init(w);
        warn_check_stmt(w, s->as.case_stmt.stmt);
        break;
    case WASMICC_CSTMT_LABEL:
        warn_mark_all_init(w);
        warn_check_stmt(w, s->as.label_stmt.stmt);
        break;
    case WASMICC_CSTMT_RETURN:
        if (s->as.ret_stmt.expr != NULL) {
            warn_check_expr(w, s->as.ret_stmt.expr);
            if (expr_is_local_addr(s->as.ret_stmt.expr)) {
                wasmicc_diag_add(
                    w->diags, WASMICC_DIAG_WARNING, s->as.ret_stmt.expr->span,
                    "returning address of local variable", NULL);
            }
        }
        break;
    default:
        break;
    }
}

/* True if s contains a break that leaves s itself (not one inside a nested loop or switch). */
static int stmt_has_own_break(const wasmicc_c_stmt *s)
{
    size_t i;
    if (s == NULL) return 0;
    switch (s->kind) {
    case WASMICC_CSTMT_BREAK:
        return 1;
    case WASMICC_CSTMT_BLOCK:
        for (i = 0u; i < s->as.block.count; ++i) {
            if (stmt_has_own_break(s->as.block.stmts[i])) return 1;
        }
        return 0;
    case WASMICC_CSTMT_IF:
        return stmt_has_own_break(s->as.if_stmt.then_branch) || stmt_has_own_break(s->as.if_stmt.else_branch);
    case WASMICC_CSTMT_LABEL:
        return stmt_has_own_break(s->as.label_stmt.stmt);
    case WASMICC_CSTMT_CASE:
        return stmt_has_own_break(s->as.case_stmt.stmt);
    default:
        return 0; /* loops and switches own the breaks inside them */
    }
}

/* True if s contains a default label belonging to this switch body. */
static int stmt_has_default(const wasmicc_c_stmt *s)
{
    size_t i;
    if (s == NULL) return 0;
    switch (s->kind) {
    case WASMICC_CSTMT_CASE:
        return s->as.case_stmt.is_default || stmt_has_default(s->as.case_stmt.stmt);
    case WASMICC_CSTMT_BLOCK:
        for (i = 0u; i < s->as.block.count; ++i) {
            if (stmt_has_default(s->as.block.stmts[i])) return 1;
        }
        return 0;
    case WASMICC_CSTMT_LABEL:
        return stmt_has_default(s->as.label_stmt.stmt);
    case WASMICC_CSTMT_IF:
        return stmt_has_default(s->as.if_stmt.then_branch) || stmt_has_default(s->as.if_stmt.else_branch);
    default:
        return 0;
    }
}

/* True if e is a call to a function that never returns (exit, abort, or one declared _Noreturn). */
static int expr_is_noreturn_call(const wasmicc_c_tu *tu, const wasmicc_c_expr *e)
{
    static const char *const names[] = { "exit", "abort", "_Exit", "quick_exit", "__builtin_unreachable", "__builtin_trap" };
    const char *name;
    size_t i;
    if (e == NULL) return 0;
    if (e->kind == WASMICC_CEXPR_BUILTIN_TRAP) return 1;
    if (e->kind != WASMICC_CEXPR_CALL || e->as.call.callee == NULL ||
        e->as.call.callee->kind != WASMICC_CEXPR_IDENT || e->as.call.callee->as.ident.sym == NULL) {
        return 0;
    }
    name = e->as.call.callee->as.ident.sym->name;
    if (name == NULL) return 0;
    for (i = 0u; i < sizeof(names) / sizeof(names[0]); ++i) {
        if (strcmp(name, names[i]) == 0) return 1;
    }
    for (i = 0u; tu != NULL && i < tu->decl_count; ++i) {
        const wasmicc_c_decl *d = tu->decls[i];
        if (d != NULL && d->is_noreturn && d->sym != NULL && d->sym->name != NULL && strcmp(d->sym->name, name) == 0) {
            return 1;
        }
    }
    return 0;
}

/* True if control can never run off the end of s: it returns, traps, calls a noreturn function,
   loops forever with no break, or is a switch with a default whose every path does one of these. */
static int stmt_always_returns(const wasmicc_c_tu *tu, const wasmicc_c_stmt *s)
{
    size_t i;
    int64_t v;
    if (s == NULL) return 0;
    switch (s->kind) {
    case WASMICC_CSTMT_RETURN:
        return 1;
    case WASMICC_CSTMT_BLOCK: {
        /* Code after a return is dead until a case or goto label makes it reachable again. */
        int dead = 0;
        for (i = 0u; i < s->as.block.count; ++i) {
            const wasmicc_c_stmt *c = s->as.block.stmts[i];
            if (c != NULL && (c->kind == WASMICC_CSTMT_CASE || c->kind == WASMICC_CSTMT_LABEL)) dead = 0;
            if (!dead) dead = stmt_always_returns(tu, c);
        }
        return dead;
    }
    case WASMICC_CSTMT_IF:
        return s->as.if_stmt.else_branch != NULL &&
               stmt_always_returns(tu, s->as.if_stmt.then_branch) &&
               stmt_always_returns(tu, s->as.if_stmt.else_branch);
    case WASMICC_CSTMT_LABEL:
        return stmt_always_returns(tu, s->as.label_stmt.stmt);
    case WASMICC_CSTMT_CASE:
        return stmt_always_returns(tu, s->as.case_stmt.stmt);
    case WASMICC_CSTMT_EXPR:
        return expr_is_noreturn_call(tu, s->as.expr_stmt.expr);
    case WASMICC_CSTMT_WHILE:
    case WASMICC_CSTMT_DO_WHILE:
        return eval_const_expr(s->as.while_stmt.cond, &v) && v != 0 && !stmt_has_own_break(s->as.while_stmt.body);
    case WASMICC_CSTMT_FOR:
        return (s->as.for_stmt.cond == NULL || (eval_const_expr(s->as.for_stmt.cond, &v) && v != 0)) &&
               !stmt_has_own_break(s->as.for_stmt.body);
    case WASMICC_CSTMT_SWITCH:
        /* Cases fall through to the next, so the body's end decides, unless a break leaves early. */
        return stmt_has_default(s->as.switch_stmt.body) &&
               !stmt_has_own_break(s->as.switch_stmt.body) &&
               stmt_always_returns(tu, s->as.switch_stmt.body);
    default:
        return 0;
    }
}

static void check_tu_warnings(wasmicc_diag_list *diags, const wasmicc_c_tu *tu)
{
    size_t i;
    if (diags == NULL || tu == NULL) return;
    for (i = 0u; i < tu->decl_count; ++i) {
        const wasmicc_c_decl *d = tu->decls[i];
        if (d != NULL && d->kind == WASMICC_CDECL_FUNC && d->body != NULL) {
            wasmicc_warn_ctx w;
            memset(&w, 0, sizeof(w));
            w.diags = diags;
            w.tu = tu;
            warn_check_stmt(&w, d->body);
            if (d->sym != NULL && d->sym->type != NULL &&
                d->sym->type->kind == WASMICC_CTYPE_FUNC &&
                d->sym->type->ret != NULL &&
                d->sym->type->ret->kind != WASMICC_CTYPE_VOID &&
                !d->is_noreturn &&
                (d->sym->name == NULL || strcmp(d->sym->name, "main") != 0) &&
                !stmt_always_returns(tu, d->body)) {
                wasmicc_diag_add(
                    diags, WASMICC_DIAG_WARNING, d->span,
                    "non-void function does not return a value in all control paths", NULL);
            }
        }
    }
}

/* ---------- Top-level declarations ---------- */

int wasmicc_c_parse(
    wasmicc_arena *arena,
    wasmicc_diag_list *diags,
    const wasmicc_tok *tokens,
    size_t token_count,
    const char *std_name,
    wasmicc_c_tu *out_tu
)
{
    wasmicc_c_parser p;
    wasmicc_c_decl **decls = NULL;
    size_t decl_count = 0u;
    size_t decl_cap = 0u;
    int c23_kw = 1;

    if (arena == NULL || tokens == NULL || token_count == 0u || out_tu == NULL) {
        return 0;
    }

    if (std_name != NULL &&
        (strcmp(std_name, "c99") == 0 || strcmp(std_name, "gnu99") == 0 ||
         strcmp(std_name, "c11") == 0 || strcmp(std_name, "gnu11") == 0 ||
         strcmp(std_name, "c17") == 0 || strcmp(std_name, "c18") == 0 ||
         strcmp(std_name, "gnu17") == 0)) {
        c23_kw = 0;
    }

    if (!c23_kw) {
        wasmicc_tok *demoted = (wasmicc_tok *)wasmicc_arena_alloc(
            arena, token_count * sizeof(wasmicc_tok));
        if (demoted != NULL) {
            size_t ti;
            memcpy(demoted, tokens, token_count * sizeof(wasmicc_tok));
            for (ti = 0u; ti < token_count; ++ti) {
                if (demoted[ti].kind == WASMICC_TOK_KEYWORD &&
                    demoted[ti].subkind >= WASMICC_CKW_C23_BOOL &&
                    demoted[ti].subkind <= WASMICC_CKW_C23_ALIGNOF) {
                    demoted[ti].kind = WASMICC_TOK_IDENT;
                    demoted[ti].subkind = 0u;
                }
            }
            tokens = demoted;
        }
    }

    memset(&p, 0, sizeof(p));
    p.arena = arena;
    p.diags = diags;
    p.tokens = tokens;
    p.count = token_count;
    p.c23_keywords = c23_kw;
    push_scope(&p);
    {
        wasmicc_span zspan;
        memset(&zspan, 0, sizeof(zspan));
        insert_sym(
            &p,
            "__builtin_va_list",
            wasmicc_c_type_ptr(arena, wasmicc_c_type_prim(WASMICC_CTYPE_CHAR)),
            WASMICC_CSYM_TYPEDEF,
            0,
            0,
            zspan
        );
        insert_sym(
            &p,
            "__v128_t",
            wasmicc_c_type_prim(WASMICC_CTYPE_V128),
            WASMICC_CSYM_TYPEDEF,
            0,
            0,
            zspan
        );
    }

    {
        size_t prev_pos = (size_t)-1;
        while (!at_eof(&p)) {
            if (p.pos == prev_pos) {
                advance(&p);
                continue;
            }
            prev_pos = p.pos;
        wasmicc_c_attrs attrs;
        int is_static = 0, is_extern = 0, is_typedef = 0;
        int g_is_nr = 0;
        const wasmicc_c_type *base;
        const char *name = NULL;
        wasmicc_span dspan;
        wasmicc_c_sym **params = NULL;
        size_t param_count = 0u;
        const wasmicc_c_type *ty;

        if (match_punct(&p, WASMICC_CPUNCT_SEMI)) {
            continue;
        }
        if (match_kw(&p, WASMICC_CKW_STATIC_ASSERT) || match_kw(&p, WASMICC_CKW_C23_STATIC_ASSERT)) {
            parse_static_assert(&p);
            continue;
        }

        memset(&attrs, 0, sizeof(attrs));
        p.cur_is_noreturn = 0;
        parse_attributes(&p, &attrs);
        base = parse_type_specifiers(&p, &is_static, &is_extern, &is_typedef);
        {
            int g_is_ce = p.cur_is_constexpr;
            uint32_t g_exp_align = p.cur_explicit_align;
            g_is_nr = p.cur_is_noreturn;
            if (base == NULL) {
                size_t before = p.pos;
                error_at_tok(&p, peek(&p), "expected declaration", NULL);
                sync_to_stmt_end(&p);
                if (p.pos == before && !at_eof(&p)) {
                    advance(&p);
                }
                continue;
            }
            parse_attributes(&p, &attrs);

            if (at_punct(&p, WASMICC_CPUNCT_SEMI)) {
                /* Forward struct/union declaration or empty typedef-less tag def. */
                advance(&p);
                continue;
            }

            ty = parse_declarator(&p, base, &name, &dspan, &params, &param_count);
            parse_attributes(&p, &attrs);

            if (is_typedef) {
                if (name != NULL) {
                    insert_sym(&p, name, ty, WASMICC_CSYM_TYPEDEF, 0, 0, dspan);
                }
                expect_punct(&p, WASMICC_CPUNCT_SEMI, "expected ';' after typedef", "insert ';'");
                continue;
            }

            if (ty == NULL || ty->kind != WASMICC_CTYPE_FUNC) {
                for (;;) {
                    wasmicc_c_expr *init_expr = NULL;
                    wasmicc_c_sym *gsym;
                    wasmicc_c_decl *d = (wasmicc_c_decl *)wasmicc_arena_calloc(
                        p.arena, 1u, sizeof(wasmicc_c_decl));
                    if (match_punct(&p, WASMICC_CPUNCT_ASSIGN)) {
                        init_expr = parse_initializer(&p, &ty);
                    }
                    gsym = name != NULL
                        ? insert_sym(&p, name, ty, WASMICC_CSYM_GLOBAL, is_static, is_extern, dspan)
                        : NULL;
                    if (gsym != NULL) {
                        gsym->is_constexpr = g_is_ce;
                        gsym->explicit_align = g_exp_align;
                        if (g_is_ce && init_expr != NULL) {
                            int64_t cv = 0;
                            if (eval_const_expr(init_expr, &cv)) {
                                gsym->has_const_int = 1;
                                gsym->const_int_val = cv;
                            }
                        }
                    }
                    d->kind = WASMICC_CDECL_GLOBAL_VAR;
                    d->sym = gsym;
                    d->span = dspan;
                    d->init = init_expr;
                    if (decl_count == decl_cap) {
                        size_t nc = decl_cap == 0u ? 16u : decl_cap * 2u;
                        wasmicc_c_decl **nd = (wasmicc_c_decl **)wasmicc_arena_alloc(
                            p.arena, nc * sizeof(wasmicc_c_decl *));
                        if (nd != NULL) {
                            if (decl_count > 0u) memcpy(nd, decls, decl_count * sizeof(wasmicc_c_decl *));
                            decls = nd;
                            decl_cap = nc;
                        }
                    }
                    if (decls != NULL) {
                        decls[decl_count++] = d;
                    }
                    if (!match_punct(&p, WASMICC_CPUNCT_COMMA)) {
                        break;
                    }
                    name = NULL;
                    ty = parse_declarator(&p, base, &name, &dspan, NULL, NULL);
                }
                expect_punct(&p, WASMICC_CPUNCT_SEMI, "expected ';' after global declaration", "insert ';'");
                continue;
            }
        }

        if (ty != NULL && ty->kind == WASMICC_CTYPE_FUNC) {
            wasmicc_c_sym *fsym;
            while (is_type_start(&p)) {
                const wasmicc_c_type *pbase = parse_type_specifiers(&p, NULL, NULL, NULL);
                for (;;) {
                    const char *pname = NULL;
                    wasmicc_span pspan;
                    const wasmicc_c_type *pty = parse_declarator(&p, pbase, &pname, &pspan, NULL, NULL);
                    size_t pi;
                    if (pty != NULL && pty->kind == WASMICC_CTYPE_ARRAY) {
                        pty = wasmicc_c_type_ptr(p.arena, pty->elem);
                    }
                    if (pname != NULL) {
                        for (pi = 0u; pi < param_count; ++pi) {
                            if (params[pi] != NULL && params[pi]->name != NULL &&
                                strcmp(params[pi]->name, pname) == 0) {
                                params[pi]->type = pty;
                                if (ty->params != NULL && pi < ty->param_count) {
                                    ((const wasmicc_c_type **)ty->params)[pi] = pty;
                                }
                            }
                        }
                    }
                    if (!match_punct(&p, WASMICC_CPUNCT_COMMA)) {
                        break;
                    }
                }
                expect_punct(&p, WASMICC_CPUNCT_SEMI, "expected ';' after K&R parameter declaration", "insert ';'");
            }
            fsym = lookup_sym_local(&p, name);
            if (fsym == NULL && name != NULL) {
                fsym = insert_sym(&p, name, ty, WASMICC_CSYM_FUNC, is_static, is_extern, dspan);
            }
            if (at_punct(&p, WASMICC_CPUNCT_LBRACE)) {
                wasmicc_c_decl *d = (wasmicc_c_decl *)wasmicc_arena_calloc(
                    p.arena, 1u, sizeof(wasmicc_c_decl));
                size_t i;
                d->kind = WASMICC_CDECL_FUNC;
                d->sym = fsym;
                d->span = dspan;
                d->export_name = attrs.export_name;
                d->import_module = attrs.import_module;
                d->import_name = attrs.import_name;
                d->params = params;
                d->param_count = param_count;
                d->is_noreturn = g_is_nr || p.cur_is_noreturn;

                p.next_local_idx = 0u;
                p.cur_ret_type = ty->ret;
                p.cur_func_name = name;
                push_scope(&p);
                for (i = 0u; i < param_count; ++i) {
                    if (params[i] != NULL && params[i]->name != NULL) {
                        params[i] = insert_sym(
                            &p,
                            params[i]->name,
                            params[i]->type,
                            WASMICC_CSYM_PARAM,
                            0,
                            0,
                            params[i]->span
                        );
                    }
                }
                d->body = parse_block(&p, 0);
                p.cur_func_name = NULL;
                pop_scope(&p);

                if (decl_count == decl_cap) {
                    size_t nc = decl_cap == 0u ? 16u : decl_cap * 2u;
                    wasmicc_c_decl **nd = (wasmicc_c_decl **)wasmicc_arena_alloc(
                        p.arena, nc * sizeof(wasmicc_c_decl *));
                    if (nd != NULL) {
                        if (decl_count > 0u) memcpy(nd, decls, decl_count * sizeof(wasmicc_c_decl *));
                        decls = nd;
                        decl_cap = nc;
                    }
                }
                if (decls != NULL) {
                    decls[decl_count++] = d;
                }
            } else {
                /* Function prototype (import via WASMICC_IMPORT or extern declaration). */
                wasmicc_c_decl *d = (wasmicc_c_decl *)wasmicc_arena_calloc(
                    p.arena, 1u, sizeof(wasmicc_c_decl));
                d->kind = WASMICC_CDECL_FUNC;
                d->sym = fsym;
                d->span = dspan;
                d->import_module = attrs.import_module;
                d->import_name = attrs.import_name;
                d->params = params;
                d->param_count = param_count;
                d->is_noreturn = g_is_nr || p.cur_is_noreturn;
                if (decl_count == decl_cap) {
                    size_t nc = decl_cap == 0u ? 16u : decl_cap * 2u;
                    wasmicc_c_decl **nd = (wasmicc_c_decl **)wasmicc_arena_alloc(
                        p.arena, nc * sizeof(wasmicc_c_decl *));
                    if (nd != NULL) {
                        if (decl_count > 0u) memcpy(nd, decls, decl_count * sizeof(wasmicc_c_decl *));
                        decls = nd;
                        decl_cap = nc;
                    }
                }
                if (decls != NULL) {
                    decls[decl_count++] = d;
                }
                while (match_punct(&p, WASMICC_CPUNCT_COMMA)) {
                    const char *next_name = NULL;
                    wasmicc_span next_span;
                    wasmicc_c_sym **next_params = NULL;
                    size_t next_pcount = 0u;
                    const wasmicc_c_type *next_ty = parse_declarator(
                        &p, base, &next_name, &next_span, &next_params, &next_pcount);
                    if (next_ty != NULL && next_ty->kind == WASMICC_CTYPE_FUNC) {
                        wasmicc_c_sym *nsym = next_name != NULL
                            ? insert_sym(&p, next_name, next_ty, WASMICC_CSYM_FUNC, is_static, is_extern, next_span)
                            : NULL;
                        wasmicc_c_decl *nd = (wasmicc_c_decl *)wasmicc_arena_calloc(
                            p.arena, 1u, sizeof(wasmicc_c_decl));
                        nd->kind = WASMICC_CDECL_FUNC;
                        nd->sym = nsym;
                        nd->span = next_span;
                        nd->params = next_params;
                        nd->param_count = next_pcount;
                        if (decl_count == decl_cap) {
                            size_t nc = decl_cap == 0u ? 16u : decl_cap * 2u;
                            wasmicc_c_decl **narr = (wasmicc_c_decl **)wasmicc_arena_alloc(
                                p.arena, nc * sizeof(wasmicc_c_decl *));
                            if (narr != NULL) {
                                if (decl_count > 0u) memcpy(narr, decls, decl_count * sizeof(wasmicc_c_decl *));
                                decls = narr;
                                decl_cap = nc;
                            }
                        }
                        if (decls != NULL) decls[decl_count++] = nd;
                    } else {
                        wasmicc_c_expr *init_expr = NULL;
                        wasmicc_c_sym *gsym;
                        wasmicc_c_decl *gd = (wasmicc_c_decl *)wasmicc_arena_calloc(
                            p.arena, 1u, sizeof(wasmicc_c_decl));
                        if (match_punct(&p, WASMICC_CPUNCT_ASSIGN)) {
                            init_expr = parse_initializer(&p, &next_ty);
                        }
                        gsym = next_name != NULL
                            ? insert_sym(&p, next_name, next_ty, WASMICC_CSYM_GLOBAL, is_static, is_extern, next_span)
                            : NULL;
                        gd->kind = WASMICC_CDECL_GLOBAL_VAR;
                        gd->sym = gsym;
                        gd->span = next_span;
                        gd->init = init_expr;
                        if (decl_count == decl_cap) {
                            size_t nc = decl_cap == 0u ? 16u : decl_cap * 2u;
                            wasmicc_c_decl **narr = (wasmicc_c_decl **)wasmicc_arena_alloc(
                                p.arena, nc * sizeof(wasmicc_c_decl *));
                            if (narr != NULL) {
                                if (decl_count > 0u) memcpy(narr, decls, decl_count * sizeof(wasmicc_c_decl *));
                                decls = narr;
                                decl_cap = nc;
                            }
                        }
                        if (decls != NULL) decls[decl_count++] = gd;
                    }
                }
                expect_punct(&p, WASMICC_CPUNCT_SEMI, "expected ';' after prototype", "insert ';'");
            }
        }
    }
    }

    out_tu->arena = arena;
    out_tu->decls = decls;
    out_tu->decl_count = decl_count;
    if (diags != NULL && wasmicc_diag_error_count(diags) > 0u) {
        return 0;
    }
    check_tu_warnings(diags, out_tu);
    return 1;
}
