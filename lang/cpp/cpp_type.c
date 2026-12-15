#include "cpp_type.h"

#include <string.h>

static const wasmicc_cpp_type g_prim_types[] = {
    { WASMICC_CPPTYPE_VOID,   0u, 1u, 0, 0, 0, NULL, NULL, NULL, NULL, 0u, NULL, NULL, 0u, 0, 0, NULL, NULL, 0u, NULL, 0u, NULL, 0u, 0, 1, 0 },
    { WASMICC_CPPTYPE_BOOL,   1u, 1u, 0, 0, 0, NULL, NULL, NULL, NULL, 0u, NULL, NULL, 0u, 0, 0, NULL, NULL, 0u, NULL, 0u, NULL, 0u, 0, 1, 0 },
    { WASMICC_CPPTYPE_CHAR,   1u, 1u, 0, 0, 0, NULL, NULL, NULL, NULL, 0u, NULL, NULL, 0u, 0, 0, NULL, NULL, 0u, NULL, 0u, NULL, 0u, 0, 1, 0 },
    { WASMICC_CPPTYPE_UCHAR,  1u, 1u, 0, 0, 0, NULL, NULL, NULL, NULL, 0u, NULL, NULL, 0u, 0, 0, NULL, NULL, 0u, NULL, 0u, NULL, 0u, 0, 1, 0 },
    { WASMICC_CPPTYPE_SHORT,  2u, 2u, 0, 0, 0, NULL, NULL, NULL, NULL, 0u, NULL, NULL, 0u, 0, 0, NULL, NULL, 0u, NULL, 0u, NULL, 0u, 0, 1, 0 },
    { WASMICC_CPPTYPE_USHORT, 2u, 2u, 0, 0, 0, NULL, NULL, NULL, NULL, 0u, NULL, NULL, 0u, 0, 0, NULL, NULL, 0u, NULL, 0u, NULL, 0u, 0, 1, 0 },
    { WASMICC_CPPTYPE_INT,    4u, 4u, 0, 0, 0, NULL, NULL, NULL, NULL, 0u, NULL, NULL, 0u, 0, 0, NULL, NULL, 0u, NULL, 0u, NULL, 0u, 0, 1, 0 },
    { WASMICC_CPPTYPE_UINT,   4u, 4u, 0, 0, 0, NULL, NULL, NULL, NULL, 0u, NULL, NULL, 0u, 0, 0, NULL, NULL, 0u, NULL, 0u, NULL, 0u, 0, 1, 0 },
    { WASMICC_CPPTYPE_LONG,   4u, 4u, 0, 0, 0, NULL, NULL, NULL, NULL, 0u, NULL, NULL, 0u, 0, 0, NULL, NULL, 0u, NULL, 0u, NULL, 0u, 0, 1, 0 },
    { WASMICC_CPPTYPE_ULONG,  4u, 4u, 0, 0, 0, NULL, NULL, NULL, NULL, 0u, NULL, NULL, 0u, 0, 0, NULL, NULL, 0u, NULL, 0u, NULL, 0u, 0, 1, 0 },
    { WASMICC_CPPTYPE_LLONG,  8u, 8u, 0, 0, 0, NULL, NULL, NULL, NULL, 0u, NULL, NULL, 0u, 0, 0, NULL, NULL, 0u, NULL, 0u, NULL, 0u, 0, 1, 0 },
    { WASMICC_CPPTYPE_ULLONG, 8u, 8u, 0, 0, 0, NULL, NULL, NULL, NULL, 0u, NULL, NULL, 0u, 0, 0, NULL, NULL, 0u, NULL, 0u, NULL, 0u, 0, 1, 0 },
    { WASMICC_CPPTYPE_FLOAT,  4u, 4u, 0, 0, 0, NULL, NULL, NULL, NULL, 0u, NULL, NULL, 0u, 0, 0, NULL, NULL, 0u, NULL, 0u, NULL, 0u, 0, 1, 0 },
    { WASMICC_CPPTYPE_DOUBLE, 8u, 8u, 0, 0, 0, NULL, NULL, NULL, NULL, 0u, NULL, NULL, 0u, 0, 0, NULL, NULL, 0u, NULL, 0u, NULL, 0u, 0, 1, 0 }
};

