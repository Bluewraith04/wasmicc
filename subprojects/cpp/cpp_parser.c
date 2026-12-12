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
    size_t body_tok_pos;
    size_t body_end_pos;
    int has_mem_inits;
    size_t mem_init_pos;
} cpp_pending_method;

typedef struct cpp_parser {
    wasmicc_arena *arena;
    wasmicc_diag_list *diags;
    const wasmicc_tok *tokens;
    size_t count;
    size_t pos;
    cpp_scope *scope;

    char ns_stack[16][64];
    size_t ns_depth;
    int anon_ns_id;
    int in_extern_c;
    int in_local_var_decl;

    wasmicc_cpp_type *cur_class;
    wasmicc_cpp_type *cur_ret_type;
    int cur_method_is_const;

    wasmicc_cpp_decl **decls;
    size_t decl_count;
    size_t decl_cap;

    wasmicc_cpp_type **classes;
    size_t class_count;
    size_t class_cap;

    cpp_pending_method *pending_methods;
    size_t pending_count;
    size_t pending_cap;
} cpp_parser;

static const wasmicc_tok *peek(const cpp_parser *p)
{
    if (p->pos >= p->count) return &p->tokens[p->count - 1u];
    return &p->tokens[p->pos];
}

static const wasmicc_tok *peek_at(const cpp_parser *p, size_t off)
{
    if (p->pos + off >= p->count) return &p->tokens[p->count - 1u];
    return &p->tokens[p->pos + off];
}

