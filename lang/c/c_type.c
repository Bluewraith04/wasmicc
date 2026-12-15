#include "c_type.h"

#include <string.h>

static uint32_t wasmicc_align_up_u32(uint32_t v, uint32_t align)
{
    if (align <= 1u) {
        return v;
    }
    return (v + align - 1u) & ~(align - 1u);
}

#define PRIM_TYPE(k, sz, al) { (k), (sz), (al), NULL, NULL, 0u, NULL, NULL, 0u, 1, NULL, NULL, 0u, 0, 0, 0 }

static const wasmicc_c_type wasmicc_prim_void   = PRIM_TYPE(WASMICC_CTYPE_VOID,   0u, 1u);
static const wasmicc_c_type wasmicc_prim_bool   = PRIM_TYPE(WASMICC_CTYPE_BOOL,   1u, 1u);
static const wasmicc_c_type wasmicc_prim_char   = PRIM_TYPE(WASMICC_CTYPE_CHAR,   1u, 1u);
static const wasmicc_c_type wasmicc_prim_uchar  = PRIM_TYPE(WASMICC_CTYPE_UCHAR,  1u, 1u);
static const wasmicc_c_type wasmicc_prim_short  = PRIM_TYPE(WASMICC_CTYPE_SHORT,  2u, 2u);
static const wasmicc_c_type wasmicc_prim_ushort = PRIM_TYPE(WASMICC_CTYPE_USHORT, 2u, 2u);
static const wasmicc_c_type wasmicc_prim_int    = PRIM_TYPE(WASMICC_CTYPE_INT,    4u, 4u);
static const wasmicc_c_type wasmicc_prim_uint   = PRIM_TYPE(WASMICC_CTYPE_UINT,   4u, 4u);
static const wasmicc_c_type wasmicc_prim_long   = PRIM_TYPE(WASMICC_CTYPE_LONG,   4u, 4u);
static const wasmicc_c_type wasmicc_prim_ulong  = PRIM_TYPE(WASMICC_CTYPE_ULONG,  4u, 4u);
static const wasmicc_c_type wasmicc_prim_llong  = PRIM_TYPE(WASMICC_CTYPE_LLONG,  8u, 8u);
static const wasmicc_c_type wasmicc_prim_ullong = PRIM_TYPE(WASMICC_CTYPE_ULLONG, 8u, 8u);
static const wasmicc_c_type wasmicc_prim_float  = PRIM_TYPE(WASMICC_CTYPE_FLOAT,  4u, 4u);
static const wasmicc_c_type wasmicc_prim_double = PRIM_TYPE(WASMICC_CTYPE_DOUBLE, 8u, 8u);
static const wasmicc_c_type wasmicc_prim_v128   = PRIM_TYPE(WASMICC_CTYPE_V128,   16u, 16u);

const wasmicc_c_type *wasmicc_c_type_prim(wasmicc_c_type_kind kind)
{
    switch (kind) {
    case WASMICC_CTYPE_VOID:   return &wasmicc_prim_void;
    case WASMICC_CTYPE_BOOL:   return &wasmicc_prim_bool;
    case WASMICC_CTYPE_CHAR:   return &wasmicc_prim_char;
    case WASMICC_CTYPE_UCHAR:  return &wasmicc_prim_uchar;
    case WASMICC_CTYPE_SHORT:  return &wasmicc_prim_short;
    case WASMICC_CTYPE_USHORT: return &wasmicc_prim_ushort;
    case WASMICC_CTYPE_INT:    return &wasmicc_prim_int;
    case WASMICC_CTYPE_UINT:   return &wasmicc_prim_uint;
    case WASMICC_CTYPE_LONG:   return &wasmicc_prim_long;
    case WASMICC_CTYPE_ULONG:  return &wasmicc_prim_ulong;
    case WASMICC_CTYPE_LLONG:  return &wasmicc_prim_llong;
    case WASMICC_CTYPE_ULLONG: return &wasmicc_prim_ullong;
    case WASMICC_CTYPE_FLOAT:  return &wasmicc_prim_float;
    case WASMICC_CTYPE_DOUBLE: return &wasmicc_prim_double;
    case WASMICC_CTYPE_V128:   return &wasmicc_prim_v128;
    default:                   return &wasmicc_prim_int;
    }
}

