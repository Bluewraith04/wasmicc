#ifndef WASMICC_CPP_TYPE_H
#define WASMICC_CPP_TYPE_H

#include "source/arena.h"

#include <stddef.h>
#include <stdint.h>

typedef struct wasmicc_cpp_type wasmicc_cpp_type;
typedef struct wasmicc_cpp_sym wasmicc_cpp_sym;

typedef enum wasmicc_cpp_type_kind {
    WASMICC_CPPTYPE_VOID = 0,
    WASMICC_CPPTYPE_BOOL,
    WASMICC_CPPTYPE_CHAR,
    WASMICC_CPPTYPE_UCHAR,
    WASMICC_CPPTYPE_SHORT,
    WASMICC_CPPTYPE_USHORT,
    WASMICC_CPPTYPE_INT,
    WASMICC_CPPTYPE_UINT,
    WASMICC_CPPTYPE_LONG,
    WASMICC_CPPTYPE_ULONG,
    WASMICC_CPPTYPE_LLONG,
    WASMICC_CPPTYPE_ULLONG,
    WASMICC_CPPTYPE_FLOAT,
    WASMICC_CPPTYPE_DOUBLE,
    WASMICC_CPPTYPE_PTR,
    WASMICC_CPPTYPE_LREF,
    WASMICC_CPPTYPE_RREF,
    WASMICC_CPPTYPE_ARRAY,
    WASMICC_CPPTYPE_FUNC,
    WASMICC_CPPTYPE_CLASS,
    WASMICC_CPPTYPE_ENUM,
    WASMICC_CPPTYPE_AUTO
} wasmicc_cpp_type_kind;

typedef enum wasmicc_cpp_access {
    WASMICC_CPPACC_PUBLIC = 0,
    WASMICC_CPPACC_PRIVATE,
    WASMICC_CPPACC_PROTECTED
} wasmicc_cpp_access;

typedef struct wasmicc_cpp_field {
    const char *name;
    const wasmicc_cpp_type *type;
    uint32_t offset;
    wasmicc_cpp_access access;
    int is_static;
} wasmicc_cpp_field;

typedef struct wasmicc_cpp_method {
    const char *name;
    const char *mangled_name;
    const wasmicc_cpp_type *func_type;
    wasmicc_cpp_access access;
    int is_ctor;
    int is_dtor;
    int is_virtual;
    int is_pure_virtual;
    int is_override;
    int is_final;
    int is_static;
    int is_const;
    int is_deleted;
    int is_defaulted;
    int32_t vtable_slot;
    wasmicc_cpp_sym *sym;
} wasmicc_cpp_method;

typedef struct wasmicc_cpp_vtable_slot {
    const char *name;
    const wasmicc_cpp_type *func_type;
    wasmicc_cpp_method *impl_method;
    int is_dtor;
    int is_pure_virtual;
} wasmicc_cpp_vtable_slot;

struct wasmicc_cpp_type {
    wasmicc_cpp_type_kind kind;
    uint32_t size;
    uint32_t align;
    int is_const;
    int is_class_kw;
    int is_scoped_enum;
    const char *tag;
    const char *ns_prefix;

    const wasmicc_cpp_type *pointee;
    const wasmicc_cpp_type *elem;
    uint32_t array_len;

    const wasmicc_cpp_type *ret;
    const wasmicc_cpp_type *const *params;
    size_t param_count;
    int is_variadic;
    int is_const_method;

    wasmicc_cpp_type *base_class;
    wasmicc_cpp_field *fields;
    size_t field_count;
    wasmicc_cpp_method *methods;
    size_t method_count;
    wasmicc_cpp_vtable_slot *vtable;
    size_t vtable_count;
    int has_vptr;
    int is_complete;
    int is_abstract;
};

const wasmicc_cpp_type *wasmicc_cpp_type_prim(wasmicc_cpp_type_kind kind);
wasmicc_cpp_type *wasmicc_cpp_type_ptr(wasmicc_arena *arena, const wasmicc_cpp_type *pointee);
wasmicc_cpp_type *wasmicc_cpp_type_lref(wasmicc_arena *arena, const wasmicc_cpp_type *pointee);
wasmicc_cpp_type *wasmicc_cpp_type_rref(wasmicc_arena *arena, const wasmicc_cpp_type *pointee);
wasmicc_cpp_type *wasmicc_cpp_type_array(wasmicc_arena *arena, const wasmicc_cpp_type *elem, uint32_t len);
wasmicc_cpp_type *wasmicc_cpp_type_func(
    wasmicc_arena *arena,
    const wasmicc_cpp_type *ret,
    const wasmicc_cpp_type *const *params,
    size_t param_count,
    int is_variadic,
    int is_const_method
);
wasmicc_cpp_type *wasmicc_cpp_type_class(
    wasmicc_arena *arena,
    const char *tag,
    const char *ns_prefix,
    int is_class_kw
);
wasmicc_cpp_type *wasmicc_cpp_type_enum(
    wasmicc_arena *arena,
    const char *tag,
    const char *ns_prefix,
    int is_scoped
);

void wasmicc_cpp_type_layout_class(wasmicc_arena *arena, wasmicc_cpp_type *cls);
const wasmicc_cpp_type *wasmicc_cpp_type_strip_ref(const wasmicc_cpp_type *ty);
int wasmicc_cpp_type_is_ref(const wasmicc_cpp_type *ty);
int wasmicc_cpp_type_is_int(const wasmicc_cpp_type *ty);
int wasmicc_cpp_type_is_float(const wasmicc_cpp_type *ty);
int wasmicc_cpp_type_is_scalar(const wasmicc_cpp_type *ty);
int wasmicc_cpp_type_is_signed(const wasmicc_cpp_type *ty);
int wasmicc_cpp_type_same(const wasmicc_cpp_type *a, const wasmicc_cpp_type *b);
int wasmicc_cpp_type_is_derived_from(const wasmicc_cpp_type *derived, const wasmicc_cpp_type *base);

const char *wasmicc_cpp_mangle(
    wasmicc_arena *arena,
    const char *ns_prefix,
    const char *class_name,
    const char *fn_name,
    const wasmicc_cpp_type *const *params,
    size_t param_count,
    int is_const_method,
    int is_extern_c
);

#endif /* WASMICC_CPP_TYPE_H */
