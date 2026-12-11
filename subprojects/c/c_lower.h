#ifndef WASMICC_C_LOWER_H
#define WASMICC_C_LOWER_H

#include "c_ast.h"
#include "ir/ir.h"
#include "source/arena.h"
#include "source/diag.h"

int wasmicc_c_lower(
    wasmicc_arena *arena,
    wasmicc_diag_list *diags,
    const wasmicc_c_tu *tu,
    int debug_info,
    int trap_signed_overflow,
    wasmicc_ir_module *out_mod
);

#endif /* WASMICC_C_LOWER_H */
