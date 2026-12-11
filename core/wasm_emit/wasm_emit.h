#ifndef WASMICC_WASM_EMIT_H
#define WASMICC_WASM_EMIT_H

#include "ir/ir.h"
#include "source/arena.h"

#include <stddef.h>
#include <stdint.h>

int wasmicc_wasm_emit(
    wasmicc_arena *arena,
    const wasmicc_ir_module *mod,
    uint8_t **out_bytes,
    size_t *out_len
);

#endif /* WASMICC_WASM_EMIT_H */
