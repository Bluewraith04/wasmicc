#include "cpp_parser.h"
#include "cpp_lex_tables.h"

#include <stdlib.h>
#include <string.h>

typedef struct cpp_sym_node {
    wasmicc_cpp_sym *sym;
    struct cpp_sym_node *next;
} cpp_sym_node;

typedef struct cpp_tag_node {
    const char *name;
    const char *ns_prefix;
    wasmicc_cpp_type *type;
    struct cpp_tag_node *next;
} cpp_tag_node;

typedef struct cpp_scope {
    cpp_sym_node *syms;
    cpp_tag_node *tags;
    const char **using_ns;
    size_t using_ns_count;
    struct cpp_scope *parent;
} cpp_scope;

typedef struct cpp_pending_method {
    wasmicc_cpp_type *cls;
    wasmicc_cpp_method *method;
    wasmicc_cpp_sym **params;
    size_t param_count;
    const wasmicc_tok *body_tokens;
    size_t body_tok_count;
    size_t body_tok_pos;
    size_t body_end_pos;
    int has_mem_inits;
    size_t mem_init_pos;
} cpp_pending_method;

typedef struct cpp_tmpl_param {
    int is_type;
    const char *name;
    const wasmicc_tok *def_toks;
    size_t def_count;
} cpp_tmpl_param;

typedef struct cpp_tmpl_def {
    int is_class;
    int is_class_kw;
    const char *name;
    wasmicc_cpp_type *owner_class;
    cpp_tmpl_param params[8];
    size_t param_count;
    int is_spec;
    const wasmicc_tok *spec_toks[8];
    size_t spec_counts[8];
    size_t spec_arg_count;
    const wasmicc_tok *body_toks;
    size_t body_count;
} cpp_tmpl_def;

typedef struct cpp_tmpl_inst {
    const char *key;
    wasmicc_cpp_type *cls_ty;
    wasmicc_cpp_sym *fn_sym;
} cpp_tmpl_inst;

typedef struct cpp_parser {
    wasmicc_arena *arena;
    wasmicc_diag_list *diags;
    const wasmicc_tok *tokens;
    size_t count;
    size_t pos;
    int pending_gt;
    cpp_scope *scope;

    char ns_stack[16][64];
    size_t ns_depth;
    int anon_ns_id;
    int in_extern_c;
    int in_local_var_decl;

    wasmicc_cpp_type *cur_class;
    wasmicc_cpp_type *cur_ret_type;
    int cur_method_is_const;

    int lambda_id;
    int in_lambda;
    int lambda_default_cap; /* 0 = none, 1 = '=', 2 = '&' */
    wasmicc_cpp_type *lambda_cls;
    cpp_scope *lambda_outer_scope;

    wasmicc_cpp_decl **decls;
    size_t decl_count;
    size_t decl_cap;

    wasmicc_cpp_type **classes;
    size_t class_count;
    size_t class_cap;

    cpp_pending_method *pending_methods;
    size_t pending_count;
    size_t pending_cap;

    cpp_tmpl_def *tmpls;
    size_t tmpl_count;
    size_t tmpl_cap;

    cpp_tmpl_inst *insts;
    size_t inst_count;
    size_t inst_cap;
} cpp_parser;

static int cpp_hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + c - 'a';
    if (c >= 'A' && c <= 'F') return 10 + c - 'A';
    return -1;
}

/** Decodes one character or escape sequence of a literal body; returns its byte value. */
static int cpp_decode_char(const char *s, size_t len, size_t *io_pos)
{
    size_t i = *io_pos;
    unsigned char ch = (unsigned char)s[i++];
    int v = 0, cnt = 0;
    if (ch != '\\' || i >= len) { *io_pos = i; return ch; }
    ch = (unsigned char)s[i++];
    switch (ch) {
    case 'a': v = '\a'; break;
    case 'b': v = '\b'; break;
    case 'f': v = '\f'; break;
    case 'n': v = '\n'; break;
    case 'r': v = '\r'; break;
    case 't': v = '\t'; break;
    case 'v': v = '\v'; break;
    case 'x':
        while (i < len && cpp_hex_digit(s[i]) >= 0) { v = (v << 4) | cpp_hex_digit(s[i]); i++; }
        v &= 0xff;
        break;
    default:
        if (ch >= '0' && ch <= '7') {
            v = ch - '0';
            cnt = 1;
            while (cnt < 3 && i < len && s[i] >= '0' && s[i] <= '7') { v = (v << 3) | (s[i] - '0'); i++; cnt++; }
            v &= 0xff;
        } else {
            v = ch; /* \\ \' \" \? and unknown escapes */
        }
        break;
    }
    *io_pos = i;
    return v;
}

static const wasmicc_tok *peek(const cpp_parser *p)
{
    static const wasmicc_tok gt_tok = {
        .kind = WASMICC_TOK_PUNCT,
        .subkind = WASMICC_CPPPUNCT_GT,
        .text = ">",
        .text_len = 1u
    };
    if (p->pending_gt > 0) return &gt_tok;
    if (p->pos >= p->count) return &p->tokens[p->count - 1u];
    return &p->tokens[p->pos];
}

static const wasmicc_tok *peek_at(const cpp_parser *p, size_t off)
{
    size_t idx;
    if (p->pending_gt > 0) {
        if (off == 0u) return peek(p);
        off -= (size_t)p->pending_gt;
    }
    idx = p->pos + off;
    if (idx >= p->count) return &p->tokens[p->count - 1u];
    return &p->tokens[idx];
}

static const wasmicc_tok *advance(cpp_parser *p)
{
    const wasmicc_tok *t = peek(p);
    if (p->pending_gt > 0) {
        p->pending_gt--;
        return t;
    }
    if (p->pos + 1u < p->count && t->kind != WASMICC_TOK_EOF) {
        p->pos++;
    }
    return t;
}

static int at_eof(const cpp_parser *p)
{
    return peek(p)->kind == WASMICC_TOK_EOF;
}

static int at_kw(const cpp_parser *p, uint16_t kw)
{
    const wasmicc_tok *t = peek(p);
    return t->kind == WASMICC_TOK_KEYWORD && t->subkind == kw;
}

static int at_punct(const cpp_parser *p, uint16_t punct)
{
    const wasmicc_tok *t = peek(p);
    return t->kind == WASMICC_TOK_PUNCT && t->subkind == punct;
}

static int match_kw(cpp_parser *p, uint16_t kw)
{
    if (at_kw(p, kw)) {
        advance(p);
        return 1;
    }
    return 0;
}

static int match_punct(cpp_parser *p, uint16_t punct)
{
    if (at_punct(p, punct)) {
        advance(p);
        return 1;
    }
    return 0;
}

static void parse_template_decl(cpp_parser *p, wasmicc_cpp_type *owner_cls);
static void parse_top_level_items(cpp_parser *p, int stop_on_rbrace);
static const wasmicc_cpp_type *parse_type_specifiers(
    cpp_parser *p, int *out_static, int *out_extern, int *out_typedef, int *out_virtual);
static const wasmicc_cpp_type *parse_typename(cpp_parser *p);
static wasmicc_cpp_stmt *parse_stmt(cpp_parser *p);

static wasmicc_cpp_type *lookup_tag(const cpp_parser *p, const char *name);
static const wasmicc_cpp_type *lookup_typedef(const cpp_parser *p, const char *name);
static const char *current_ns_prefix(const cpp_parser *p);
static void insert_tag(cpp_parser *p, const char *name, wasmicc_cpp_type *ty);
static void add_class_to_tu(cpp_parser *p, wasmicc_cpp_type *cls);

static void add_tmpl_def(cpp_parser *p, const cpp_tmpl_def *def)
{
    if (p->tmpl_count == p->tmpl_cap) {
        size_t nc = p->tmpl_cap == 0u ? 16u : p->tmpl_cap * 2u;
        cpp_tmpl_def *nt = (cpp_tmpl_def *)wasmicc_arena_alloc(p->arena, nc * sizeof(cpp_tmpl_def));
        if (nt == NULL) return;
        if (p->tmpl_count > 0u) memcpy(nt, p->tmpls, p->tmpl_count * sizeof(cpp_tmpl_def));
        p->tmpls = nt;
        p->tmpl_cap = nc;
    }
    p->tmpls[p->tmpl_count++] = *def;
}

static const cpp_tmpl_def *find_primary_class_tmpl(const cpp_parser *p, const char *name)
{
    size_t i;
    if (name == NULL) return NULL;
    for (i = 0u; i < p->tmpl_count; ++i) {
        if (p->tmpls[i].is_class && !p->tmpls[i].is_spec &&
            p->tmpls[i].name != NULL && strcmp(p->tmpls[i].name, name) == 0) {
            return &p->tmpls[i];
        }
    }
    return NULL;
}

static size_t tmpl_body_param_count(const cpp_tmpl_def *ft)
{
    size_t i = 0u;
    size_t commas = 0u;
    int any = 0;
    int pd = 0;
    while (i < ft->body_count &&
           !(ft->body_toks[i].kind == WASMICC_TOK_PUNCT && ft->body_toks[i].subkind == WASMICC_CPPPUNCT_LPAREN)) {
        i++;
    }
    if (i >= ft->body_count) return 0u;
    i++;
    while (i < ft->body_count) {
        const wasmicc_tok *tk = &ft->body_toks[i];
        if (tk->kind == WASMICC_TOK_PUNCT) {
            if (tk->subkind == WASMICC_CPPPUNCT_LPAREN) pd++;
            else if (tk->subkind == WASMICC_CPPPUNCT_RPAREN) {
                if (pd == 0) break;
                pd--;
            } else if (tk->subkind == WASMICC_CPPPUNCT_COMMA && pd == 0) {
                commas++;
            }
        }
        any = 1;
        i++;
    }
    return any ? (commas + 1u) : 0u;
}

static const cpp_tmpl_def *find_func_tmpl(
    const cpp_parser *p,
    const wasmicc_cpp_type *owner_cls,
    const char *name,
    int call_ac
)
{
    size_t i;
    const cpp_tmpl_def *fallback = NULL;
    if (name == NULL) return NULL;
    for (i = 0u; i < p->tmpl_count; ++i) {
        if (!p->tmpls[i].is_class && p->tmpls[i].owner_class == owner_cls &&
            p->tmpls[i].name != NULL && strcmp(p->tmpls[i].name, name) == 0) {
            if (call_ac < 0 || (int)tmpl_body_param_count(&p->tmpls[i]) == call_ac) {
                return &p->tmpls[i];
            }
            if (fallback == NULL) fallback = &p->tmpls[i];
        }
    }
    return fallback;
}

static const cpp_tmpl_inst *find_tmpl_inst(const cpp_parser *p, const char *key)
{
    size_t i;
    if (key == NULL) return NULL;
    for (i = 0u; i < p->inst_count; ++i) {
        if (p->insts[i].key != NULL && strcmp(p->insts[i].key, key) == 0) {
            return &p->insts[i];
        }
    }
    return NULL;
}

static void record_tmpl_inst(cpp_parser *p, const char *key, wasmicc_cpp_type *cls_ty, wasmicc_cpp_sym *fn_sym)
{
    if (p->inst_count == p->inst_cap) {
        size_t nc = p->inst_cap == 0u ? 32u : p->inst_cap * 2u;
        cpp_tmpl_inst *ni = (cpp_tmpl_inst *)wasmicc_arena_alloc(p->arena, nc * sizeof(cpp_tmpl_inst));
        if (ni == NULL) return;
        if (p->inst_count > 0u) memcpy(ni, p->insts, p->inst_count * sizeof(cpp_tmpl_inst));
        p->insts = ni;
        p->inst_cap = nc;
    }
    p->insts[p->inst_count].key = key;
    p->insts[p->inst_count].cls_ty = cls_ty;
    p->insts[p->inst_count].fn_sym = fn_sym;
    p->inst_count++;
}

static int toks_equal(const wasmicc_tok *a, size_t ac, const wasmicc_tok *b, size_t bc)
{
    size_t i;
    if (ac != bc) return 0;
    for (i = 0u; i < ac; ++i) {
        if (a[i].kind != b[i].kind || a[i].subkind != b[i].subkind) return 0;
        if (a[i].text != NULL && b[i].text != NULL && strcmp(a[i].text, b[i].text) != 0) return 0;
    }
    return 1;
}

static const char *build_tmpl_key(
    wasmicc_arena *arena,
    const char *base,
    const wasmicc_tok *const *arg_toks,
    const size_t *arg_counts,
    size_t arg_count
)
{
    char buf[256];
    size_t pos = 0u;
    size_t i, j;
    size_t bl = strlen(base);
    if (bl > 64u) bl = 64u;
    memcpy(buf, base, bl);
    pos = bl;
    for (i = 0u; i < arg_count; ++i) {
        if (pos + 2u < sizeof(buf)) {
            buf[pos++] = '$';
        }
        for (j = 0u; j < arg_counts[i]; ++j) {
            const char *txt = arg_toks[i][j].text;
            size_t k;
            if (txt == NULL) continue;
            for (k = 0u; txt[k] != '\0' && pos + 4u < sizeof(buf); ++k) {
                char ch = txt[k];
                if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                    (ch >= '0' && ch <= '9') || ch == '_') {
                    buf[pos++] = ch;
                } else if (ch == '*') {
                    buf[pos++] = 'P';
                } else if (ch == '&') {
                    buf[pos++] = 'R';
                } else {
                    buf[pos++] = '_';
                }
            }
        }
    }
    buf[pos] = '\0';
    return wasmicc_arena_strndup(arena, buf, pos);
}

static int capture_tmpl_args(
    cpp_parser *p,
    const wasmicc_tok **out_toks,
    size_t *out_counts,
    size_t *out_count
)
{
    int angle = 1;
    int paren = 0;
    int brack = 0;
    size_t cur_start;
    size_t argc = 0u;
    wasmicc_tok *buf = NULL;
    size_t bcount = 0u;
    size_t bcap = 64u;

    if (!match_punct(p, WASMICC_CPPPUNCT_LT)) return 0;
    buf = (wasmicc_tok *)wasmicc_arena_alloc(p->arena, bcap * sizeof(wasmicc_tok));
    if (buf == NULL) return 0;
    cur_start = 0u;

    while (!at_eof(p) && angle > 0) {
        const wasmicc_tok *t = peek(p);
        if (t->kind == WASMICC_TOK_PUNCT) {
            if (t->subkind == WASMICC_CPPPUNCT_LPAREN) paren++;
            else if (t->subkind == WASMICC_CPPPUNCT_RPAREN && paren > 0) paren--;
            else if (t->subkind == WASMICC_CPPPUNCT_LBRACKET) brack++;
            else if (t->subkind == WASMICC_CPPPUNCT_RBRACKET && brack > 0) brack--;
            else if (paren == 0 && brack == 0) {
                if (t->subkind == WASMICC_CPPPUNCT_LT) {
                    angle++;
                } else if (t->subkind == WASMICC_CPPPUNCT_GT) {
                    angle--;
                    if (angle == 0) {
                        advance(p);
                        break;
                    }
                } else if (t->subkind == WASMICC_CPPPUNCT_RSHIFT) {
                    static const wasmicc_tok gt1 = {
                        .kind = WASMICC_TOK_PUNCT,
                        .subkind = WASMICC_CPPPUNCT_GT,
                        .text = ">",
                        .text_len = 1u
                    };
                    advance(p);
                    if (angle >= 2) {
                        int push_n = (angle > 2) ? 2 : 1;
                        int pi;
                        if (bcount + 2u >= bcap) {
                            size_t nc = bcap * 2u;
                            wasmicc_tok *nb = (wasmicc_tok *)wasmicc_arena_alloc(p->arena, nc * sizeof(wasmicc_tok));
                            memcpy(nb, buf, bcount * sizeof(wasmicc_tok));
                            buf = nb; bcap = nc;
                        }
                        for (pi = 0; pi < push_n; ++pi) buf[bcount++] = gt1;
                        angle -= 2;
                        if (angle > 0) continue;
                        break;
                    } else {
                        angle = 0;
                        p->pending_gt++;
                        break;
                    }
                } else if (angle == 1 && t->subkind == WASMICC_CPPPUNCT_COMMA) {
                    if (argc < 8u) {
                        out_toks[argc] = buf + cur_start;
                        out_counts[argc] = bcount - cur_start;
                        argc++;
                    }
                    advance(p);
                    cur_start = bcount;
                    continue;
                }
            }
        }
        if (bcount >= bcap) {
            size_t nc = bcap * 2u;
            wasmicc_tok *nb = (wasmicc_tok *)wasmicc_arena_alloc(p->arena, nc * sizeof(wasmicc_tok));
            if (nb == NULL) break;
            memcpy(nb, buf, bcount * sizeof(wasmicc_tok));
            buf = nb;
            bcap = nc;
        }
        buf[bcount++] = *advance(p);
    }
    if (bcount > cur_start && argc < 8u) {
        out_toks[argc] = buf + cur_start;
        out_counts[argc] = bcount - cur_start;
        argc++;
    }
    *out_count = argc;
    return 1;
}

static int parse_template_param_list(cpp_parser *p, cpp_tmpl_param *params, size_t *out_count)
{
    size_t pc = 0u;
    if (!match_punct(p, WASMICC_CPPPUNCT_LT)) return 0;
    while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_GT)) {
        cpp_tmpl_param tp;
        memset(&tp, 0, sizeof(tp));
        if (match_kw(p, WASMICC_CPPKW_TYPENAME) || match_kw(p, WASMICC_CPPKW_CLASS)) {
            tp.is_type = 1;
        } else {
            /* non-type parameter (e.g., int N, size_t N, T v) */
            while (!at_eof(p) && peek(p)->kind == WASMICC_TOK_KEYWORD) advance(p);
            if (peek(p)->kind == WASMICC_TOK_IDENT && peek_at(p, 1u)->kind == WASMICC_TOK_IDENT) {
                advance(p);
            }
            tp.is_type = 0;
        }
        if (peek(p)->kind == WASMICC_TOK_IDENT) {
            tp.name = advance(p)->text;
        }
        if (match_punct(p, WASMICC_CPPPUNCT_ASSIGN)) {
            size_t ds = p->pos;
            int ad = 0;
            while (!at_eof(p)) {
                const wasmicc_tok *dt = peek(p);
                if (dt->kind == WASMICC_TOK_PUNCT) {
                    if (dt->subkind == WASMICC_CPPPUNCT_LT) ad++;
                    else if (dt->subkind == WASMICC_CPPPUNCT_GT) {
                        if (ad == 0) break;
                        ad--;
                    } else if (dt->subkind == WASMICC_CPPPUNCT_COMMA && ad == 0) {
                        break;
                    }
                }
                advance(p);
            }
            tp.def_toks = &p->tokens[ds];
            tp.def_count = p->pos - ds;
        }
        if (pc < 8u) params[pc++] = tp;
        if (!match_punct(p, WASMICC_CPPPUNCT_COMMA)) break;
    }
    match_punct(p, WASMICC_CPPPUNCT_GT);
    *out_count = pc;
    return 1;
}

static void type_to_toks(
    cpp_parser *p,
    const wasmicc_cpp_type *ty,
    const wasmicc_tok **out_toks,
    size_t *out_count
)
{
    wasmicc_tok *buf = (wasmicc_tok *)wasmicc_arena_calloc(p->arena, 8u, sizeof(wasmicc_tok));
    size_t n = 0u;
    ty = wasmicc_cpp_type_strip_ref(ty);
    if (buf == NULL || ty == NULL) {
        *out_toks = NULL;
        *out_count = 0u;
        return;
    }
    if (ty->kind == WASMICC_CPPTYPE_PTR && ty->pointee != NULL) {
        const wasmicc_tok *pt = NULL;
        size_t pc = 0u;
        type_to_toks(p, ty->pointee, &pt, &pc);
        if (pc > 0u && pc <= 6u) {
            memcpy(buf, pt, pc * sizeof(wasmicc_tok));
            n = pc;
        }
        buf[n].kind = WASMICC_TOK_PUNCT;
        buf[n].subkind = WASMICC_CPPPUNCT_STAR;
        buf[n].text = "*";
        buf[n].text_len = 1u;
        n++;
        *out_toks = buf;
        *out_count = n;
        return;
    }
    if (ty->kind == WASMICC_CPPTYPE_CLASS && ty->tag != NULL) {
        buf[0].kind = WASMICC_TOK_IDENT;
        buf[0].text = ty->tag;
        buf[0].text_len = strlen(ty->tag);
        *out_toks = buf;
        *out_count = 1u;
        return;
    }
    buf[0].kind = WASMICC_TOK_KEYWORD;
    switch (ty->kind) {
    case WASMICC_CPPTYPE_BOOL:   buf[0].subkind = WASMICC_CPPKW_BOOL; buf[0].text = "bool"; break;
    case WASMICC_CPPTYPE_CHAR:   buf[0].subkind = WASMICC_CPPKW_CHAR; buf[0].text = "char"; break;
    case WASMICC_CPPTYPE_SHORT:  buf[0].subkind = WASMICC_CPPKW_SHORT; buf[0].text = "short"; break;
    case WASMICC_CPPTYPE_LONG:   buf[0].subkind = WASMICC_CPPKW_LONG; buf[0].text = "long"; break;
    case WASMICC_CPPTYPE_FLOAT:  buf[0].subkind = WASMICC_CPPKW_FLOAT; buf[0].text = "float"; break;
    case WASMICC_CPPTYPE_DOUBLE: buf[0].subkind = WASMICC_CPPKW_DOUBLE; buf[0].text = "double"; break;
    case WASMICC_CPPTYPE_VOID:   buf[0].subkind = WASMICC_CPPKW_VOID; buf[0].text = "void"; break;
    default:                     buf[0].subkind = WASMICC_CPPKW_INT; buf[0].text = "int"; break;
    }
    buf[0].text_len = strlen(buf[0].text);
    *out_toks = buf;
    *out_count = 1u;
}

