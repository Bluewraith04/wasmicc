#ifndef WASMICC_IR_H
#define WASMICC_IR_H

#include "source/arena.h"

#include <stddef.h>
#include <stdint.h>

typedef enum wasmicc_ir_vtype {
    WASMICC_IR_VOID = 0,
    WASMICC_IR_I32,
    WASMICC_IR_I64,
    WASMICC_IR_F32,
    WASMICC_IR_F64,
    WASMICC_IR_V128
} wasmicc_ir_vtype;

typedef enum wasmicc_ir_op_kind {
    WASMICC_OP_CONST_I32 = 0,
    WASMICC_OP_CONST_I64,
    WASMICC_OP_LOCAL_GET,
    WASMICC_OP_LOCAL_SET,
    WASMICC_OP_LOCAL_TEE,
    WASMICC_OP_FRAME_ADDR,
    WASMICC_OP_DATA_ADDR,

    WASMICC_OP_LOAD_I8_S,
    WASMICC_OP_LOAD_I8_U,
    WASMICC_OP_LOAD_I16_S,
    WASMICC_OP_LOAD_I16_U,
    WASMICC_OP_LOAD_I32,
    WASMICC_OP_LOAD_I64,
    WASMICC_OP_STORE_I8,
    WASMICC_OP_STORE_I16,
    WASMICC_OP_STORE_I32,
    WASMICC_OP_STORE_I64,

    WASMICC_OP_I32_ADD,
    WASMICC_OP_I32_SUB,
    WASMICC_OP_I32_MUL,
    WASMICC_OP_I32_DIV_S,
    WASMICC_OP_I32_DIV_U,
    WASMICC_OP_I32_REM_S,
    WASMICC_OP_I32_REM_U,
    WASMICC_OP_I32_AND,
    WASMICC_OP_I32_OR,
    WASMICC_OP_I32_XOR,
    WASMICC_OP_I32_SHL,
    WASMICC_OP_I32_SHR_S,
    WASMICC_OP_I32_SHR_U,
    WASMICC_OP_I32_EQZ,
    WASMICC_OP_I32_EQ,
    WASMICC_OP_I32_NE,
    WASMICC_OP_I32_LT_S,
    WASMICC_OP_I32_LT_U,
    WASMICC_OP_I32_LE_S,
    WASMICC_OP_I32_LE_U,
    WASMICC_OP_I32_GT_S,
    WASMICC_OP_I32_GT_U,
    WASMICC_OP_I32_GE_S,
    WASMICC_OP_I32_GE_U,
    WASMICC_OP_I32_EXTEND8_S,
    WASMICC_OP_I32_EXTEND16_S,

    WASMICC_OP_I64_ADD,
    WASMICC_OP_I64_SUB,
    WASMICC_OP_I64_MUL,
    WASMICC_OP_I64_DIV_S,
    WASMICC_OP_I64_DIV_U,
    WASMICC_OP_I64_REM_S,
    WASMICC_OP_I64_REM_U,
    WASMICC_OP_I64_AND,
    WASMICC_OP_I64_OR,
    WASMICC_OP_I64_XOR,
    WASMICC_OP_I64_SHL,
    WASMICC_OP_I64_SHR_S,
    WASMICC_OP_I64_SHR_U,
    WASMICC_OP_I64_EQZ,
    WASMICC_OP_I64_EQ,
    WASMICC_OP_I64_NE,
    WASMICC_OP_I64_LT_S,
    WASMICC_OP_I64_LT_U,
    WASMICC_OP_I64_LE_S,
    WASMICC_OP_I64_LE_U,
    WASMICC_OP_I64_GT_S,
    WASMICC_OP_I64_GT_U,
    WASMICC_OP_I64_GE_S,
    WASMICC_OP_I64_GE_U,

    WASMICC_OP_I32_WRAP_I64,
    WASMICC_OP_I64_EXTEND_I32_S,
    WASMICC_OP_I64_EXTEND_I32_U,

    WASMICC_OP_CONST_F32,
    WASMICC_OP_CONST_F64,
    WASMICC_OP_LOAD_F32,
    WASMICC_OP_LOAD_F64,
    WASMICC_OP_STORE_F32,
    WASMICC_OP_STORE_F64,

    WASMICC_OP_F32_NEG,
    WASMICC_OP_F32_ADD,
    WASMICC_OP_F32_SUB,
    WASMICC_OP_F32_MUL,
    WASMICC_OP_F32_DIV,
    WASMICC_OP_F32_EQ,
    WASMICC_OP_F32_NE,
    WASMICC_OP_F32_LT,
    WASMICC_OP_F32_LE,
    WASMICC_OP_F32_GT,
    WASMICC_OP_F32_GE,

    WASMICC_OP_F64_NEG,
    WASMICC_OP_F64_ADD,
    WASMICC_OP_F64_SUB,
    WASMICC_OP_F64_MUL,
    WASMICC_OP_F64_DIV,
    WASMICC_OP_F64_EQ,
    WASMICC_OP_F64_NE,
    WASMICC_OP_F64_LT,
    WASMICC_OP_F64_LE,
    WASMICC_OP_F64_GT,
    WASMICC_OP_F64_GE,
    WASMICC_OP_F32_ABS,
    WASMICC_OP_F32_CEIL,
    WASMICC_OP_F32_FLOOR,
    WASMICC_OP_F32_TRUNC,
    WASMICC_OP_F32_NEAREST,
    WASMICC_OP_F32_SQRT,
    WASMICC_OP_F32_COPYSIGN,
    WASMICC_OP_F64_ABS,
    WASMICC_OP_F64_CEIL,
    WASMICC_OP_F64_FLOOR,
    WASMICC_OP_F64_TRUNC,
    WASMICC_OP_F64_NEAREST,
    WASMICC_OP_F64_SQRT,
    WASMICC_OP_F64_COPYSIGN,

    WASMICC_OP_F32_CONVERT_I32_S,
    WASMICC_OP_F32_CONVERT_I32_U,
    WASMICC_OP_F32_CONVERT_I64_S,
    WASMICC_OP_F32_CONVERT_I64_U,
    WASMICC_OP_F32_DEMOTE_F64,
    WASMICC_OP_F64_CONVERT_I32_S,
    WASMICC_OP_F64_CONVERT_I32_U,
    WASMICC_OP_F64_CONVERT_I64_S,
    WASMICC_OP_F64_CONVERT_I64_U,
    WASMICC_OP_F64_PROMOTE_F32,
    WASMICC_OP_I32_TRUNC_SAT_F32_S,
    WASMICC_OP_I32_TRUNC_SAT_F32_U,
    WASMICC_OP_I32_TRUNC_SAT_F64_S,
    WASMICC_OP_I32_TRUNC_SAT_F64_U,
    WASMICC_OP_I64_TRUNC_SAT_F32_S,
    WASMICC_OP_I64_TRUNC_SAT_F32_U,
    WASMICC_OP_I64_TRUNC_SAT_F64_S,
    WASMICC_OP_I64_TRUNC_SAT_F64_U,

    WASMICC_OP_BLOCK,
    WASMICC_OP_LOOP,
    WASMICC_OP_IF,
    WASMICC_OP_ELSE,
    WASMICC_OP_END,
    WASMICC_OP_BR,
    WASMICC_OP_BR_IF,
    WASMICC_OP_BR_TABLE,
    WASMICC_OP_RETURN,
    WASMICC_OP_DROP,
    WASMICC_OP_CALL,
    WASMICC_OP_CALL_INDIRECT,
    WASMICC_OP_MEMORY_COPY,
    WASMICC_OP_MEMORY_FILL,
    WASMICC_OP_SP_GET,
    WASMICC_OP_SP_SET,
    WASMICC_OP_FUNC_ADDR,
    WASMICC_OP_MEMORY_SIZE,
    WASMICC_OP_MEMORY_GROW,
    WASMICC_OP_DATA_END,
    WASMICC_OP_HEAP_BASE,
    WASMICC_OP_UNREACHABLE,

    WASMICC_OP_SIMD_OP,
    WASMICC_OP_SIMD_MEM,
    WASMICC_OP_SIMD_LANE,
    WASMICC_OP_SIMD_MEM_LANE,
    WASMICC_OP_SIMD_CONST16
} wasmicc_ir_op_kind;

