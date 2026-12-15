#ifndef WASMICC_C_TYPE_H
#define WASMICC_C_TYPE_H

#include "source/arena.h"

#include <stddef.h>
#include <stdint.h>

typedef struct wasmicc_c_type wasmicc_c_type;

typedef enum wasmicc_c_type_kind {
    WASMICC_CTYPE_VOID = 0,
    WASMICC_CTYPE_BOOL,
    WASMICC_CTYPE_CHAR,
    WASMICC_CTYPE_UCHAR,
    WASMICC_CTYPE_SHORT,
    WASMICC_CTYPE_USHORT,
    WASMICC_CTYPE_INT,
    WASMICC_CTYPE_UINT,
    WASMICC_CTYPE_LONG,
    WASMICC_CTYPE_ULONG,
    WASMICC_CTYPE_LLONG,
    WASMICC_CTYPE_ULLONG,
    WASMICC_CTYPE_FLOAT,
    WASMICC_CTYPE_DOUBLE,
    WASMICC_CTYPE_PTR,
    WASMICC_CTYPE_ARRAY,
    WASMICC_CTYPE_STRUCT,
    WASMICC_CTYPE_UNION,
    WASMICC_CTYPE_FUNC,
    WASMICC_CTYPE_V128
} wasmicc_c_type_kind;

typedef struct wasmicc_c_field {
    const char *name;
    const wasmicc_c_type *type;
    uint32_t offset;
    uint32_t explicit_align;
    int is_bitfield;
    int is_anon;
    int is_promoted;
    uint8_t bit_width;
    uint8_t bit_offset;
} wasmicc_c_field;

struct wasmicc_c_type {
    wasmicc_c_type_kind kind;
    uint32_t size;
    uint32_t align;
    const wasmicc_c_type *pointee;
    const wasmicc_c_type *elem;
    uint32_t array_len;
    const char *tag;
    wasmicc_c_field *fields;
    size_t field_count;
    int is_complete;
    const wasmicc_c_type *ret;
    const wasmicc_c_type **params;
    size_t param_count;
    int is_variadic;
    int is_schar;      /* char written as 'signed char' (same layout, distinct in _Generic) */
    int pointee_const; /* pointer to const-qualified type (only _Generic looks at it) */
};

const wasmicc_c_type *wasmicc_c_type_prim(wasmicc_c_type_kind kind);
wasmicc_c_type *wasmicc_c_type_ptr(wasmicc_arena *arena, const wasmicc_c_type *pointee);
wasmicc_c_type *wasmicc_c_type_array(wasmicc_arena *arena, const wasmicc_c_type *elem, uint32_t len);
wasmicc_c_type *wasmicc_c_type_struct(wasmicc_arena *arena, const char *tag);
wasmicc_c_type *wasmicc_c_type_union(wasmicc_arena *arena, const char *tag);
wasmicc_c_type *wasmicc_c_type_func(
    wasmicc_arena *arena,
    const wasmicc_c_type *ret,
    const wasmicc_c_type **params,
    size_t param_count,
    int is_variadic
);

void wasmicc_c_type_layout_struct_arena(
    wasmicc_arena *arena, wasmicc_c_type *ty, wasmicc_c_field *fields, size_t count);
void wasmicc_c_type_layout_union_arena(
    wasmicc_arena *arena, wasmicc_c_type *ty, wasmicc_c_field *fields, size_t count);
void wasmicc_c_type_layout_struct(wasmicc_c_type *ty, wasmicc_c_field *fields, size_t count);
void wasmicc_c_type_layout_union(wasmicc_c_type *ty, wasmicc_c_field *fields, size_t count);

int wasmicc_c_type_is_int(const wasmicc_c_type *ty);
int wasmicc_c_type_is_float(const wasmicc_c_type *ty);
int wasmicc_c_type_is_signed(const wasmicc_c_type *ty);
int wasmicc_c_type_is_ptr(const wasmicc_c_type *ty);
const wasmicc_c_type *wasmicc_c_type_promote(const wasmicc_c_type *ty);
const wasmicc_c_type *wasmicc_c_type_usual_arith(const wasmicc_c_type *a, const wasmicc_c_type *b);
int wasmicc_c_type_is_scalar(const wasmicc_c_type *ty);
int wasmicc_c_type_equal(const wasmicc_c_type *a, const wasmicc_c_type *b);
int wasmicc_c_type_generic_match(const wasmicc_c_type *a, const wasmicc_c_type *b);
const wasmicc_c_type *wasmicc_c_type_schar(void);
const wasmicc_c_field *wasmicc_c_type_find_field(const wasmicc_c_type *ty, const char *name);

#endif /* WASMICC_C_TYPE_H */