static wasmicc_cpp_type *instantiate_class_template(
    cpp_parser *p,
    const char *name,
    const wasmicc_tok *const *in_toks,
    const size_t *in_counts,
    size_t in_count
)
{
    const cpp_tmpl_def *primary = find_primary_class_tmpl(p, name);
    const cpp_tmpl_def *chosen = primary;
    const wasmicc_tok *args[8];
    size_t counts[8];
    const wasmicc_tok *bind_toks[8];
    size_t bind_counts[8];
    const cpp_tmpl_param *bind_params;
    size_t bind_param_count;
    const char *inst_name;
    const cpp_tmpl_inst *cached;
    wasmicc_tok *out;
    size_t ocap = 256u;
    size_t oc = 0u;
    size_t i;

    if (primary == NULL) return NULL;
    for (i = 0u; i < primary->param_count && i < 8u; ++i) {
        if (i < in_count) {
            size_t k;
            int has_cc = 0;
            for (k = 0u; k + 1u < in_counts[i]; ++k) {
                if (in_toks[i][k].kind == WASMICC_TOK_PUNCT &&
                    in_toks[i][k].subkind == WASMICC_CPPPUNCT_COLONCOLON) {
                    has_cc = 1;
                    break;
                }
            }
            if (has_cc) {
                wasmicc_tok *nb = (wasmicc_tok *)wasmicc_arena_calloc(p->arena, in_counts[i] + 1u, sizeof(wasmicc_tok));
                const wasmicc_tok *sv_t = p->tokens;
                size_t sv_c = p->count, sv_p = p->pos;
                int sv_g = p->pending_gt;
                const wasmicc_cpp_type *nty;
                memcpy(nb, in_toks[i], in_counts[i] * sizeof(wasmicc_tok));
                nb[in_counts[i]].kind = WASMICC_TOK_EOF;
                p->tokens = nb; p->count = in_counts[i] + 1u; p->pos = 0u; p->pending_gt = 0;
                nty = parse_typename(p);
                p->tokens = sv_t; p->count = sv_c; p->pos = sv_p; p->pending_gt = sv_g;
                if (nty != NULL) {
                    type_to_toks(p, nty, &args[i], &counts[i]);
                } else {
                    args[i] = in_toks[i];
                    counts[i] = in_counts[i];
                }
            } else {
                args[i] = in_toks[i];
                counts[i] = in_counts[i];
            }
        } else {
            args[i] = primary->params[i].def_toks;
            counts[i] = primary->params[i].def_count;
        }
    }
    inst_name = build_tmpl_key(p->arena, name, args, counts, primary->param_count);
    cached = find_tmpl_inst(p, inst_name);
    if (cached != NULL) return cached->cls_ty;

    bind_params = primary->params;
    bind_param_count = primary->param_count;
    for (i = 0u; i < primary->param_count; ++i) {
        bind_toks[i] = args[i];
        bind_counts[i] = counts[i];
    }

    /* Check explicit specialization first */
    for (i = 0u; i < p->tmpl_count; ++i) {
        const cpp_tmpl_def *tm = &p->tmpls[i];
        size_t k;
        int match = 1;
        if (!tm->is_class || !tm->is_spec || tm->param_count != 0u) continue;
        if (tm->name == NULL || strcmp(tm->name, name) != 0) continue;
        if (tm->spec_arg_count != primary->param_count) continue;
        for (k = 0u; k < tm->spec_arg_count; ++k) {
            if (!toks_equal(tm->spec_toks[k], tm->spec_counts[k], args[k], counts[k])) {
                match = 0;
                break;
            }
        }
        if (match) {
            chosen = tm;
            bind_params = tm->params;
            bind_param_count = 0u;
            break;
        }
    }

    /* Check partial specialization (e.g. template <typename T> struct Box<T*>) */
    if (chosen == primary) {
        for (i = 0u; i < p->tmpl_count; ++i) {
            const cpp_tmpl_def *tm = &p->tmpls[i];
            size_t k;
            int match = 1;
            const wasmicc_tok *ptoks[8];
            size_t pcounts[8];
            if (!tm->is_class || !tm->is_spec || tm->param_count == 0u) continue;
            if (tm->name == NULL || strcmp(tm->name, name) != 0) continue;
            if (tm->spec_arg_count != primary->param_count) continue;
            memset(ptoks, 0, sizeof(ptoks));
            memset(pcounts, 0, sizeof(pcounts));
            for (k = 0u; k < tm->spec_arg_count; ++k) {
                const wasmicc_tok *st = tm->spec_toks[k];
                size_t sc = tm->spec_counts[k];
                if (sc == 2u &&
                    st[1].kind == WASMICC_TOK_PUNCT &&
                    (st[1].subkind == WASMICC_CPPPUNCT_STAR || st[1].subkind == WASMICC_CPPPUNCT_AMP ||
                     st[1].subkind == WASMICC_CPPPUNCT_ANDAND) &&
                    counts[k] >= 2u &&
                    args[k][counts[k] - 1u].kind == WASMICC_TOK_PUNCT &&
                    args[k][counts[k] - 1u].subkind == st[1].subkind) {
                    if (tm->param_count >= 1u && tm->params[0].name != NULL &&
                        st[0].text != NULL &&
                        strcmp(st[0].text, tm->params[0].name) == 0) {
                        ptoks[0] = args[k];
                        pcounts[0] = counts[k] - 1u;
                    }
                } else if (sc == 1u && st[0].kind == WASMICC_TOK_IDENT && st[0].text != NULL &&
                           tm->param_count >= 1u && tm->params[0].name != NULL &&
                           strcmp(st[0].text, tm->params[0].name) == 0) {
                    if (ptoks[0] == NULL) {
                        ptoks[0] = args[k];
                        pcounts[0] = counts[k];
                    } else if (!toks_equal(ptoks[0], pcounts[0], args[k], counts[k])) {
                        match = 0;
                        break;
                    }
                } else if (!toks_equal(st, sc, args[k], counts[k])) {
                    match = 0;
                    break;
                }
            }
            if (match) {
                chosen = tm;
                bind_params = tm->params;
                bind_param_count = tm->param_count;
                for (k = 0u; k < bind_param_count; ++k) {
                    bind_toks[k] = ptoks[k] != NULL ? ptoks[k] : args[k];
                    bind_counts[k] = ptoks[k] != NULL ? pcounts[k] : counts[k];
                }
                break;
            }
        }
    }

    ocap = chosen->body_count * 2u + 32u;
    out = (wasmicc_tok *)wasmicc_arena_alloc(p->arena, ocap * sizeof(wasmicc_tok));
    if (out == NULL) return NULL;

    out[oc].kind = WASMICC_TOK_KEYWORD;
    out[oc].subkind = chosen->is_class_kw ? WASMICC_CPPKW_CLASS : WASMICC_CPPKW_STRUCT;
    out[oc].text = chosen->is_class_kw ? "class" : "struct";
    out[oc].text_len = strlen(out[oc].text);
    oc++;

    out[oc].kind = WASMICC_TOK_IDENT;
    out[oc].subkind = 0u;
    out[oc].text = inst_name;
    out[oc].text_len = strlen(inst_name);
    oc++;

    for (i = 0u; i < chosen->body_count; ++i) {
        const wasmicc_tok *bt = &chosen->body_toks[i];
        size_t k;
        int replaced = 0;
        if (bt->kind == WASMICC_TOK_IDENT && bt->text != NULL) {
            for (k = 0u; k < bind_param_count; ++k) {
                if (bind_params[k].name != NULL && strcmp(bt->text, bind_params[k].name) == 0) {
                    if (oc + bind_counts[k] + 4u >= ocap) {
                        size_t nc = (oc + bind_counts[k] + 32u) * 2u;
                        wasmicc_tok *no = (wasmicc_tok *)wasmicc_arena_alloc(p->arena, nc * sizeof(wasmicc_tok));
                        memcpy(no, out, oc * sizeof(wasmicc_tok));
                        out = no; ocap = nc;
                    }
                    memcpy(out + oc, bind_toks[k], bind_counts[k] * sizeof(wasmicc_tok));
                    oc += bind_counts[k];
                    replaced = 1;
                    break;
                }
            }
            if (!replaced && strcmp(bt->text, name) == 0 &&
                (i + 1u >= chosen->body_count ||
                 chosen->body_toks[i + 1u].kind != WASMICC_TOK_PUNCT ||
                 chosen->body_toks[i + 1u].subkind != WASMICC_CPPPUNCT_LT)) {
                out[oc] = *bt;
                out[oc].text = inst_name;
                out[oc].text_len = strlen(inst_name);
                oc++;
                replaced = 1;
            }
        }
        if (!replaced) {
            if (oc + 4u >= ocap) {
                size_t nc = ocap * 2u;
                wasmicc_tok *no = (wasmicc_tok *)wasmicc_arena_alloc(p->arena, nc * sizeof(wasmicc_tok));
                memcpy(no, out, oc * sizeof(wasmicc_tok));
                out = no; ocap = nc;
            }
            out[oc++] = *bt;
        }
    }
    memset(&out[oc], 0, sizeof(wasmicc_tok));
    out[oc].kind = WASMICC_TOK_EOF;
    oc++;

    {
        const wasmicc_tok *sv_toks = p->tokens;
        size_t sv_cnt = p->count;
        size_t sv_pos = p->pos;
        int sv_gt = p->pending_gt;
        wasmicc_cpp_type *res = wasmicc_cpp_type_class(
            p->arena, inst_name, current_ns_prefix(p), chosen->is_class_kw);
        insert_tag(p, inst_name, res);
        add_class_to_tu(p, res);
        record_tmpl_inst(p, inst_name, res, NULL);

        p->tokens = out;
        p->count = oc;
        p->pos = 0u;
        p->pending_gt = 0;
        parse_top_level_items(p, 0);
        p->tokens = sv_toks;
        p->count = sv_cnt;
        p->pos = sv_pos;
        p->pending_gt = sv_gt;

        return lookup_tag(p, inst_name);
    }
}

static wasmicc_cpp_sym *instantiate_func_template(
    cpp_parser *p,
    const cpp_tmpl_def *ft,
    const wasmicc_tok *const *exp_toks,
    const size_t *exp_counts,
    size_t exp_count,
    wasmicc_cpp_expr **call_args,
    size_t call_ac
)
{
    const wasmicc_tok *args[8];
    size_t counts[8];
    const char *inst_key;
    const cpp_tmpl_inst *cached;
    wasmicc_tok *out;
    size_t ocap;
    size_t oc = 0u;
    size_t i;

    if (ft == NULL) return NULL;
    memset(args, 0, sizeof(args));
    memset(counts, 0, sizeof(counts));
    for (i = 0u; i < ft->param_count && i < 8u; ++i) {
        if (i < exp_count) {
            args[i] = exp_toks[i];
            counts[i] = exp_counts[i];
        } else {
            args[i] = ft->params[i].def_toks;
            counts[i] = ft->params[i].def_count;
        }
    }

    /* Deduce missing type params from call_args by scanning param list inside ft->body_toks */
    {
        size_t lp = 0u;
        size_t aidx = 0u;
        while (lp < ft->body_count &&
               !(ft->body_toks[lp].kind == WASMICC_TOK_PUNCT &&
                 ft->body_toks[lp].subkind == WASMICC_CPPPUNCT_LPAREN)) {
            lp++;
        }
        if (lp < ft->body_count) lp++;
        while (lp < ft->body_count && aidx < call_ac) {
            int pd = 0;
            size_t ps = lp;
            while (lp < ft->body_count) {
                const wasmicc_tok *t = &ft->body_toks[lp];
                if (t->kind == WASMICC_TOK_PUNCT) {
                    if (t->subkind == WASMICC_CPPPUNCT_LPAREN) pd++;
                    else if (t->subkind == WASMICC_CPPPUNCT_RPAREN) {
                        if (pd == 0) break;
                        pd--;
                    } else if (t->subkind == WASMICC_CPPPUNCT_COMMA && pd == 0) {
                        break;
                    }
                }
                lp++;
            }
            for (i = ps; i < lp; ++i) {
                size_t k;
                if (ft->body_toks[i].kind != WASMICC_TOK_IDENT || ft->body_toks[i].text == NULL) continue;
                for (k = 0u; k < ft->param_count; ++k) {
                    if (ft->params[k].is_type && args[k] == NULL &&
                        ft->params[k].name != NULL &&
                        strcmp(ft->body_toks[i].text, ft->params[k].name) == 0 &&
                        call_args[aidx] != NULL) {
                        type_to_toks(p, call_args[aidx]->type, &args[k], &counts[k]);
                    }
                }
            }
            aidx++;
            if (lp < ft->body_count && ft->body_toks[lp].kind == WASMICC_TOK_PUNCT &&
                ft->body_toks[lp].subkind == WASMICC_CPPPUNCT_COMMA) {
                lp++;
            } else {
                break;
            }
        }
    }

    inst_key = build_tmpl_key(p->arena, ft->name, args, counts, ft->param_count);
    cached = find_tmpl_inst(p, inst_key);
    if (cached != NULL) return cached->fn_sym;

    ocap = ft->body_count * 2u + 16u;
    out = (wasmicc_tok *)wasmicc_arena_alloc(p->arena, ocap * sizeof(wasmicc_tok));
    if (out == NULL) return NULL;
    for (i = 0u; i < ft->body_count; ++i) {
        const wasmicc_tok *bt = &ft->body_toks[i];
        size_t k;
        int replaced = 0;
        if (bt->kind == WASMICC_TOK_IDENT && bt->text != NULL) {
            for (k = 0u; k < ft->param_count; ++k) {
                if (ft->params[k].name != NULL && strcmp(bt->text, ft->params[k].name) == 0 &&
                    args[k] != NULL && counts[k] > 0u) {
                    if (oc + counts[k] + 4u >= ocap) {
                        size_t nc = (oc + counts[k] + 32u) * 2u;
                        wasmicc_tok *no = (wasmicc_tok *)wasmicc_arena_alloc(p->arena, nc * sizeof(wasmicc_tok));
                        memcpy(no, out, oc * sizeof(wasmicc_tok));
                        out = no; ocap = nc;
                    }
                    memcpy(out + oc, args[k], counts[k] * sizeof(wasmicc_tok));
                    oc += counts[k];
                    replaced = 1;
                    break;
                }
            }
        }
        if (!replaced) {
            if (oc + 4u >= ocap) {
                size_t nc = ocap * 2u;
                wasmicc_tok *no = (wasmicc_tok *)wasmicc_arena_alloc(p->arena, nc * sizeof(wasmicc_tok));
                memcpy(no, out, oc * sizeof(wasmicc_tok));
                out = no; ocap = nc;
            }
            out[oc++] = *bt;
        }
    }
    memset(&out[oc], 0, sizeof(wasmicc_tok));
    out[oc].kind = WASMICC_TOK_EOF;
    oc++;

    {
        const wasmicc_tok *sv_toks = p->tokens;
        size_t sv_cnt = p->count;
        size_t sv_pos = p->pos;
        int sv_gt = p->pending_gt;
        size_t prev_decls = p->decl_count;
        int sv_ec = p->in_extern_c;
        wasmicc_cpp_sym *sym = NULL;

        p->tokens = out;
        p->count = oc;
        p->pos = 0u;
        p->pending_gt = 0;
        p->in_extern_c = 0;
        parse_top_level_items(p, 0);
        p->tokens = sv_toks;
        p->count = sv_cnt;
        p->pos = sv_pos;
        p->pending_gt = sv_gt;
        p->in_extern_c = sv_ec;

        for (i = prev_decls; i < p->decl_count; ++i) {
            if (p->decls[i] != NULL && p->decls[i]->kind == WASMICC_CPPDECL_FUNC &&
                p->decls[i]->sym != NULL && p->decls[i]->sym->name != NULL &&
                ft->name != NULL && strcmp(p->decls[i]->sym->name, ft->name) == 0) {
                sym = p->decls[i]->sym;
                break;
            }
        }
        record_tmpl_inst(p, inst_key, NULL, sym);
        return sym;
    }
}

static void error_at(cpp_parser *p, wasmicc_span sp, const char *msg, const char *fix)
{
    if (p->diags != NULL) {
        wasmicc_diag_add(p->diags, WASMICC_DIAG_ERROR, sp, msg, fix);
    }
}

static int expect_punct(cpp_parser *p, uint16_t punct, const char *msg, const char *fix)
{
    if (match_punct(p, punct)) return 1;
    error_at(p, peek(p)->span, msg, fix);
    return 0;
}

static const char *current_ns_prefix(const cpp_parser *p)
{
    char buf[256];
    size_t pos = 0u;
    size_t i;
    if (p->ns_depth == 0u) return "";
    for (i = 0u; i < p->ns_depth; ++i) {
        size_t n = strlen(p->ns_stack[i]);
        if (i > 0u && pos + 2u < sizeof(buf)) {
            buf[pos++] = ':';
            buf[pos++] = ':';
        }
        if (pos + n < sizeof(buf)) {
            memcpy(buf + pos, p->ns_stack[i], n);
            pos += n;
        }
    }
    buf[pos] = '\0';
    return wasmicc_arena_strndup(p->arena, buf, pos);
}

static void push_scope(cpp_parser *p)
{
    cpp_scope *s = (cpp_scope *)wasmicc_arena_calloc(p->arena, 1u, sizeof(cpp_scope));
    if (s != NULL) {
        s->parent = p->scope;
        p->scope = s;
    }
}

static void pop_scope(cpp_parser *p)
{
    if (p->scope != NULL && p->scope->parent != NULL) {
        p->scope = p->scope->parent;
    }
}

static void add_decl(cpp_parser *p, wasmicc_cpp_decl *d)
{
    if (d == NULL) return;
    if (p->decl_count == p->decl_cap) {
        size_t nc = p->decl_cap == 0u ? 32u : p->decl_cap * 2u;
        wasmicc_cpp_decl **nd = (wasmicc_cpp_decl **)wasmicc_arena_alloc(
            p->arena, nc * sizeof(wasmicc_cpp_decl *));
        if (nd == NULL) return;
        if (p->decl_count > 0u) memcpy(nd, p->decls, p->decl_count * sizeof(wasmicc_cpp_decl *));
        p->decls = nd;
        p->decl_cap = nc;
    }
    p->decls[p->decl_count++] = d;
}

static void add_class_to_tu(cpp_parser *p, wasmicc_cpp_type *cls)
{
    if (cls == NULL) return;
    if (p->class_count == p->class_cap) {
        size_t nc = p->class_cap == 0u ? 16u : p->class_cap * 2u;
        wasmicc_cpp_type **nc_arr = (wasmicc_cpp_type **)wasmicc_arena_alloc(
            p->arena, nc * sizeof(wasmicc_cpp_type *));
        if (nc_arr == NULL) return;
        if (p->class_count > 0u) memcpy(nc_arr, p->classes, p->class_count * sizeof(wasmicc_cpp_type *));
        p->classes = nc_arr;
        p->class_cap = nc;
    }
    p->classes[p->class_count++] = cls;
}

static void insert_sym_root(cpp_parser *p, wasmicc_cpp_sym *sym)
{
    cpp_scope *s = p->scope;
    cpp_sym_node *n;
    if (s == NULL || sym == NULL) return;
    while (s->parent != NULL) s = s->parent;
    n = (cpp_sym_node *)wasmicc_arena_alloc(p->arena, sizeof(cpp_sym_node));
    if (n == NULL) return;
    n->sym = sym;
    n->next = s->syms;
    s->syms = n;
}

static wasmicc_cpp_sym *insert_sym(
    cpp_parser *p,
    const char *name,
    const char *mangled_name,
    const wasmicc_cpp_type *type,
    wasmicc_cpp_sym_kind kind,
    wasmicc_span span
)
{
    wasmicc_cpp_sym *sym = (wasmicc_cpp_sym *)wasmicc_arena_calloc(p->arena, 1u, sizeof(wasmicc_cpp_sym));
    cpp_sym_node *n = (cpp_sym_node *)wasmicc_arena_calloc(p->arena, 1u, sizeof(cpp_sym_node));
    if (sym == NULL || n == NULL) return NULL;
    sym->name = name;
    sym->mangled_name = mangled_name != NULL ? mangled_name : name;
    sym->ns_prefix = current_ns_prefix(p);
    sym->type = type;
    sym->kind = kind;
    sym->span = span;
    n->sym = sym;
    if (p->scope != NULL) {
        n->next = p->scope->syms;
        p->scope->syms = n;
    }
    return sym;
}

static wasmicc_cpp_sym *lookup_sym_in_ns(const cpp_parser *p, const char *name, const char *ns_prefix)
{
    cpp_scope *s;
    if (name == NULL) return NULL;
    for (s = p->scope; s != NULL; s = s->parent) {
        cpp_sym_node *n;
        for (n = s->syms; n != NULL; n = n->next) {
            if (n->sym != NULL && n->sym->name != NULL &&
                strcmp(n->sym->name, name) == 0) {
                if (ns_prefix == NULL) {
                    return n->sym;
                }
                if (n->sym->ns_prefix != NULL && strcmp(n->sym->ns_prefix, ns_prefix) == 0) {
                    return n->sym;
                }
            }
        }
    }
    return NULL;
}

static wasmicc_cpp_sym *lookup_sym(const cpp_parser *p, const char *name)
{
    const char *cur_ns = current_ns_prefix(p);
    wasmicc_cpp_sym *sym;
    if (cur_ns[0] != '\0') {
        sym = lookup_sym_in_ns(p, name, cur_ns);
        if (sym != NULL) return sym;
    }
    sym = lookup_sym_in_ns(p, name, "");
    if (sym != NULL) return sym;
    return lookup_sym_in_ns(p, name, NULL);
}

static void insert_tag(cpp_parser *p, const char *name, wasmicc_cpp_type *ty)
{
    cpp_tag_node *n = (cpp_tag_node *)wasmicc_arena_calloc(p->arena, 1u, sizeof(cpp_tag_node));
    if (n == NULL || p->scope == NULL || name == NULL) return;
    n->name = name;
    n->ns_prefix = current_ns_prefix(p);
    n->type = ty;
    n->next = p->scope->tags;
    p->scope->tags = n;
}

static wasmicc_cpp_type *lookup_tag_in_ns(const cpp_parser *p, const char *name, const char *ns_prefix)
{
    cpp_scope *s;
    if (name == NULL) return NULL;
    for (s = p->scope; s != NULL; s = s->parent) {
        cpp_tag_node *n;
        for (n = s->tags; n != NULL; n = n->next) {
            if (n->name != NULL && strcmp(n->name, name) == 0) {
                if (ns_prefix == NULL || (n->ns_prefix != NULL && strcmp(n->ns_prefix, ns_prefix) == 0)) {
                    return n->type;
                }
            }
        }
    }
    return NULL;
}

static wasmicc_cpp_type *lookup_tag(const cpp_parser *p, const char *name)
{
    const char *cur_ns = current_ns_prefix(p);
    wasmicc_cpp_type *t;
    if (cur_ns[0] != '\0') {
        t = lookup_tag_in_ns(p, name, cur_ns);
        if (t != NULL) return t;
    }
    t = lookup_tag_in_ns(p, name, "");
    if (t != NULL) return t;
    return lookup_tag_in_ns(p, name, NULL);
}

static const wasmicc_cpp_type *lookup_typedef(const cpp_parser *p, const char *name)
{
    wasmicc_cpp_sym *s = lookup_sym(p, name);
    if (s != NULL && s->kind == WASMICC_CPPSYM_TYPEDEF) return s->type;
    return NULL;
}

/* Forward declarations */
static const wasmicc_cpp_type *parse_type_specifiers(cpp_parser *p, int *out_static, int *out_extern, int *out_typedef, int *out_virtual);
static const wasmicc_cpp_type *parse_declarator(cpp_parser *p, const wasmicc_cpp_type *base, const char **out_name, wasmicc_span *out_span, wasmicc_cpp_sym ***out_params, size_t *out_param_count, int *out_is_const_method);
static wasmicc_cpp_expr *parse_assign(cpp_parser *p);
static wasmicc_cpp_expr *parse_expr(cpp_parser *p);
static wasmicc_cpp_stmt *parse_stmt(cpp_parser *p);
static wasmicc_cpp_stmt *parse_block(cpp_parser *p, int new_scope);

static const char *parse_qualified_name(cpp_parser *p, char *out_ns, size_t ns_cap, const char **out_last)
{
    char full_ns[256];
    size_t npos = 0u;
    const char *parts[16];
    size_t pcount = 0u;

    if (match_punct(p, WASMICC_CPPPUNCT_COLONCOLON)) {
        /* leading :: */
    }
    if (peek(p)->kind != WASMICC_TOK_IDENT) {
        if (out_ns != NULL && ns_cap > 0u) out_ns[0] = '\0';
        if (out_last != NULL) *out_last = NULL;
        return NULL;
    }
    parts[pcount++] = advance(p)->text;
    while (match_punct(p, WASMICC_CPPPUNCT_COLONCOLON)) {
        if (peek(p)->kind == WASMICC_TOK_IDENT) {
            if (pcount < 16u) parts[pcount++] = advance(p)->text;
            else advance(p);
        } else {
            break;
        }
    }
    if (out_last != NULL) *out_last = parts[pcount - 1u];
    full_ns[0] = '\0';
    if (pcount > 1u) {
        size_t i;
        for (i = 0u; i + 1u < pcount; ++i) {
            size_t len = strlen(parts[i]);
            if (i > 0u && npos + 2u < sizeof(full_ns)) {
                full_ns[npos++] = ':';
                full_ns[npos++] = ':';
            }
            if (npos + len < sizeof(full_ns)) {
                memcpy(full_ns + npos, parts[i], len);
                npos += len;
            }
        }
        full_ns[npos] = '\0';
    }
    if (out_ns != NULL && ns_cap > 0u) {
        size_t cp = npos < ns_cap - 1u ? npos : ns_cap - 1u;
        memcpy(out_ns, full_ns, cp);
        out_ns[cp] = '\0';
    }
    return parts[pcount - 1u];
}

static int is_type_start(const cpp_parser *p)
{
    const wasmicc_tok *t = peek(p);
    if (t->kind == WASMICC_TOK_KEYWORD) {
        switch (t->subkind) {
        case WASMICC_CPPKW_VOID:
        case WASMICC_CPPKW_BOOL:
        case WASMICC_CPPKW_CHAR:
        case WASMICC_CPPKW_SHORT:
        case WASMICC_CPPKW_INT:
        case WASMICC_CPPKW_LONG:
        case WASMICC_CPPKW_SIGNED:
        case WASMICC_CPPKW_UNSIGNED:
        case WASMICC_CPPKW_FLOAT:
        case WASMICC_CPPKW_DOUBLE:
        case WASMICC_CPPKW_CONST:
        case WASMICC_CPPKW_VOLATILE:
        case WASMICC_CPPKW_STATIC:
        case WASMICC_CPPKW_EXTERN:
        case WASMICC_CPPKW_INLINE:
        case WASMICC_CPPKW_VIRTUAL:
        case WASMICC_CPPKW_CONSTEXPR:
        case WASMICC_CPPKW_STRUCT:
        case WASMICC_CPPKW_CLASS:
        case WASMICC_CPPKW_UNION:
        case WASMICC_CPPKW_ENUM:
        case WASMICC_CPPKW_TYPEDEF:
        case WASMICC_CPPKW_AUTO:
            return 1;
        default:
            return 0;
        }
    }
    if (t->kind == WASMICC_TOK_IDENT ||
        (t->kind == WASMICC_TOK_PUNCT && t->subkind == WASMICC_CPPPUNCT_COLONCOLON)) {
        if (lookup_typedef(p, t->text) != NULL || lookup_tag(p, t->text) != NULL ||
            find_primary_class_tmpl(p, t->text) != NULL) {
            return 1;
        }
        if (peek_at(p, 1u)->kind == WASMICC_TOK_PUNCT &&
            peek_at(p, 1u)->subkind == WASMICC_CPPPUNCT_COLONCOLON) {
            const wasmicc_tok *t2 = peek_at(p, 2u);
            if (t2->kind == WASMICC_TOK_IDENT &&
                (lookup_typedef(p, t2->text) != NULL || lookup_tag(p, t2->text) != NULL ||
                 find_primary_class_tmpl(p, t2->text) != NULL)) {
                return 1;
            }
            return 0;
        }
    }
    return 0;
}

static int rank_arg_conversion(const wasmicc_cpp_type *param_ty, const wasmicc_cpp_type *arg_ty, int arg_is_lvalue)
{
    const wasmicc_cpp_type *pb = wasmicc_cpp_type_strip_ref(param_ty);
    const wasmicc_cpp_type *ab = wasmicc_cpp_type_strip_ref(arg_ty);
    if (param_ty == NULL || arg_ty == NULL) return -1;
    if (param_ty->kind == WASMICC_CPPTYPE_LREF) {
        if (!arg_is_lvalue && !pb->is_const) return -1;
        if (wasmicc_cpp_type_same(pb, ab)) return arg_is_lvalue ? 3 : 2;
        if (wasmicc_cpp_type_is_derived_from(ab, pb)) return 1;
        return -1;
    }
    if (param_ty->kind == WASMICC_CPPTYPE_RREF) {
        if (arg_is_lvalue) return -1;
        if (wasmicc_cpp_type_same(pb, ab)) return 3;
        return -1;
    }
    if (wasmicc_cpp_type_same(pb, ab)) return 3;
    if (pb->kind == WASMICC_CPPTYPE_PTR && ab->kind == WASMICC_CPPTYPE_PTR) {
        if (pb->pointee != NULL && pb->pointee->kind == WASMICC_CPPTYPE_VOID) return 1;
        if (wasmicc_cpp_type_is_derived_from(ab->pointee, pb->pointee)) return 2;
        if (wasmicc_cpp_type_same(pb->pointee, ab->pointee)) return 3;
        return -1;
    }
    if (wasmicc_cpp_type_is_scalar(pb) && wasmicc_cpp_type_is_scalar(ab)) {
        return 1;
    }
    if (pb->kind == WASMICC_CPPTYPE_CLASS && ab->kind == WASMICC_CPPTYPE_CLASS) {
        if (wasmicc_cpp_type_is_derived_from(ab, pb)) return 1;
    }
    return -1;
}

