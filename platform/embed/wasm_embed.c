#include "driver/driver.h"
#include "c_frontend.h"
#if WASMICC_WITH_CPP
#include "cpp_frontend.h"
#endif

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wasmicc.h>

typedef struct wasmicc_vfs_file {
    char *path;
    uint8_t *data;
    size_t len;
} wasmicc_vfs_file;

static wasmicc_vfs_file *g_files = NULL;
static size_t g_file_count = 0u;
static size_t g_file_cap = 0u;

static uint8_t *g_out_buf = NULL;
static size_t g_out_len = 0u;
static size_t g_out_cap = 0u;

static char *g_err_buf = NULL;
static size_t g_err_len = 0u;
static size_t g_err_cap = 0u;

static char *g_diag_buf = NULL;
static size_t g_diag_len = 0u;
static size_t g_diag_cap = 0u;
static uint32_t g_diag_cnt = 0u;

static int append_buf(char **buf, size_t *len, size_t *cap, const char *s, size_t slen)
{
    if (*len + slen + 1u > *cap) {
        size_t nc = (*cap == 0u) ? 512u : (*cap * 2u);
        char *nb;
        while (nc < *len + slen + 1u) {
            nc *= 2u;
        }
        nb = (char *)realloc(*buf, nc);
        if (nb == NULL) {
            return 0;
        }
        *buf = nb;
        *cap = nc;
    }
    if (slen > 0u && s != NULL) {
        memcpy(*buf + *len, s, slen);
        *len += slen;
    }
    (*buf)[*len] = '\0';
    return 1;
}

static void append_cstr(char **buf, size_t *len, size_t *cap, const char *s)
{
    if (s != NULL) {
        (void)append_buf(buf, len, cap, s, strlen(s));
    }
}

static void append_u32(char **buf, size_t *len, size_t *cap, uint32_t v)
{
    char tmp[16];
    size_t n = 0u;
    if (v == 0u) {
        (void)append_buf(buf, len, cap, "0", 1u);
        return;
    }
    while (v > 0u && n < sizeof(tmp)) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (n > 0u) {
        n--;
        (void)append_buf(buf, len, cap, &tmp[n], 1u);
    }
}

static void append_json_str(char **buf, size_t *len, size_t *cap, const char *s)
{
    size_t i;
    (void)append_buf(buf, len, cap, "\"", 1u);
    if (s != NULL) {
        for (i = 0u; s[i] != '\0'; ++i) {
            unsigned char c = (unsigned char)s[i];
            if (c == '"') {
                (void)append_buf(buf, len, cap, "\\\"", 2u);
            } else if (c == '\\') {
                (void)append_buf(buf, len, cap, "\\\\", 2u);
            } else if (c == '\n') {
                (void)append_buf(buf, len, cap, "\\n", 2u);
            } else if (c == '\r') {
                (void)append_buf(buf, len, cap, "\\r", 2u);
            } else if (c == '\t') {
                (void)append_buf(buf, len, cap, "\\t", 2u);
            } else if (c < 0x20u) {
                static const char hex[] = "0123456789abcdef";
                char esc[6];
                esc[0] = '\\';
                esc[1] = 'u';
                esc[2] = '0';
                esc[3] = '0';
                esc[4] = hex[(c >> 4) & 0xfu];
                esc[5] = hex[c & 0xfu];
                (void)append_buf(buf, len, cap, esc, 6u);
            } else {
                (void)append_buf(buf, len, cap, (const char *)&c, 1u);
            }
        }
    }
    (void)append_buf(buf, len, cap, "\"", 1u);
}

static void embed_write(void *ud, int is_error, const char *text, size_t len)
{
    (void)ud;
    (void)is_error;
    if (text != NULL && len > 0u) {
        (void)append_buf(&g_err_buf, &g_err_len, &g_err_cap, text, len);
    }
}

static int embed_read_file(void *ud, const char *path, const char **out_data, size_t *out_len)
{
    size_t i;
    (void)ud;
    if (path == NULL || out_data == NULL || out_len == NULL) {
        return -1;
    }
    for (i = 0u; i < g_file_count; ++i) {
        if (g_files[i].path != NULL && strcmp(g_files[i].path, path) == 0) {
            *out_data = (const char *)g_files[i].data;
            *out_len = g_files[i].len;
            return 0;
        }
    }
    return -1;
}