static const wasmicc_tok *advance(cpp_parser *p)
{
    const wasmicc_tok *t = peek(p);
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
    if (t->kind == WASMICC_TOK_IDENT) {
        if (lookup_typedef(p, t->text) != NULL || lookup_tag(p, t->text) != NULL) {
            return 1;
        }
        if (peek_at(p, 1u)->kind == WASMICC_TOK_PUNCT &&
            peek_at(p, 1u)->subkind == WASMICC_CPPPUNCT_COLONCOLON) {
            return 1;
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
    p->pending_methods[p->pending_count++] = *pm;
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
            const wasmicc_cpp_type *td = lookup_typedef(p, t->text);
            if (td != NULL) {
                advance(p);
                user_ty = td;
                saw_any = 1;
                break;
            }
            {
                wasmicc_cpp_type *tag_ty = lookup_tag(p, t->text);
                if (tag_ty != NULL) {
                    advance(p);
                    user_ty = tag_ty;
                    saw_any = 1;
                    break;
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

static wasmicc_cpp_expr *parse_primary(cpp_parser *p)
{
    const wasmicc_tok *t = peek(p);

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
        advance(p);
        e->type = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_CHAR);
        e->as.int_lit.val = t->text_len >= 2u ? (unsigned char)t->text[1] : 0;
        return e;
    }
    if (t->kind == WASMICC_TOK_STR_LIT) {
        wasmicc_cpp_expr *e = alloc_expr(p, WASMICC_CPPEXPR_STR_LIT, t->span);
        advance(p);
        e->type = wasmicc_cpp_type_ptr(p->arena, wasmicc_cpp_type_prim(WASMICC_CPPTYPE_CHAR));
        if (t->text_len >= 2u) {
            size_t slen = t->text_len - 2u;
            uint8_t *buf = (uint8_t *)wasmicc_arena_alloc(p->arena, slen + 1u);
            if (buf != NULL) {
                memcpy(buf, t->text + 1u, slen);
                buf[slen] = '\0';
            }
            e->as.str_lit.bytes = buf;
            e->as.str_lit.len = slen + 1u;
        }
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
    if (t->kind == WASMICC_TOK_IDENT) {
        char ns[256];
        const char *last = NULL;
        wasmicc_cpp_sym *sym = NULL;
        wasmicc_cpp_type *tag_ty = NULL;

        parse_qualified_name(p, ns, sizeof(ns), &last);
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
            /* Check temporary object construction: TypeName(args...) */
            wasmicc_cpp_type *ct = lookup_tag(p, last);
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
            /* Inside a class method, check implicit this->field */
            if (p->cur_class != NULL) {
                const wasmicc_cpp_type *owner = NULL;
                const wasmicc_cpp_field *fld = find_field_in_class(p->cur_class, last, &owner);
                sym = lookup_sym(p, last);
                if (sym == NULL && fld != NULL) {
                    wasmicc_cpp_expr *te = alloc_expr(p, WASMICC_CPPEXPR_THIS, t->span);
                    wasmicc_cpp_expr *me = alloc_expr(p, WASMICC_CPPEXPR_MEMBER, t->span);
                    te->type = wasmicc_cpp_type_ptr(p->arena, p->cur_class);
                    me->type = fld->type;
                    me->as.member.base = te;
                    me->as.member.field = fld;
                    me->as.member.owner_class = owner;
                    me->as.member.is_arrow = 1;
                    return me;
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
            if (e != NULL && e->kind == WASMICC_CPPEXPR_IDENT && e->as.ident.sym != NULL) {
                wasmicc_cpp_sym *rs = resolve_overload(
                    p, e->as.ident.sym->name, e->as.ident.sym->ns_prefix, args, ac);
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
            }
            if (rec != NULL && rec->kind == WASMICC_CPPTYPE_CLASS && rec->tag != NULL) {
                const wasmicc_cpp_type *canon = lookup_tag(p, rec->tag);
                if (canon != NULL) rec = canon;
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
        case WASMICC_CPPPUNCT_BANG:  ue->as.unary.op = WASMICC_CPPUNOP_LOGNOT; ue->type = wasmicc_cpp_type_prim(WASMICC_CPPTYPE_BOOL); break;
        case WASMICC_CPPPUNCT_AMP:
            ue->as.unary.op = WASMICC_CPPUNOP_ADDR;
            ue->type = wasmicc_cpp_type_ptr(p->arena, wasmicc_cpp_type_strip_ref(opnd->type));
            if (opnd->kind == WASMICC_CPPEXPR_IDENT && opnd->as.ident.sym != NULL) {
                opnd->as.ident.sym->addr_taken = 1;
            }
            break;
        case WASMICC_CPPPUNCT_STAR: {
            const wasmicc_cpp_type *bt = wasmicc_cpp_type_strip_ref(opnd->type);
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
            wasmicc_cpp_expr *be = alloc_expr(p, WASMICC_CPPEXPR_BINARY, t->span);
            be->as.binary.op = op;
            be->as.binary.lhs = lhs;
            be->as.binary.rhs = parse_assign(p);
            be->type = wasmicc_cpp_type_strip_ref(lhs->type);
            return be;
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
        expect_punct(p, WASMICC_CPPPUNCT_LPAREN, "expected '('", "insert '('"); /* after while */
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
    size_t saved_pos = p->pos;
    for (i = 0u; i < p->pending_count; ++i) {
        cpp_pending_method *pm = &p->pending_methods[i];
        wasmicc_cpp_decl *d = (wasmicc_cpp_decl *)wasmicc_arena_calloc(p->arena, 1u, sizeof(wasmicc_cpp_decl));
        size_t k;
        wasmicc_cpp_mem_init minits[32];
        size_t mcount = 0u;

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
    p->pos = saved_pos;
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
            } else if (peek(p)->kind == WASMICC_TOK_IDENT) {
                const char *alias = advance(p)->text;
                if (match_punct(p, WASMICC_CPPPUNCT_ASSIGN)) {
                    const wasmicc_cpp_type *ty = parse_typename(p);
                    insert_sym(p, alias, alias, ty, WASMICC_CPPSYM_TYPEDEF, t->span);
                }
                expect_punct(p, WASMICC_CPPPUNCT_SEMI, "expected ';'", "insert ';'");
            }
            continue;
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
                    expect_punct(p, WASMICC_CPPPUNCT_SEMI, "expected ';'", "insert ';'");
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