static const wasmicc_cpp_type g_auto_type = {
    WASMICC_CPPTYPE_AUTO, 4u, 4u, 0, 0, 0, NULL, NULL, NULL, NULL, 0u, NULL, NULL, 0u, 0, 0, NULL, NULL, 0u, NULL, 0u, NULL, 0u, 0, 0, 0
};

const wasmicc_cpp_type *wasmicc_cpp_type_prim(wasmicc_cpp_type_kind kind)
{
    if (kind == WASMICC_CPPTYPE_AUTO) return &g_auto_type;
    if ((size_t)kind < sizeof(g_prim_types) / sizeof(g_prim_types[0])) {
        return &g_prim_types[(size_t)kind];
    }
    return &g_prim_types[WASMICC_CPPTYPE_INT];
}

wasmicc_cpp_type *wasmicc_cpp_type_ptr(wasmicc_arena *arena, const wasmicc_cpp_type *pointee)
{
    wasmicc_cpp_type *t = (wasmicc_cpp_type *)wasmicc_arena_calloc(arena, 1u, sizeof(wasmicc_cpp_type));
    if (t == NULL) return NULL;
    t->kind = WASMICC_CPPTYPE_PTR;
    t->size = 4u;
    t->align = 4u;
    t->pointee = pointee;
    t->is_complete = 1;
    return t;
}

wasmicc_cpp_type *wasmicc_cpp_type_lref(wasmicc_arena *arena, const wasmicc_cpp_type *pointee)
{
    wasmicc_cpp_type *t = (wasmicc_cpp_type *)wasmicc_arena_calloc(arena, 1u, sizeof(wasmicc_cpp_type));
    if (t == NULL) return NULL;
    t->kind = WASMICC_CPPTYPE_LREF;
    t->size = 4u;
    t->align = 4u;
    t->pointee = pointee;
    t->is_complete = 1;
    return t;
}

wasmicc_cpp_type *wasmicc_cpp_type_rref(wasmicc_arena *arena, const wasmicc_cpp_type *pointee)
{
    wasmicc_cpp_type *t = (wasmicc_cpp_type *)wasmicc_arena_calloc(arena, 1u, sizeof(wasmicc_cpp_type));
    if (t == NULL) return NULL;
    t->kind = WASMICC_CPPTYPE_RREF;
    t->size = 4u;
    t->align = 4u;
    t->pointee = pointee;
    t->is_complete = 1;
    return t;
}

wasmicc_cpp_type *wasmicc_cpp_type_array(wasmicc_arena *arena, const wasmicc_cpp_type *elem, uint32_t len)
{
    wasmicc_cpp_type *t = (wasmicc_cpp_type *)wasmicc_arena_calloc(arena, 1u, sizeof(wasmicc_cpp_type));
    uint32_t esz = (elem != NULL && elem->size > 0u) ? elem->size : 1u;
    uint32_t eal = (elem != NULL && elem->align > 0u) ? elem->align : 1u;
    if (t == NULL) return NULL;
    t->kind = WASMICC_CPPTYPE_ARRAY;
    t->elem = elem;
    t->array_len = len;
    t->size = esz * len;
    t->align = eal;
    t->is_complete = (len > 0u);
    return t;
}

wasmicc_cpp_type *wasmicc_cpp_type_func(
    wasmicc_arena *arena,
    const wasmicc_cpp_type *ret,
    const wasmicc_cpp_type *const *params,
    size_t param_count,
    int is_variadic,
    int is_const_method
)
{
    wasmicc_cpp_type *t = (wasmicc_cpp_type *)wasmicc_arena_calloc(arena, 1u, sizeof(wasmicc_cpp_type));
    if (t == NULL) return NULL;
    t->kind = WASMICC_CPPTYPE_FUNC;
    t->ret = ret;
    t->params = params;
    t->param_count = param_count;
    t->is_variadic = is_variadic;
    t->is_const_method = is_const_method;
    t->size = 4u;
    t->align = 4u;
    t->is_complete = 1;
    return t;
}

