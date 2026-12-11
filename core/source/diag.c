#include "source/diag.h"

#include <string.h>

typedef struct wasmicc_fmt_buf {
    char *buf;
    size_t cap;
    size_t len;
} wasmicc_fmt_buf;

static void wasmicc_fmt_putc(wasmicc_fmt_buf *out, char c)
{
    if (out->len + 1u < out->cap && out->buf != NULL) {
        out->buf[out->len] = c;
    }
    out->len++;
}

static void wasmicc_fmt_puts(wasmicc_fmt_buf *out, const char *s)
{
    if (s == NULL) {
        return;
    }
    while (*s != '\0') {
        wasmicc_fmt_putc(out, *s++);
    }
}

static void wasmicc_fmt_u32(wasmicc_fmt_buf *out, uint32_t v)
{
    char digits[16];
    size_t n = 0u;
    if (v == 0u) {
        wasmicc_fmt_putc(out, '0');
        return;
    }
    while (v > 0u) {
        digits[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (n > 0u) {
        wasmicc_fmt_putc(out, digits[--n]);
    }
}

static const char *wasmicc_severity_str(wasmicc_diag_severity severity)
{
    switch (severity) {
    case WASMICC_DIAG_NOTE:
        return "note";
    case WASMICC_DIAG_WARNING:
        return "warning";
    case WASMICC_DIAG_ERROR:
    default:
        return "error";
    }
}

void wasmicc_diag_init(wasmicc_diag_list *list, wasmicc_arena *arena, uint32_t max_errors)
{
    if (list == NULL) {
        return;
    }
    list->arena = arena;
    list->items = NULL;
    list->count = 0u;
    list->cap = 0u;
    list->error_count = 0u;
    list->max_errors = max_errors != 0u ? max_errors : WASMICC_DIAG_DEFAULT_MAX_ERRORS;
}

int wasmicc_diag_add(
    wasmicc_diag_list *list,
    wasmicc_diag_severity severity,
    wasmicc_span span,
    const char *message,
    const char *fix
)
{
    wasmicc_diag *item;

    if (list == NULL || list->arena == NULL || message == NULL) {
        return 0;
    }
    if (severity == WASMICC_DIAG_ERROR && list->error_count >= list->max_errors) {
        return 0;
    }

    if (list->count == list->cap) {
        size_t new_cap = list->cap == 0u ? 16u : list->cap * 2u;
        wasmicc_diag *new_items = (wasmicc_diag *)wasmicc_arena_alloc(
            list->arena, new_cap * sizeof(wasmicc_diag));
        if (new_items == NULL) {
            return 0;
        }
        if (list->count > 0u) {
            memcpy(new_items, list->items, list->count * sizeof(wasmicc_diag));
        }
        list->items = new_items;
        list->cap = new_cap;
    }

    item = &list->items[list->count++];
    item->severity = severity;
    item->span = span;
    item->message = wasmicc_arena_strndup(list->arena, message, strlen(message));
    item->fix = fix != NULL ? wasmicc_arena_strndup(list->arena, fix, strlen(fix)) : NULL;

    if (severity == WASMICC_DIAG_ERROR) {
        list->error_count++;
    }
    return 1;
}

size_t wasmicc_diag_count(const wasmicc_diag_list *list)
{
    return list != NULL ? list->count : 0u;
}

uint32_t wasmicc_diag_error_count(const wasmicc_diag_list *list)
{
    return list != NULL ? list->error_count : 0u;
}

const wasmicc_diag *wasmicc_diag_get(const wasmicc_diag_list *list, size_t index)
{
    if (list == NULL || index >= list->count) {
        return NULL;
    }
    return &list->items[index];
}

size_t wasmicc_diag_format_one(
    const wasmicc_source_mgr *src,
    const wasmicc_diag *diag,
    char *buf,
    size_t cap
)
{
    wasmicc_fmt_buf out;
    wasmicc_loc loc;

    if (diag == NULL) {
        if (buf != NULL && cap > 0u) {
            buf[0] = '\0';
        }
        return 0u;
    }

    out.buf = buf;
    out.cap = cap;
    out.len = 0u;

    loc = wasmicc_source_locate(src, diag->span);

    wasmicc_fmt_puts(&out, loc.filename);
    wasmicc_fmt_putc(&out, ':');
    wasmicc_fmt_u32(&out, loc.line);
    wasmicc_fmt_putc(&out, ':');
    wasmicc_fmt_u32(&out, loc.col);
    wasmicc_fmt_puts(&out, ": ");
    wasmicc_fmt_puts(&out, wasmicc_severity_str(diag->severity));
    wasmicc_fmt_puts(&out, ": ");
    wasmicc_fmt_puts(&out, diag->message);
    wasmicc_fmt_putc(&out, '\n');

    if (diag->fix != NULL && diag->fix[0] != '\0') {
        wasmicc_fmt_puts(&out, loc.filename);
        wasmicc_fmt_putc(&out, ':');
        wasmicc_fmt_u32(&out, loc.line);
        wasmicc_fmt_putc(&out, ':');
        wasmicc_fmt_u32(&out, loc.col);
        wasmicc_fmt_puts(&out, ": note: fix: ");
        wasmicc_fmt_puts(&out, diag->fix);
        wasmicc_fmt_putc(&out, '\n');
    }

    if (buf != NULL && cap > 0u) {
        size_t nul_pos = out.len < cap ? out.len : cap - 1u;
        buf[nul_pos] = '\0';
    }
    return out.len;
}

void wasmicc_diag_format_all(
    const wasmicc_source_mgr *src,
    const wasmicc_diag_list *list,
    wasmicc_write_fn write_fn,
    void *user_data
)
{
    size_t i;
    char stack_buf[512];

    if (list == NULL || write_fn == NULL) {
        return;
    }
    for (i = 0u; i < list->count; ++i) {
        const wasmicc_diag *diag = &list->items[i];
        size_t len = wasmicc_diag_format_one(src, diag, stack_buf, sizeof(stack_buf));
        size_t written = len < sizeof(stack_buf) ? len : sizeof(stack_buf) - 1u;
        int is_error = diag->severity != WASMICC_DIAG_NOTE ? 1 : 0;
        write_fn(user_data, is_error, stack_buf, written);
    }
}