static int embed_write_file(void *ud, const char *path, const uint8_t *data, size_t len)
{
    (void)ud;
    (void)path;
    if (len > g_out_cap) {
        size_t nc = len;
        uint8_t *nb = (uint8_t *)realloc(g_out_buf, nc > 0u ? nc : 1u);
        if (nb == NULL) {
            return -1;
        }
        g_out_buf = nb;
        g_out_cap = nc;
    }
    if (len > 0u && data != NULL && g_out_buf != NULL) {
        memcpy(g_out_buf, data, len);
    }
    g_out_len = len;
    return 0;
}

static void embed_on_diag(
    void *ud,
    int severity,
    const char *file,
    uint32_t line,
    uint32_t col,
    uint32_t length,
    const char *message,
    const char *fix
)
{
    const char *sev_str = "error";
    (void)ud;
    if (severity == 0) {
        sev_str = "note";
    } else if (severity == 1) {
        sev_str = "warning";
    }
    if (g_diag_cnt > 0u) {
        (void)append_buf(&g_diag_buf, &g_diag_len, &g_diag_cap, ",", 1u);
    }
    append_cstr(&g_diag_buf, &g_diag_len, &g_diag_cap, "{\"severity\":");
    append_json_str(&g_diag_buf, &g_diag_len, &g_diag_cap, sev_str);
    append_cstr(&g_diag_buf, &g_diag_len, &g_diag_cap, ",\"file\":");
    append_json_str(&g_diag_buf, &g_diag_len, &g_diag_cap, file);
    append_cstr(&g_diag_buf, &g_diag_len, &g_diag_cap, ",\"line\":");
    append_u32(&g_diag_buf, &g_diag_len, &g_diag_cap, line);
    append_cstr(&g_diag_buf, &g_diag_len, &g_diag_cap, ",\"col\":");
    append_u32(&g_diag_buf, &g_diag_len, &g_diag_cap, col);
    append_cstr(&g_diag_buf, &g_diag_len, &g_diag_cap, ",\"length\":");
    append_u32(&g_diag_buf, &g_diag_len, &g_diag_cap, length);
    append_cstr(&g_diag_buf, &g_diag_len, &g_diag_cap, ",\"message\":");
    append_json_str(&g_diag_buf, &g_diag_len, &g_diag_cap, message);
    append_cstr(&g_diag_buf, &g_diag_len, &g_diag_cap, ",\"fix\":");
    if (fix != NULL) {
        append_json_str(&g_diag_buf, &g_diag_len, &g_diag_cap, fix);
    } else {
        append_cstr(&g_diag_buf, &g_diag_len, &g_diag_cap, "null");
    }
    append_cstr(&g_diag_buf, &g_diag_len, &g_diag_cap, "}");
    g_diag_cnt++;
}

WASMICC_EXPORT("wasmicc_alloc")
void *wasmicc_alloc(size_t n)
{
    return malloc(n > 0u ? n : 1u);
}

WASMICC_EXPORT("wasmicc_free")
void wasmicc_free(void *p)
{
    free(p);
}

WASMICC_EXPORT("wasmicc_reset")
void wasmicc_reset(void)
{
    size_t i;
    for (i = 0u; i < g_file_count; ++i) {
        free(g_files[i].path);
        free(g_files[i].data);
        g_files[i].path = NULL;
        g_files[i].data = NULL;
        g_files[i].len = 0u;
    }
    g_file_count = 0u;
    g_out_len = 0u;
    g_err_len = 0u;
    if (g_err_buf != NULL) g_err_buf[0] = '\0';
    g_diag_len = 0u;
    if (g_diag_buf != NULL) g_diag_buf[0] = '\0';
    g_diag_cnt = 0u;
}

