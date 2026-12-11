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
    WASMICC_IR_F64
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

    WASMICC_OP_BLOCK,
    WASMICC_OP_LOOP,
    WASMICC_OP_IF,
    WASMICC_OP_ELSE,
    WASMICC_OP_END,
    WASMICC_OP_BR,
    WASMICC_OP_BR_IF,
    WASMICC_OP_RETURN,
    WASMICC_OP_DROP,
    WASMICC_OP_CALL,
    WASMICC_OP_UNREACHABLE
} wasmicc_ir_op_kind;

typedef struct wasmicc_ir_op {
    wasmicc_ir_op_kind kind;
    union {
        int32_t i32;
        int64_t i64;
        uint32_t u32;
        wasmicc_ir_vtype block_type;
    } imm;
} wasmicc_ir_op;

typedef struct wasmicc_ir_func {
    uint32_t index;
    const char *name;
    const char *export_name;
    const char *import_module;
    const char *import_name;
    int is_import;

    wasmicc_ir_vtype *param_types;
    size_t param_count;
    wasmicc_ir_vtype ret_type;

    wasmicc_ir_vtype *local_types;
    size_t local_count;
    size_t local_cap;

    uint32_t frame_size;

    wasmicc_ir_op *ops;
    size_t op_count;
    size_t op_cap;
} wasmicc_ir_func;

typedef struct wasmicc_ir_module {
    wasmicc_arena *arena;
    wasmicc_ir_func **funcs;
    size_t func_count;
    size_t func_cap;

    uint32_t data_base;
    uint8_t *data_bytes;
    size_t data_len;
    size_t data_cap;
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

uint32_t wasmicc_ir_add_data(
    wasmicc_ir_module *mod,
    const void *bytes,
    size_t len,
    uint32_t align
);

uint32_t wasmicc_ir_func_add_local(wasmicc_ir_func *fn, wasmicc_ir_vtype ty);
uint32_t wasmicc_ir_func_alloc_frame(wasmicc_ir_func *fn, uint32_t size, uint32_t align);

void wasmicc_ir_emit(wasmicc_ir_module *mod, wasmicc_ir_func *fn, wasmicc_ir_op_kind kind);
void wasmicc_ir_emit_i32(wasmicc_ir_module *mod, wasmicc_ir_func *fn, wasmicc_ir_op_kind kind, int32_t val);
void wasmicc_ir_emit_i64(wasmicc_ir_module *mod, wasmicc_ir_func *fn, wasmicc_ir_op_kind kind, int64_t val);
void wasmicc_ir_emit_u32(wasmicc_ir_module *mod, wasmicc_ir_func *fn, wasmicc_ir_op_kind kind, uint32_t val);
void wasmicc_ir_emit_block(wasmicc_ir_module *mod, wasmicc_ir_func *fn, wasmicc_ir_op_kind kind, wasmicc_ir_vtype bt);

#endif /* WASMICC_IR_H */