wasmicc_cpp_type *wasmicc_cpp_type_class(
    wasmicc_arena *arena,
    const char *tag,
    const char *ns_prefix,
    int is_class_kw
)
{
    wasmicc_cpp_type *t = (wasmicc_cpp_type *)wasmicc_arena_calloc(arena, 1u, sizeof(wasmicc_cpp_type));
    if (t == NULL) return NULL;
    t->kind = WASMICC_CPPTYPE_CLASS;
    t->tag = tag;
    t->ns_prefix = ns_prefix;
    t->is_class_kw = is_class_kw;
    t->size = 1u;
    t->align = 1u;
    return t;
}

wasmicc_cpp_type *wasmicc_cpp_type_enum(
    wasmicc_arena *arena,
    const char *tag,
    const char *ns_prefix,
    int is_scoped
)
{
    wasmicc_cpp_type *t = (wasmicc_cpp_type *)wasmicc_arena_calloc(arena, 1u, sizeof(wasmicc_cpp_type));
    if (t == NULL) return NULL;
    t->kind = WASMICC_CPPTYPE_ENUM;
    t->tag = tag;
    t->ns_prefix = ns_prefix;
    t->is_scoped_enum = is_scoped;
    t->size = 4u;
    t->align = 4u;
    t->is_complete = 1;
    return t;
}

static uint32_t align_up_u32(uint32_t v, uint32_t al)
{
    if (al == 0u) al = 1u;
    return (v + (al - 1u)) & ~(al - 1u);
}

static int method_sig_matches(const wasmicc_cpp_type *a, const wasmicc_cpp_type *b)
{
    size_t i;
    if (a == NULL || b == NULL) return 0;
    if (a->param_count != b->param_count) return 0;
    if (a->is_const_method != b->is_const_method) return 0;
    for (i = 0u; i < a->param_count; ++i) {
        if (!wasmicc_cpp_type_same(a->params[i], b->params[i])) return 0;
    }
    return 1;
}

void wasmicc_cpp_type_layout_class(wasmicc_arena *arena, wasmicc_cpp_type *cls)
{
    uint32_t off = 0u;
    uint32_t max_al = 1u;
    size_t i;
    int need_vptr = 0;
    wasmicc_cpp_vtable_slot *vt = NULL;
    size_t vt_count = 0u;
    size_t vt_cap = 0u;

    if (cls == NULL || cls->kind != WASMICC_CPPTYPE_CLASS) return;

    if (cls->base_class != NULL && cls->base_class->has_vptr) {
        need_vptr = 1;
    }
    for (i = 0u; i < cls->method_count; ++i) {
        if (cls->methods[i].is_virtual) {
            need_vptr = 1;
            break;
        }
    }

    if (need_vptr) {
        cls->has_vptr = 1;
        off = 4u;
        max_al = 4u;
        if (cls->base_class != NULL && cls->base_class->vtable_count > 0u) {
            vt_cap = cls->base_class->vtable_count + cls->method_count + 4u;
            vt = (wasmicc_cpp_vtable_slot *)wasmicc_arena_alloc(
                arena, vt_cap * sizeof(wasmicc_cpp_vtable_slot));
            if (vt != NULL) {
                memcpy(vt, cls->base_class->vtable,
                    cls->base_class->vtable_count * sizeof(wasmicc_cpp_vtable_slot));
                vt_count = cls->base_class->vtable_count;
            }
        } else {
            vt_cap = cls->method_count + 4u;
            vt = (wasmicc_cpp_vtable_slot *)wasmicc_arena_alloc(
                arena, vt_cap * sizeof(wasmicc_cpp_vtable_slot));
        }

        for (i = 0u; i < cls->method_count && vt != NULL; ++i) {
            wasmicc_cpp_method *m = &cls->methods[i];
            size_t s;
            int matched = 0;
            if (m->is_static || m->is_ctor) continue;
            for (s = 0u; s < vt_count; ++s) {
                if ((m->is_dtor && vt[s].is_dtor) ||
                    (!m->is_dtor && !vt[s].is_dtor &&
                     m->name != NULL && vt[s].name != NULL &&
                     strcmp(m->name, vt[s].name) == 0 &&
                     method_sig_matches(m->func_type, vt[s].func_type))) {
                    vt[s].impl_method = m;
                    vt[s].is_pure_virtual = m->is_pure_virtual;
                    m->is_virtual = 1;
                    m->vtable_slot = (int32_t)s;
                    matched = 1;
                    break;
                }
            }
            if (!matched && m->is_virtual) {
                vt[vt_count].name = m->name;
                vt[vt_count].func_type = m->func_type;
                vt[vt_count].impl_method = m;
                vt[vt_count].is_dtor = m->is_dtor;
                vt[vt_count].is_pure_virtual = m->is_pure_virtual;
                m->vtable_slot = (int32_t)vt_count;
                vt_count++;
            }
        }
        cls->vtable = vt;
        cls->vtable_count = vt_count;
        for (i = 0u; i < vt_count; ++i) {
            if (vt[i].is_pure_virtual) cls->is_abstract = 1;
        }
    }

    if (cls->base_class != NULL) {
        uint32_t bsz = cls->base_class->size;
        uint32_t bal = cls->base_class->align > 0u ? cls->base_class->align : 1u;
        if (cls->base_class->has_vptr) {
            /* Base vptr is already accounted for at offset 0. */
            if (bsz > off) off = bsz;
        } else {
            off = align_up_u32(off, bal);
            off += bsz;
        }
        if (bal > max_al) max_al = bal;
    }

    for (i = 0u; i < cls->field_count; ++i) {
        uint32_t fsz;
        uint32_t fal;
        if (cls->fields[i].is_static) continue;
        fsz = (cls->fields[i].type != NULL && cls->fields[i].type->size > 0u)
            ? cls->fields[i].type->size : 4u;
        fal = (cls->fields[i].type != NULL && cls->fields[i].type->align > 0u)
            ? cls->fields[i].type->align : 4u;
        off = align_up_u32(off, fal);
        cls->fields[i].offset = off;
        off += fsz;
        if (fal > max_al) max_al = fal;
    }

    if (off == 0u) off = 1u;
    cls->size = align_up_u32(off, max_al);
    cls->align = max_al;
    cls->is_complete = 1;
}