static int expr_is_lvalue(const wasmicc_cpp_expr *e)
{
    if (e == NULL) return 0;
    if (e->kind == WASMICC_CPPEXPR_IDENT && e->as.ident.sym != NULL &&
        e->as.ident.sym->kind != WASMICC_CPPSYM_ENUM_CONST &&
        e->as.ident.sym->kind != WASMICC_CPPSYM_FUNC) {
        return e->type == NULL || e->type->kind != WASMICC_CPPTYPE_RREF;
    }
    if (e->kind == WASMICC_CPPEXPR_MEMBER || e->kind == WASMICC_CPPEXPR_INDEX) return 1;
    if (e->kind == WASMICC_CPPEXPR_UNARY && e->as.unary.op == WASMICC_CPPUNOP_DEREF) return 1;
    if (e->type != NULL && e->type->kind == WASMICC_CPPTYPE_LREF) return 1;
    return 0;
}

static wasmicc_cpp_sym *resolve_overload(
    const cpp_parser *p,
    const char *name,
    const char *ns_filter,
    wasmicc_cpp_expr **args,
    size_t arg_count
)
{
    cpp_scope *s;
    wasmicc_cpp_sym *best = NULL;
    int best_score = -1;

    for (s = p->scope; s != NULL; s = s->parent) {
        cpp_sym_node *n;
        for (n = s->syms; n != NULL; n = n->next) {
            wasmicc_cpp_sym *sym = n->sym;
            const wasmicc_cpp_type *ft;
            size_t i;
            int total_score = 0;
            int ok = 1;
            if (sym == NULL || sym->kind != WASMICC_CPPSYM_FUNC || sym->name == NULL) continue;
            if (strcmp(sym->name, name) != 0) continue;
            if (ns_filter != NULL && ns_filter[0] != '\0' &&
                (sym->ns_prefix == NULL || strcmp(sym->ns_prefix, ns_filter) != 0)) {
                continue;
            }
            ft = sym->type;
            if (ft == NULL || ft->kind != WASMICC_CPPTYPE_FUNC) continue;
            if (!ft->is_variadic && ft->param_count != arg_count) continue;
            if (ft->is_variadic && arg_count < ft->param_count) continue;
            for (i = 0u; i < ft->param_count; ++i) {
                int r = rank_arg_conversion(ft->params[i], args[i]->type, expr_is_lvalue(args[i]));
                if (r < 0) {
                    ok = 0;
                    break;
                }
                total_score += r;
            }
            if (ok && total_score > best_score) {
                best_score = total_score;
                best = sym;
            }
        }
    }
    return best;
}

static wasmicc_cpp_method *resolve_method(
    wasmicc_cpp_type *cls,
    const char *name,
    int is_ctor,
    int is_const_obj,
    wasmicc_cpp_expr **args,
    size_t arg_count
)
{
    wasmicc_cpp_type *cur = cls;
    wasmicc_cpp_method *best = NULL;
    int best_score = -1;

    while (cur != NULL) {
        size_t i;
        for (i = 0u; i < cur->method_count; ++i) {
            wasmicc_cpp_method *m = &cur->methods[i];
            const wasmicc_cpp_type *ft = m->func_type;
            size_t k;
            int score = 0;
            int ok = 1;
            if (m->is_deleted) continue;
            if (is_ctor) {
                if (!m->is_ctor) continue;
            } else {
                if (m->is_ctor || m->is_dtor || m->name == NULL || strcmp(m->name, name) != 0) continue;
            }
            if (is_const_obj && !m->is_const && !m->is_static && !m->is_ctor) continue;
            if (ft == NULL || ft->param_count != arg_count) continue;
            for (k = 0u; k < arg_count; ++k) {
                int r = rank_arg_conversion(ft->params[k], args[k]->type, expr_is_lvalue(args[k]));
                if (r < 0) {
                    ok = 0;
                    break;
                }
                score += r;
            }
            if (ok && score > best_score) {
                best_score = score;
                best = m;
            }
        }
        if (is_ctor || best != NULL) break;
        cur = cur->base_class;
    }
    return best;
}

static const wasmicc_cpp_field *find_field_in_class(
    const wasmicc_cpp_type *cls,
    const char *name,
    const wasmicc_cpp_type **out_owner
)
{
    const wasmicc_cpp_type *cur = cls;
    while (cur != NULL) {
        size_t i;
        for (i = 0u; i < cur->field_count; ++i) {
            if (cur->fields[i].name != NULL && strcmp(cur->fields[i].name, name) == 0) {
                if (out_owner != NULL) *out_owner = cur;
                return &cur->fields[i];
            }
        }
        cur = cur->base_class;
    }
    return NULL;
}

static int check_access(cpp_parser *p, const wasmicc_cpp_type *owner, wasmicc_cpp_access acc, wasmicc_span sp)
{
    if (acc == WASMICC_CPPACC_PUBLIC) return 1;
    if (p->cur_class == owner) return 1;
    if (acc == WASMICC_CPPACC_PROTECTED && wasmicc_cpp_type_is_derived_from(p->cur_class, owner)) {
        return 1;
    }
    error_at(p, sp, "cannot access private or protected class member", NULL);
    return 0;
}

static const char *parse_operator_name(cpp_parser *p)
{
    if (match_punct(p, WASMICC_CPPPUNCT_PLUS)) return "operator+";
    if (match_punct(p, WASMICC_CPPPUNCT_MINUS)) return "operator-";
    if (match_punct(p, WASMICC_CPPPUNCT_STAR)) return "operator*";
    if (match_punct(p, WASMICC_CPPPUNCT_SLASH)) return "operator/";
    if (match_punct(p, WASMICC_CPPPUNCT_EQ)) return "operator==";
    if (match_punct(p, WASMICC_CPPPUNCT_NE)) return "operator!=";
    if (match_punct(p, WASMICC_CPPPUNCT_LT)) return "operator<";
    if (match_punct(p, WASMICC_CPPPUNCT_LE)) return "operator<=";
    if (match_punct(p, WASMICC_CPPPUNCT_GT)) return "operator>";
    if (match_punct(p, WASMICC_CPPPUNCT_GE)) return "operator>=";
    if (match_punct(p, WASMICC_CPPPUNCT_ASSIGN)) return "operator=";
    if (match_punct(p, WASMICC_CPPPUNCT_ADD_ASSIGN)) return "operator+=";
    if (match_punct(p, WASMICC_CPPPUNCT_SUB_ASSIGN)) return "operator-=";
    if (match_punct(p, WASMICC_CPPPUNCT_LBRACKET)) {
        expect_punct(p, WASMICC_CPPPUNCT_RBRACKET, "expected ']'", "insert ']'");
        return "operator[]";
    }
    if (match_punct(p, WASMICC_CPPPUNCT_LPAREN)) {
        expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
        return "operator()";
    }
    if (match_punct(p, WASMICC_CPPPUNCT_ARROW)) return "operator->";
    if (match_punct(p, WASMICC_CPPPUNCT_BANG)) return "operator!";
    if (match_punct(p, WASMICC_CPPPUNCT_LSHIFT)) return "operator<<";
    if (match_punct(p, WASMICC_CPPPUNCT_RSHIFT)) return "operator>>";
    if (match_punct(p, WASMICC_CPPPUNCT_INC)) return "operator++";
    if (match_punct(p, WASMICC_CPPPUNCT_DEC)) return "operator--";
    if (match_kw(p, WASMICC_CPPKW_BOOL)) return "operator bool";
    if (match_kw(p, WASMICC_CPPKW_NEW)) {
        if (match_punct(p, WASMICC_CPPPUNCT_LBRACKET)) {
            expect_punct(p, WASMICC_CPPPUNCT_RBRACKET, "expected ']'", "insert ']'");
            return "operator new[]";
        }
        return "operator new";
    }
    if (match_kw(p, WASMICC_CPPKW_DELETE)) {
        if (match_punct(p, WASMICC_CPPPUNCT_LBRACKET)) {
            expect_punct(p, WASMICC_CPPPUNCT_RBRACKET, "expected ']'", "insert ']'");
            return "operator delete[]";
        }
        return "operator delete";
    }
    error_at(p, peek(p)->span, "unsupported operator overload", NULL);
    return "operator?";
}

static wasmicc_cpp_expr *alloc_expr(cpp_parser *p, wasmicc_cpp_expr_kind kind, wasmicc_span span)
{
    wasmicc_cpp_expr *e = (wasmicc_cpp_expr *)wasmicc_arena_calloc(p->arena, 1u, sizeof(wasmicc_cpp_expr));
    if (e != NULL) {
        e->kind = kind;
        e->span = span;
    }
    return e;
}

static wasmicc_cpp_stmt *alloc_stmt(cpp_parser *p, wasmicc_cpp_stmt_kind kind, wasmicc_span span)
{
    wasmicc_cpp_stmt *s = (wasmicc_cpp_stmt *)wasmicc_arena_calloc(p->arena, 1u, sizeof(wasmicc_cpp_stmt));
    if (s != NULL) {
        s->kind = kind;
        s->span = span;
    }
    return s;
}

static const wasmicc_cpp_type *parse_enum(cpp_parser *p)
{
    int is_scoped = match_kw(p, WASMICC_CPPKW_CLASS) || match_kw(p, WASMICC_CPPKW_STRUCT);
    const char *tag = NULL;
    wasmicc_cpp_type *ty;
    int64_t next_val = 0;

    if (peek(p)->kind == WASMICC_TOK_IDENT) {
        tag = advance(p)->text;
    }
    ty = wasmicc_cpp_type_enum(p->arena, tag, current_ns_prefix(p), is_scoped);
    if (tag != NULL) insert_tag(p, tag, ty);

    if (match_punct(p, WASMICC_CPPPUNCT_LBRACE)) {
        while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_RBRACE)) {
            if (peek(p)->kind == WASMICC_TOK_IDENT) {
                const wasmicc_tok *id = advance(p);
                if (match_punct(p, WASMICC_CPPPUNCT_ASSIGN)) {
                    wasmicc_cpp_expr *ve = parse_assign(p);
                    if (ve != NULL && ve->kind == WASMICC_CPPEXPR_INT_LIT) {
                        next_val = ve->as.int_lit.val;
                    }
                }
                {
                    wasmicc_cpp_sym *es = insert_sym(
                        p, id->text, id->text, ty, WASMICC_CPPSYM_ENUM_CONST, id->span);
                    if (es != NULL) {
                        es->enum_val = next_val;
                        es->owner_class = is_scoped ? ty : NULL;
                    }
                }
                next_val++;
            } else {
                advance(p);
            }
            if (!match_punct(p, WASMICC_CPPPUNCT_COMMA)) break;
        }
        expect_punct(p, WASMICC_CPPPUNCT_RBRACE, "expected '}' after enum", "insert '}'");
    }
    return ty;
}

static void add_pending_method(cpp_parser *p, const cpp_pending_method *pm)
{
    if (p->pending_count == p->pending_cap) {
        size_t nc = p->pending_cap == 0u ? 16u : p->pending_cap * 2u;
        cpp_pending_method *np = (cpp_pending_method *)wasmicc_arena_alloc(
            p->arena, nc * sizeof(cpp_pending_method));
        if (np == NULL) return;
        if (p->pending_count > 0u) memcpy(np, p->pending_methods, p->pending_count * sizeof(cpp_pending_method));
        p->pending_methods = np;
        p->pending_cap = nc;
    }
    p->pending_methods[p->pending_count] = *pm;
    p->pending_methods[p->pending_count].body_tokens = p->tokens;
    p->pending_methods[p->pending_count].body_tok_count = p->count;
    p->pending_count++;
}

static void skip_balanced_braces(cpp_parser *p)
{
    int depth = 0;
    while (!at_eof(p)) {
        if (match_punct(p, WASMICC_CPPPUNCT_LBRACE)) {
            depth++;
        } else if (match_punct(p, WASMICC_CPPPUNCT_RBRACE)) {
            depth--;
            if (depth <= 0) break;
        } else {
            advance(p);
        }
    }
}

static const wasmicc_cpp_type *parse_class_or_struct(cpp_parser *p, int is_class_kw)
{
    const char *tag = NULL;
    wasmicc_cpp_type *cls = NULL;

    if (peek(p)->kind == WASMICC_TOK_IDENT) {
        tag = advance(p)->text;
        cls = lookup_tag(p, tag);
    }

    if (!at_punct(p, WASMICC_CPPPUNCT_COLON) && !at_punct(p, WASMICC_CPPPUNCT_LBRACE)) {
        if (cls == NULL) {
            cls = wasmicc_cpp_type_class(p->arena, tag, current_ns_prefix(p), is_class_kw);
            if (tag != NULL) insert_tag(p, tag, cls);
        }
        return cls;
    }

    if (cls == NULL || cls->is_complete) {
        cls = wasmicc_cpp_type_class(p->arena, tag, current_ns_prefix(p), is_class_kw);
        if (tag != NULL) insert_tag(p, tag, cls);
    }

    if (match_punct(p, WASMICC_CPPPUNCT_COLON)) {
        int base_count = 0;
        for (;;) {
            if (match_kw(p, WASMICC_CPPKW_VIRTUAL)) {
                error_at(p, peek(p)->span, "virtual inheritance is not supported", NULL);
            }
            (void)(match_kw(p, WASMICC_CPPKW_PUBLIC) ||
                   match_kw(p, WASMICC_CPPKW_PRIVATE) ||
                   match_kw(p, WASMICC_CPPKW_PROTECTED));
            if (peek(p)->kind == WASMICC_TOK_IDENT) {
                const char *bname = advance(p)->text;
                wasmicc_cpp_type *bty = lookup_tag(p, bname);
                if (base_count == 0 && bty != NULL && bty->kind == WASMICC_CPPTYPE_CLASS) {
                    cls->base_class = bty;
                } else if (base_count > 0) {
                    error_at(p, peek(p)->span, "multiple inheritance is not supported", NULL);
                }
                base_count++;
            }
            if (!match_punct(p, WASMICC_CPPPUNCT_COMMA)) break;
        }
    }

    if (match_punct(p, WASMICC_CPPPUNCT_LBRACE)) {
        wasmicc_cpp_access cur_acc = is_class_kw ? WASMICC_CPPACC_PRIVATE : WASMICC_CPPACC_PUBLIC;
        wasmicc_cpp_field fields[128];
        size_t fcount = 0u;
        wasmicc_cpp_method methods[128];
        size_t mcount = 0u;
        wasmicc_cpp_type *saved_cls = p->cur_class;
        size_t pm_start = p->pending_count;

        p->cur_class = cls;
        push_scope(p);

        while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_RBRACE)) {
            size_t before = p->pos;
            int is_static = 0, is_virtual = 0;
            const wasmicc_cpp_type *base;

            if (match_punct(p, WASMICC_CPPPUNCT_SEMI)) continue;
            if (match_kw(p, WASMICC_CPPKW_TEMPLATE)) {
                parse_template_decl(p, cls);
                continue;
            }
            if (match_kw(p, WASMICC_CPPKW_PUBLIC)) {
                expect_punct(p, WASMICC_CPPPUNCT_COLON, "expected ':'", "insert ':'");
                cur_acc = WASMICC_CPPACC_PUBLIC;
                continue;
            }
            if (match_kw(p, WASMICC_CPPKW_PRIVATE)) {
                expect_punct(p, WASMICC_CPPPUNCT_COLON, "expected ':'", "insert ':'");
                cur_acc = WASMICC_CPPACC_PRIVATE;
                continue;
            }
            if (match_kw(p, WASMICC_CPPKW_PROTECTED)) {
                expect_punct(p, WASMICC_CPPPUNCT_COLON, "expected ':'", "insert ':'");
                cur_acc = WASMICC_CPPACC_PROTECTED;
                continue;
            }

            is_virtual = match_kw(p, WASMICC_CPPKW_VIRTUAL);
            (void)match_kw(p, WASMICC_CPPKW_EXPLICIT);
            (void)match_kw(p, WASMICC_CPPKW_INLINE);

            /* Destructor: ~ClassName() */
            if (match_punct(p, WASMICC_CPPPUNCT_TILDE)) {
                const wasmicc_tok *dname = advance(p);
                wasmicc_cpp_method *m = &methods[mcount++];
                memset(m, 0, sizeof(*m));
                m->name = "~dtor";
                m->access = cur_acc;
                m->is_dtor = 1;
                m->is_virtual = is_virtual;
                m->func_type = wasmicc_cpp_type_func(p->arena, wasmicc_cpp_type_prim(WASMICC_CPPTYPE_VOID), NULL, 0u, 0, 0);
                m->mangled_name = wasmicc_cpp_mangle(p->arena, cls->ns_prefix, cls->tag, "dtor", NULL, 0u, 0, 0);
                m->sym = insert_sym(p, m->mangled_name, m->mangled_name, m->func_type, WASMICC_CPPSYM_FUNC, dname->span);
                expect_punct(p, WASMICC_CPPPUNCT_LPAREN, "expected '('", "insert '('");
                expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
                (void)match_kw(p, WASMICC_CPPKW_OVERRIDE);
                (void)match_kw(p, WASMICC_CPPKW_NOEXCEPT);
                if (at_punct(p, WASMICC_CPPPUNCT_LBRACE)) {
                    cpp_pending_method pm;
                    memset(&pm, 0, sizeof(pm));
                    pm.cls = cls;
                    pm.method = m;
                    pm.body_tok_pos = p->pos;
                    skip_balanced_braces(p);
                    pm.body_end_pos = p->pos;
                    add_pending_method(p, &pm);
                } else {
                    if (match_punct(p, WASMICC_CPPPUNCT_ASSIGN)) {
                        if (match_kw(p, WASMICC_CPPKW_DEFAULT)) m->is_defaulted = 1;
                        else if (match_kw(p, WASMICC_CPPKW_DELETE)) m->is_deleted = 1;
                    }
                    expect_punct(p, WASMICC_CPPPUNCT_SEMI, "expected ';'", "insert ';'");
                }
                continue;
            }

            if (match_kw(p, WASMICC_CPPKW_USING) && tag != NULL && peek(p)->kind == WASMICC_TOK_IDENT) {
                const char *aname = advance(p)->text;
                if (match_punct(p, WASMICC_CPPPUNCT_ASSIGN)) {
                    const wasmicc_cpp_type *aty = parse_typename(p);
                    char qn[256];
                    size_t tl = strlen(tag), al = strlen(aname);
                    if (tl + al + 3u < sizeof(qn)) {
                        memcpy(qn, tag, tl);
                        qn[tl] = ':'; qn[tl + 1u] = ':';
                        memcpy(qn + tl + 2u, aname, al + 1u);
                        insert_sym_root(p, insert_sym(p, wasmicc_arena_strndup(p->arena, qn, tl + al + 2u), qn, aty, WASMICC_CPPSYM_TYPEDEF, peek(p)->span));
                    }
                }
                expect_punct(p, WASMICC_CPPPUNCT_SEMI, "expected ';'", "insert ';'");
                continue;
            }
            if (match_kw(p, WASMICC_CPPKW_TYPEDEF) && tag != NULL) {
                const wasmicc_cpp_type *tb = parse_type_specifiers(p, NULL, NULL, NULL, NULL);
                const char *aname = NULL;
                wasmicc_span asp = peek(p)->span;
                const wasmicc_cpp_type *aty = parse_declarator(p, tb, &aname, &asp, NULL, NULL, NULL);
                if (aname != NULL) {
                    char qn[256];
                    size_t tl = strlen(tag), al = strlen(aname);
                    if (tl + al + 3u < sizeof(qn)) {
                        memcpy(qn, tag, tl);
                        qn[tl] = ':'; qn[tl + 1u] = ':';
                        memcpy(qn + tl + 2u, aname, al + 1u);
                        insert_sym_root(p, insert_sym(p, wasmicc_arena_strndup(p->arena, qn, tl + al + 2u), qn, aty, WASMICC_CPPSYM_TYPEDEF, asp));
                    }
                }
                expect_punct(p, WASMICC_CPPPUNCT_SEMI, "expected ';'", "insert ';'");
                continue;
            }
            if (at_kw(p, WASMICC_CPPKW_STATIC) && tag != NULL) {
                size_t sv = p->pos;
                const wasmicc_cpp_type *cb = parse_type_specifiers(p, &is_static, NULL, NULL, NULL);
                if (peek(p)->kind == WASMICC_TOK_IDENT &&
                    peek_at(p, 1u)->kind == WASMICC_TOK_PUNCT &&
                    peek_at(p, 1u)->subkind == WASMICC_CPPPUNCT_ASSIGN) {
                    const char *cname = advance(p)->text;
                    advance(p); /* '=' */
                    {
                        wasmicc_cpp_expr *ve = parse_assign(p);
                        int64_t cv = (ve != NULL && ve->kind == WASMICC_CPPEXPR_INT_LIT) ? ve->as.int_lit.val : 0;
                        char qn[256];
                        size_t tl = strlen(tag), cl = strlen(cname);
                        if (tl + cl + 3u < sizeof(qn)) {
                            wasmicc_cpp_sym *es;
                            memcpy(qn, tag, tl);
                            qn[tl] = ':'; qn[tl + 1u] = ':';
                            memcpy(qn + tl + 2u, cname, cl + 1u);
                            es = insert_sym(p, wasmicc_arena_strndup(p->arena, qn, tl + cl + 2u), qn, cb, WASMICC_CPPSYM_ENUM_CONST, peek(p)->span);
                            if (es != NULL) es->enum_val = cv;
                            insert_sym_root(p, es);
                        }
                    }
                    expect_punct(p, WASMICC_CPPPUNCT_SEMI, "expected ';'", "insert ';'");
                    continue;
                }
                p->pos = sv;
                is_static = 0;
            }

            /* Constructor: ClassName(...) */
            if (tag != NULL && peek(p)->kind == WASMICC_TOK_IDENT &&
                strcmp(peek(p)->text, tag) == 0 &&
                peek_at(p, 1u)->kind == WASMICC_TOK_PUNCT &&
                peek_at(p, 1u)->subkind == WASMICC_CPPPUNCT_LPAREN) {
                const wasmicc_tok *cname = advance(p);
                wasmicc_cpp_sym **cparams = NULL;
                size_t cpcount = 0u;
                const wasmicc_cpp_type *ptypes[32];
                size_t i;
                wasmicc_cpp_method *m = &methods[mcount++];
                memset(m, 0, sizeof(*m));
                m->name = tag;
                m->access = cur_acc;
                m->is_ctor = 1;

                advance(p); /* '(' */
                cparams = (wasmicc_cpp_sym **)wasmicc_arena_alloc(p->arena, 32u * sizeof(wasmicc_cpp_sym *));
                while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_RPAREN)) {
                    const wasmicc_cpp_type *pb = parse_type_specifiers(p, NULL, NULL, NULL, NULL);
                    const char *pn = NULL;
                    wasmicc_span psp;
                    const wasmicc_cpp_type *pt = parse_declarator(p, pb, &pn, &psp, NULL, NULL, NULL);
                    if (match_punct(p, WASMICC_CPPPUNCT_ASSIGN)) {
                        (void)parse_assign(p); /* default arg value (handled in call if needed) */
                    }
                    ptypes[cpcount] = pt;
                    cparams[cpcount] = (wasmicc_cpp_sym *)wasmicc_arena_calloc(p->arena, 1u, sizeof(wasmicc_cpp_sym));
                    cparams[cpcount]->name = pn;
                    cparams[cpcount]->type = pt;
                    cparams[cpcount]->kind = WASMICC_CPPSYM_PARAM;
                    cparams[cpcount]->span = psp;
                    cpcount++;
                    if (!match_punct(p, WASMICC_CPPPUNCT_COMMA)) break;
                }
                expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
                for (i = 0u; i < cpcount; ++i) (void)ptypes[i];
                m->func_type = wasmicc_cpp_type_func(p->arena, wasmicc_cpp_type_prim(WASMICC_CPPTYPE_VOID),
                    cpcount > 0u ? memcpy(wasmicc_arena_alloc(p->arena, cpcount * sizeof(const wasmicc_cpp_type *)), ptypes, cpcount * sizeof(const wasmicc_cpp_type *)) : NULL,
                    cpcount, 0, 0);
                m->mangled_name = wasmicc_cpp_mangle(p->arena, cls->ns_prefix, cls->tag, "ctor", m->func_type->params, cpcount, 0, 0);
                m->sym = insert_sym(p, m->mangled_name, m->mangled_name, m->func_type, WASMICC_CPPSYM_FUNC, cname->span);

                {
                    cpp_pending_method pm;
                    memset(&pm, 0, sizeof(pm));
                    pm.cls = cls;
                    pm.method = m;
                    pm.params = cparams;
                    pm.param_count = cpcount;
                    if (at_punct(p, WASMICC_CPPPUNCT_COLON)) {
                        pm.has_mem_inits = 1;
                        pm.mem_init_pos = p->pos;
                        while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_LBRACE) &&
                               !at_punct(p, WASMICC_CPPPUNCT_SEMI)) {
                            advance(p);
                        }
                    }
                    if (at_punct(p, WASMICC_CPPPUNCT_LBRACE)) {
                        pm.body_tok_pos = p->pos;
                        skip_balanced_braces(p);
                        pm.body_end_pos = p->pos;
                        add_pending_method(p, &pm);
                    } else {
                        if (match_punct(p, WASMICC_CPPPUNCT_ASSIGN)) {
                            if (match_kw(p, WASMICC_CPPKW_DEFAULT)) m->is_defaulted = 1;
                            else if (match_kw(p, WASMICC_CPPKW_DELETE)) m->is_deleted = 1;
                        }
                        expect_punct(p, WASMICC_CPPPUNCT_SEMI, "expected ';'", "insert ';'");
                    }
                }
                continue;
            }

            /* Normal field or method */
            base = parse_type_specifiers(p, &is_static, NULL, NULL, &is_virtual);
            if (base == NULL) {
                if (p->pos == before) advance(p);
                continue;
            }
            for (;;) {
                const char *mname = NULL;
                wasmicc_span mspan;
                wasmicc_cpp_sym **mparams = NULL;
                size_t mpcount = 0u;
                int mconst = 0;
                const wasmicc_cpp_type *mty = parse_declarator(
                    p, base, &mname, &mspan, &mparams, &mpcount, &mconst);

                if (mty != NULL && mty->kind == WASMICC_CPPTYPE_FUNC) {
                    wasmicc_cpp_method *m = &methods[mcount++];
                    memset(m, 0, sizeof(*m));
                    m->name = mname;
                    m->access = cur_acc;
                    m->func_type = mty;
                    m->is_virtual = is_virtual;
                    m->is_static = is_static;
                    m->is_const = mconst;
                    m->mangled_name = wasmicc_cpp_mangle(
                        p->arena, cls->ns_prefix, cls->tag, mname, mty->params, mpcount, mconst, 0);
                    m->sym = insert_sym(
                        p, m->mangled_name, m->mangled_name, mty, WASMICC_CPPSYM_FUNC, mspan);

                    if (match_kw(p, WASMICC_CPPKW_OVERRIDE)) {
                        m->is_override = 1;
                        m->is_virtual = 1;
                    }
                    if (match_kw(p, WASMICC_CPPKW_FINAL)) {
                        m->is_final = 1;
                        m->is_virtual = 1;
                    }
                    (void)match_kw(p, WASMICC_CPPKW_OVERRIDE);
                    if (at_punct(p, WASMICC_CPPPUNCT_LBRACE)) {
                        cpp_pending_method pm;
                        memset(&pm, 0, sizeof(pm));
                        pm.cls = cls;
                        pm.method = m;
                        pm.params = mparams;
                        pm.param_count = mpcount;
                        pm.body_tok_pos = p->pos;
                        skip_balanced_braces(p);
                        pm.body_end_pos = p->pos;
                        add_pending_method(p, &pm);
                        break;
                    }
                    if (match_punct(p, WASMICC_CPPPUNCT_ASSIGN)) {
                        if (peek(p)->kind == WASMICC_TOK_INT_LIT && strcmp(peek(p)->text, "0") == 0) {
                            advance(p);
                            m->is_pure_virtual = 1;
                            m->is_virtual = 1;
                        } else if (match_kw(p, WASMICC_CPPKW_DEFAULT)) {
                            m->is_defaulted = 1;
                        } else if (match_kw(p, WASMICC_CPPKW_DELETE)) {
                            m->is_deleted = 1;
                        }
                    }
                    expect_punct(p, WASMICC_CPPPUNCT_SEMI, "expected ';'", "insert ';'");
                    break;
                } else {
                    if (fcount < 128u) {
                        fields[fcount].name = mname;
                        fields[fcount].type = mty;
                        fields[fcount].access = cur_acc;
                        fields[fcount].is_static = is_static;
                        fcount++;
                    }
                    if (!match_punct(p, WASMICC_CPPPUNCT_COMMA)) {
                        expect_punct(p, WASMICC_CPPPUNCT_SEMI, "expected ';' after member", "insert ';'");
                        break;
                    }
                }
            }
        }
        expect_punct(p, WASMICC_CPPPUNCT_RBRACE, "expected '}'", "insert '}'");
        pop_scope(p);
        p->cur_class = saved_cls;

        cls->field_count = fcount;
        if (fcount > 0u) {
            cls->fields = (wasmicc_cpp_field *)wasmicc_arena_alloc(
                p->arena, fcount * sizeof(wasmicc_cpp_field));
            if (cls->fields != NULL) memcpy(cls->fields, fields, fcount * sizeof(wasmicc_cpp_field));
        }
        cls->method_count = mcount;
        if (mcount > 0u) {
            size_t k;
            cls->methods = (wasmicc_cpp_method *)wasmicc_arena_alloc(
                p->arena, mcount * sizeof(wasmicc_cpp_method));
            if (cls->methods != NULL) {
                memcpy(cls->methods, methods, mcount * sizeof(wasmicc_cpp_method));
                for (k = pm_start; k < p->pending_count; ++k) {
                    size_t idx = (size_t)(p->pending_methods[k].method - methods);
                    if (idx < mcount) {
                        p->pending_methods[k].method = &cls->methods[idx];
                    }
                }
            }
        }
        wasmicc_cpp_type_layout_class(p->arena, cls);
        add_class_to_tu(p, cls);
    }
    return cls;
}

