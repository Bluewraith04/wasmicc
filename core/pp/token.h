#ifndef WASMICC_PP_TOKEN_H
#define WASMICC_PP_TOKEN_H

#include "source/source.h"

#include <stddef.h>
#include <stdint.h>

typedef enum wasmicc_tok_kind {
    WASMICC_TOK_EOF = 0,
    WASMICC_TOK_IDENT,
    WASMICC_TOK_KEYWORD,
    WASMICC_TOK_INT_LIT,
    WASMICC_TOK_FLOAT_LIT,
    WASMICC_TOK_CHAR_LIT,
    WASMICC_TOK_STR_LIT,
    WASMICC_TOK_PUNCT,
    WASMICC_TOK_HEADER_NAME,
    WASMICC_TOK_INVALID
} wasmicc_tok_kind;

enum {
    WASMICC_TOK_BOL = 1u,
    WASMICC_TOK_SPACE = 2u,
    WASMICC_TOK_FROM_MACRO = 4u,
    WASMICC_TOK_NOEXPAND = 8u   /* identifier named a macro being expanded: never expand it again */
};

typedef struct wasmicc_tok {
    wasmicc_tok_kind kind;
    uint16_t subkind;
    uint8_t flags;
    wasmicc_span span;
    wasmicc_span macro_def_span;
    const char *text;
    uint32_t text_len;
} wasmicc_tok;

typedef struct wasmicc_kw_entry {
    const char *text;
    uint16_t id;
} wasmicc_kw_entry;

typedef struct wasmicc_punct_entry {
    const char *text;
    uint16_t id;
} wasmicc_punct_entry;

typedef struct wasmicc_lex_tables {
    const wasmicc_kw_entry *keywords;
    size_t keyword_count;
    const wasmicc_punct_entry *punctuators;
    size_t punctuator_count;
} wasmicc_lex_tables;

#endif /* WASMICC_PP_TOKEN_H */