const wasmicc_cpp_type *wasmicc_cpp_type_strip_ref(const wasmicc_cpp_type *ty)
{
    if (ty != NULL && (ty->kind == WASMICC_CPPTYPE_LREF || ty->kind == WASMICC_CPPTYPE_RREF)) {
        return ty->pointee;
    }
    return ty;
}

int wasmicc_cpp_type_is_ref(const wasmicc_cpp_type *ty)
{
    return ty != NULL && (ty->kind == WASMICC_CPPTYPE_LREF || ty->kind == WASMICC_CPPTYPE_RREF);
}

int wasmicc_cpp_type_is_int(const wasmicc_cpp_type *ty)
{
    ty = wasmicc_cpp_type_strip_ref(ty);
    if (ty == NULL) return 0;
    return (ty->kind >= WASMICC_CPPTYPE_BOOL && ty->kind <= WASMICC_CPPTYPE_ULLONG) ||
           ty->kind == WASMICC_CPPTYPE_ENUM;
}

int wasmicc_cpp_type_is_float(const wasmicc_cpp_type *ty)
{
    ty = wasmicc_cpp_type_strip_ref(ty);
    return ty != NULL && (ty->kind == WASMICC_CPPTYPE_FLOAT || ty->kind == WASMICC_CPPTYPE_DOUBLE);
}

int wasmicc_cpp_type_is_scalar(const wasmicc_cpp_type *ty)
{
    ty = wasmicc_cpp_type_strip_ref(ty);
    if (ty == NULL) return 0;
    return wasmicc_cpp_type_is_int(ty) || wasmicc_cpp_type_is_float(ty) ||
           ty->kind == WASMICC_CPPTYPE_PTR;
}

int wasmicc_cpp_type_is_signed(const wasmicc_cpp_type *ty)
{
    ty = wasmicc_cpp_type_strip_ref(ty);
    if (ty == NULL) return 1;
    switch (ty->kind) {
    case WASMICC_CPPTYPE_BOOL:
    case WASMICC_CPPTYPE_UCHAR:
    case WASMICC_CPPTYPE_USHORT:
    case WASMICC_CPPTYPE_UINT:
    case WASMICC_CPPTYPE_ULONG:
    case WASMICC_CPPTYPE_ULLONG:
    case WASMICC_CPPTYPE_PTR:
        return 0;
    default:
        return 1;
    }
}