static const wasmicc_cpp_type *parse_type_specifiers(
    cpp_parser *p,
    int *out_static,
    int *out_extern,
    int *out_typedef,
    int *out_virtual
)
{
    int is_void = 0, is_bool = 0, is_char = 0, is_short = 0, is_int = 0;
    int long_count = 0, is_signed = 0, is_unsigned = 0, is_float = 0, is_double = 0;
    int is_const = 0, is_auto = 0;
    const wasmicc_cpp_type *user_ty = NULL;
    int saw_any = 0;

    if (out_static) *out_static = 0;
    if (out_extern) *out_extern = 0;
    if (out_typedef) *out_typedef = 0;
    if (out_virtual) *out_virtual = 0;

    for (;;) {
        const wasmicc_tok *t = peek(p);
        if (t->kind == WASMICC_TOK_KEYWORD) {
            switch (t->subkind) {
            case WASMICC_CPPKW_STATIC:   if (out_static) *out_static = 1; advance(p); saw_any = 1; continue;
            case WASMICC_CPPKW_EXTERN:   if (out_extern) *out_extern = 1; advance(p); saw_any = 1; continue;
            case WASMICC_CPPKW_TYPEDEF:  if (out_typedef) *out_typedef = 1; advance(p); saw_any = 1; continue;
            case WASMICC_CPPKW_VIRTUAL:  if (out_virtual) *out_virtual = 1; advance(p); saw_any = 1; continue;
            case WASMICC_CPPKW_CONST:    is_const = 1; advance(p); saw_any = 1; continue;
            case WASMICC_CPPKW_VOLATILE:
            case WASMICC_CPPKW_INLINE:
            case WASMICC_CPPKW_CONSTEXPR:
            case WASMICC_CPPKW_EXPLICIT:
            case WASMICC_CPPKW_REGISTER: advance(p); saw_any = 1; continue;
            case WASMICC_CPPKW_VOID:     is_void = 1; advance(p); saw_any = 1; continue;
            case WASMICC_CPPKW_BOOL:     is_bool = 1; advance(p); saw_any = 1; continue;
            case WASMICC_CPPKW_CHAR:     is_char = 1; advance(p); saw_any = 1; continue;
            case WASMICC_CPPKW_SHORT:    is_short = 1; advance(p); saw_any = 1; continue;
            case WASMICC_CPPKW_INT:      is_int = 1; advance(p); saw_any = 1; continue;
            case WASMICC_CPPKW_LONG:     long_count++; advance(p); saw_any = 1; continue;
            case WASMICC_CPPKW_SIGNED:   is_signed = 1; advance(p); saw_any = 1; continue;
            case WASMICC_CPPKW_UNSIGNED: is_unsigned = 1; advance(p); saw_any = 1; continue;
            case WASMICC_CPPKW_FLOAT:    is_float = 1; advance(p); saw_any = 1; continue;
            case WASMICC_CPPKW_DOUBLE:   is_double = 1; advance(p); saw_any = 1; continue;
            case WASMICC_CPPKW_AUTO:     is_auto = 1; advance(p); saw_any = 1; continue;
            case WASMICC_CPPKW_CLASS:
            case WASMICC_CPPKW_STRUCT:
            case WASMICC_CPPKW_UNION:
                advance(p);
                user_ty = parse_class_or_struct(p, t->subkind == WASMICC_CPPKW_CLASS);
                saw_any = 1;
                break;
            case WASMICC_CPPKW_ENUM:
                advance(p);
                user_ty = parse_enum(p);
                saw_any = 1;
                break;
            default:
                break;
            }
            if (user_ty != NULL) break;
            if (t == peek(p)) break;
        } else if (t->kind == WASMICC_TOK_IDENT && user_ty == NULL &&
                   !is_void && !is_bool && !is_char && !is_short && !is_int &&
                   long_count == 0 && !is_float && !is_double && !is_auto) {
            const char *tname = t->text;
            const wasmicc_cpp_type *td;
            wasmicc_cpp_type *tag_ty;
            if (peek_at(p, 1u)->kind == WASMICC_TOK_PUNCT &&
                peek_at(p, 1u)->subkind == WASMICC_CPPPUNCT_COLONCOLON) {
                char ns_dummy[256];
                const char *qlast = NULL;
                size_t saved = p->pos;
                parse_qualified_name(p, ns_dummy, sizeof(ns_dummy), &qlast);
                tname = qlast != NULL ? qlast : t->text;
                td = lookup_typedef(p, tname);
                if (td != NULL) {
                    user_ty = td;
                    saw_any = 1;
                    break;
                }
                tag_ty = lookup_tag(p, tname);
                if (tag_ty != NULL) {
                    user_ty = tag_ty;
                    saw_any = 1;
                    break;
                }
                if (find_primary_class_tmpl(p, tname) != NULL && at_punct(p, WASMICC_CPPPUNCT_LT)) {
                    const wasmicc_tok *atoks[8];
                    size_t acounts[8];
                    size_t ac = 0u;
                    if (capture_tmpl_args(p, atoks, acounts, &ac)) {
                        user_ty = instantiate_class_template(p, tname, atoks, acounts, ac);
                        if (user_ty != NULL) {
                            while (match_punct(p, WASMICC_CPPPUNCT_COLONCOLON) && peek(p)->kind == WASMICC_TOK_IDENT && user_ty->tag != NULL) {
                                const char *sub_nm = advance(p)->text;
                                char qn[256];
                                size_t tl = strlen(user_ty->tag), sl = strlen(sub_nm);
                                if (tl + sl + 3u < sizeof(qn)) {
                                    const wasmicc_cpp_type *ntd;
                                    memcpy(qn, user_ty->tag, tl);
                                    qn[tl] = ':'; qn[tl + 1u] = ':';
                                    memcpy(qn + tl + 2u, sub_nm, sl + 1u);
                                    ntd = lookup_typedef(p, qn);
                                    if (ntd != NULL) user_ty = ntd;
                                }
                            }
                            saw_any = 1;
                            break;
                        }
                    }
                }
                p->pos = saved;
                break;
            }
            td = lookup_typedef(p, tname);
            if (td != NULL) {
                advance(p);
                user_ty = td;
                saw_any = 1;
                break;
            }
            tag_ty = lookup_tag(p, tname);
            if (tag_ty != NULL) {
                advance(p);
                user_ty = tag_ty;
                saw_any = 1;
                break;
            }
            if (find_primary_class_tmpl(p, tname) != NULL) {
                advance(p);
                if (at_punct(p, WASMICC_CPPPUNCT_LT)) {
                    const wasmicc_tok *atoks[8];
                    size_t acounts[8];
                    size_t ac = 0u;
                    if (capture_tmpl_args(p, atoks, acounts, &ac)) {
                        user_ty = instantiate_class_template(p, tname, atoks, acounts, ac);
                        if (user_ty != NULL) {
                            saw_any = 1;
                            break;
                        }
                    }
                }
            }
            break;
        } else {
            break;
        }
    }

    if (!saw_any) return NULL;
    if (user_ty != NULL) {
        if (is_const && !user_ty->is_const) {
            wasmicc_cpp_type *ct = (wasmicc_cpp_type *)wasmicc_arena_alloc(p->arena, sizeof(wasmicc_cpp_type));
            if (ct != NULL) {
                *ct = *user_ty;
                ct->is_const = 1;
                return ct;
            }
        }
        return user_ty;
    }

    {
        const wasmicc_cpp_type *res;
        if (is_auto) res = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_AUTO);
        else if (is_void) res = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_VOID);
        else if (is_bool) res = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_BOOL);
        else if (is_double) res = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_DOUBLE);
        else if (is_float) res = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_FLOAT);
        else if (is_char) res = wasmicc_cpp_type_prim(is_unsigned ? WASMICC_CPPTYPE_UCHAR : WASMICC_CPPTYPE_CHAR);
        else if (is_short) res = wasmicc_cpp_type_prim(is_unsigned ? WASMICC_CPPTYPE_USHORT : WASMICC_CPPTYPE_SHORT);
        else if (long_count >= 2) res = wasmicc_cpp_type_prim(is_unsigned ? WASMICC_CPPTYPE_ULLONG : WASMICC_CPPTYPE_LLONG);
        else if (long_count == 1) res = wasmicc_cpp_type_prim(is_unsigned ? WASMICC_CPPTYPE_ULONG : WASMICC_CPPTYPE_LONG);
        else if (is_unsigned) res = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_UINT);
        else { (void)is_signed; res = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_INT); }

        if (is_const) {
            wasmicc_cpp_type *ct = (wasmicc_cpp_type *)wasmicc_arena_alloc(p->arena, sizeof(wasmicc_cpp_type));
            if (ct != NULL) {
                *ct = *res;
                ct->is_const = 1;
                return ct;
            }
        }
        return res;
    }
}

static const wasmicc_cpp_type *parse_type_suffix(
    cpp_parser *p,
    const wasmicc_cpp_type *base,
    wasmicc_cpp_sym ***out_params,
    size_t *out_param_count,
    int *out_is_const_method
)
{
    if (match_punct(p, WASMICC_CPPPUNCT_LBRACKET)) {
        uint32_t len = 0u;
        if (!at_punct(p, WASMICC_CPPPUNCT_RBRACKET)) {
            wasmicc_cpp_expr *e = parse_assign(p);
            if (e != NULL && e->kind == WASMICC_CPPEXPR_INT_LIT && e->as.int_lit.val > 0) {
                len = (uint32_t)e->as.int_lit.val;
            }
        }
        expect_punct(p, WASMICC_CPPPUNCT_RBRACKET, "expected ']'", "insert ']'");
        base = parse_type_suffix(p, base, NULL, NULL, NULL);
        return wasmicc_cpp_type_array(p->arena, base, len);
    }

    if (p->in_local_var_decl && base != NULL && base->kind == WASMICC_CPPTYPE_CLASS) {
        return base;
    }

    if (match_punct(p, WASMICC_CPPPUNCT_LPAREN)) {
        const wasmicc_cpp_type *ptypes[32];
        wasmicc_cpp_sym *psyms[32];
        size_t pcount = 0u;
        int is_var = 0;
        int is_const_m = 0;

        if (at_kw(p, WASMICC_CPPKW_VOID) && peek_at(p, 1u)->kind == WASMICC_TOK_PUNCT &&
            peek_at(p, 1u)->subkind == WASMICC_CPPPUNCT_RPAREN) {
            advance(p);
        } else {
            while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_RPAREN)) {
                size_t before = p->pos;
                if (match_punct(p, WASMICC_CPPPUNCT_ELLIPSIS)) {
                    is_var = 1;
                    break;
                }
                {
                    const wasmicc_cpp_type *pb = parse_type_specifiers(p, NULL, NULL, NULL, NULL);
                    const char *pn = NULL;
                    wasmicc_span psp;
                    const wasmicc_cpp_type *pt = parse_declarator(p, pb, &pn, &psp, NULL, NULL, NULL);
                    if (match_punct(p, WASMICC_CPPPUNCT_ASSIGN)) {
                        (void)parse_assign(p);
                    }
                    if (pt != NULL && pt->kind == WASMICC_CPPTYPE_ARRAY) {
                        pt = wasmicc_cpp_type_ptr(p->arena, pt->elem);
                    }
                    if (pcount < 32u) {
                        wasmicc_cpp_sym *ps = (wasmicc_cpp_sym *)wasmicc_arena_calloc(
                            p->arena, 1u, sizeof(wasmicc_cpp_sym));
                        ptypes[pcount] = pt;
                        if (ps != NULL) {
                            ps->name = pn;
                            ps->type = pt;
                            ps->kind = WASMICC_CPPSYM_PARAM;
                            ps->span = psp;
                        }
                        psyms[pcount] = ps;
                        pcount++;
                    }
                }
                if (!match_punct(p, WASMICC_CPPPUNCT_COMMA)) break;
                if (p->pos == before) break;
            }
        }
        expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
        is_const_m = match_kw(p, WASMICC_CPPKW_CONST);
        (void)match_kw(p, WASMICC_CPPKW_NOEXCEPT);
        if (out_is_const_method != NULL) *out_is_const_method = is_const_m;
        if (out_params != NULL && pcount > 0u) {
            *out_params = (wasmicc_cpp_sym **)wasmicc_arena_alloc(p->arena, pcount * sizeof(wasmicc_cpp_sym *));
            if (*out_params != NULL) memcpy(*out_params, psyms, pcount * sizeof(wasmicc_cpp_sym *));
        }
        if (out_param_count != NULL) *out_param_count = pcount;
        {
            const wasmicc_cpp_type **pt_copy = NULL;
            if (pcount > 0u) {
                pt_copy = (const wasmicc_cpp_type **)wasmicc_arena_alloc(
                    p->arena, pcount * sizeof(const wasmicc_cpp_type *));
                if (pt_copy != NULL) memcpy(pt_copy, ptypes, pcount * sizeof(const wasmicc_cpp_type *));
            }
            return wasmicc_cpp_type_func(p->arena, base, pt_copy, pcount, is_var, is_const_m);
        }
    }
    return base;
}

static const wasmicc_cpp_type *parse_declarator(
    cpp_parser *p,
    const wasmicc_cpp_type *base,
    const char **out_name,
    wasmicc_span *out_span,
    wasmicc_cpp_sym ***out_params,
    size_t *out_param_count,
    int *out_is_const_method
)
{
    for (;;) {
        if (match_punct(p, WASMICC_CPPPUNCT_STAR)) {
            while (match_kw(p, WASMICC_CPPKW_CONST) || match_kw(p, WASMICC_CPPKW_VOLATILE)) {}
            base = wasmicc_cpp_type_ptr(p->arena, base);
        } else if (match_punct(p, WASMICC_CPPPUNCT_ANDAND)) {
            base = wasmicc_cpp_type_rref(p->arena, base);
        } else if (match_punct(p, WASMICC_CPPPUNCT_AMP)) {
            base = wasmicc_cpp_type_lref(p->arena, base);
        } else {
            break;
        }
    }

    if (at_punct(p, WASMICC_CPPPUNCT_LPAREN) &&
        peek_at(p, 1u)->kind == WASMICC_TOK_PUNCT &&
        peek_at(p, 1u)->subkind == WASMICC_CPPPUNCT_STAR) {
        advance(p); /* '(' */
        advance(p); /* '*' */
        if (peek(p)->kind == WASMICC_TOK_IDENT) {
            const wasmicc_tok *id = advance(p);
            if (out_name) *out_name = id->text;
            if (out_span) *out_span = id->span;
        }
        expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
        return wasmicc_cpp_type_ptr(
            p->arena,
            parse_type_suffix(p, base, out_params, out_param_count, out_is_const_method)
        );
    }

    if (match_kw(p, WASMICC_CPPKW_OPERATOR)) {
        if (out_span) *out_span = peek(p)->span;
        if (out_name) *out_name = parse_operator_name(p);
    } else if (peek(p)->kind == WASMICC_TOK_IDENT) {
        const wasmicc_tok *id = advance(p);
        if (out_name) *out_name = id->text;
        if (out_span) *out_span = id->span;
    } else if (out_span) {
        *out_span = peek(p)->span;
    }

    return parse_type_suffix(p, base, out_params, out_param_count, out_is_const_method);
}

static const wasmicc_cpp_type *parse_typename(cpp_parser *p)
{
    const wasmicc_cpp_type *base = parse_type_specifiers(p, NULL, NULL, NULL, NULL);
    return parse_declarator(p, base, NULL, NULL, NULL, NULL, NULL);
}

static wasmicc_cpp_expr *parse_unary(cpp_parser *p);

static const wasmicc_cpp_type *find_stmt_ret_type(const wasmicc_cpp_stmt *s)
{
    size_t i;
    if (s == NULL) return NULL;
    switch (s->kind) {
    case WASMICC_CPPSTMT_RETURN:
        return s->as.ret_stmt.expr != NULL ? s->as.ret_stmt.expr->type : wasmicc_cpp_type_prim(WASMICC_CPPTYPE_VOID);
    case WASMICC_CPPSTMT_BLOCK:
        for (i = 0u; i < s->as.block.count; ++i) {
            const wasmicc_cpp_type *rt = find_stmt_ret_type(s->as.block.stmts[i]);
            if (rt != NULL) return rt;
        }
        return NULL;
    case WASMICC_CPPSTMT_IF: {
        const wasmicc_cpp_type *rt = find_stmt_ret_type(s->as.if_stmt.then_b);
        return rt != NULL ? rt : find_stmt_ret_type(s->as.if_stmt.else_b);
    }
    case WASMICC_CPPSTMT_WHILE:
    case WASMICC_CPPSTMT_DO_WHILE:
        return find_stmt_ret_type(s->as.while_stmt.body);
    case WASMICC_CPPSTMT_FOR:
        return find_stmt_ret_type(s->as.for_stmt.body);
    default:
        return NULL;
    }
}

static wasmicc_cpp_sym *lookup_sym_from_scope(cpp_scope *s, const char *name)
{
    while (s != NULL) {
        cpp_sym_node *n = s->syms;
        while (n != NULL) {
            if (n->sym != NULL && n->sym->name != NULL && strcmp(n->sym->name, name) == 0) {
                return n->sym;
            }
            n = n->next;
        }
        s = s->parent;
    }
    return NULL;
}

typedef struct cpp_lambda_cap {
    const char *name;
    int by_ref;
    wasmicc_cpp_sym *outer_sym;
} cpp_lambda_cap;

static const wasmicc_cpp_field *add_lambda_cap_field(
    cpp_parser *p,
    wasmicc_cpp_type *cls,
    const char *name,
    const wasmicc_cpp_type *fty
)
{
    wasmicc_cpp_field *nf;
    size_t nc = cls->field_count + 1u;
    size_t i;
    for (i = 0u; i < cls->field_count; ++i) {
        if (cls->fields[i].name != NULL && strcmp(cls->fields[i].name, name) == 0) {
            return &cls->fields[i];
        }
    }
    nf = (wasmicc_cpp_field *)wasmicc_arena_alloc(p->arena, nc * sizeof(wasmicc_cpp_field));
    if (nf == NULL) return NULL;
    if (cls->field_count > 0u && cls->fields != NULL) {
        memcpy(nf, cls->fields, cls->field_count * sizeof(wasmicc_cpp_field));
    }
    memset(&nf[cls->field_count], 0, sizeof(wasmicc_cpp_field));
    nf[cls->field_count].name = name;
    nf[cls->field_count].type = fty;
    nf[cls->field_count].access = WASMICC_CPPACC_PUBLIC;
    cls->fields = nf;
    cls->field_count = nc;
    wasmicc_cpp_type_layout_class(p->arena, cls);
    return &cls->fields[cls->field_count - 1u];
}