wasmicc_c_type *wasmicc_c_type_ptr(wasmicc_arena *arena, const wasmicc_c_type *pointee)
{
    wasmicc_c_type *ty = (wasmicc_c_type *)wasmicc_arena_calloc(arena, 1u, sizeof(wasmicc_c_type));
    if (ty == NULL) {
        return NULL;
    }
    ty->kind = WASMICC_CTYPE_PTR;
    ty->size = 4u;
    ty->align = 4u;
    ty->pointee = pointee;
    ty->is_complete = 1;
    return ty;
}

wasmicc_c_type *wasmicc_c_type_array(wasmicc_arena *arena, const wasmicc_c_type *elem, uint32_t len)
{
    wasmicc_c_type *ty = (wasmicc_c_type *)wasmicc_arena_calloc(arena, 1u, sizeof(wasmicc_c_type));
    if (ty == NULL) {
        return NULL;
    }
    ty->kind = WASMICC_CTYPE_ARRAY;
    ty->elem = elem;
    ty->array_len = len;
    ty->align = elem != NULL ? elem->align : 1u;
    ty->size = elem != NULL ? (elem->size * len) : 0u;
    ty->is_complete = (elem != NULL && elem->is_complete);
    return ty;
}

wasmicc_c_type *wasmicc_c_type_struct(wasmicc_arena *arena, const char *tag)
{
    wasmicc_c_type *ty = (wasmicc_c_type *)wasmicc_arena_calloc(arena, 1u, sizeof(wasmicc_c_type));
    if (ty == NULL) {
        return NULL;
    }
    ty->kind = WASMICC_CTYPE_STRUCT;
    ty->tag = tag;
    ty->align = 1u;
    ty->is_complete = 0;
    return ty;
}

wasmicc_c_type *wasmicc_c_type_union(wasmicc_arena *arena, const char *tag)
{
    wasmicc_c_type *ty = (wasmicc_c_type *)wasmicc_arena_calloc(arena, 1u, sizeof(wasmicc_c_type));
    if (ty == NULL) {
        return NULL;
    }
    ty->kind = WASMICC_CTYPE_UNION;
    ty->tag = tag;
    ty->align = 1u;
    ty->is_complete = 0;
    return ty;
}

wasmicc_c_type *wasmicc_c_type_func(
    wasmicc_arena *arena,
    const wasmicc_c_type *ret,
    const wasmicc_c_type **params,
    size_t param_count,
    int is_variadic
)
{
    wasmicc_c_type *ty = (wasmicc_c_type *)wasmicc_arena_calloc(arena, 1u, sizeof(wasmicc_c_type));
    if (ty == NULL) {
        return NULL;
    }
    ty->kind = WASMICC_CTYPE_FUNC;
    ty->size = 0u;
    ty->align = 1u;
    ty->ret = ret;
    ty->params = params;
    ty->param_count = param_count;
    ty->is_variadic = is_variadic;
    ty->is_complete = 1;
    return ty;
}