int wasmicc_cpp_type_same(const wasmicc_cpp_type *a, const wasmicc_cpp_type *b)
{
    size_t i;
    if (a == b) return 1;
    if (a == NULL || b == NULL) return 0;
    if (a->kind != b->kind) return 0;
    if (a->kind == WASMICC_CPPTYPE_PTR || a->kind == WASMICC_CPPTYPE_LREF || a->kind == WASMICC_CPPTYPE_RREF) {
        return wasmicc_cpp_type_same(a->pointee, b->pointee);
    }
    if (a->kind == WASMICC_CPPTYPE_ARRAY) {
        return a->array_len == b->array_len && wasmicc_cpp_type_same(a->elem, b->elem);
    }
    if (a->kind == WASMICC_CPPTYPE_FUNC) {
        if (a->param_count != b->param_count || a->is_variadic != b->is_variadic ||
            !wasmicc_cpp_type_same(a->ret, b->ret)) return 0;
        for (i = 0u; i < a->param_count; ++i) {
            if (!wasmicc_cpp_type_same(a->params[i], b->params[i])) return 0;
        }
        return 1;
    }
    if (a->kind == WASMICC_CPPTYPE_CLASS || a->kind == WASMICC_CPPTYPE_ENUM) {
        return a == b || (a->tag != NULL && b->tag != NULL && strcmp(a->tag, b->tag) == 0 &&
                          ((a->ns_prefix == b->ns_prefix) ||
                           (a->ns_prefix != NULL && b->ns_prefix != NULL &&
                            strcmp(a->ns_prefix, b->ns_prefix) == 0)));
    }
    return 1;
}

int wasmicc_cpp_type_is_derived_from(const wasmicc_cpp_type *derived, const wasmicc_cpp_type *base)
{
    const wasmicc_cpp_type *cur = wasmicc_cpp_type_strip_ref(derived);
    base = wasmicc_cpp_type_strip_ref(base);
    if (cur == NULL || base == NULL || cur->kind != WASMICC_CPPTYPE_CLASS || base->kind != WASMICC_CPPTYPE_CLASS) {
        return 0;
    }
    while (cur != NULL) {
        if (wasmicc_cpp_type_same(cur, base)) return 1;
        cur = cur->base_class;
    }
    return 0;
}

static void mangle_append_str(char *buf, size_t *pos, size_t cap, const char *s)
{
    size_t n;
    if (s == NULL) return;
    n = strlen(s);
    if (*pos + n < cap) {
        memcpy(buf + *pos, s, n);
        *pos += n;
    }
}

static void mangle_append_u32(char *buf, size_t *pos, size_t cap, uint32_t v)
{
    char tmp[16];
    size_t n = 0u;
    if (v == 0u) {
        mangle_append_str(buf, pos, cap, "0");
        return;
    }
    while (v > 0u && n < sizeof(tmp)) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (n > 0u) {
        char ch[2];
        n--;
        ch[0] = tmp[n];
        ch[1] = '\0';
        mangle_append_str(buf, pos, cap, ch);
    }
}

