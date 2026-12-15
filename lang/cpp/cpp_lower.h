#ifndef WASMICC_CPP_LOWER_H
#define WASMICC_CPP_LOWER_H

#include "cpp_ast.h"
#include "ir/ir.h"
#include "source/arena.h"
#include "source/diag.h"

int wasmicc_cpp_lower(
    wasmicc_arena *arena,
    wasmicc_diag_list *diags,
    const wasmicc_cpp_tu *tu,
    int debug_info,
    int trap_signed_overflow,
    wasmicc_ir_module *out_mod
);

#endif /* WASMICC_CPP_LOWER_H */
