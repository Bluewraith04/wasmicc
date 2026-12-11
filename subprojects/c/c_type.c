#include "c_type.h"

#include <string.h>

static uint32_t wasmicc_align_up_u32(uint32_t v, uint32_t align)
{
    if (align <= 1u) {
        return v;
    }
    return (v + align - 1u) & ~(align - 1u);
}

#define PRIM_TYPE(k, sz, al) { (k), (sz), (al), NULL, NULL, 0u, NULL, NULL, 0u, 1, NULL, NULL, 0u, 0 }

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

void wasmicc_c_type_layout_struct(wasmicc_c_type *ty, wasmicc_c_field *fields, size_t count)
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
    ty->fields = fields;
    ty->field_count = count;
    ty->align = max_align;
    ty->size = wasmicc_align_up_u32((bit_cursor + 7u) / 8u, max_align);
    ty->is_complete = 1;
}

void wasmicc_c_type_layout_union(wasmicc_c_type *ty, wasmicc_c_field *fields, size_t count)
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
        fields[i].offset = 0u;
        if (sz > max_size) {
            max_size = sz;
        }
        if (al > max_align) {
            max_align = al;
        }
    }
    ty->fields = fields;
    ty->field_count = count;
    ty->align = max_align;
    ty->size = wasmicc_align_up_u32(max_size, max_align);
    ty->is_complete = 1;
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