static void wasmicc_c_promote_anon_fields(
    wasmicc_arena *arena,
    wasmicc_c_type *ty,
    wasmicc_c_field *fields,
    size_t count
)
{
    size_t extra = 0u;
    size_t i;
    wasmicc_c_field *all;
    size_t out_idx;

    if (arena == NULL) {
        ty->fields = fields;
        ty->field_count = count;
        return;
    }
    for (i = 0u; i < count; ++i) {
        if (fields[i].is_anon && fields[i].type != NULL &&
            (fields[i].type->kind == WASMICC_CTYPE_STRUCT ||
             fields[i].type->kind == WASMICC_CTYPE_UNION)) {
            extra += fields[i].type->field_count;
        }
    }
    if (extra == 0u) {
        ty->fields = fields;
        ty->field_count = count;
        return;
    }
    all = (wasmicc_c_field *)wasmicc_arena_alloc(arena, (count + extra) * sizeof(wasmicc_c_field));
    if (all == NULL) {
        ty->fields = fields;
        ty->field_count = count;
        return;
    }
    memcpy(all, fields, count * sizeof(wasmicc_c_field));
    out_idx = count;
    for (i = 0u; i < count; ++i) {
        if (fields[i].is_anon && fields[i].type != NULL &&
            (fields[i].type->kind == WASMICC_CTYPE_STRUCT ||
             fields[i].type->kind == WASMICC_CTYPE_UNION)) {
            const wasmicc_c_type *sub = fields[i].type;
            size_t j;
            for (j = 0u; j < sub->field_count; ++j) {
                if (sub->fields[j].name != NULL) {
                    wasmicc_c_field pf = sub->fields[j];
                    pf.offset += fields[i].offset;
                    pf.is_promoted = 1;
                    all[out_idx++] = pf;
                }
            }
        }
    }
    ty->fields = all;
    ty->field_count = out_idx;
}

void wasmicc_c_type_layout_struct_arena(
    wasmicc_arena *arena, wasmicc_c_type *ty, wasmicc_c_field *fields, size_t count)
{
    uint32_t bit_cursor = 0u;
    uint32_t max_align = 1u;
    size_t i;

    if (ty == NULL) {
        return;
    }
    for (i = 0u; i < count; ++i) {
        uint32_t al = fields[i].type != NULL && fields[i].type->align > 0u
            ? fields[i].type->align : 1u;
        uint32_t sz = fields[i].type != NULL ? fields[i].type->size : 0u;
        if (fields[i].explicit_align > al) {
            al = fields[i].explicit_align;
        }
        if (fields[i].is_bitfield) {
            uint32_t unit_bits = (sz > 0u ? sz : 4u) * 8u;
            uint32_t align_bits = al * 8u;
            if (fields[i].bit_width == 0u) {
                uint32_t byte_off = wasmicc_align_up_u32((bit_cursor + 7u) / 8u, al);
                fields[i].offset = byte_off;
                fields[i].bit_offset = 0u;
                bit_cursor = byte_off * 8u;
            } else {
                uint32_t rem = bit_cursor % unit_bits;
                if (rem + fields[i].bit_width > unit_bits) {
                    bit_cursor = ((bit_cursor + align_bits - 1u) / align_bits) * align_bits;
                }
                fields[i].offset = (bit_cursor / unit_bits) * (sz > 0u ? sz : 4u);
                fields[i].bit_offset = (uint8_t)(bit_cursor % unit_bits);
                bit_cursor += fields[i].bit_width;
                if (al > max_align) {
                    max_align = al;
                }
            }
        } else {
            uint32_t byte_off = wasmicc_align_up_u32((bit_cursor + 7u) / 8u, al);
            fields[i].offset = byte_off;
            bit_cursor = (byte_off + sz) * 8u;
            if (al > max_align) {
                max_align = al;
            }
        }
    }
    wasmicc_c_promote_anon_fields(arena, ty, fields, count);
    ty->align = max_align;
    ty->size = wasmicc_align_up_u32((bit_cursor + 7u) / 8u, max_align);
    ty->is_complete = 1;
}

void wasmicc_c_type_layout_union_arena(
    wasmicc_arena *arena, wasmicc_c_type *ty, wasmicc_c_field *fields, size_t count)
{
    uint32_t max_size = 0u;
    uint32_t max_align = 1u;
    size_t i;

    if (ty == NULL) {
        return;
    }
    for (i = 0u; i < count; ++i) {
        uint32_t al = fields[i].type != NULL && fields[i].type->align > 0u
            ? fields[i].type->align : 1u;
        uint32_t sz = fields[i].type != NULL ? fields[i].type->size : 0u;
        if (fields[i].explicit_align > al) {
            al = fields[i].explicit_align;
        }
        fields[i].offset = 0u;
        if (sz > max_size) {
            max_size = sz;
        }
        if (al > max_align) {
            max_align = al;
        }
    }
    wasmicc_c_promote_anon_fields(arena, ty, fields, count);
    ty->align = max_align;
    ty->size = wasmicc_align_up_u32(max_size, max_align);
    ty->is_complete = 1;
}

