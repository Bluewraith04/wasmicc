#ifndef WASMICC_WASM_OBJ_H
#define WASMICC_WASM_OBJ_H

#include "ir/ir.h"
#include "source/arena.h"

#include <stddef.h>
#include <stdint.h>

#define WASMICC_OBJ_MAGIC_0 'W'
#define WASMICC_OBJ_MAGIC_1 'I'
#define WASMICC_OBJ_MAGIC_2 'C'
#define WASMICC_OBJ_MAGIC_3 'O'
#define WASMICC_OBJ_FORMAT_VERSION 1u

int wasmicc_obj_write(
    wasmicc_arena *arena,
    const wasmicc_ir_module *mod,
    uint8_t **out_bytes,
    size_t *out_len
);

int wasmicc_obj_read(
    wasmicc_arena *arena,
    const uint8_t *bytes,
    size_t len,
    wasmicc_ir_module *out_mod,
    const char **out_err
);

#endif /* WASMICC_WASM_OBJ_H */