typedef struct wasmicc_ir_br_table {
    const uint32_t *targets;
    uint32_t target_count;
    uint32_t default_target;
} wasmicc_ir_br_table;

typedef struct wasmicc_ir_sig {
    wasmicc_ir_vtype *params;
    size_t param_count;
    wasmicc_ir_vtype ret_type;
} wasmicc_ir_sig;

typedef struct wasmicc_ir_op {
    wasmicc_ir_op_kind kind;
    union {
        int32_t i32;
        int64_t i64;
        uint32_t u32;
        float f32;
        double f64;
        wasmicc_ir_vtype block_type;
        wasmicc_ir_br_table br_table;
        const uint8_t *simd16;
    } imm;
} wasmicc_ir_op;

typedef enum wasmicc_ir_reloc_kind {
    WASMICC_RELOC_DATA = 0,
    WASMICC_RELOC_FUNC
} wasmicc_ir_reloc_kind;

typedef struct wasmicc_ir_reloc {
    uint32_t offset;
    wasmicc_ir_reloc_kind kind;
    uint32_t target_id;
    uint32_t addend;
} wasmicc_ir_reloc;

typedef struct wasmicc_ir_frame_var {
    const char *name;
    uint32_t offset;
    uint32_t size;
    const char *type_name;
} wasmicc_ir_frame_var;

