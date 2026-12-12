#ifndef WASMICC_CPP_PARSER_H
#define WASMICC_CPP_PARSER_H

#include "cpp_ast.h"
#include "pp/token.h"
#include "source/arena.h"
#include "source/diag.h"

int wasmicc_cpp_parse(
    wasmicc_arena *arena,
    wasmicc_diag_list *diags,
    const wasmicc_tok *tokens,
    size_t token_count,
    wasmicc_cpp_tu *out_tu
);

#endif /* WASMICC_CPP_PARSER_H */