void wasmicc_c_type_layout_struct(wasmicc_c_type *ty, wasmicc_c_field *fields, size_t count)
{
    wasmicc_c_type_layout_struct_arena(NULL, ty, fields, count);
}

void wasmicc_c_type_layout_union(wasmicc_c_type *ty, wasmicc_c_field *fields, size_t count)
{
    wasmicc_c_type_layout_union_arena(NULL, ty, fields, count);
}

int wasmicc_c_type_is_int(const wasmicc_c_type *ty)
{
    if (ty == NULL) {
        return 0;
    }
    return ty->kind >= WASMICC_CTYPE_BOOL && ty->kind <= WASMICC_CTYPE_ULLONG;
}

int wasmicc_c_type_is_float(const wasmicc_c_type *ty)
{
    return ty != NULL && (ty->kind == WASMICC_CTYPE_FLOAT || ty->kind == WASMICC_CTYPE_DOUBLE);
}

int wasmicc_c_type_is_signed(const wasmicc_c_type *ty)
{
    if (ty == NULL) {
        return 0;
    }
    switch (ty->kind) {
    case WASMICC_CTYPE_CHAR:
    case WASMICC_CTYPE_SHORT:
    case WASMICC_CTYPE_INT:
    case WASMICC_CTYPE_LONG:
    case WASMICC_CTYPE_LLONG:
        return 1;
    default:
        return 0;
    }
}

/** Integer promotion (C99 6.3.1.1): types narrower than int become int. */
const wasmicc_c_type *wasmicc_c_type_promote(const wasmicc_c_type *ty)
{
    if (ty != NULL && ty->kind >= WASMICC_CTYPE_BOOL && ty->kind <= WASMICC_CTYPE_USHORT) {
        return wasmicc_c_type_prim(WASMICC_CTYPE_INT);
    }
    return ty;
}

static int int_rank(wasmicc_c_type_kind k)
{
    switch (k) {
    case WASMICC_CTYPE_LONG: case WASMICC_CTYPE_ULONG: return 2;
    case WASMICC_CTYPE_LLONG: case WASMICC_CTYPE_ULLONG: return 3;
    default: return 1;
    }
}

static wasmicc_c_type_kind to_unsigned(wasmicc_c_type_kind k)
{
    switch (k) {
    case WASMICC_CTYPE_INT: return WASMICC_CTYPE_UINT;
    case WASMICC_CTYPE_LONG: return WASMICC_CTYPE_ULONG;
    case WASMICC_CTYPE_LLONG: return WASMICC_CTYPE_ULLONG;
    default: return k;
    }
}

/** Usual arithmetic conversions (C99 6.3.1.8); non-arithmetic operands return a unchanged. */
const wasmicc_c_type *wasmicc_c_type_usual_arith(const wasmicc_c_type *a, const wasmicc_c_type *b)
{
    int sa, sb;
    if (a == NULL || b == NULL) return a != NULL ? a : b;
    if (!(wasmicc_c_type_is_int(a) || wasmicc_c_type_is_float(a)) ||
        !(wasmicc_c_type_is_int(b) || wasmicc_c_type_is_float(b))) {
        return a;
    }
    if (a->kind == WASMICC_CTYPE_DOUBLE || b->kind == WASMICC_CTYPE_DOUBLE) return wasmicc_c_type_prim(WASMICC_CTYPE_DOUBLE);
    if (a->kind == WASMICC_CTYPE_FLOAT || b->kind == WASMICC_CTYPE_FLOAT) return wasmicc_c_type_prim(WASMICC_CTYPE_FLOAT);
    a = wasmicc_c_type_promote(a);
    b = wasmicc_c_type_promote(b);
    if (a->kind == b->kind) return a;
    sa = wasmicc_c_type_is_signed(a);
    sb = wasmicc_c_type_is_signed(b);
    if (sa == sb) return int_rank(a->kind) >= int_rank(b->kind) ? a : b;
    {
        const wasmicc_c_type *s = sa ? a : b;
        const wasmicc_c_type *u = sa ? b : a;
        if (int_rank(u->kind) >= int_rank(s->kind)) return u;
        if (s->size > u->size) return s;
        return wasmicc_c_type_prim(to_unsigned(s->kind));
    }
}