typedef struct wasmicc_ir_data_obj {
    uint32_t id;
    const char *name;
    const char *type_name;
    int is_static;
    int is_extern;
    uint32_t align;
    uint32_t size;
    uint8_t *bytes;
    wasmicc_ir_reloc *relocs;
    size_t reloc_count;
    size_t reloc_cap;
} wasmicc_ir_data_obj;

typedef struct wasmicc_ir_func {
    uint32_t index;
    const char *name;
    const char *export_name;
    const char *import_module;
    const char *import_name;
    int is_import;
    int is_extern;
    int is_static;

    wasmicc_ir_vtype *param_types;
    size_t param_count;
    wasmicc_ir_vtype ret_type;

    wasmicc_ir_vtype *local_types;
    size_t local_count;
    size_t local_cap;

    uint32_t frame_size;
    wasmicc_ir_frame_var *frame_vars;
    size_t frame_var_count;
    size_t frame_var_cap;

    wasmicc_ir_op *ops;
    size_t op_count;
    size_t op_cap;
} wasmicc_ir_func;

typedef struct wasmicc_ir_debug_ext {
    uint8_t kind;
    const char *name;
    const char *detail;
} wasmicc_ir_debug_ext;

typedef struct wasmicc_ir_module {
    wasmicc_arena *arena;
    wasmicc_ir_func **funcs;
    size_t func_count;
    size_t func_cap;

    uint32_t data_base;
    uint8_t *data_bytes;
    size_t data_len;
    size_t data_cap;

    wasmicc_ir_data_obj *data_objs;
    size_t data_obj_count;
    size_t data_obj_cap;

    uint32_t *table_funcs;
    size_t table_func_count;
    size_t table_func_cap;

    wasmicc_ir_sig *indirect_sigs;
    size_t indirect_sig_count;
    size_t indirect_sig_cap;

    wasmicc_ir_debug_ext *debug_ext;
    size_t debug_ext_count;
    size_t debug_ext_cap;

    int debug_info;
} wasmicc_ir_module;

void wasmicc_ir_module_init(wasmicc_ir_module *mod, wasmicc_arena *arena);

wasmicc_ir_func *wasmicc_ir_add_import(
    wasmicc_ir_module *mod,
    const char *name,
    const char *import_module,
    const char *import_name,
    const wasmicc_ir_vtype *param_types,
    size_t param_count,
    wasmicc_ir_vtype ret_type
);