static void mangle_append_type(char *buf, size_t *pos, size_t cap, const wasmicc_cpp_type *t)
{
    if (t == NULL) {
        mangle_append_str(buf, pos, cap, "v");
        return;
    }
    if (t->is_const) mangle_append_str(buf, pos, cap, "K");
    switch (t->kind) {
    case WASMICC_CPPTYPE_VOID:   mangle_append_str(buf, pos, cap, "v"); break;
    case WASMICC_CPPTYPE_BOOL:   mangle_append_str(buf, pos, cap, "b"); break;
    case WASMICC_CPPTYPE_CHAR:   mangle_append_str(buf, pos, cap, "c"); break;
    case WASMICC_CPPTYPE_UCHAR:  mangle_append_str(buf, pos, cap, "h"); break;
    case WASMICC_CPPTYPE_SHORT:  mangle_append_str(buf, pos, cap, "s"); break;
    case WASMICC_CPPTYPE_USHORT: mangle_append_str(buf, pos, cap, "t"); break;
    case WASMICC_CPPTYPE_INT:    mangle_append_str(buf, pos, cap, "i"); break;
    case WASMICC_CPPTYPE_UINT:   mangle_append_str(buf, pos, cap, "j"); break;
    case WASMICC_CPPTYPE_LONG:   mangle_append_str(buf, pos, cap, "l"); break;
    case WASMICC_CPPTYPE_ULONG:  mangle_append_str(buf, pos, cap, "m"); break;
    case WASMICC_CPPTYPE_LLONG:  mangle_append_str(buf, pos, cap, "x"); break;
    case WASMICC_CPPTYPE_ULLONG: mangle_append_str(buf, pos, cap, "y"); break;
    case WASMICC_CPPTYPE_FLOAT:  mangle_append_str(buf, pos, cap, "f"); break;
    case WASMICC_CPPTYPE_DOUBLE: mangle_append_str(buf, pos, cap, "d"); break;
    case WASMICC_CPPTYPE_PTR:
        mangle_append_str(buf, pos, cap, "P");
        mangle_append_type(buf, pos, cap, t->pointee);
        break;
    case WASMICC_CPPTYPE_LREF:
        mangle_append_str(buf, pos, cap, "R");
        mangle_append_type(buf, pos, cap, t->pointee);
        break;
    case WASMICC_CPPTYPE_RREF:
        mangle_append_str(buf, pos, cap, "O");
        mangle_append_type(buf, pos, cap, t->pointee);
        break;
    case WASMICC_CPPTYPE_CLASS:
    case WASMICC_CPPTYPE_ENUM: {
        const char *tag = t->tag != NULL ? t->tag : "anon";
        mangle_append_u32(buf, pos, cap, (uint32_t)strlen(tag));
        mangle_append_str(buf, pos, cap, tag);
        break;
    }
    default:
        mangle_append_str(buf, pos, cap, "i");
        break;
    }
}

const char *wasmicc_cpp_mangle(
    wasmicc_arena *arena,
    const char *ns_prefix,
    const char *class_name,
    const char *fn_name,
    const wasmicc_cpp_type *const *params,
    size_t param_count,
    int is_const_method,
    int is_extern_c
)
{
    char buf[512];
    size_t pos = 0u;
    size_t i;

    if (is_extern_c && class_name == NULL && (ns_prefix == NULL || ns_prefix[0] == '\0')) {
        return fn_name != NULL ? fn_name : "";
    }
    if (fn_name != NULL && strcmp(fn_name, "main") == 0 && class_name == NULL &&
        (ns_prefix == NULL || ns_prefix[0] == '\0')) {
        return "main";
    }

    mangle_append_str(buf, &pos, sizeof(buf), "_Z");
    if (ns_prefix != NULL && ns_prefix[0] != '\0') {
        mangle_append_str(buf, &pos, sizeof(buf), "N");
        mangle_append_u32(buf, &pos, sizeof(buf), (uint32_t)strlen(ns_prefix));
        mangle_append_str(buf, &pos, sizeof(buf), ns_prefix);
    }
    if (class_name != NULL && class_name[0] != '\0') {
        mangle_append_u32(buf, &pos, sizeof(buf), (uint32_t)strlen(class_name));
        mangle_append_str(buf, &pos, sizeof(buf), class_name);
    }
    if (fn_name != NULL) {
        mangle_append_u32(buf, &pos, sizeof(buf), (uint32_t)strlen(fn_name));
        mangle_append_str(buf, &pos, sizeof(buf), fn_name);
    }
    if (is_const_method) mangle_append_str(buf, &pos, sizeof(buf), "K");
    mangle_append_str(buf, &pos, sizeof(buf), "_");
    if (param_count == 0u) {
        mangle_append_str(buf, &pos, sizeof(buf), "v");
    } else {
        for (i = 0u; i < param_count; ++i) {
            mangle_append_type(buf, &pos, sizeof(buf), params != NULL ? params[i] : NULL);
        }
    }
    buf[pos] = '\0';
    return wasmicc_arena_strndup(arena, buf, pos);
}