static wasmicc_cpp_expr *parse_lambda(cpp_parser *p, wasmicc_span sp)
{
    cpp_lambda_cap caps[16];
    size_t cap_count = 0u;
    int def_cap = 0;
    wasmicc_cpp_sym *params[16];
    const wasmicc_cpp_type *ptypes[16];
    size_t pcount = 0u;
    const wasmicc_cpp_type *ret_ty = NULL;
    wasmicc_cpp_type *cls;
    char *lname;
    size_t pos_n = 0u;
    int id = p->lambda_id++;
    wasmicc_cpp_stmt *body;
    wasmicc_cpp_decl *cd;
    wasmicc_cpp_decl *fd;
    wasmicc_cpp_method *opm;
    wasmicc_cpp_type *ft;
    wasmicc_cpp_expr *init_e;
    size_t i;

    /* Capture list */
    if (!at_punct(p, WASMICC_CPPPUNCT_RBRACKET)) {
        for (;;) {
            if (match_punct(p, WASMICC_CPPPUNCT_ASSIGN)) {
                def_cap = 1;
            } else if (match_punct(p, WASMICC_CPPPUNCT_AMP)) {
                if (peek(p)->kind == WASMICC_TOK_IDENT) {
                    const char *cn = advance(p)->text;
                    if (cap_count < 16u) {
                        caps[cap_count].name = cn;
                        caps[cap_count].by_ref = 1;
                        caps[cap_count].outer_sym = lookup_sym(p, cn);
                        cap_count++;
                    }
                } else {
                    def_cap = 2;
                }
            } else if (peek(p)->kind == WASMICC_TOK_IDENT) {
                const char *cn = advance(p)->text;
                if (cap_count < 16u) {
                    caps[cap_count].name = cn;
                    caps[cap_count].by_ref = 0;
                    caps[cap_count].outer_sym = lookup_sym(p, cn);
                    cap_count++;
                }
            } else {
                break;
            }
            if (!match_punct(p, WASMICC_CPPPUNCT_COMMA)) break;
        }
    }
    expect_punct(p, WASMICC_CPPPUNCT_RBRACKET, "expected ']'", "insert ']'");

    lname = (char *)wasmicc_arena_alloc(p->arena, 32u);
    if (lname != NULL) {
        int tmp = id;
        char rev[12];
        size_t rk = 0u;
        memcpy(lname, "__lambda_", 9u);
        pos_n = 9u;
        if (tmp == 0) lname[pos_n++] = '0';
        else {
            while (tmp > 0 && rk < sizeof(rev)) {
                rev[rk++] = (char)('0' + (tmp % 10));
                tmp /= 10;
            }
            while (rk > 0u) lname[pos_n++] = rev[--rk];
        }
        lname[pos_n] = '\0';
    }
    cls = wasmicc_cpp_type_class(p->arena, lname != NULL ? lname : "__lambda", "", 0);
    add_class_to_tu(p, cls);

    if (match_punct(p, WASMICC_CPPPUNCT_LPAREN)) {
        while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_RPAREN)) {
            const wasmicc_cpp_type *pb = parse_type_specifiers(p, NULL, NULL, NULL, NULL);
            const char *pname = NULL;
            wasmicc_span psp = peek(p)->span;
            const wasmicc_cpp_type *pty = parse_declarator(p, pb, &pname, &psp, NULL, NULL, NULL);
            if (pcount < 16u) {
                wasmicc_cpp_sym *ps = (wasmicc_cpp_sym *)wasmicc_arena_calloc(p->arena, 1u, sizeof(wasmicc_cpp_sym));
                if (ps != NULL) {
                    ps->kind = WASMICC_CPPSYM_PARAM;
                    ps->name = pname;
                    ps->mangled_name = pname;
                    ps->type = pty;
                    ps->span = psp;
                }
                params[pcount] = ps;
                ptypes[pcount] = pty;
                pcount++;
            }
            if (!match_punct(p, WASMICC_CPPPUNCT_COMMA)) break;
        }
        expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
    }
    if (match_punct(p, WASMICC_CPPPUNCT_ARROW)) {
        ret_ty = parse_typename(p);
    }

    for (i = 0u; i < cap_count; ++i) {
        if (caps[i].outer_sym != NULL) {
            const wasmicc_cpp_type *ct = caps[i].outer_sym->type;
            if (caps[i].by_ref) {
                caps[i].outer_sym->addr_taken = 1;
                ct = wasmicc_cpp_type_ptr(p->arena, wasmicc_cpp_type_strip_ref(ct));
            }
            add_lambda_cap_field(p, cls, caps[i].name, ct);
        }
    }

    {
        wasmicc_cpp_type *sv_cls = p->cur_class;
        wasmicc_cpp_type *sv_ret = p->cur_ret_type;
        int sv_in_lam = p->in_lambda;
        int sv_def_cap = p->lambda_default_cap;
        wasmicc_cpp_type *sv_lam_cls = p->lambda_cls;
        cpp_scope *sv_outer = p->lambda_outer_scope;

        p->cur_class = cls;
        p->cur_ret_type = (wasmicc_cpp_type *)ret_ty;
        p->in_lambda = 1;
        p->lambda_default_cap = def_cap;
        p->lambda_cls = cls;
        p->lambda_outer_scope = p->scope;

        push_scope(p);
        for (i = 0u; i < pcount; ++i) {
            if (params[i] != NULL && params[i]->name != NULL) {
                params[i] = insert_sym(
                    p, params[i]->name, params[i]->name, params[i]->type, WASMICC_CPPSYM_PARAM, params[i]->span);
            }
        }
        body = parse_block(p, 0);
        pop_scope(p);

        p->cur_class = sv_cls;
        p->cur_ret_type = sv_ret;
        p->in_lambda = sv_in_lam;
        p->lambda_default_cap = sv_def_cap;
        p->lambda_cls = sv_lam_cls;
        p->lambda_outer_scope = sv_outer;
    }

    if (ret_ty == NULL) {
        ret_ty = find_stmt_ret_type(body);
        if (ret_ty == NULL) ret_ty = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_VOID);
    }
    wasmicc_cpp_type_layout_class(p->arena, cls);

    {
        /* The function type keeps the parameter array, so it must outlive this frame. */
        const wasmicc_cpp_type **pt_copy = NULL;
        if (pcount > 0u) {
            pt_copy = (const wasmicc_cpp_type **)wasmicc_arena_alloc(
                p->arena, pcount * sizeof(const wasmicc_cpp_type *));
            if (pt_copy != NULL) memcpy(pt_copy, ptypes, pcount * sizeof(const wasmicc_cpp_type *));
        }
        ft = wasmicc_cpp_type_func(p->arena, ret_ty, pt_copy, pcount, 0, 1);
    }
    opm =(wasmicc_cpp_method *)wasmicc_arena_calloc(p->arena, 1u, sizeof(wasmicc_cpp_method));
    if (opm != NULL) {
        opm->name = "operator()";
        opm->mangled_name = wasmicc_cpp_mangle(
            p->arena, "", cls->tag, "operator()", ptypes, pcount, 1, 0);
        opm->func_type = ft;
        opm->access = WASMICC_CPPACC_PUBLIC;
        opm->is_const = 1;
        opm->sym = (wasmicc_cpp_sym *)wasmicc_arena_calloc(p->arena, 1u, sizeof(wasmicc_cpp_sym));
        if (opm->sym != NULL) {
            opm->sym->kind = WASMICC_CPPSYM_FUNC;
            opm->sym->name = "operator()";
            opm->sym->mangled_name = opm->mangled_name;
            opm->sym->type = ft;
            opm->sym->owner_class = cls;
            opm->sym->span = sp;
        }
        cls->methods = opm;
        cls->method_count = 1u;
    }

    cd = (wasmicc_cpp_decl *)wasmicc_arena_calloc(p->arena, 1u, sizeof(wasmicc_cpp_decl));
    if (cd != NULL) {
        cd->kind = WASMICC_CPPDECL_CLASS;
        cd->cls_type = cls;
        cd->span = sp;
        add_decl(p, cd);
    }

    fd = (wasmicc_cpp_decl *)wasmicc_arena_calloc(p->arena, 1u, sizeof(wasmicc_cpp_decl));
    if (fd != NULL && opm != NULL) {
        fd->kind = WASMICC_CPPDECL_FUNC;
        fd->sym = opm->sym;
        fd->cls_type = cls;
        fd->method_desc = opm;
        fd->params = (wasmicc_cpp_sym **)wasmicc_arena_alloc(p->arena, (pcount + 1u) * sizeof(wasmicc_cpp_sym *));
        if (pcount > 0u && fd->params != NULL) memcpy(fd->params, params, pcount * sizeof(wasmicc_cpp_sym *));
        fd->param_count = pcount;
        fd->body = body;
        fd->span = sp;
        add_decl(p, fd);
    }

    init_e = alloc_expr(p, WASMICC_CPPEXPR_INIT_LIST, sp);
    init_e->type = cls;
    init_e->as.init_list.item_count = cls->field_count;
    if (cls->field_count > 0u) {
        init_e->as.init_list.items = (wasmicc_cpp_expr **)wasmicc_arena_alloc(
            p->arena, cls->field_count * sizeof(wasmicc_cpp_expr *));
        for (i = 0u; i < cls->field_count; ++i) {
            const char *fn = cls->fields[i].name;
            wasmicc_cpp_sym *os = lookup_sym(p, fn);
            wasmicc_cpp_expr *id_e = alloc_expr(p, WASMICC_CPPEXPR_IDENT, sp);
            id_e->as.ident.sym = os;
            id_e->type = os != NULL ? os->type : cls->fields[i].type;
            if (cls->fields[i].type != NULL && cls->fields[i].type->kind == WASMICC_CPPTYPE_PTR &&
                (os == NULL || os->type == NULL || os->type->kind != WASMICC_CPPTYPE_PTR)) {
                wasmicc_cpp_expr *ae = alloc_expr(p, WASMICC_CPPEXPR_UNARY, sp);
                ae->as.unary.op = WASMICC_CPPUNOP_ADDR;
                ae->as.unary.operand = id_e;
                ae->type = cls->fields[i].type;
                if (os != NULL) os->addr_taken = 1;
                init_e->as.init_list.items[i] = ae;
            } else {
                init_e->as.init_list.items[i] = id_e;
            }
        }
    }
    return init_e;
}

static wasmicc_cpp_expr *parse_primary(cpp_parser *p)
{
    const wasmicc_tok *t = peek(p);

    if (match_punct(p, WASMICC_CPPPUNCT_LBRACKET)) {
        return parse_lambda(p, t->span);
    }

    if (match_kw(p, WASMICC_CPPKW_DYNAMIC_CAST) || match_kw(p, WASMICC_CPPKW_TYPEID)) {
        error_at(p, t->span, "RTTI is not supported (-fno-rtti)", NULL);
        return alloc_expr(p, WASMICC_CPPEXPR_INT_LIT, t->span);
    }
    if (match_kw(p, WASMICC_CPPKW_THROW)) {
        error_at(p, t->span, "C++ exceptions are not supported (-fno-exceptions)", NULL);
        return alloc_expr(p, WASMICC_CPPEXPR_INT_LIT, t->span);
    }
    if (match_kw(p, WASMICC_CPPKW_STATIC_CAST) ||
        match_kw(p, WASMICC_CPPKW_REINTERPRET_CAST) ||
        match_kw(p, WASMICC_CPPKW_CONST_CAST)) {
        const wasmicc_cpp_type *ty;
        wasmicc_cpp_expr *inner;
        wasmicc_cpp_expr *ce = alloc_expr(p, WASMICC_CPPEXPR_CAST, t->span);
        expect_punct(p, WASMICC_CPPPUNCT_LT, "expected '<'", "insert '<'");
        ty = parse_typename(p);
        expect_punct(p, WASMICC_CPPPUNCT_GT, "expected '>'", "insert '>'");
        expect_punct(p, WASMICC_CPPPUNCT_LPAREN, "expected '('", "insert '('");
        inner = parse_expr(p);
        expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
        ce->type = ty;
        ce->as.cast.target_type = ty;
        ce->as.cast.expr = inner;
        return ce;
    }
    if (match_kw(p, WASMICC_CPPKW_TRUE)) {
        wasmicc_cpp_expr *e = alloc_expr(p, WASMICC_CPPEXPR_INT_LIT, t->span);
        e->type = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_BOOL);
        e->as.int_lit.val = 1;
        return e;
    }
    if (match_kw(p, WASMICC_CPPKW_FALSE)) {
        wasmicc_cpp_expr *e = alloc_expr(p, WASMICC_CPPEXPR_INT_LIT, t->span);
        e->type = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_BOOL);
        e->as.int_lit.val = 0;
        return e;
    }
    if (match_kw(p, WASMICC_CPPKW_NULLPTR)) {
        wasmicc_cpp_expr *e = alloc_expr(p, WASMICC_CPPEXPR_NULLPTR, t->span);
        e->type = wasmicc_cpp_type_ptr(p->arena, wasmicc_cpp_type_prim(WASMICC_CPPTYPE_VOID));
        return e;
    }
    if (match_kw(p, WASMICC_CPPKW_THIS)) {
        wasmicc_cpp_expr *e = alloc_expr(p, WASMICC_CPPEXPR_THIS, t->span);
        e->type = wasmicc_cpp_type_ptr(p->arena, p->cur_class);
        return e;
    }
    if (match_kw(p, WASMICC_CPPKW_NEW)) {
        const wasmicc_cpp_type *ty = parse_type_specifiers(p, NULL, NULL, NULL, NULL);
        wasmicc_cpp_expr *ne = alloc_expr(p, WASMICC_CPPEXPR_NEW, t->span);
        wasmicc_cpp_expr *args[16];
        size_t acount = 0u;
        if (match_punct(p, WASMICC_CPPPUNCT_LPAREN)) {
            while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_RPAREN)) {
                if (acount < 16u) args[acount++] = parse_assign(p);
                if (!match_punct(p, WASMICC_CPPPUNCT_COMMA)) break;
            }
            expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
        }
        ne->type = wasmicc_cpp_type_ptr(p->arena, ty);
        ne->as.new_expr.alloc_type = ty;
        if (acount > 0u) {
            ne->as.new_expr.args = (wasmicc_cpp_expr **)wasmicc_arena_alloc(
                p->arena, acount * sizeof(wasmicc_cpp_expr *));
            if (ne->as.new_expr.args != NULL) memcpy(ne->as.new_expr.args, args, acount * sizeof(wasmicc_cpp_expr *));
        }
        ne->as.new_expr.arg_count = acount;
        if (ty != NULL && ty->kind == WASMICC_CPPTYPE_CLASS) {
            ne->as.new_expr.ctor = resolve_method((wasmicc_cpp_type *)ty, NULL, 1, 0, args, acount);
        }
        return ne;
    }
    if (match_kw(p, WASMICC_CPPKW_DELETE)) {
        wasmicc_cpp_expr *de = alloc_expr(p, WASMICC_CPPEXPR_DELETE, t->span);
        wasmicc_cpp_expr *inner = parse_unary(p);
        de->type = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_VOID);
        de->as.del_expr.ptr = inner;
        if (inner != NULL && inner->type != NULL && inner->type->kind == WASMICC_CPPTYPE_PTR) {
            de->as.del_expr.elem_type = inner->type->pointee;
        }
        return de;
    }
    if (t->kind == WASMICC_TOK_INT_LIT) {
        wasmicc_cpp_expr *e = alloc_expr(p, WASMICC_CPPEXPR_INT_LIT, t->span);
        advance(p);
        e->type = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_INT);
        e->as.int_lit.val = (int64_t)strtoll(t->text, NULL, 0);
        return e;
    }
    if (t->kind == WASMICC_TOK_FLOAT_LIT) {
        wasmicc_cpp_expr *e = alloc_expr(p, WASMICC_CPPEXPR_FLOAT_LIT, t->span);
        advance(p);
        e->type = (strchr(t->text, 'f') || strchr(t->text, 'F'))
            ? wasmicc_cpp_type_prim(WASMICC_CPPTYPE_FLOAT)
            : wasmicc_cpp_type_prim(WASMICC_CPPTYPE_DOUBLE);
        e->as.float_lit.val = strtod(t->text, NULL);
        return e;
    }
    if (t->kind == WASMICC_TOK_CHAR_LIT) {
        wasmicc_cpp_expr *e = alloc_expr(p, WASMICC_CPPEXPR_INT_LIT, t->span);
        size_t q = 0u, pos;
        advance(p);
        e->type = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_CHAR);
        while (q < t->text_len && t->text[q] != '\'') q++;
        pos = q + 1u;
        e->as.int_lit.val = pos < t->text_len ? (signed char)cpp_decode_char(t->text, t->text_len - 1u, &pos) : 0;
        return e;
    }
    if (t->kind == WASMICC_TOK_STR_LIT) {
        wasmicc_cpp_expr *e = alloc_expr(p, WASMICC_CPPEXPR_STR_LIT, t->span);
        size_t total = 0u, n = 0u, k;
        uint8_t *buf;
        /* Adjacent literals are joined; the decoded size never exceeds the source size. */
        for (k = p->pos; k < p->count && p->tokens[k].kind == WASMICC_TOK_STR_LIT; ++k) total += p->tokens[k].text_len;
        buf = (uint8_t *)wasmicc_arena_alloc(p->arena, total + 1u);
        e->type = wasmicc_cpp_type_ptr(p->arena, wasmicc_cpp_type_prim(WASMICC_CPPTYPE_CHAR));
        while (peek(p)->kind == WASMICC_TOK_STR_LIT) {
            const wasmicc_tok *st = peek(p);
            size_t q = 0u, pos, end = st->text_len > 0u ? st->text_len - 1u : 0u;
            while (q < st->text_len && st->text[q] != '"') q++;
            pos = q + 1u;
            while (pos < end && buf != NULL) buf[n++] = (uint8_t)cpp_decode_char(st->text, end, &pos);
            advance(p);
        }
        if (buf != NULL) buf[n] = '\0';
        e->as.str_lit.bytes = buf;
        e->as.str_lit.len = n + 1u;
        return e;
    }
    if (match_punct(p, WASMICC_CPPPUNCT_LPAREN)) {
        if (is_type_start(p)) {
            const wasmicc_cpp_type *ty = parse_typename(p);
            expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
            {
                wasmicc_cpp_expr *ce = alloc_expr(p, WASMICC_CPPEXPR_CAST, t->span);
                ce->type = ty;
                ce->as.cast.target_type = ty;
                ce->as.cast.expr = parse_unary(p);
                return ce;
            }
        }
        {
            wasmicc_cpp_expr *e = parse_expr(p);
            expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
            return e;
        }
    }
    if (t->kind == WASMICC_TOK_IDENT ||
        (t->kind == WASMICC_TOK_PUNCT && t->subkind == WASMICC_CPPPUNCT_COLONCOLON)) {
        char ns[256];
        const char *last = NULL;
        wasmicc_cpp_sym *sym = NULL;
        wasmicc_cpp_type *tag_ty = NULL;

        parse_qualified_name(p, ns, sizeof(ns), &last);
        if (last != NULL && strcmp(last, "__builtin_trap") == 0 && match_punct(p, WASMICC_CPPPUNCT_LPAREN)) {
            expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
            {
                wasmicc_cpp_expr *te = alloc_expr(p, WASMICC_CPPEXPR_TRAP, t->span);
                te->type = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_VOID);
                return te;
            }
        }
        if (last != NULL && find_func_tmpl(p, NULL, last, -1) != NULL && at_punct(p, WASMICC_CPPPUNCT_LT)) {
            const wasmicc_tok *etoks[8];
            size_t ecounts[8];
            size_t ec = 0u;
            if (capture_tmpl_args(p, etoks, ecounts, &ec) && match_punct(p, WASMICC_CPPPUNCT_LPAREN)) {
                wasmicc_cpp_expr *args[16];
                size_t ac = 0u;
                wasmicc_cpp_expr *ce = alloc_expr(p, WASMICC_CPPEXPR_CALL, t->span);
                const cpp_tmpl_def *ftmpl;
                wasmicc_cpp_sym *rs;
                while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_RPAREN)) {
                    if (ac < 16u) args[ac++] = parse_assign(p);
                    if (!match_punct(p, WASMICC_CPPPUNCT_COMMA)) break;
                }
                expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
                ftmpl = find_func_tmpl(p, NULL, last, (int)ac);
                rs = instantiate_func_template(p, ftmpl, etoks, ecounts, ec, args, ac);
                ce->as.call.resolved_sym = rs;
                ce->type = (rs != NULL && rs->type != NULL && rs->type->kind == WASMICC_CPPTYPE_FUNC)
                    ? rs->type->ret : wasmicc_cpp_type_prim(WASMICC_CPPTYPE_INT);
                ce->as.call.arg_count = ac;
                if (ac > 0u) {
                    ce->as.call.args = (wasmicc_cpp_expr **)wasmicc_arena_alloc(p->arena, ac * sizeof(wasmicc_cpp_expr *));
                    memcpy(ce->as.call.args, args, ac * sizeof(wasmicc_cpp_expr *));
                }
                return ce;
            }
        }
        if (last != NULL && find_primary_class_tmpl(p, last) != NULL && at_punct(p, WASMICC_CPPPUNCT_LT)) {
            const wasmicc_tok *atoks[8];
            size_t acounts[8];
            size_t ac = 0u;
            if (capture_tmpl_args(p, atoks, acounts, &ac)) {
                wasmicc_cpp_type *ct = instantiate_class_template(p, last, atoks, acounts, ac);
                if (ct != NULL && match_punct(p, WASMICC_CPPPUNCT_COLONCOLON) && peek(p)->kind == WASMICC_TOK_IDENT && ct->tag != NULL) {
                    const char *mname = advance(p)->text;
                    char qn[256];
                    size_t tl = strlen(ct->tag), ml = strlen(mname);
                    if (tl + ml + 3u < sizeof(qn)) {
                        memcpy(qn, ct->tag, tl);
                        qn[tl] = ':'; qn[tl + 1u] = ':';
                        memcpy(qn + tl + 2u, mname, ml + 1u);
                        sym = lookup_sym(p, qn);
                        if (sym != NULL && sym->kind == WASMICC_CPPSYM_ENUM_CONST) {
                            wasmicc_cpp_expr *e = alloc_expr(p, WASMICC_CPPEXPR_INT_LIT, t->span);
                            e->type = sym->type;
                            e->as.int_lit.val = sym->enum_val;
                            return e;
                        }
                    }
                } else if (ct != NULL && at_punct(p, WASMICC_CPPPUNCT_LPAREN)) {
                    wasmicc_cpp_expr *args[16];
                    size_t cac = 0u;
                    wasmicc_cpp_expr *ce = alloc_expr(p, WASMICC_CPPEXPR_CONSTRUCT, t->span);
                    advance(p);
                    while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_RPAREN)) {
                        if (cac < 16u) args[cac++] = parse_assign(p);
                        if (!match_punct(p, WASMICC_CPPPUNCT_COMMA)) break;
                    }
                    expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
                    ce->type = ct;
                    ce->as.construct.cls_type = ct;
                    ce->as.construct.arg_count = cac;
                    if (cac > 0u) {
                        ce->as.construct.args = (wasmicc_cpp_expr **)wasmicc_arena_alloc(p->arena, cac * sizeof(wasmicc_cpp_expr *));
                        memcpy(ce->as.construct.args, args, cac * sizeof(wasmicc_cpp_expr *));
                    }
                    ce->as.construct.ctor = resolve_method(ct, NULL, 1, 0, args, cac);
                    return ce;
                }
            }
        }
        if (ns[0] != '\0') {
            tag_ty = lookup_tag_in_ns(p, ns, NULL);
            if (tag_ty != NULL && tag_ty->kind == WASMICC_CPPTYPE_CLASS) {
                /* Static method call Class::method(...) */
                if (at_punct(p, WASMICC_CPPPUNCT_LPAREN)) {
                    wasmicc_cpp_expr *args[16];
                    size_t ac = 0u;
                    wasmicc_cpp_method *m;
                    advance(p);
                    while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_RPAREN)) {
                        if (ac < 16u) args[ac++] = parse_assign(p);
                        if (!match_punct(p, WASMICC_CPPPUNCT_COMMA)) break;
                    }
                    expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
                    m = resolve_method(tag_ty, last, 0, 0, args, ac);
                    if (m != NULL) {
                        wasmicc_cpp_expr *mc = alloc_expr(p, WASMICC_CPPEXPR_METHOD_CALL, t->span);
                        mc->type = m->func_type != NULL ? m->func_type->ret : wasmicc_cpp_type_prim(WASMICC_CPPTYPE_INT);
                        mc->as.method_call.method = m;
                        mc->as.method_call.arg_count = ac;
                        if (ac > 0u) {
                            mc->as.method_call.args = (wasmicc_cpp_expr **)wasmicc_arena_alloc(
                                p->arena, ac * sizeof(wasmicc_cpp_expr *));
                            if (mc->as.method_call.args != NULL) {
                                memcpy(mc->as.method_call.args, args, ac * sizeof(wasmicc_cpp_expr *));
                            }
                        }
                        return mc;
                    }
                }
            }
            sym = lookup_sym_in_ns(p, last, ns);
            if (sym == NULL) sym = lookup_sym(p, last);
        } else {
            /* Check temporary object construction: TypeName(args...) or ClassTmpl<Args>(args...) */
            wasmicc_cpp_type *ct = lookup_tag(p, last);
            const cpp_tmpl_def *ctmpl = find_primary_class_tmpl(p, last);
            const cpp_tmpl_def *ftmpl = find_func_tmpl(p, NULL, last, -1);
            if (ct == NULL && ctmpl != NULL && at_punct(p, WASMICC_CPPPUNCT_LT)) {
                const wasmicc_tok *atoks[8];
                size_t acounts[8];
                size_t ac = 0u;
                if (capture_tmpl_args(p, atoks, acounts, &ac)) {
                    ct = instantiate_class_template(p, last, atoks, acounts, ac);
                }
            }
            if (ftmpl != NULL && at_punct(p, WASMICC_CPPPUNCT_LT)) {
                const wasmicc_tok *etoks[8];
                size_t ecounts[8];
                size_t ec = 0u;
                if (capture_tmpl_args(p, etoks, ecounts, &ec) && match_punct(p, WASMICC_CPPPUNCT_LPAREN)) {
                    wasmicc_cpp_expr *args[16];
                    size_t ac = 0u;
                    wasmicc_cpp_expr *ce = alloc_expr(p, WASMICC_CPPEXPR_CALL, t->span);
                    wasmicc_cpp_sym *rs;
                    while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_RPAREN)) {
                        if (ac < 16u) args[ac++] = parse_assign(p);
                        if (!match_punct(p, WASMICC_CPPPUNCT_COMMA)) break;
                    }
                    expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
                    rs = instantiate_func_template(p, ftmpl, etoks, ecounts, ec, args, ac);
                    ce->as.call.resolved_sym = rs;
                    ce->type = (rs != NULL && rs->type != NULL && rs->type->kind == WASMICC_CPPTYPE_FUNC)
                        ? rs->type->ret : wasmicc_cpp_type_prim(WASMICC_CPPTYPE_INT);
                    ce->as.call.arg_count = ac;
                    if (ac > 0u) {
                        ce->as.call.args = (wasmicc_cpp_expr **)wasmicc_arena_alloc(p->arena, ac * sizeof(wasmicc_cpp_expr *));
                        memcpy(ce->as.call.args, args, ac * sizeof(wasmicc_cpp_expr *));
                    }
                    return ce;
                }
            }
            if (ct != NULL && ct->kind == WASMICC_CPPTYPE_CLASS && at_punct(p, WASMICC_CPPPUNCT_LPAREN)) {
                wasmicc_cpp_expr *args[16];
                size_t ac = 0u;
                wasmicc_cpp_expr *ce = alloc_expr(p, WASMICC_CPPEXPR_CONSTRUCT, t->span);
                advance(p);
                while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_RPAREN)) {
                    if (ac < 16u) args[ac++] = parse_assign(p);
                    if (!match_punct(p, WASMICC_CPPPUNCT_COMMA)) break;
                }
                expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
                ce->type = ct;
                ce->as.construct.cls_type = ct;
                ce->as.construct.arg_count = ac;
                if (ac > 0u) {
                    ce->as.construct.args = (wasmicc_cpp_expr **)wasmicc_arena_alloc(
                        p->arena, ac * sizeof(wasmicc_cpp_expr *));
                    if (ce->as.construct.args != NULL) {
                        memcpy(ce->as.construct.args, args, ac * sizeof(wasmicc_cpp_expr *));
                    }
                }
                ce->as.construct.ctor = resolve_method(ct, NULL, 1, 0, args, ac);
                return ce;
            }
            /* Inside a class method or lambda, check implicit this->field / outer captures */
            if (p->cur_class != NULL) {
                const wasmicc_cpp_type *owner = NULL;
                const wasmicc_cpp_field *fld = find_field_in_class(p->cur_class, last, &owner);
                if (p->in_lambda) {
                    cpp_scope *sc;
                    for (sc = p->scope; sc != NULL && sc != p->lambda_outer_scope; sc = sc->parent) {
                        cpp_sym_node *n = sc->syms;
                        while (n != NULL) {
                            if (n->sym != NULL && n->sym->name != NULL && strcmp(n->sym->name, last) == 0) {
                                sym = n->sym;
                                break;
                            }
                            n = n->next;
                        }
                        if (sym != NULL) break;
                    }
                } else {
                    sym = lookup_sym(p, last);
                }
                if (sym == NULL && fld != NULL) {
                    wasmicc_cpp_expr *te = alloc_expr(p, WASMICC_CPPEXPR_THIS, t->span);
                    wasmicc_cpp_expr *me = alloc_expr(p, WASMICC_CPPEXPR_MEMBER, t->span);
                    te->type = wasmicc_cpp_type_ptr(p->arena, p->cur_class);
                    me->type = fld->type;
                    me->as.member.base = te;
                    me->as.member.field = fld;
                    me->as.member.owner_class = owner;
                    me->as.member.is_arrow = 1;
                    if (p->in_lambda && fld->type != NULL && fld->type->kind == WASMICC_CPPTYPE_PTR) {
                        wasmicc_cpp_sym *os = lookup_sym_from_scope(p->lambda_outer_scope, last);
                        if (os != NULL && os->type != NULL && os->type->kind != WASMICC_CPPTYPE_PTR) {
                            wasmicc_cpp_expr *de = alloc_expr(p, WASMICC_CPPEXPR_UNARY, t->span);
                            de->as.unary.op = WASMICC_CPPUNOP_DEREF;
                            de->as.unary.operand = me;
                            de->type = fld->type->pointee;
                            return de;
                        }
                    }
                    return me;
                }
                if (sym == NULL && p->in_lambda && p->lambda_default_cap != 0 && p->lambda_outer_scope != NULL) {
                    wasmicc_cpp_sym *os = lookup_sym_from_scope(p->lambda_outer_scope, last);
                    if (os != NULL && (os->kind == WASMICC_CPPSYM_LOCAL || os->kind == WASMICC_CPPSYM_PARAM)) {
                        const wasmicc_cpp_type *ct = os->type;
                        int by_ref = (p->lambda_default_cap == 2);
                        const wasmicc_cpp_field *cf;
                        if (by_ref) {
                            os->addr_taken = 1;
                            ct = wasmicc_cpp_type_ptr(p->arena, wasmicc_cpp_type_strip_ref(ct));
                        }
                        cf = add_lambda_cap_field(p, p->lambda_cls, last, ct);
                        if (cf != NULL) {
                            wasmicc_cpp_expr *te = alloc_expr(p, WASMICC_CPPEXPR_THIS, t->span);
                            wasmicc_cpp_expr *me = alloc_expr(p, WASMICC_CPPEXPR_MEMBER, t->span);
                            te->type = wasmicc_cpp_type_ptr(p->arena, p->cur_class);
                            me->type = cf->type;
                            me->as.member.base = te;
                            me->as.member.field = cf;
                            me->as.member.owner_class = p->cur_class;
                            me->as.member.is_arrow = 1;
                            if (by_ref) {
                                wasmicc_cpp_expr *de = alloc_expr(p, WASMICC_CPPEXPR_UNARY, t->span);
                                de->as.unary.op = WASMICC_CPPUNOP_DEREF;
                                de->as.unary.operand = me;
                                de->type = wasmicc_cpp_type_strip_ref(os->type);
                                return de;
                            }
                            return me;
                        }
                    }
                }
            }
            if (sym == NULL) sym = lookup_sym(p, last);
        }

        if (sym != NULL && sym->kind == WASMICC_CPPSYM_ENUM_CONST) {
            wasmicc_cpp_expr *e = alloc_expr(p, WASMICC_CPPEXPR_INT_LIT, t->span);
            e->type = sym->type;
            e->as.int_lit.val = sym->enum_val;
            return e;
        }
        {
            wasmicc_cpp_expr *e = alloc_expr(p, WASMICC_CPPEXPR_IDENT, t->span);
            if (sym == NULL) {
                sym = (wasmicc_cpp_sym *)wasmicc_arena_calloc(p->arena, 1u, sizeof(wasmicc_cpp_sym));
                if (sym != NULL) {
                    sym->name = last;
                    sym->mangled_name = last;
                    sym->ns_prefix = ns[0] != '\0' ? wasmicc_arena_strndup(p->arena, ns, strlen(ns)) : "";
                    sym->kind = WASMICC_CPPSYM_FUNC;
                }
            }
            e->as.ident.sym = sym;
            e->type = sym != NULL ? sym->type : wasmicc_cpp_type_prim(WASMICC_CPPTYPE_INT);
            return e;
        }
    }

    error_at(p, t->span, "expected expression", NULL);
    return alloc_expr(p, WASMICC_CPPEXPR_INT_LIT, t->span);
}