WASMICC_EXPORT("wasmicc_vfs_add")
int wasmicc_vfs_add(const char *path, const uint8_t *data, size_t len)
{
    size_t i;
    size_t plen;
    uint8_t *copy;
    if (path == NULL) {
        return -1;
    }
    copy = (uint8_t *)malloc(len + 1u);
    if (copy == NULL) {
        return -1;
    }
    if (len > 0u && data != NULL) {
        memcpy(copy, data, len);
    }
    copy[len] = '\0';

    for (i = 0u; i < g_file_count; ++i) {
        if (g_files[i].path != NULL && strcmp(g_files[i].path, path) == 0) {
            free(g_files[i].data);
            g_files[i].data = copy;
            g_files[i].len = len;
            return 0;
        }
    }

    if (g_file_count == g_file_cap) {
        size_t nc = (g_file_cap == 0u) ? 32u : (g_file_cap * 2u);
        wasmicc_vfs_file *nf = (wasmicc_vfs_file *)realloc(
            g_files, nc * sizeof(wasmicc_vfs_file));
        if (nf == NULL) {
            free(copy);
            return -1;
        }
        g_files = nf;
        g_file_cap = nc;
    }
    plen = strlen(path);
    g_files[g_file_count].path = (char *)malloc(plen + 1u);
    if (g_files[g_file_count].path == NULL) {
        free(copy);
        return -1;
    }
    memcpy(g_files[g_file_count].path, path, plen + 1u);
    g_files[g_file_count].data = copy;
    g_files[g_file_count].len = len;
    g_file_count++;
    return 0;
}

WASMICC_EXPORT("compile")
int compile(const char *argv_nul_sep, size_t argv_len)
{
    wasmicc_host host;
#if WASMICC_WITH_CPP
    const wasmicc_frontend *frontends[2];
    size_t nfe = 2u;
#else
    const wasmicc_frontend *frontends[1];
    size_t nfe = 1u;
#endif
    const char *argv[128];
    int argc = 1;
    size_t pos = 0u;
    int rc;

    g_out_len = 0u;
    g_err_len = 0u;
    if (g_err_buf != NULL) g_err_buf[0] = '\0';
    g_diag_len = 0u;
    g_diag_cnt = 0u;
    (void)append_buf(&g_diag_buf, &g_diag_len, &g_diag_cap, "[", 1u);

    argv[0] = "wasmicc";
    if (argv_nul_sep != NULL && argv_len > 0u) {
        while (pos < argv_len && argc < 128) {
            if (argv_nul_sep[pos] == '\0') {
                pos++;
                continue;
            }
            argv[argc++] = argv_nul_sep + pos;
            while (pos < argv_len && argv_nul_sep[pos] != '\0') {
                pos++;
            }
            if (pos < argv_len) {
                pos++;
            }
        }
    }

    memset(&host, 0, sizeof(host));
    host.write = embed_write;
    host.read_file = embed_read_file;
    host.write_file = embed_write_file;
    host.on_diag = embed_on_diag;
    host.user_data = NULL;

    frontends[0] = wasmicc_c_frontend();
#if WASMICC_WITH_CPP
    frontends[1] = wasmicc_cpp_frontend();
#endif
    rc = wasmicc_driver_run(&host, frontends, nfe, argc, argv);
    (void)append_buf(&g_diag_buf, &g_diag_len, &g_diag_cap, "]", 1u);
    return rc;
}

WASMICC_EXPORT("wasmicc_output_ptr")
const uint8_t *wasmicc_output_ptr(void)
{
    return g_out_buf;
}

WASMICC_EXPORT("wasmicc_output_len")
size_t wasmicc_output_len(void)
{
    return g_out_len;
}

WASMICC_EXPORT("wasmicc_diag_count")
uint32_t wasmicc_embed_diag_count(void)
{
    return g_diag_cnt;
}

WASMICC_EXPORT("wasmicc_diag_json_ptr")
const char *wasmicc_diag_json_ptr(void)
{
    return g_diag_buf != NULL ? g_diag_buf : "[]";
}

WASMICC_EXPORT("wasmicc_diag_json_len")
size_t wasmicc_diag_json_len(void)
{
    return g_diag_buf != NULL ? g_diag_len : 2u;
}

WASMICC_EXPORT("wasmicc_stderr_ptr")
const char *wasmicc_stderr_ptr(void)
{
    return g_err_buf != NULL ? g_err_buf : "";
}

WASMICC_EXPORT("wasmicc_stderr_len")
size_t wasmicc_stderr_len(void)
{
    return g_err_len;
}