wasmicc_ir_func *wasmicc_ir_add_func(
    wasmicc_ir_module *mod,
    const char *name,
    const char *export_name,
    const wasmicc_ir_vtype *param_types,
    size_t param_count,
    wasmicc_ir_vtype ret_type
);

wasmicc_ir_func *wasmicc_ir_add_extern_func(
    wasmicc_ir_module *mod,
    const char *name,
    const wasmicc_ir_vtype *param_types,
    size_t param_count,
    wasmicc_ir_vtype ret_type
);

uint32_t wasmicc_ir_add_data_obj(
    wasmicc_ir_module *mod,
    const char *name,
    int is_static,
    int is_extern,
    const void *bytes,
    size_t len,
    uint32_t align
);

void wasmicc_ir_data_add_reloc(
    wasmicc_ir_module *mod,
    uint32_t data_id,
    uint32_t offset,
    wasmicc_ir_reloc_kind kind,
    uint32_t target_id,
    uint32_t addend
);

uint32_t wasmicc_ir_add_data(
    wasmicc_ir_module *mod,
    const void *bytes,
    size_t len,
    uint32_t align
);

uint32_t wasmicc_ir_func_add_local(wasmicc_ir_func *fn, wasmicc_ir_vtype ty);
uint32_t wasmicc_ir_func_alloc_frame(wasmicc_ir_func *fn, uint32_t size, uint32_t align);
void wasmicc_ir_func_add_frame_var(
    wasmicc_ir_module *mod,
    wasmicc_ir_func *fn,
    const char *name,
    uint32_t offset,
    uint32_t size,
    const char *type_name
);

void wasmicc_ir_emit(wasmicc_ir_module *mod, wasmicc_ir_func *fn, wasmicc_ir_op_kind kind);
void wasmicc_ir_emit_i32(wasmicc_ir_module *mod, wasmicc_ir_func *fn, wasmicc_ir_op_kind kind, int32_t val);
void wasmicc_ir_emit_i64(wasmicc_ir_module *mod, wasmicc_ir_func *fn, wasmicc_ir_op_kind kind, int64_t val);
void wasmicc_ir_emit_u32(wasmicc_ir_module *mod, wasmicc_ir_func *fn, wasmicc_ir_op_kind kind, uint32_t val);
void wasmicc_ir_emit_f32(wasmicc_ir_module *mod, wasmicc_ir_func *fn, wasmicc_ir_op_kind kind, float val);
void wasmicc_ir_emit_f64(wasmicc_ir_module *mod, wasmicc_ir_func *fn, wasmicc_ir_op_kind kind, double val);
void wasmicc_ir_emit_block(wasmicc_ir_module *mod, wasmicc_ir_func *fn, wasmicc_ir_op_kind kind, wasmicc_ir_vtype bt);
void wasmicc_ir_emit_br_table(
    wasmicc_ir_module *mod,
    wasmicc_ir_func *fn,
    const uint32_t *targets,
    uint32_t target_count,
    uint32_t default_target
);
void wasmicc_ir_emit_call_indirect(wasmicc_ir_module *mod, wasmicc_ir_func *fn, uint32_t sig_idx);
void wasmicc_ir_emit_simd16(wasmicc_ir_module *mod, wasmicc_ir_func *fn, uint16_t sub_opcode, const uint8_t bytes[16]);

uint32_t wasmicc_ir_add_table_func(wasmicc_ir_module *mod, uint32_t func_idx);
uint32_t wasmicc_ir_add_indirect_sig(
    wasmicc_ir_module *mod,
    const wasmicc_ir_vtype *params,
    size_t param_count,
    wasmicc_ir_vtype ret_type
);

void wasmicc_ir_add_debug_ext(
    wasmicc_ir_module *mod,
    uint8_t kind,
    const char *name,
    const char *detail
);

#endif /* WASMICC_IR_H */