static void mark_ref_arg_addr_taken(const wasmicc_cpp_type *func_ty, wasmicc_cpp_expr **args, size_t ac)
{
    size_t i;
    if (func_ty == NULL || func_ty->kind != WASMICC_CPPTYPE_FUNC) return;
    for (i = 0u; i < ac && i < func_ty->param_count; i++) {
        if (wasmicc_cpp_type_is_ref(func_ty->params[i]) &&
            args[i] != NULL && args[i]->kind == WASMICC_CPPEXPR_IDENT &&
            args[i]->as.ident.sym != NULL) {
            args[i]->as.ident.sym->addr_taken = 1;
        }
    }
}

static wasmicc_cpp_expr *parse_postfix(cpp_parser *p)
{
    wasmicc_cpp_expr *e = parse_primary(p);
    for (;;) {
        const wasmicc_tok *t = peek(p);
        if (match_punct(p, WASMICC_CPPPUNCT_LPAREN)) {
            wasmicc_cpp_expr *args[16];
            size_t ac = 0u;
            wasmicc_cpp_expr *ce = alloc_expr(p, WASMICC_CPPEXPR_CALL, t->span);
            while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_RPAREN)) {
                if (ac < 16u) args[ac++] = parse_assign(p);
                if (!match_punct(p, WASMICC_CPPPUNCT_COMMA)) break;
            }
            expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
            if (e != NULL && e->type != NULL) {
                const wasmicc_cpp_type *ct = wasmicc_cpp_type_strip_ref(e->type);
                if (ct != NULL && ct->kind == WASMICC_CPPTYPE_CLASS) {
                    wasmicc_cpp_method *opm = resolve_method((wasmicc_cpp_type *)ct, "operator()", 0, ct->is_const, args, ac);
                    if (opm != NULL) {
                        wasmicc_cpp_expr *mc = alloc_expr(p, WASMICC_CPPEXPR_METHOD_CALL, t->span);
                        mc->type = opm->func_type != NULL ? opm->func_type->ret : wasmicc_cpp_type_prim(WASMICC_CPPTYPE_INT);
                        mc->as.method_call.obj = e;
                        mc->as.method_call.method = opm;
                        mc->as.method_call.arg_count = ac;
                        mark_ref_arg_addr_taken(opm->func_type, args, ac);
                        if (ac > 0u) {
                            mc->as.method_call.args = (wasmicc_cpp_expr **)wasmicc_arena_alloc(
                                p->arena, ac * sizeof(wasmicc_cpp_expr *));
                            if (mc->as.method_call.args != NULL) memcpy(mc->as.method_call.args, args, ac * sizeof(wasmicc_cpp_expr *));
                        }
                        e = mc;
                        continue;
                    }
                }
            }
            if (e != NULL && e->kind == WASMICC_CPPEXPR_IDENT && e->as.ident.sym != NULL) {
                wasmicc_cpp_sym *rs = NULL;
                if (p->cur_class != NULL &&
                    (e->as.ident.sym->ns_prefix == NULL || e->as.ident.sym->ns_prefix[0] == '\0')) {
                    wasmicc_cpp_method *cm = resolve_method(
                        p->cur_class, e->as.ident.sym->name, 0, p->cur_method_is_const, args, ac);
                    if (cm != NULL) {
                        wasmicc_cpp_expr *te = alloc_expr(p, WASMICC_CPPEXPR_THIS, t->span);
                        wasmicc_cpp_expr *mc = alloc_expr(p, WASMICC_CPPEXPR_METHOD_CALL, t->span);
                        te->type = wasmicc_cpp_type_ptr(p->arena, p->cur_class);
                        mc->type = cm->func_type != NULL ? cm->func_type->ret : wasmicc_cpp_type_prim(WASMICC_CPPTYPE_INT);
                        mc->as.method_call.obj = te;
                        mc->as.method_call.is_arrow = 1;
                        mc->as.method_call.method = cm;
                        mc->as.method_call.arg_count = ac;
                        mark_ref_arg_addr_taken(cm->func_type, args, ac);
                        if (ac > 0u) {
                            mc->as.method_call.args = (wasmicc_cpp_expr **)wasmicc_arena_alloc(
                                p->arena, ac * sizeof(wasmicc_cpp_expr *));
                            if (mc->as.method_call.args != NULL) memcpy(mc->as.method_call.args, args, ac * sizeof(wasmicc_cpp_expr *));
                        }
                        e = mc;
                        continue;
                    }
                }
                rs = resolve_overload(
                    p, e->as.ident.sym->name, e->as.ident.sym->ns_prefix, args, ac);
                if (rs == NULL) {
                    const cpp_tmpl_def *ft = find_func_tmpl(p, NULL, e->as.ident.sym->name, (int)ac);
                    if (ft != NULL) {
                        rs = instantiate_func_template(p, ft, NULL, NULL, 0u, args, ac);
                    }
                }
                if (rs != NULL) {
                    ce->as.call.resolved_sym = rs;
                    ce->type = rs->type != NULL && rs->type->kind == WASMICC_CPPTYPE_FUNC
                        ? rs->type->ret : wasmicc_cpp_type_prim(WASMICC_CPPTYPE_INT);
                    mark_ref_arg_addr_taken(rs->type, args, ac);
                } else {
                    ce->as.call.resolved_sym = e->as.ident.sym;
                    ce->type = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_INT);
                }
            }
            ce->as.call.callee = e;
            ce->as.call.arg_count = ac;
            if (ac > 0u) {
                ce->as.call.args = (wasmicc_cpp_expr **)wasmicc_arena_alloc(
                    p->arena, ac * sizeof(wasmicc_cpp_expr *));
                if (ce->as.call.args != NULL) memcpy(ce->as.call.args, args, ac * sizeof(wasmicc_cpp_expr *));
            }
            e = ce;
            continue;
        }
        if (match_punct(p, WASMICC_CPPPUNCT_LBRACKET)) {
            wasmicc_cpp_expr *idx = parse_expr(p);
            const wasmicc_cpp_type *bt = wasmicc_cpp_type_strip_ref(e->type);
            expect_punct(p, WASMICC_CPPPUNCT_RBRACKET, "expected ']'", "insert ']'");
            if (bt != NULL && bt->kind == WASMICC_CPPTYPE_CLASS) {
                wasmicc_cpp_expr *args[1];
                wasmicc_cpp_method *opm;
                args[0] = idx;
                opm = resolve_method((wasmicc_cpp_type *)bt, "operator[]", 0, bt->is_const, args, 1u);
                if (opm != NULL) {
                    wasmicc_cpp_expr *mc = alloc_expr(p, WASMICC_CPPEXPR_METHOD_CALL, t->span);
                    mc->type = opm->func_type != NULL ? opm->func_type->ret : wasmicc_cpp_type_prim(WASMICC_CPPTYPE_INT);
                    mc->as.method_call.obj = e;
                    mc->as.method_call.method = opm;
                    mc->as.method_call.arg_count = 1u;
                    mc->as.method_call.args = (wasmicc_cpp_expr **)wasmicc_arena_alloc(p->arena, sizeof(wasmicc_cpp_expr *));
                    mc->as.method_call.args[0] = idx;
                    e = mc;
                    continue;
                }
            }
            {
                wasmicc_cpp_expr *ie = alloc_expr(p, WASMICC_CPPEXPR_INDEX, t->span);
                ie->as.index_op.base = e;
                ie->as.index_op.index = idx;
                if (bt != NULL && (bt->kind == WASMICC_CPPTYPE_PTR || bt->kind == WASMICC_CPPTYPE_ARRAY)) {
                    ie->type = bt->kind == WASMICC_CPPTYPE_PTR ? bt->pointee : bt->elem;
                } else {
                    ie->type = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_INT);
                }
                e = ie;
                continue;
            }
        }
        if (match_punct(p, WASMICC_CPPPUNCT_DOT) || match_punct(p, WASMICC_CPPPUNCT_ARROW)) {
            int is_arrow = (t->subkind == WASMICC_CPPPUNCT_ARROW);
            const wasmicc_cpp_type *rec = wasmicc_cpp_type_strip_ref(e->type);
            int rec_is_const = (rec != NULL) ? rec->is_const : 0;
            const char *mname = NULL;
            if (is_arrow && rec != NULL && rec->kind == WASMICC_CPPTYPE_PTR) {
                rec = rec->pointee;
                if (rec != NULL) rec_is_const = rec->is_const;
            } else if (is_arrow && rec != NULL && rec->kind == WASMICC_CPPTYPE_CLASS) {
                wasmicc_cpp_method *op_arrow = resolve_method((wasmicc_cpp_type *)rec, "operator->", 0, rec_is_const, NULL, 0u);
                if (op_arrow != NULL) {
                    wasmicc_cpp_expr *mc = alloc_expr(p, WASMICC_CPPEXPR_METHOD_CALL, t->span);
                    mc->type = op_arrow->func_type != NULL ? op_arrow->func_type->ret : rec;
                    mc->as.method_call.obj = e;
                    mc->as.method_call.method = op_arrow;
                    e = mc;
                    rec = wasmicc_cpp_type_strip_ref(e->type);
                    if (rec != NULL && rec->kind == WASMICC_CPPTYPE_PTR) {
                        rec = rec->pointee;
                        if (rec != NULL) rec_is_const = rec->is_const;
                    }
                }
            }
            if (rec != NULL && rec->kind == WASMICC_CPPTYPE_CLASS && rec->tag != NULL) {
                const wasmicc_cpp_type *canon = lookup_tag(p, rec->tag);
                if (canon != NULL) rec = canon;
            }
            if (match_punct(p, WASMICC_CPPPUNCT_TILDE)) {
                while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_LPAREN)) advance(p);
                expect_punct(p, WASMICC_CPPPUNCT_LPAREN, "expected '('", "insert '('");
                expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
                if (rec != NULL && rec->kind == WASMICC_CPPTYPE_CLASS) {
                    size_t mi;
                    for (mi = 0u; mi < rec->method_count; ++mi) {
                        if (rec->methods[mi].is_dtor) {
                            wasmicc_cpp_expr *mc = alloc_expr(p, WASMICC_CPPEXPR_METHOD_CALL, t->span);
                            mc->type = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_VOID);
                            mc->as.method_call.obj = e;
                            mc->as.method_call.is_arrow = is_arrow;
                            mc->as.method_call.method = &rec->methods[mi];
                            e = mc;
                            break;
                        }
                    }
                } else {
                    wasmicc_cpp_expr *nop = alloc_expr(p, WASMICC_CPPEXPR_INT_LIT, t->span);
                    nop->type = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_VOID);
                    e = nop;
                }
                continue;
            }
            if (peek(p)->kind == WASMICC_TOK_IDENT) {
                mname = advance(p)->text;
            }
            if (mname != NULL && at_punct(p, WASMICC_CPPPUNCT_LPAREN)) {
                wasmicc_cpp_expr *args[16];
                size_t ac = 0u;
                wasmicc_cpp_method *m;
                advance(p);
                while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_RPAREN)) {
                    if (ac < 16u) args[ac++] = parse_assign(p);
                    if (!match_punct(p, WASMICC_CPPPUNCT_COMMA)) break;
                }
                expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
                m = (rec != NULL && rec->kind == WASMICC_CPPTYPE_CLASS)
                    ? resolve_method((wasmicc_cpp_type *)rec, mname, 0, rec_is_const, args, ac)
                    : NULL;
                if (m != NULL) {
                    check_access(p, rec, m->access, t->span);
                    {
                        wasmicc_cpp_expr *mc = alloc_expr(p, WASMICC_CPPEXPR_METHOD_CALL, t->span);
                        mc->type = m->func_type != NULL ? m->func_type->ret : wasmicc_cpp_type_prim(WASMICC_CPPTYPE_INT);
                        mc->as.method_call.obj = e;
                        mc->as.method_call.is_arrow = is_arrow;
                        mc->as.method_call.method = m;
                        mc->as.method_call.vtable_slot = m->vtable_slot;
                        mc->as.method_call.is_virtual_dispatch = (is_arrow || wasmicc_cpp_type_is_ref(e->type)) && m->is_virtual;
                        mc->as.method_call.arg_count = ac;
                        mark_ref_arg_addr_taken(m->func_type, args, ac);
                        if (ac > 0u) {
                            mc->as.method_call.args = (wasmicc_cpp_expr **)wasmicc_arena_alloc(
                                p->arena, ac * sizeof(wasmicc_cpp_expr *));
                            if (mc->as.method_call.args != NULL) {
                                memcpy(mc->as.method_call.args, args, ac * sizeof(wasmicc_cpp_expr *));
                            }
                        }
                        e = mc;
                        continue;
                    }
                }
            }
            if (mname != NULL && rec != NULL && rec->kind == WASMICC_CPPTYPE_CLASS) {
                const wasmicc_cpp_type *owner = NULL;
                const wasmicc_cpp_field *fld = find_field_in_class(rec, mname, &owner);
                wasmicc_cpp_expr *me = alloc_expr(p, WASMICC_CPPEXPR_MEMBER, t->span);
                if (fld != NULL) check_access(p, owner, fld->access, t->span);
                me->as.member.base = e;
                me->as.member.field = fld;
                me->as.member.owner_class = owner;
                me->as.member.is_arrow = is_arrow;
                me->type = fld != NULL ? fld->type : wasmicc_cpp_type_prim(WASMICC_CPPTYPE_INT);
                e = me;
                continue;
            }
            continue;
        }
        if (match_punct(p, WASMICC_CPPPUNCT_INC) || match_punct(p, WASMICC_CPPPUNCT_DEC)) {
            wasmicc_cpp_expr *ue = alloc_expr(p, WASMICC_CPPEXPR_UNARY, t->span);
            ue->as.unary.op = (t->subkind == WASMICC_CPPPUNCT_INC)
                ? WASMICC_CPPUNOP_POST_INC : WASMICC_CPPUNOP_POST_DEC;
            ue->as.unary.operand = e;
            ue->type = wasmicc_cpp_type_strip_ref(e->type);
            e = ue;
            continue;
        }
        break;
    }
    return e;
}

static wasmicc_cpp_expr *parse_unary(cpp_parser *p)
{
    const wasmicc_tok *t = peek(p);
    if (match_kw(p, WASMICC_CPPKW_SIZEOF)) {
        wasmicc_cpp_expr *se = alloc_expr(p, WASMICC_CPPEXPR_SIZEOF, t->span);
        const wasmicc_cpp_type *ty = NULL;
        if (match_punct(p, WASMICC_CPPPUNCT_LPAREN)) {
            if (is_type_start(p)) {
                ty = parse_typename(p);
            } else {
                wasmicc_cpp_expr *sub = parse_expr(p);
                ty = sub != NULL ? sub->type : NULL;
            }
            expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
        } else {
            wasmicc_cpp_expr *sub = parse_unary(p);
            ty = sub != NULL ? sub->type : NULL;
        }
        ty = wasmicc_cpp_type_strip_ref(ty);
        se->type = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_ULONG);
        se->as.sizeof_expr.size_val = (ty != NULL && ty->size > 0u) ? ty->size : 4u;
        return se;
    }
    if (match_punct(p, WASMICC_CPPPUNCT_MINUS) || match_punct(p, WASMICC_CPPPUNCT_PLUS) ||
        match_punct(p, WASMICC_CPPPUNCT_TILDE) || match_punct(p, WASMICC_CPPPUNCT_BANG) ||
        match_punct(p, WASMICC_CPPPUNCT_AMP) || match_punct(p, WASMICC_CPPPUNCT_STAR) ||
        match_punct(p, WASMICC_CPPPUNCT_INC) || match_punct(p, WASMICC_CPPPUNCT_DEC)) {
        wasmicc_cpp_expr *ue = alloc_expr(p, WASMICC_CPPEXPR_UNARY, t->span);
        wasmicc_cpp_expr *opnd = parse_unary(p);
        ue->as.unary.operand = opnd;
        switch (t->subkind) {
        case WASMICC_CPPPUNCT_MINUS: ue->as.unary.op = WASMICC_CPPUNOP_NEG; ue->type = wasmicc_cpp_type_strip_ref(opnd->type); break;
        case WASMICC_CPPPUNCT_PLUS:  ue->as.unary.op = WASMICC_CPPUNOP_PLUS; ue->type = wasmicc_cpp_type_strip_ref(opnd->type); break;
        case WASMICC_CPPPUNCT_TILDE: ue->as.unary.op = WASMICC_CPPUNOP_BITNOT; ue->type = wasmicc_cpp_type_strip_ref(opnd->type); break;
        case WASMICC_CPPPUNCT_BANG: {
            const wasmicc_cpp_type *bt = wasmicc_cpp_type_strip_ref(opnd->type);
            if (bt != NULL && bt->kind == WASMICC_CPPTYPE_CLASS) {
                wasmicc_cpp_method *m_not = resolve_method((wasmicc_cpp_type *)bt, "operator!", 0, bt->is_const, NULL, 0u);
                if (m_not != NULL) {
                    wasmicc_cpp_expr *mc = alloc_expr(p, WASMICC_CPPEXPR_METHOD_CALL, t->span);
                    mc->type = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_BOOL);
                    mc->as.method_call.obj = opnd;
                    mc->as.method_call.method = m_not;
                    return mc;
                }
            }
            ue->as.unary.op = WASMICC_CPPUNOP_LOGNOT;
            ue->type = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_BOOL);
            break;
        }
        case WASMICC_CPPPUNCT_AMP:
            ue->as.unary.op = WASMICC_CPPUNOP_ADDR;
            ue->type = wasmicc_cpp_type_ptr(p->arena, wasmicc_cpp_type_strip_ref(opnd->type));
            if (opnd->kind == WASMICC_CPPEXPR_IDENT && opnd->as.ident.sym != NULL) {
                opnd->as.ident.sym->addr_taken = 1;
            }
            break;
        case WASMICC_CPPPUNCT_STAR: {
            const wasmicc_cpp_type *bt = wasmicc_cpp_type_strip_ref(opnd->type);
            if (bt != NULL && bt->kind == WASMICC_CPPTYPE_CLASS) {
                wasmicc_cpp_method *m_star = resolve_method((wasmicc_cpp_type *)bt, "operator*", 0, bt->is_const, NULL, 0u);
                if (m_star != NULL) {
                    wasmicc_cpp_expr *mc = alloc_expr(p, WASMICC_CPPEXPR_METHOD_CALL, t->span);
                    mc->type = m_star->func_type != NULL ? m_star->func_type->ret : bt;
                    mc->as.method_call.obj = opnd;
                    mc->as.method_call.method = m_star;
                    return mc;
                }
            }
            ue->as.unary.op = WASMICC_CPPUNOP_DEREF;
            ue->type = (bt != NULL && bt->kind == WASMICC_CPPTYPE_PTR) ? bt->pointee : wasmicc_cpp_type_prim(WASMICC_CPPTYPE_INT);
            break;
        }
        case WASMICC_CPPPUNCT_INC:   ue->as.unary.op = WASMICC_CPPUNOP_PRE_INC; ue->type = wasmicc_cpp_type_strip_ref(opnd->type); break;
        case WASMICC_CPPPUNCT_DEC:   ue->as.unary.op = WASMICC_CPPUNOP_PRE_DEC; ue->type = wasmicc_cpp_type_strip_ref(opnd->type); break;
        default: break;
        }
        return ue;
    }
    return parse_postfix(p);
}

static int get_binop_prec(uint16_t punct, wasmicc_cpp_binop *out_op)
{
    switch (punct) {
    case WASMICC_CPPPUNCT_OROR:    *out_op = WASMICC_CPPBIN_LOGOR; return 1;
    case WASMICC_CPPPUNCT_ANDAND:  *out_op = WASMICC_CPPBIN_LOGAND; return 2;
    case WASMICC_CPPPUNCT_PIPE:    *out_op = WASMICC_CPPBIN_BITOR; return 3;
    case WASMICC_CPPPUNCT_CARET:   *out_op = WASMICC_CPPBIN_BITXOR; return 4;
    case WASMICC_CPPPUNCT_AMP:     *out_op = WASMICC_CPPBIN_BITAND; return 5;
    case WASMICC_CPPPUNCT_EQ:      *out_op = WASMICC_CPPBIN_EQ; return 6;
    case WASMICC_CPPPUNCT_NE:      *out_op = WASMICC_CPPBIN_NE; return 6;
    case WASMICC_CPPPUNCT_LT:      *out_op = WASMICC_CPPBIN_LT; return 7;
    case WASMICC_CPPPUNCT_LE:      *out_op = WASMICC_CPPBIN_LE; return 7;
    case WASMICC_CPPPUNCT_GT:      *out_op = WASMICC_CPPBIN_GT; return 7;
    case WASMICC_CPPPUNCT_GE:      *out_op = WASMICC_CPPBIN_GE; return 7;
    case WASMICC_CPPPUNCT_LSHIFT:  *out_op = WASMICC_CPPBIN_SHL; return 8;
    case WASMICC_CPPPUNCT_RSHIFT:  *out_op = WASMICC_CPPBIN_SHR; return 8;
    case WASMICC_CPPPUNCT_PLUS:    *out_op = WASMICC_CPPBIN_ADD; return 9;
    case WASMICC_CPPPUNCT_MINUS:   *out_op = WASMICC_CPPBIN_SUB; return 9;
    case WASMICC_CPPPUNCT_STAR:    *out_op = WASMICC_CPPBIN_MUL; return 10;
    case WASMICC_CPPPUNCT_SLASH:   *out_op = WASMICC_CPPBIN_DIV; return 10;
    case WASMICC_CPPPUNCT_PERCENT: *out_op = WASMICC_CPPBIN_MOD; return 10;
    default: return 0;
    }
}

