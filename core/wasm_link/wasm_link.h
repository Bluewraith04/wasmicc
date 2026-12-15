#ifndef WASMICC_WASM_LINK_H
#define WASMICC_WASM_LINK_H

#include "ir/ir.h"
#include "source/arena.h"
#include "source/diag.h"

#include <stddef.h>

typedef struct wasmicc_link_input {
    const char *filename;
    const wasmicc_ir_module *mod;
    int is_library; /* from -l: definitions yield to earlier ones (archive semantics) */
} wasmicc_link_input;

int wasmicc_link(
    wasmicc_arena *arena,
    const wasmicc_link_input *inputs,
    size_t input_count,
    wasmicc_ir_module *out_mod,
    wasmicc_write_fn err_write,
    void *err_user_data
);

#endif /* WASMICC_WASM_LINK_H */
