#include "pp/lexer.h"

#include <string.h>

static int wasmicc_is_alpha(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c >= 0x80u; /* UTF-8 identifier bytes */
}

static int wasmicc_is_digit(unsigned char c)
{
    return c >= '0' && c <= '9';
}

static int wasmicc_is_alnum(unsigned char c)
{
    return wasmicc_is_alpha(c) || wasmicc_is_digit(c);
}

static int wasmicc_is_ident_cont(unsigned char c)
{
    return wasmicc_is_alnum(c) || c == '$';
}

static int wasmicc_is_hex(unsigned char c)
{
    return wasmicc_is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static int wasmicc_has_line_splice(const char *data, size_t len)
{
    size_t i;
    for (i = 0u; i + 1u < len; ++i) {
        if (data[i] == '\\' && (data[i + 1u] == '\n' ||
            (data[i + 1u] == '\r' && i + 2u < len && data[i + 2u] == '\n'))) {
            return 1;
        }
    }
    return 0;
}

static int wasmicc_splice_lines(
    wasmicc_arena *arena,
    const char *data,
    size_t len,
    const char **out_buf,
    size_t *out_len,
    uint32_t **out_phys_offsets
)
{
    char *buf;
    uint32_t *phys;
    size_t i = 0u;
    size_t j = 0u;

    buf = (char *)wasmicc_arena_alloc(arena, len + 1u);
    phys = (uint32_t *)wasmicc_arena_alloc(arena, (len + 1u) * sizeof(uint32_t));
    if (buf == NULL || phys == NULL) {
        return 0;
    }

    while (i < len) {
        if (data[i] == '\\' && i + 1u < len && data[i + 1u] == '\n') {
            i += 2u;
            continue;
        }
        if (data[i] == '\\' && i + 2u < len && data[i + 1u] == '\r' && data[i + 2u] == '\n') {
            i += 3u;
            continue;
        }
        buf[j] = data[i];
        phys[j] = (uint32_t)i;
        i++;
        j++;
    }
    buf[j] = '\0';
    phys[j] = (uint32_t)len;

    *out_buf = buf;
    *out_len = j;
    *out_phys_offsets = phys;
    return 1;
}

typedef struct wasmicc_tok_vec {
    wasmicc_arena *arena;
    wasmicc_tok *items;
    size_t count;
    size_t cap;
} wasmicc_tok_vec;

static int wasmicc_tok_vec_push(wasmicc_tok_vec *vec, const wasmicc_tok *tok)
{
    if (vec->count == vec->cap) {
        size_t new_cap = vec->cap == 0u ? 64u : vec->cap * 2u;
        wasmicc_tok *new_items = (wasmicc_tok *)wasmicc_arena_alloc(
            vec->arena, new_cap * sizeof(wasmicc_tok));
        if (new_items == NULL) {
            return 0;
        }
        if (vec->count > 0u) {
            memcpy(new_items, vec->items, vec->count * sizeof(wasmicc_tok));
        }
        vec->items = new_items;
        vec->cap = new_cap;
    }
    vec->items[vec->count++] = *tok;
    return 1;
}

static size_t wasmicc_match_punctuator(
    const char *p,
    size_t rem,
    const wasmicc_lex_tables *tables,
    uint16_t *out_id
)
{
    size_t best_len = 0u;
    uint16_t best_id = 0u;
    size_t i;

    if (tables != NULL && tables->punctuators != NULL) {
        for (i = 0u; i < tables->punctuator_count; ++i) {
            const char *pt = tables->punctuators[i].text;
            size_t plen = strlen(pt);
            if (plen > best_len && plen <= rem && memcmp(p, pt, plen) == 0) {
                best_len = plen;
                best_id = tables->punctuators[i].id;
            }
        }
    }

    if (best_len > 0u) {
        *out_id = best_id;
        return best_len;
    }

    /* Always recognize ## and # for preprocessing even if frontend tables omit them. */
    if (rem >= 2u && p[0] == '#' && p[1] == '#') {
        *out_id = 0u;
        return 2u;
    }
    *out_id = 0u;
    return 1u;
}

size_t wasmicc_lex_buffer(
    wasmicc_arena *arena,
    wasmicc_diag_list *diags,
    wasmicc_file_id file_id,
    const char *data,
    size_t len,
    const wasmicc_lex_tables *tables,
    wasmicc_tok **out_tokens
)
{
    const char *buf = data;
    size_t buf_len = len;
    uint32_t *phys_offsets = NULL;
    wasmicc_tok_vec vec;
    size_t i = 0u;
    uint8_t at_bol = 1u;
    uint8_t had_space = 0u;
    wasmicc_tok eof_tok;

    if (arena == NULL || out_tokens == NULL) {
        return 0u;
    }
    if (data == NULL) {
        buf = "";
        buf_len = 0u;
    } else if (wasmicc_has_line_splice(data, len)) {
        if (!wasmicc_splice_lines(arena, data, len, &buf, &buf_len, &phys_offsets)) {
            *out_tokens = NULL;
            return 0u;
        }
    }

    vec.arena = arena;
    vec.items = NULL;
    vec.count = 0u;
    vec.cap = 0u;

    while (i < buf_len) {
        unsigned char c = (unsigned char)buf[i];
        uint32_t phys_start = phys_offsets != NULL ? phys_offsets[i] : (uint32_t)i;
        wasmicc_tok tok;

        if (c == '\r' || c == '\n') {
            if (c == '\r' && i + 1u < buf_len && buf[i + 1u] == '\n') {
                i += 2u;
            } else {
                i += 1u;
            }
            at_bol = 1u;
            had_space = 0u;
            continue;
        }

        if (c == ' ' || c == '\t' || c == '\v' || c == '\f') {
            had_space = 1u;
            i++;
            continue;
        }

        /* Line comment */
        if (c == '/' && i + 1u < buf_len && buf[i + 1u] == '/') {
            i += 2u;
            while (i < buf_len && buf[i] != '\n' && buf[i] != '\r') {
                i++;
            }
            had_space = 1u;
            continue;
        }

        /* Block comment */
        if (c == '/' && i + 1u < buf_len && buf[i + 1u] == '*') {
            size_t comment_start = i;
            int closed = 0;
            i += 2u;
            while (i + 1u < buf_len) {
                if (buf[i] == '*' && buf[i + 1u] == '/') {
                    i += 2u;
                    closed = 1;
                    break;
                }
                i++;
            }
            if (!closed) {
                i = buf_len;
                if (diags != NULL) {
                    wasmicc_span sp;
                    sp.file_id = file_id;
                    sp.offset = phys_offsets != NULL ? phys_offsets[comment_start] : (uint32_t)comment_start;
                    sp.length = 2u;
                    wasmicc_diag_add(diags, WASMICC_DIAG_ERROR, sp, "unterminated /* comment", NULL);
                }
            }
            had_space = 1u;
            continue;
        }

        memset(&tok, 0, sizeof(tok));
        tok.flags = (uint8_t)((at_bol ? WASMICC_TOK_BOL : 0u) | (had_space ? WASMICC_TOK_SPACE : 0u));
        tok.span.file_id = file_id;
        tok.span.offset = phys_start;

        /* Unicode / wide string or char literal (u8"...", u"...", U"...", L"...", u8'...', etc.) */
        if (c == 'u' && i + 2u < buf_len && buf[i + 1u] == '8' && (buf[i + 2u] == '"' || buf[i + 2u] == '\'')) {
            unsigned char quote = (unsigned char)buf[i + 2u];
            size_t start = i;
            int closed = 0;
            i += 3u;
            while (i < buf_len) {
                unsigned char ch = (unsigned char)buf[i];
                if (ch == '\\' && i + 1u < buf_len && buf[i + 1u] != '\n' && buf[i + 1u] != '\r') {
                    i += 2u;
                    continue;
                }
                if (ch == quote) {
                    i++;
                    closed = 1;
                    break;
                }
                if (ch == '\n' || ch == '\r') {
                    break;
                }
                i++;
            }
            if (!closed && diags != NULL) {
                wasmicc_span sp;
                sp.file_id = file_id;
                sp.offset = phys_start;
                sp.length = 3u;
                wasmicc_diag_add(
                    diags,
                    WASMICC_DIAG_ERROR,
                    sp,
                    quote == '"' ? "unterminated string literal" : "unterminated character literal",
                    NULL
                );
            }
            tok.kind = quote == '"' ? WASMICC_TOK_STR_LIT : WASMICC_TOK_CHAR_LIT;
            tok.text_len = (uint32_t)(i - start);
            tok.text = wasmicc_arena_strndup(arena, buf + start, tok.text_len);
            tok.span.length = tok.text_len;
        } else if ((c == 'u' || c == 'U' || c == 'L') && i + 1u < buf_len && (buf[i + 1u] == '"' || buf[i + 1u] == '\'')) {
            unsigned char quote = (unsigned char)buf[i + 1u];
            size_t start = i;
            int closed = 0;
            i += 2u;
            while (i < buf_len) {
                unsigned char ch = (unsigned char)buf[i];
                if (ch == '\\' && i + 1u < buf_len && buf[i + 1u] != '\n' && buf[i + 1u] != '\r') {
                    i += 2u;
                    continue;
                }
                if (ch == quote) {
                    i++;
                    closed = 1;
                    break;
                }
                if (ch == '\n' || ch == '\r') {
                    break;
                }
                i++;
            }
            if (!closed && diags != NULL) {
                wasmicc_span sp;
                sp.file_id = file_id;
                sp.offset = phys_start;
                sp.length = 2u;
                wasmicc_diag_add(
                    diags,
                    WASMICC_DIAG_ERROR,
                    sp,
                    quote == '"' ? "unterminated string literal" : "unterminated character literal",
                    NULL
                );
            }
            tok.kind = quote == '"' ? WASMICC_TOK_STR_LIT : WASMICC_TOK_CHAR_LIT;
            tok.text_len = (uint32_t)(i - start);
            tok.text = wasmicc_arena_strndup(arena, buf + start, tok.text_len);
            tok.span.length = tok.text_len;
        }
        /* Identifiers */
        else if (wasmicc_is_alpha(c)) {
            size_t start = i;
            i++;
            while (i < buf_len && wasmicc_is_ident_cont((unsigned char)buf[i])) {
                i++;
            }
            tok.kind = WASMICC_TOK_IDENT;
            tok.text_len = (uint32_t)(i - start);
            tok.text = wasmicc_arena_strndup(arena, buf + start, tok.text_len);
            tok.span.length = tok.text_len;
        }
        /* Numbers (int and float literals, including 0x, 0b, digit separators ') */
        else if (wasmicc_is_digit(c) || (c == '.' && i + 1u < buf_len && wasmicc_is_digit((unsigned char)buf[i + 1u]))) {
            size_t start = i;
            int is_float = (c == '.');
            if (c == '0' && i + 1u < buf_len && (buf[i + 1u] == 'b' || buf[i + 1u] == 'B')) {
                i += 2u;
                while (i < buf_len && (buf[i] == '0' || buf[i] == '1' || buf[i] == '\'')) {
                    i++;
                }
            } else if (c == '0' && i + 1u < buf_len && (buf[i + 1u] == 'x' || buf[i + 1u] == 'X')) {
                i += 2u;
                while (i < buf_len && (wasmicc_is_hex((unsigned char)buf[i]) || buf[i] == '\'')) {
                    i++;
                }
                if (i < buf_len && buf[i] == '.') {
                    is_float = 1;
                    i++;
                    while (i < buf_len && (wasmicc_is_hex((unsigned char)buf[i]) || buf[i] == '\'')) {
                        i++;
                    }
                }
                if (i < buf_len && (buf[i] == 'p' || buf[i] == 'P')) {
                    is_float = 1;
                    i++;
                    if (i < buf_len && (buf[i] == '+' || buf[i] == '-')) {
                        i++;
                    }
                    while (i < buf_len && (wasmicc_is_digit((unsigned char)buf[i]) || buf[i] == '\'')) {
                        i++;
                    }
                }
            } else {
                while (i < buf_len && (wasmicc_is_digit((unsigned char)buf[i]) || buf[i] == '\'')) {
                    i++;
                }
                if (i < buf_len && buf[i] == '.') {
                    is_float = 1;
                    i++;
                    while (i < buf_len && (wasmicc_is_digit((unsigned char)buf[i]) || buf[i] == '\'')) {
                        i++;
                    }
                }
                if (i < buf_len && (buf[i] == 'e' || buf[i] == 'E')) {
                    is_float = 1;
                    i++;
                    if (i < buf_len && (buf[i] == '+' || buf[i] == '-')) {
                        i++;
                    }
                    while (i < buf_len && (wasmicc_is_digit((unsigned char)buf[i]) || buf[i] == '\'')) {
                        i++;
                    }
                }
            }
            while (i < buf_len && wasmicc_is_alnum((unsigned char)buf[i])) {
                i++;
            }
            tok.kind = is_float ? WASMICC_TOK_FLOAT_LIT : WASMICC_TOK_INT_LIT;
            tok.text_len = (uint32_t)(i - start);
            tok.text = wasmicc_arena_strndup(arena, buf + start, tok.text_len);
            tok.span.length = tok.text_len;
        }
        /* String or char literal */
        else if (c == '"' || c == '\'') {
            unsigned char quote = c;
            size_t start = i;
            int closed = 0;
            i++;
            while (i < buf_len) {
                unsigned char ch = (unsigned char)buf[i];
                if (ch == '\\' && i + 1u < buf_len && buf[i + 1u] != '\n' && buf[i + 1u] != '\r') {
                    i += 2u;
                    continue;
                }
                if (ch == quote) {
                    i++;
                    closed = 1;
                    break;
                }
                if (ch == '\n' || ch == '\r') {
                    break;
                }
                i++;
            }
            if (!closed && diags != NULL) {
                wasmicc_span sp;
                sp.file_id = file_id;
                sp.offset = phys_start;
                sp.length = 1u;
                wasmicc_diag_add(
                    diags,
                    WASMICC_DIAG_ERROR,
                    sp,
                    quote == '"' ? "unterminated string literal" : "unterminated character literal",
                    NULL
                );
            }
            tok.kind = quote == '"' ? WASMICC_TOK_STR_LIT : WASMICC_TOK_CHAR_LIT;
            tok.text_len = (uint32_t)(i - start);
            tok.text = wasmicc_arena_strndup(arena, buf + start, tok.text_len);
            tok.span.length = tok.text_len;
        }
        /* Punctuators */
        else {
            uint16_t punct_id = 0u;
            size_t plen = wasmicc_match_punctuator(buf + i, buf_len - i, tables, &punct_id);
            tok.kind = WASMICC_TOK_PUNCT;
            tok.subkind = punct_id;
            tok.text_len = (uint32_t)plen;
            tok.text = wasmicc_arena_strndup(arena, buf + i, plen);
            tok.span.length = (uint32_t)plen;
            i += plen;
        }

        wasmicc_tok_vec_push(&vec, &tok);
        at_bol = 0u;
        had_space = 0u;
    }

    memset(&eof_tok, 0, sizeof(eof_tok));
    eof_tok.kind = WASMICC_TOK_EOF;
    eof_tok.flags = at_bol ? WASMICC_TOK_BOL : 0u;
    eof_tok.span.file_id = file_id;
    eof_tok.span.offset = (uint32_t)len;
    eof_tok.span.length = 0u;
    eof_tok.text = "";
    eof_tok.text_len = 0u;
    wasmicc_tok_vec_push(&vec, &eof_tok);

    *out_tokens = vec.items;
    return vec.count;
}

size_t wasmicc_lex_file(
    wasmicc_arena *arena,
    const wasmicc_source_mgr *src,
    wasmicc_diag_list *diags,
    wasmicc_file_id file_id,
    const wasmicc_lex_tables *tables,
    wasmicc_tok **out_tokens
)
{
    const wasmicc_source_file *file = wasmicc_source_get_file(src, file_id);
    if (file == NULL) {
        if (out_tokens != NULL) {
            *out_tokens = NULL;
        }
        return 0u;
    }
    return wasmicc_lex_buffer(arena, diags, file_id, file->data, file->len, tables, out_tokens);
}