static const char *binop_to_op_name(wasmicc_cpp_binop op)
{
    switch (op) {
    case WASMICC_CPPBIN_ADD: return "operator+";
    case WASMICC_CPPBIN_SUB: return "operator-";
    case WASMICC_CPPBIN_MUL: return "operator*";
    case WASMICC_CPPBIN_DIV: return "operator/";
    case WASMICC_CPPBIN_EQ:  return "operator==";
    case WASMICC_CPPBIN_NE:  return "operator!=";
    case WASMICC_CPPBIN_LT:  return "operator<";
    case WASMICC_CPPBIN_LE:  return "operator<=";
    case WASMICC_CPPBIN_GT:  return "operator>";
    case WASMICC_CPPBIN_GE:  return "operator>=";
    case WASMICC_CPPBIN_SHL: return "operator<<";
    case WASMICC_CPPBIN_SHR: return "operator>>";
    default: return NULL;
    }
}

static wasmicc_cpp_expr *parse_binop(cpp_parser *p, int min_prec)
{
    wasmicc_cpp_expr *lhs = parse_unary(p);
    for (;;) {
        const wasmicc_tok *t = peek(p);
        wasmicc_cpp_binop op = WASMICC_CPPBIN_ADD;
        int prec;
        if (t->kind != WASMICC_TOK_PUNCT) break;
        prec = get_binop_prec(t->subkind, &op);
        if (prec == 0 || prec < min_prec) break;
        advance(p);
        {
            wasmicc_cpp_expr *rhs = parse_binop(p, prec + 1);
            const wasmicc_cpp_type *lt = wasmicc_cpp_type_strip_ref(lhs->type);
            const char *op_name = binop_to_op_name(op);
            if (lt != NULL && lt->kind == WASMICC_CPPTYPE_CLASS && op_name != NULL) {
                wasmicc_cpp_expr *args[1];
                wasmicc_cpp_method *m;
                args[0] = rhs;
                m = resolve_method((wasmicc_cpp_type *)lt, op_name, 0, lt->is_const, args, 1u);
                if (m != NULL) {
                    wasmicc_cpp_expr *mc = alloc_expr(p, WASMICC_CPPEXPR_METHOD_CALL, t->span);
                    mark_ref_arg_addr_taken(m->func_type, args, 1u);
                    mc->type = m->func_type != NULL ? m->func_type->ret : lt;
                    mc->as.method_call.obj = lhs;
                    mc->as.method_call.method = m;
                    mc->as.method_call.arg_count = 1u;
                    mc->as.method_call.args = (wasmicc_cpp_expr **)wasmicc_arena_alloc(p->arena, sizeof(wasmicc_cpp_expr *));
                    mc->as.method_call.args[0] = rhs;
                    lhs = mc;
                    continue;
                }
            }
            {
                wasmicc_cpp_expr *be = alloc_expr(p, WASMICC_CPPEXPR_BINARY, t->span);
                be->as.binary.op = op;
                be->as.binary.lhs = lhs;
                be->as.binary.rhs = rhs;
                if (op >= WASMICC_CPPBIN_LT && op <= WASMICC_CPPBIN_LOGOR) {
                    be->type = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_BOOL);
                } else if (lt != NULL && lt->kind == WASMICC_CPPTYPE_PTR) {
                    be->type = lt;
                } else {
                    be->type = lt != NULL ? lt : wasmicc_cpp_type_prim(WASMICC_CPPTYPE_INT);
                }
                lhs = be;
            }
        }
    }
    return lhs;
}

static wasmicc_cpp_expr *parse_conditional(cpp_parser *p)
{
    wasmicc_cpp_expr *cond = parse_binop(p, 1);
    if (match_punct(p, WASMICC_CPPPUNCT_QUESTION)) {
        wasmicc_cpp_expr *te = alloc_expr(p, WASMICC_CPPEXPR_TERNARY, cond->span);
        te->as.ternary.cond = cond;
        te->as.ternary.then_e = parse_expr(p);
        expect_punct(p, WASMICC_CPPPUNCT_COLON, "expected ':'", "insert ':'");
        te->as.ternary.else_e = parse_conditional(p);
        te->type = te->as.ternary.then_e != NULL ? te->as.ternary.then_e->type : cond->type;
        return te;
    }
    return cond;
}

static wasmicc_cpp_expr *parse_assign(cpp_parser *p)
{
    wasmicc_cpp_expr *lhs = parse_conditional(p);
    const wasmicc_tok *t = peek(p);
    if (t->kind == WASMICC_TOK_PUNCT &&
        (t->subkind == WASMICC_CPPPUNCT_ASSIGN ||
         t->subkind == WASMICC_CPPPUNCT_ADD_ASSIGN ||
         t->subkind == WASMICC_CPPPUNCT_SUB_ASSIGN ||
         t->subkind == WASMICC_CPPPUNCT_MUL_ASSIGN ||
         t->subkind == WASMICC_CPPPUNCT_DIV_ASSIGN)) {
        wasmicc_cpp_binop op = WASMICC_CPPBIN_ASSIGN;
        if (t->subkind == WASMICC_CPPPUNCT_ADD_ASSIGN) op = WASMICC_CPPBIN_ADD_ASSIGN;
        else if (t->subkind == WASMICC_CPPPUNCT_SUB_ASSIGN) op = WASMICC_CPPBIN_SUB_ASSIGN;
        else if (t->subkind == WASMICC_CPPPUNCT_MUL_ASSIGN) op = WASMICC_CPPBIN_MUL_ASSIGN;
        else if (t->subkind == WASMICC_CPPPUNCT_DIV_ASSIGN) op = WASMICC_CPPBIN_DIV_ASSIGN;
        advance(p);
        {
            wasmicc_cpp_expr *rhs = parse_assign(p);
            const wasmicc_cpp_type *lt = wasmicc_cpp_type_strip_ref(lhs->type);
            if ((op == WASMICC_CPPBIN_ASSIGN || op == WASMICC_CPPBIN_ADD_ASSIGN || op == WASMICC_CPPBIN_SUB_ASSIGN) &&
                lt != NULL && lt->kind == WASMICC_CPPTYPE_CLASS) {
                const char *op_nm = (op == WASMICC_CPPBIN_ADD_ASSIGN) ? "operator+="
                                  : (op == WASMICC_CPPBIN_SUB_ASSIGN) ? "operator-="
                                  : "operator=";
                wasmicc_cpp_expr *args[1];
                wasmicc_cpp_method *m_eq;
                args[0] = rhs;
                m_eq = resolve_method((wasmicc_cpp_type *)lt, op_nm, 0, 0, args, 1u);
                if (m_eq != NULL) {
                    wasmicc_cpp_expr *mc = alloc_expr(p, WASMICC_CPPEXPR_METHOD_CALL, t->span);
                    mc->type = m_eq->func_type != NULL ? m_eq->func_type->ret : lt;
                    mc->as.method_call.obj = lhs;
                    mc->as.method_call.method = m_eq;
                    mc->as.method_call.arg_count = 1u;
                    mc->as.method_call.args = (wasmicc_cpp_expr **)wasmicc_arena_alloc(p->arena, sizeof(wasmicc_cpp_expr *));
                    mc->as.method_call.args[0] = rhs;
                    return mc;
                }
            }
            {
                wasmicc_cpp_expr *be = alloc_expr(p, WASMICC_CPPEXPR_BINARY, t->span);
                be->as.binary.op = op;
                be->as.binary.lhs = lhs;
                be->as.binary.rhs = rhs;
                be->type = lt;
                return be;
            }
        }
    }
    return lhs;
}

static wasmicc_cpp_expr *parse_expr(cpp_parser *p)
{
    wasmicc_cpp_expr *e = parse_assign(p);
    while (match_punct(p, WASMICC_CPPPUNCT_COMMA)) {
        wasmicc_cpp_expr *ce = alloc_expr(p, WASMICC_CPPEXPR_BINARY, e->span);
        ce->as.binary.op = WASMICC_CPPBIN_COMMA;
        ce->as.binary.lhs = e;
        ce->as.binary.rhs = parse_assign(p);
        ce->type = ce->as.binary.rhs->type;
        e = ce;
    }
    return e;
}

static wasmicc_cpp_stmt *parse_local_decl(cpp_parser *p)
{
    int is_static = 0, is_extern = 0, is_typedef = 0;
    const wasmicc_cpp_type *base = parse_type_specifiers(p, &is_static, &is_extern, &is_typedef, NULL);
    wasmicc_cpp_stmt *blk = alloc_stmt(p, WASMICC_CPPSTMT_BLOCK, peek(p)->span);
    wasmicc_cpp_stmt **list = (wasmicc_cpp_stmt **)wasmicc_arena_alloc(p->arena, 16u * sizeof(wasmicc_cpp_stmt *));
    size_t lcount = 0u;
    (void)is_extern;

    for (;;) {
        const char *name = NULL;
        wasmicc_span dspan;
        const wasmicc_cpp_type *ty;
        p->in_local_var_decl = 1;
        ty = parse_declarator(p, base, &name, &dspan, NULL, NULL, NULL);
        p->in_local_var_decl = 0;
        if (is_typedef) {
            if (name != NULL) insert_sym(p, name, name, ty, WASMICC_CPPSYM_TYPEDEF, dspan);
        } else {
            wasmicc_cpp_stmt *st = alloc_stmt(p, WASMICC_CPPSTMT_VAR_DECL, dspan);
            wasmicc_cpp_sym *sym = insert_sym(p, name, name, ty, WASMICC_CPPSYM_LOCAL, dspan);
            if (sym != NULL) sym->is_static = is_static;
            st->as.var_decl.sym = sym;

            if (match_punct(p, WASMICC_CPPPUNCT_ASSIGN)) {
                if (match_punct(p, WASMICC_CPPPUNCT_LBRACE)) {
                    wasmicc_cpp_expr *items[32];
                    size_t ic = 0u;
                    wasmicc_cpp_expr *il = alloc_expr(p, WASMICC_CPPEXPR_INIT_LIST, dspan);
                    while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_RBRACE)) {
                        if (ic < 32u) items[ic++] = parse_assign(p);
                        if (!match_punct(p, WASMICC_CPPPUNCT_COMMA)) break;
                    }
                    expect_punct(p, WASMICC_CPPPUNCT_RBRACE, "expected '}'", "insert '}'");
                    il->type = ty;
                    if (ic > 0u) {
                        il->as.init_list.items = (wasmicc_cpp_expr **)wasmicc_arena_alloc(
                            p->arena, ic * sizeof(wasmicc_cpp_expr *));
                        memcpy(il->as.init_list.items, items, ic * sizeof(wasmicc_cpp_expr *));
                    }
                    il->as.init_list.item_count = ic;
                    st->as.var_decl.init = il;
                } else {
                    st->as.var_decl.init = parse_assign(p);
                    if (wasmicc_cpp_type_is_ref(ty) && st->as.var_decl.init != NULL &&
                        st->as.var_decl.init->kind == WASMICC_CPPEXPR_IDENT &&
                        st->as.var_decl.init->as.ident.sym != NULL) {
                        st->as.var_decl.init->as.ident.sym->addr_taken = 1;
                    }
                    if (ty != NULL && ty->kind == WASMICC_CPPTYPE_AUTO && st->as.var_decl.init != NULL) {
                        sym->type = wasmicc_cpp_type_strip_ref(st->as.var_decl.init->type);
                    }
                    if (ty != NULL && ty->kind == WASMICC_CPPTYPE_CLASS && st->as.var_decl.init != NULL) {
                        wasmicc_cpp_expr *args[1];
                        args[0] = st->as.var_decl.init;
                        st->as.var_decl.ctor = resolve_method((wasmicc_cpp_type *)ty, NULL, 1, 0, args, 1u);
                        if (st->as.var_decl.ctor != NULL) {
                            st->as.var_decl.ctor_args = (wasmicc_cpp_expr **)wasmicc_arena_alloc(p->arena, sizeof(wasmicc_cpp_expr *));
                            st->as.var_decl.ctor_args[0] = args[0];
                            st->as.var_decl.ctor_arg_count = 1u;
                            st->as.var_decl.init = NULL;
                        }
                    }
                }
            } else if (match_punct(p, WASMICC_CPPPUNCT_LPAREN)) {
                wasmicc_cpp_expr *args[16];
                size_t ac = 0u;
                while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_RPAREN)) {
                    if (ac < 16u) args[ac++] = parse_assign(p);
                    if (!match_punct(p, WASMICC_CPPPUNCT_COMMA)) break;
                }
                expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
                if (ty != NULL && ty->kind == WASMICC_CPPTYPE_CLASS) {
                    st->as.var_decl.ctor = resolve_method((wasmicc_cpp_type *)ty, NULL, 1, 0, args, ac);
                    if (ac > 0u) {
                        st->as.var_decl.ctor_args = (wasmicc_cpp_expr **)wasmicc_arena_alloc(
                            p->arena, ac * sizeof(wasmicc_cpp_expr *));
                        memcpy(st->as.var_decl.ctor_args, args, ac * sizeof(wasmicc_cpp_expr *));
                    }
                    st->as.var_decl.ctor_arg_count = ac;
                    if (st->as.var_decl.ctor != NULL) {
                        mark_ref_arg_addr_taken(st->as.var_decl.ctor->func_type, st->as.var_decl.ctor_args, ac);
                    }
                } else if (ac > 0u) {
                    st->as.var_decl.init = args[0];
                }
            } else if (match_punct(p, WASMICC_CPPPUNCT_LBRACE)) {
                wasmicc_cpp_expr *items[32];
                size_t ic = 0u;
                while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_RBRACE)) {
                    if (ic < 32u) items[ic++] = parse_assign(p);
                    if (!match_punct(p, WASMICC_CPPPUNCT_COMMA)) break;
                }
                expect_punct(p, WASMICC_CPPPUNCT_RBRACE, "expected '}'", "insert '}'");
                if (ty != NULL && ty->kind == WASMICC_CPPTYPE_CLASS) {
                    st->as.var_decl.ctor = resolve_method((wasmicc_cpp_type *)ty, NULL, 1, 0, items, ic);
                    if (st->as.var_decl.ctor != NULL) {
                        if (ic > 0u) {
                            st->as.var_decl.ctor_args = (wasmicc_cpp_expr **)wasmicc_arena_alloc(
                                p->arena, ic * sizeof(wasmicc_cpp_expr *));
                            memcpy(st->as.var_decl.ctor_args, items, ic * sizeof(wasmicc_cpp_expr *));
                        }
                        st->as.var_decl.ctor_arg_count = ic;
                    } else {
                        wasmicc_cpp_expr *il = alloc_expr(p, WASMICC_CPPEXPR_INIT_LIST, dspan);
                        il->type = ty;
                        if (ic > 0u) {
                            il->as.init_list.items = (wasmicc_cpp_expr **)wasmicc_arena_alloc(
                                p->arena, ic * sizeof(wasmicc_cpp_expr *));
                            memcpy(il->as.init_list.items, items, ic * sizeof(wasmicc_cpp_expr *));
                        }
                        il->as.init_list.item_count = ic;
                        st->as.var_decl.init = il;
                    }
                } else if (ic > 0u) {
                    st->as.var_decl.init = items[0];
                    if (ty != NULL && ty->kind == WASMICC_CPPTYPE_AUTO && items[0] != NULL) {
                        sym->type = wasmicc_cpp_type_strip_ref(items[0]->type);
                    }
                }
            } else if (ty != NULL && ty->kind == WASMICC_CPPTYPE_CLASS) {
                st->as.var_decl.ctor = resolve_method((wasmicc_cpp_type *)ty, NULL, 1, 0, NULL, 0u);
            }
            if (lcount < 16u && list != NULL) list[lcount++] = st;
        }
        if (!match_punct(p, WASMICC_CPPPUNCT_COMMA)) break;
    }
    expect_punct(p, WASMICC_CPPPUNCT_SEMI, "expected ';'", "insert ';'");
    if (lcount == 1u) return list[0];
    blk->as.block.stmts = list;
    blk->as.block.count = lcount;
    return blk;
}

static wasmicc_cpp_stmt *parse_block(cpp_parser *p, int new_scope)
{
    wasmicc_span sp = peek(p)->span;
    wasmicc_cpp_stmt **stmts = NULL;
    size_t count = 0u, cap = 0u;
    wasmicc_cpp_stmt *blk;

    expect_punct(p, WASMICC_CPPPUNCT_LBRACE, "expected '{'", "insert '{'");
    if (new_scope) push_scope(p);
    while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_RBRACE)) {
        size_t before = p->pos;
        wasmicc_cpp_stmt *s = parse_stmt(p);
        if (p->pos == before && !at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_RBRACE)) advance(p);
        if (count == cap) {
            size_t nc = cap == 0u ? 16u : cap * 2u;
            wasmicc_cpp_stmt **ns = (wasmicc_cpp_stmt **)wasmicc_arena_alloc(
                p->arena, nc * sizeof(wasmicc_cpp_stmt *));
            if (ns == NULL) break;
            if (count > 0u) memcpy(ns, stmts, count * sizeof(wasmicc_cpp_stmt *));
            stmts = ns;
            cap = nc;
        }
        stmts[count++] = s;
    }
    expect_punct(p, WASMICC_CPPPUNCT_RBRACE, "expected '}'", "insert '}'");
    if (new_scope) pop_scope(p);
    blk = alloc_stmt(p, WASMICC_CPPSTMT_BLOCK, sp);
    blk->as.block.stmts = stmts;
    blk->as.block.count = count;
    return blk;
}

static wasmicc_cpp_stmt *parse_stmt(cpp_parser *p)
{
    const wasmicc_tok *t = peek(p);
    if (match_punct(p, WASMICC_CPPPUNCT_SEMI)) return alloc_stmt(p, WASMICC_CPPSTMT_EMPTY, t->span);
    if (at_punct(p, WASMICC_CPPPUNCT_LBRACE)) return parse_block(p, 1);
    if (match_kw(p, WASMICC_CPPKW_TRY)) {
        error_at(p, t->span, "C++ exceptions are not supported (-fno-exceptions)", NULL);
        if (at_punct(p, WASMICC_CPPPUNCT_LBRACE)) skip_balanced_braces(p);
        while (match_kw(p, WASMICC_CPPKW_CATCH)) {
            if (match_punct(p, WASMICC_CPPPUNCT_LPAREN)) {
                while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_RPAREN)) advance(p);
                match_punct(p, WASMICC_CPPPUNCT_RPAREN);
            }
            if (at_punct(p, WASMICC_CPPPUNCT_LBRACE)) skip_balanced_braces(p);
        }
        return alloc_stmt(p, WASMICC_CPPSTMT_EMPTY, t->span);
    }
    if (match_kw(p, WASMICC_CPPKW_IF)) {
        wasmicc_cpp_stmt *s = alloc_stmt(p, WASMICC_CPPSTMT_IF, t->span);
        expect_punct(p, WASMICC_CPPPUNCT_LPAREN, "expected '('", "insert '('");
        s->as.if_stmt.cond = parse_expr(p);
        expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
        s->as.if_stmt.then_b = parse_stmt(p);
        if (match_kw(p, WASMICC_CPPKW_ELSE)) s->as.if_stmt.else_b = parse_stmt(p);
        return s;
    }
    if (match_kw(p, WASMICC_CPPKW_WHILE)) {
        wasmicc_cpp_stmt *s = alloc_stmt(p, WASMICC_CPPSTMT_WHILE, t->span);
        expect_punct(p, WASMICC_CPPPUNCT_LPAREN, "expected '('", "insert '('");
        s->as.while_stmt.cond = parse_expr(p);
        expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
        s->as.while_stmt.body = parse_stmt(p);
        return s;
    }
    if (match_kw(p, WASMICC_CPPKW_DO)) {
        wasmicc_cpp_stmt *s = alloc_stmt(p, WASMICC_CPPSTMT_DO_WHILE, t->span);
        s->as.while_stmt.body = parse_stmt(p);
        if (!match_kw(p, WASMICC_CPPKW_WHILE)) error_at(p, peek(p)->span, "expected 'while'", "insert 'while'");
        expect_punct(p, WASMICC_CPPPUNCT_LPAREN, "expected '('", "insert '('");
        s->as.while_stmt.cond = parse_expr(p);
        expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
        expect_punct(p, WASMICC_CPPPUNCT_SEMI, "expected ';'", "insert ';'");
        return s;
    }
    if (match_kw(p, WASMICC_CPPKW_FOR)) {
        wasmicc_cpp_stmt *s = alloc_stmt(p, WASMICC_CPPSTMT_FOR, t->span);
        push_scope(p);
        expect_punct(p, WASMICC_CPPPUNCT_LPAREN, "expected '('", "insert '('");
        if (!match_punct(p, WASMICC_CPPPUNCT_SEMI)) {
            if (is_type_start(p)) {
                size_t save_pos = p->pos;
                const char *vname = NULL;
                wasmicc_span vspan = t->span;
                const wasmicc_cpp_type *vbase = parse_type_specifiers(p, NULL, NULL, NULL, NULL);
                const wasmicc_cpp_type *vty;
                p->in_local_var_decl = 1;
                vty = parse_declarator(p, vbase, &vname, &vspan, NULL, NULL, NULL);
                p->in_local_var_decl = 0;
                if (match_punct(p, WASMICC_CPPPUNCT_COLON)) {
                    wasmicc_cpp_expr *range_e = parse_assign(p);
                    const wasmicc_cpp_type *rt = wasmicc_cpp_type_strip_ref(range_e->type);
                    wasmicc_cpp_stmt *blk = alloc_stmt(p, WASMICC_CPPSTMT_BLOCK, t->span);
                    wasmicc_cpp_stmt **bstmts = (wasmicc_cpp_stmt **)wasmicc_arena_alloc(p->arena, 4u * sizeof(wasmicc_cpp_stmt *));
                    size_t bcount = 0u;
                    wasmicc_cpp_sym *vsym;
                    wasmicc_cpp_stmt *vdecl;
                    wasmicc_cpp_stmt *user_body;
                    wasmicc_cpp_stmt *loop_blk;
                    wasmicc_cpp_stmt **lbstmts;

                    expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
                    if (rt != NULL && rt->kind == WASMICC_CPPTYPE_ARRAY) {
                        const wasmicc_cpp_type *int_ty = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_INT);
                        wasmicc_cpp_sym *isym = insert_sym(p, "__ridx", "__ridx", int_ty, WASMICC_CPPSYM_LOCAL, vspan);
                        wasmicc_cpp_stmt *idecl = alloc_stmt(p, WASMICC_CPPSTMT_VAR_DECL, vspan);
                        wasmicc_cpp_expr *z = alloc_expr(p, WASMICC_CPPEXPR_INT_LIT, vspan);
                        wasmicc_cpp_expr *iref1 = alloc_expr(p, WASMICC_CPPEXPR_IDENT, vspan);
                        wasmicc_cpp_expr *len_e = alloc_expr(p, WASMICC_CPPEXPR_INT_LIT, vspan);
                        wasmicc_cpp_expr *cond_e = alloc_expr(p, WASMICC_CPPEXPR_BINARY, vspan);
                        wasmicc_cpp_expr *iref2 = alloc_expr(p, WASMICC_CPPEXPR_IDENT, vspan);
                        wasmicc_cpp_expr *post_e = alloc_expr(p, WASMICC_CPPEXPR_UNARY, vspan);
                        wasmicc_cpp_expr *iref3 = alloc_expr(p, WASMICC_CPPEXPR_IDENT, vspan);
                        wasmicc_cpp_expr *idx_e = alloc_expr(p, WASMICC_CPPEXPR_INDEX, vspan);
                        const wasmicc_cpp_type *elem_ty = rt->elem != NULL ? rt->elem : int_ty;
                        if (vty != NULL && vty->kind == WASMICC_CPPTYPE_AUTO) vty = elem_ty;

                        z->type = int_ty; z->as.int_lit.val = 0;
                        idecl->as.var_decl.sym = isym; idecl->as.var_decl.init = z;
                        s->as.for_stmt.init = idecl;

                        iref1->type = int_ty; iref1->as.ident.sym = isym;
                        len_e->type = int_ty; len_e->as.int_lit.val = (int64_t)rt->array_len;
                        cond_e->type = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_BOOL);
                        cond_e->as.binary.op = WASMICC_CPPBIN_LT;
                        cond_e->as.binary.lhs = iref1; cond_e->as.binary.rhs = len_e;
                        s->as.for_stmt.cond = cond_e;

                        iref2->type = int_ty; iref2->as.ident.sym = isym;
                        post_e->type = int_ty; post_e->as.unary.op = WASMICC_CPPUNOP_PRE_INC;
                        post_e->as.unary.operand = iref2;
                        s->as.for_stmt.post = post_e;

                        iref3->type = int_ty; iref3->as.ident.sym = isym;
                        idx_e->type = elem_ty;
                        idx_e->as.index_op.base = range_e;
                        idx_e->as.index_op.index = iref3;

                        vsym = insert_sym(p, vname, vname, vty, WASMICC_CPPSYM_LOCAL, vspan);
                        vdecl = alloc_stmt(p, WASMICC_CPPSTMT_VAR_DECL, vspan);
                        vdecl->as.var_decl.sym = vsym;
                        vdecl->as.var_decl.init = idx_e;
                    } else {
                        /* Class range with .begin() / .end() */
                        wasmicc_cpp_method *mb = (rt != NULL && rt->kind == WASMICC_CPPTYPE_CLASS)
                            ? resolve_method((wasmicc_cpp_type *)rt, "begin", 0, rt->is_const, NULL, 0u) : NULL;
                        wasmicc_cpp_method *me = (rt != NULL && rt->kind == WASMICC_CPPTYPE_CLASS)
                            ? resolve_method((wasmicc_cpp_type *)rt, "end", 0, rt->is_const, NULL, 0u) : NULL;
                        const wasmicc_cpp_type *it_ty = (mb != NULL && mb->func_type != NULL)
                            ? mb->func_type->ret : wasmicc_cpp_type_ptr(p->arena, wasmicc_cpp_type_prim(WASMICC_CPPTYPE_INT));
                        wasmicc_cpp_sym *itsym = insert_sym(p, "__rit", "__rit", it_ty, WASMICC_CPPSYM_LOCAL, vspan);
                        wasmicc_cpp_sym *endsym = insert_sym(p, "__rend", "__rend", it_ty, WASMICC_CPPSYM_LOCAL, vspan);
                        wasmicc_cpp_stmt *itdecl = alloc_stmt(p, WASMICC_CPPSTMT_VAR_DECL, vspan);
                        wasmicc_cpp_stmt *enddecl = alloc_stmt(p, WASMICC_CPPSTMT_VAR_DECL, vspan);
                        wasmicc_cpp_expr *bcall = alloc_expr(p, WASMICC_CPPEXPR_METHOD_CALL, vspan);
                        wasmicc_cpp_expr *ecall = alloc_expr(p, WASMICC_CPPEXPR_METHOD_CALL, vspan);
                        wasmicc_cpp_expr *it1 = alloc_expr(p, WASMICC_CPPEXPR_IDENT, vspan);
                        wasmicc_cpp_expr *end1 = alloc_expr(p, WASMICC_CPPEXPR_IDENT, vspan);
                        wasmicc_cpp_expr *cond_e = alloc_expr(p, WASMICC_CPPEXPR_BINARY, vspan);
                        wasmicc_cpp_expr *it2 = alloc_expr(p, WASMICC_CPPEXPR_IDENT, vspan);
                        wasmicc_cpp_expr *post_e = alloc_expr(p, WASMICC_CPPEXPR_UNARY, vspan);
                        wasmicc_cpp_expr *it3 = alloc_expr(p, WASMICC_CPPEXPR_IDENT, vspan);
                        wasmicc_cpp_expr *deref_e = alloc_expr(p, WASMICC_CPPEXPR_UNARY, vspan);
                        const wasmicc_cpp_type *elem_ty = (it_ty != NULL && it_ty->kind == WASMICC_CPPTYPE_PTR)
                            ? it_ty->pointee : wasmicc_cpp_type_prim(WASMICC_CPPTYPE_INT);
                        if (vty != NULL && vty->kind == WASMICC_CPPTYPE_AUTO) vty = elem_ty;

                        bcall->type = it_ty; bcall->as.method_call.obj = range_e; bcall->as.method_call.method = mb;
                        ecall->type = it_ty; ecall->as.method_call.obj = range_e; ecall->as.method_call.method = me;
                        itdecl->as.var_decl.sym = itsym; itdecl->as.var_decl.init = bcall;
                        enddecl->as.var_decl.sym = endsym; enddecl->as.var_decl.init = ecall;
                        bstmts[bcount++] = enddecl;
                        s->as.for_stmt.init = itdecl;

                        it1->type = it_ty; it1->as.ident.sym = itsym;
                        end1->type = it_ty; end1->as.ident.sym = endsym;
                        cond_e->type = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_BOOL);
                        cond_e->as.binary.op = WASMICC_CPPBIN_NE;
                        cond_e->as.binary.lhs = it1; cond_e->as.binary.rhs = end1;
                        s->as.for_stmt.cond = cond_e;

                        it2->type = it_ty; it2->as.ident.sym = itsym;
                        post_e->type = it_ty; post_e->as.unary.op = WASMICC_CPPUNOP_PRE_INC;
                        post_e->as.unary.operand = it2;
                        s->as.for_stmt.post = post_e;

                        it3->type = it_ty; it3->as.ident.sym = itsym;
                        deref_e->type = elem_ty; deref_e->as.unary.op = WASMICC_CPPUNOP_DEREF;
                        deref_e->as.unary.operand = it3;

                        vsym = insert_sym(p, vname, vname, vty, WASMICC_CPPSYM_LOCAL, vspan);
                        vdecl = alloc_stmt(p, WASMICC_CPPSTMT_VAR_DECL, vspan);
                        vdecl->as.var_decl.sym = vsym;
                        vdecl->as.var_decl.init = deref_e;
                    }

                    user_body = parse_stmt(p);
                    loop_blk = alloc_stmt(p, WASMICC_CPPSTMT_BLOCK, vspan);
                    lbstmts = (wasmicc_cpp_stmt **)wasmicc_arena_alloc(p->arena, 2u * sizeof(wasmicc_cpp_stmt *));
                    lbstmts[0] = vdecl;
                    lbstmts[1] = user_body;
                    loop_blk->as.block.stmts = lbstmts;
                    loop_blk->as.block.count = 2u;
                    s->as.for_stmt.body = loop_blk;
                    bstmts[bcount++] = s;
                    blk->as.block.stmts = bstmts;
                    blk->as.block.count = bcount;
                    pop_scope(p);
                    return blk;
                }
                p->pos = save_pos;
                s->as.for_stmt.init = parse_local_decl(p);
            } else {
                wasmicc_cpp_stmt *es = alloc_stmt(p, WASMICC_CPPSTMT_EXPR, peek(p)->span);
                es->as.expr_stmt.expr = parse_expr(p);
                expect_punct(p, WASMICC_CPPPUNCT_SEMI, "expected ';'", "insert ';'");
                s->as.for_stmt.init = es;
            }
        }
        if (!at_punct(p, WASMICC_CPPPUNCT_SEMI)) s->as.for_stmt.cond = parse_expr(p);
        expect_punct(p, WASMICC_CPPPUNCT_SEMI, "expected ';'", "insert ';'");
        if (!at_punct(p, WASMICC_CPPPUNCT_RPAREN)) s->as.for_stmt.post = parse_expr(p);
        expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
        s->as.for_stmt.body = parse_stmt(p);
        pop_scope(p);
        return s;
    }
    if (match_kw(p, WASMICC_CPPKW_BREAK)) {
        expect_punct(p, WASMICC_CPPPUNCT_SEMI, "expected ';'", "insert ';'");
        return alloc_stmt(p, WASMICC_CPPSTMT_BREAK, t->span);
    }
    if (match_kw(p, WASMICC_CPPKW_CONTINUE)) {
        expect_punct(p, WASMICC_CPPPUNCT_SEMI, "expected ';'", "insert ';'");
        return alloc_stmt(p, WASMICC_CPPSTMT_CONTINUE, t->span);
    }
    if (match_kw(p, WASMICC_CPPKW_RETURN)) {
        wasmicc_cpp_stmt *s = alloc_stmt(p, WASMICC_CPPSTMT_RETURN, t->span);
        if (!at_punct(p, WASMICC_CPPPUNCT_SEMI)) s->as.ret_stmt.expr = parse_expr(p);
        expect_punct(p, WASMICC_CPPPUNCT_SEMI, "expected ';'", "insert ';'");
        return s;
    }
    if (is_type_start(p)) return parse_local_decl(p);
    {
        wasmicc_cpp_stmt *s = alloc_stmt(p, WASMICC_CPPSTMT_EXPR, t->span);
        s->as.expr_stmt.expr = parse_expr(p);
        expect_punct(p, WASMICC_CPPPUNCT_SEMI, "expected ';'", "insert ';'");
        return s;
    }
}