int wasmicc_c_type_is_ptr(const wasmicc_c_type *ty)
{
    return ty != NULL && ty->kind == WASMICC_CTYPE_PTR;
}

int wasmicc_c_type_is_scalar(const wasmicc_c_type *ty)
{
    if (ty == NULL) {
        return 0;
    }
    return (ty->kind >= WASMICC_CTYPE_BOOL && ty->kind <= WASMICC_CTYPE_PTR);
}

static const wasmicc_c_type wasmicc_prim_schar =
    { WASMICC_CTYPE_CHAR, 1u, 1u, NULL, NULL, 0u, NULL, NULL, 0u, 1, NULL, NULL, 0u, 0, 1, 0 };

/** 'signed char': laid out and computed like char, distinct only in _Generic. */
const wasmicc_c_type *wasmicc_c_type_schar(void)
{
    return &wasmicc_prim_schar;
}

/** Type compatibility for _Generic: like equality, but signed char and pointee const count. */
int wasmicc_c_type_generic_match(const wasmicc_c_type *a, const wasmicc_c_type *b)
{
    if (a == NULL || b == NULL) return a == b;
    if (a->kind == WASMICC_CTYPE_CHAR && b->kind == WASMICC_CTYPE_CHAR) return a->is_schar == b->is_schar;
    if (a->kind == WASMICC_CTYPE_PTR && b->kind == WASMICC_CTYPE_PTR) {
        return a->pointee_const == b->pointee_const && wasmicc_c_type_generic_match(a->pointee, b->pointee);
    }
    return wasmicc_c_type_equal(a, b);
}

int wasmicc_c_type_equal(const wasmicc_c_type *a, const wasmicc_c_type *b)
{
    size_t i;
    if (a == b) {
        return 1;
    }
    if (a == NULL || b == NULL || a->kind != b->kind) {
        return 0;
    }
    switch (a->kind) {
    case WASMICC_CTYPE_PTR:
        return wasmicc_c_type_equal(a->pointee, b->pointee);
    case WASMICC_CTYPE_ARRAY:
        return a->array_len == b->array_len && wasmicc_c_type_equal(a->elem, b->elem);
    case WASMICC_CTYPE_STRUCT:
    case WASMICC_CTYPE_UNION:
        return a == b;
    case WASMICC_CTYPE_FUNC:
        if (a->param_count != b->param_count || a->is_variadic != b->is_variadic ||
            !wasmicc_c_type_equal(a->ret, b->ret)) {
            return 0;
        }
        for (i = 0u; i < a->param_count; ++i) {
            if (!wasmicc_c_type_equal(a->params[i], b->params[i])) {
                return 0;
            }
        }
        return 1;
    default:
        return 1;
    }
}

const wasmicc_c_field *wasmicc_c_type_find_field(const wasmicc_c_type *ty, const char *name)
{
    size_t i;
    if (ty == NULL || name == NULL ||
        (ty->kind != WASMICC_CTYPE_STRUCT && ty->kind != WASMICC_CTYPE_UNION)) {
        return NULL;
    }
    for (i = 0u; i < ty->field_count; ++i) {
        if (ty->fields[i].name != NULL && strcmp(ty->fields[i].name, name) == 0) {
            return &ty->fields[i];
        }
    }
    return NULL;
}
