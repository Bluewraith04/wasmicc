#ifndef WASMICC_PP_LEXER_H
#define WASMICC_PP_LEXER_H

#include "pp/token.h"
#include "source/arena.h"
#include "source/diag.h"
#include "source/source.h"

#include <stddef.h>

size_t wasmicc_lex_buffer(
    wasmicc_arena *arena,
    wasmicc_diag_list *diags,
    wasmicc_file_id file_id,
    const char *data,
    size_t len,
    const wasmicc_lex_tables *tables,
    wasmicc_tok **out_tokens
);

size_t wasmicc_lex_file(
    wasmicc_arena *arena,
    const wasmicc_source_mgr *src,
    wasmicc_diag_list *diags,
    wasmicc_file_id file_id,
    const wasmicc_lex_tables *tables,
    wasmicc_tok **out_tokens
);

#endif /* WASMICC_PP_LEXER_H */