static void parse_pending_method_bodies(cpp_parser *p)
{
    size_t i;
    const wasmicc_tok *saved_toks = p->tokens;
    size_t saved_count = p->count;
    size_t saved_pos = p->pos;
    int saved_gt = p->pending_gt;
    for (i = 0u; i < p->pending_count; ++i) {
        cpp_pending_method *pm = &p->pending_methods[i];
        wasmicc_cpp_decl *d = (wasmicc_cpp_decl *)wasmicc_arena_calloc(p->arena, 1u, sizeof(wasmicc_cpp_decl));
        size_t k;
        wasmicc_cpp_mem_init minits[32];
        size_t mcount = 0u;

        if (pm->body_tokens != NULL && pm->body_tok_count > 0u) {
            p->tokens = pm->body_tokens;
            p->count = pm->body_tok_count;
            p->pending_gt = 0;
        }

        d->kind = WASMICC_CPPDECL_FUNC;
        d->sym = pm->method->sym;
        d->cls_type = pm->cls;
        d->method_desc = pm->method;
        d->params = pm->params;
        d->param_count = pm->param_count;
        d->span = pm->method->sym != NULL ? pm->method->sym->span : peek(p)->span;

        p->cur_class = pm->cls;
        p->cur_method_is_const = pm->method->is_const;
        push_scope(p);
        for (k = 0u; k < pm->param_count; ++k) {
            if (pm->params[k] != NULL && pm->params[k]->name != NULL) {
                pm->params[k] = insert_sym(
                    p, pm->params[k]->name, pm->params[k]->name,
                    pm->params[k]->type, WASMICC_CPPSYM_PARAM, pm->params[k]->span);
            }
        }

        if (pm->has_mem_inits) {
            p->pos = pm->mem_init_pos;
            if (match_punct(p, WASMICC_CPPPUNCT_COLON)) {
                while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_LBRACE)) {
                    const char *iname = peek(p)->kind == WASMICC_TOK_IDENT ? advance(p)->text : NULL;
                    wasmicc_cpp_expr *args[8];
                    size_t ac = 0u;
                    if (match_punct(p, WASMICC_CPPPUNCT_LPAREN)) {
                        while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_RPAREN)) {
                            if (ac < 8u) args[ac++] = parse_assign(p);
                            if (!match_punct(p, WASMICC_CPPPUNCT_COMMA)) break;
                        }
                        expect_punct(p, WASMICC_CPPPUNCT_RPAREN, "expected ')'", "insert ')'");
                    }
                    if (iname != NULL && mcount < 32u) {
                        const wasmicc_cpp_type *owner = NULL;
                        const wasmicc_cpp_field *fld = find_field_in_class(pm->cls, iname, &owner);
                        memset(&minits[mcount], 0, sizeof(wasmicc_cpp_mem_init));
                        if (fld != NULL) {
                            minits[mcount].field = fld;
                        } else if (pm->cls->base_class != NULL && pm->cls->base_class->tag != NULL &&
                                   strcmp(pm->cls->base_class->tag, iname) == 0) {
                            minits[mcount].base_class = pm->cls->base_class;
                            minits[mcount].base_ctor = resolve_method(pm->cls->base_class, NULL, 1, 0, args, ac);
                        }
                        if (ac > 0u) {
                            minits[mcount].args = (wasmicc_cpp_expr **)wasmicc_arena_alloc(
                                p->arena, ac * sizeof(wasmicc_cpp_expr *));
                            memcpy(minits[mcount].args, args, ac * sizeof(wasmicc_cpp_expr *));
                        }
                        minits[mcount].arg_count = ac;
                        mcount++;
                    }
                    if (!match_punct(p, WASMICC_CPPPUNCT_COMMA)) break;
                }
            }
        }
        d->mem_init_count = mcount;
        if (mcount > 0u) {
            d->mem_inits = (wasmicc_cpp_mem_init *)wasmicc_arena_alloc(
                p->arena, mcount * sizeof(wasmicc_cpp_mem_init));
            memcpy(d->mem_inits, minits, mcount * sizeof(wasmicc_cpp_mem_init));
        }

        p->pos = pm->body_tok_pos;
        d->body = parse_block(p, 0);
        pop_scope(p);
        p->cur_class = NULL;
        p->cur_method_is_const = 0;
        add_decl(p, d);
    }
    p->pending_count = 0u;
    p->tokens = saved_toks;
    p->count = saved_count;
    p->pos = saved_pos;
    p->pending_gt = saved_gt;
}

static void parse_template_decl(cpp_parser *p, wasmicc_cpp_type *owner_cls)
{
    cpp_tmpl_def def;
    memset(&def, 0, sizeof(def));
    def.owner_class = owner_cls;
    parse_template_param_list(p, def.params, &def.param_count);

    if (at_kw(p, WASMICC_CPPKW_STRUCT) || at_kw(p, WASMICC_CPPKW_CLASS)) {
        size_t body_start;
        def.is_class = 1;
        def.is_class_kw = (peek(p)->subkind == WASMICC_CPPKW_CLASS);
        advance(p);
        if (peek(p)->kind == WASMICC_TOK_IDENT) {
            def.name = advance(p)->text;
        }
        if (at_punct(p, WASMICC_CPPPUNCT_LT)) {
            def.is_spec = 1;
            capture_tmpl_args(p, def.spec_toks, def.spec_counts, &def.spec_arg_count);
        }
        body_start = p->pos;
        while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_LBRACE) && !at_punct(p, WASMICC_CPPPUNCT_SEMI)) {
            advance(p);
        }
        if (at_punct(p, WASMICC_CPPPUNCT_LBRACE)) {
            skip_balanced_braces(p);
        }
        match_punct(p, WASMICC_CPPPUNCT_SEMI);
        def.body_toks = &p->tokens[body_start];
        def.body_count = p->pos - body_start;
        if (def.body_count > 1u) {
            add_tmpl_def(p, &def);
        }
        return;
    }

    {
        size_t body_start = p->pos;
        const char *last_ident = NULL;
        while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_LPAREN) &&
               !at_punct(p, WASMICC_CPPPUNCT_SEMI) && !at_punct(p, WASMICC_CPPPUNCT_LBRACE)) {
            const wasmicc_tok *tk = peek(p);
            if (tk->kind == WASMICC_TOK_IDENT) last_ident = tk->text;
            advance(p);
        }
        def.name = last_ident;
        if (at_punct(p, WASMICC_CPPPUNCT_LPAREN)) {
            int pd = 1;
            advance(p);
            while (!at_eof(p) && pd > 0) {
                const wasmicc_tok *tk = advance(p);
                if (tk->kind == WASMICC_TOK_PUNCT) {
                    if (tk->subkind == WASMICC_CPPPUNCT_LPAREN) pd++;
                    else if (tk->subkind == WASMICC_CPPPUNCT_RPAREN) pd--;
                }
            }
        }
        while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_LBRACE) && !at_punct(p, WASMICC_CPPPUNCT_SEMI)) {
            advance(p);
        }
        if (at_punct(p, WASMICC_CPPPUNCT_LBRACE)) {
            skip_balanced_braces(p);
        } else {
            match_punct(p, WASMICC_CPPPUNCT_SEMI);
        }
        def.body_toks = &p->tokens[body_start];
        def.body_count = p->pos - body_start;
        add_tmpl_def(p, &def);
    }
}

static void parse_top_level_items(cpp_parser *p, int stop_on_rbrace)
{
    size_t prev_pos = (size_t)-1;
    while (!at_eof(p)) {
        const wasmicc_tok *t;
        if (stop_on_rbrace && at_punct(p, WASMICC_CPPPUNCT_RBRACE)) break;
        if (p->pos == prev_pos) {
            advance(p);
            continue;
        }
        prev_pos = p->pos;
        t = peek(p);

        if (match_punct(p, WASMICC_CPPPUNCT_SEMI)) continue;

        if (match_kw(p, WASMICC_CPPKW_TEMPLATE)) {
            parse_template_decl(p, NULL);
            continue;
        }

        if (match_kw(p, WASMICC_CPPKW_NAMESPACE)) {
            char name_buf[64];
            if (peek(p)->kind == WASMICC_TOK_IDENT) {
                const char *nm = advance(p)->text;
                size_t n = strlen(nm);
                if (n >= sizeof(name_buf)) n = sizeof(name_buf) - 1u;
                memcpy(name_buf, nm, n);
                name_buf[n] = '\0';
            } else {
                p->anon_ns_id++;
                memcpy(name_buf, "__anon", 7u);
            }
            if (p->ns_depth < 16u) {
                memcpy(p->ns_stack[p->ns_depth], name_buf, sizeof(name_buf));
                p->ns_depth++;
            }
            expect_punct(p, WASMICC_CPPPUNCT_LBRACE, "expected '{'", "insert '{'");
            parse_top_level_items(p, 1);
            expect_punct(p, WASMICC_CPPPUNCT_RBRACE, "expected '}'", "insert '}'");
            if (p->ns_depth > 0u) p->ns_depth--;
            continue;
        }

        if (match_kw(p, WASMICC_CPPKW_EXTERN) && peek(p)->kind == WASMICC_TOK_STR_LIT) {
            int prev_ec = p->in_extern_c;
            advance(p); /* "C" */
            p->in_extern_c = 1;
            if (match_punct(p, WASMICC_CPPPUNCT_LBRACE)) {
                parse_top_level_items(p, 1);
                expect_punct(p, WASMICC_CPPPUNCT_RBRACE, "expected '}'", "insert '}'");
            } else {
                parse_top_level_items(p, 0);
            }
            p->in_extern_c = prev_ec;
            continue;
        }

        if (match_kw(p, WASMICC_CPPKW_USING)) {
            if (match_kw(p, WASMICC_CPPKW_NAMESPACE)) {
                char ns[256];
                const char *last = NULL;
                parse_qualified_name(p, ns, sizeof(ns), &last);
                expect_punct(p, WASMICC_CPPPUNCT_SEMI, "expected ';'", "insert ';'");
            } else if (match_punct(p, WASMICC_CPPPUNCT_COLONCOLON)) {
                if (peek(p)->kind == WASMICC_TOK_IDENT) advance(p);
                expect_punct(p, WASMICC_CPPPUNCT_SEMI, "expected ';'", "insert ';'");
            } else if (peek(p)->kind == WASMICC_TOK_IDENT) {
                const char *alias = advance(p)->text;
                if (match_punct(p, WASMICC_CPPPUNCT_ASSIGN)) {
                    const wasmicc_cpp_type *ty;
                    match_punct(p, WASMICC_CPPPUNCT_COLONCOLON);
                    ty = parse_typename(p);
                    insert_sym(p, alias, alias, ty, WASMICC_CPPSYM_TYPEDEF, t->span);
                }
                expect_punct(p, WASMICC_CPPPUNCT_SEMI, "expected ';'", "insert ';'");
            }
            continue;
        }

        {
            const char *imp_mod = NULL, *imp_name = NULL, *exp_name = NULL;
            while (peek(p)->kind == WASMICC_TOK_IDENT &&
                   strcmp(peek(p)->text, "__attribute__") == 0) {
                advance(p);
                if (match_punct(p, WASMICC_CPPPUNCT_LPAREN) &&
                    match_punct(p, WASMICC_CPPPUNCT_LPAREN)) {
                    int depth = 2;
                    while (!at_eof(p) && depth > 0) {
                        const wasmicc_tok *at = peek(p);
                        if (at->kind == WASMICC_TOK_IDENT &&
                            (strcmp(at->text, "import_module") == 0 ||
                             strcmp(at->text, "import_name") == 0 ||
                             strcmp(at->text, "export_name") == 0)) {
                            const char *ak = at->text;
                            advance(p);
                            if (match_punct(p, WASMICC_CPPPUNCT_LPAREN)) {
                                const wasmicc_tok *sv = peek(p);
                                if (sv->kind == WASMICC_TOK_STR_LIT) {
                                    char *unq = (char *)wasmicc_arena_alloc(p->arena, sv->text_len + 1u);
                                    size_t ui = 0u, si = 1u;
                                    while (si + 1u < sv->text_len) {
                                        if (unq != NULL) unq[ui++] = sv->text[si];
                                        si++;
                                    }
                                    if (unq != NULL) {
                                        unq[ui] = '\0';
                                        if (ak[0] == 'e') exp_name = unq;
                                        else if (ak[7] == 'm') imp_mod = unq;
                                        else imp_name = unq;
                                    }
                                    advance(p);
                                }
                                match_punct(p, WASMICC_CPPPUNCT_RPAREN);
                            }
                            continue;
                        }
                        if (at->kind == WASMICC_TOK_PUNCT && at->subkind == WASMICC_CPPPUNCT_LPAREN) depth++;
                        else if (at->kind == WASMICC_TOK_PUNCT && at->subkind == WASMICC_CPPPUNCT_RPAREN) depth--;
                        advance(p);
                    }
                }
            }
            {
            int is_static = 0, is_extern = 0, is_typedef = 0;
            const wasmicc_cpp_type *base = parse_type_specifiers(p, &is_static, &is_extern, &is_typedef, NULL);
            const char *name = NULL;
            wasmicc_span dspan;
            wasmicc_cpp_sym **params = NULL;
            size_t param_count = 0u;
            const wasmicc_cpp_type *ty;

            if (base == NULL) {
                error_at(p, peek(p)->span, "expected declaration", NULL);
                while (!at_eof(p) && !at_punct(p, WASMICC_CPPPUNCT_SEMI) && !at_punct(p, WASMICC_CPPPUNCT_RBRACE)) {
                    advance(p);
                }
                match_punct(p, WASMICC_CPPPUNCT_SEMI);
                continue;
            }
            if (match_punct(p, WASMICC_CPPPUNCT_SEMI)) continue;

            ty = parse_declarator(p, base, &name, &dspan, &params, &param_count, NULL);
            if (is_typedef) {
                if (name != NULL) insert_sym(p, name, name, ty, WASMICC_CPPSYM_TYPEDEF, dspan);
                expect_punct(p, WASMICC_CPPPUNCT_SEMI, "expected ';'", "insert ';'");
                continue;
            }
            if (ty != NULL && ty->kind == WASMICC_CPPTYPE_FUNC) {
                const char *mangled = wasmicc_cpp_mangle(
                    p->arena, current_ns_prefix(p), NULL, name, ty->params, param_count, 0, p->in_extern_c);
                wasmicc_cpp_sym *fsym = insert_sym(p, name, mangled, ty, WASMICC_CPPSYM_FUNC, dspan);
                if (fsym != NULL) {
                    fsym->is_static = is_static;
                    fsym->is_extern = is_extern;
                    fsym->is_extern_c = p->in_extern_c;
                    if (imp_mod != NULL) fsym->import_module = imp_mod;
                    if (imp_name != NULL) fsym->import_name = imp_name;
                    if (exp_name != NULL) fsym->export_name = exp_name;
                }
                if (at_punct(p, WASMICC_CPPPUNCT_LBRACE)) {
                    wasmicc_cpp_decl *d = (wasmicc_cpp_decl *)wasmicc_arena_calloc(
                        p->arena, 1u, sizeof(wasmicc_cpp_decl));
                    size_t k;
                    d->kind = WASMICC_CPPDECL_FUNC;
                    d->sym = fsym;
                    d->params = params;
                    d->param_count = param_count;
                    d->span = dspan;
                    p->cur_ret_type = (wasmicc_cpp_type *)ty->ret;
                    push_scope(p);
                    for (k = 0u; k < param_count; ++k) {
                        if (params[k] != NULL && params[k]->name != NULL) {
                            params[k] = insert_sym(
                                p, params[k]->name, params[k]->name,
                                params[k]->type, WASMICC_CPPSYM_PARAM, params[k]->span);
                        }
                    }
                    d->body = parse_block(p, 0);
                    pop_scope(p);
                    add_decl(p, d);
                } else {
                    wasmicc_cpp_decl *d = (wasmicc_cpp_decl *)wasmicc_arena_calloc(
                        p->arena, 1u, sizeof(wasmicc_cpp_decl));
                    expect_punct(p, WASMICC_CPPPUNCT_SEMI, "expected ';'", "insert ';'");
                    if (d != NULL) {
                        d->kind = WASMICC_CPPDECL_FUNC;
                        d->sym = fsym;
                        d->params = params;
                        d->param_count = param_count;
                        d->body = NULL;
                        d->span = dspan;
                        add_decl(p, d);
                    }
                }
            } else {
                for (;;) {
                    wasmicc_cpp_decl *d = (wasmicc_cpp_decl *)wasmicc_arena_calloc(
                        p->arena, 1u, sizeof(wasmicc_cpp_decl));
                    const char *mangled = (p->ns_depth > 0u && !p->in_extern_c)
                        ? wasmicc_cpp_mangle(p->arena, current_ns_prefix(p), NULL, name, NULL, 0u, 0, 0)
                        : name;
                    wasmicc_cpp_sym *gsym = insert_sym(p, name, mangled, ty, WASMICC_CPPSYM_GLOBAL, dspan);
                    if (gsym != NULL) {
                        gsym->is_static = is_static;
                        gsym->is_extern = is_extern;
                    }
                    d->kind = WASMICC_CPPDECL_GLOBAL_VAR;
                    d->sym = gsym;
                    d->span = dspan;
                    if (match_punct(p, WASMICC_CPPPUNCT_ASSIGN)) d->init = parse_assign(p);
                    add_decl(p, d);
                    if (!match_punct(p, WASMICC_CPPPUNCT_COMMA)) break;
                    name = NULL;
                    ty = parse_declarator(p, base, &name, &dspan, NULL, NULL, NULL);
                }
                expect_punct(p, WASMICC_CPPPUNCT_SEMI, "expected ';'", "insert ';'");
            }
            }
        }
        parse_pending_method_bodies(p);
    }
    parse_pending_method_bodies(p);
}

int wasmicc_cpp_parse(
    wasmicc_arena *arena,
    wasmicc_diag_list *diags,
    const wasmicc_tok *tokens,
    size_t token_count,
    wasmicc_cpp_tu *out_tu
)
{
    cpp_parser p;
    if (arena == NULL || tokens == NULL || token_count == 0u || out_tu == NULL) return 0;

    memset(&p, 0, sizeof(p));
    p.arena = arena;
    p.diags = diags;
    p.tokens = tokens;
    p.count = token_count;
    push_scope(&p);
    parse_top_level_items(&p, 0);

    out_tu->arena = arena;
    out_tu->decls = p.decls;
    out_tu->decl_count = p.decl_count;
    out_tu->classes = p.classes;
    out_tu->class_count = p.class_count;
    return diags == NULL || wasmicc_diag_error_count(diags) == 0u;
}
