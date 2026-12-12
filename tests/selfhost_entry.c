#include "driver/driver.h"
#include "c_frontend.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wasmicc.h>

#define SH_MAX_FILES 32
#define SH_MAX_PATH  128

typedef struct sh_file {
    char path[SH_MAX_PATH];
    uint8_t *data;
    size_t len;
    int used;
} sh_file;

static sh_file g_files[SH_MAX_FILES];
static uint8_t *g_out_buf = NULL;
static size_t g_out_len = 0u;
static char *g_err_buf = NULL;
static size_t g_err_len = 0u;
static size_t g_err_cap = 0u;

static void sh_host_write(void *ud, int is_error, const char *text, size_t len)
{
    (void)ud;
    (void)is_error;
    if (text == NULL || len == 0u) return;
    if (g_err_len + len + 1u > g_err_cap) {
        size_t nc = g_err_cap == 0u ? 1024u : g_err_cap * 2u;
        char *nb;
        while (nc < g_err_len + len + 1u) nc *= 2u;
        nb = (char *)realloc(g_err_buf, nc);
        if (nb == NULL) return;
        g_err_buf = nb;
        g_err_cap = nc;
    }
    memcpy(g_err_buf + g_err_len, text, len);
    g_err_len += len;
    g_err_buf[g_err_len] = '\0';
}

static int sh_host_read_file(void *ud, const char *path, const char **out_data, size_t *out_len)
{
    int i;
    (void)ud;
    if (path == NULL || out_data == NULL || out_len == NULL) return -1;
    for (i = 0; i < SH_MAX_FILES; ++i) {
        if (g_files[i].used && strcmp(g_files[i].path, path) == 0) {
            *out_data = (const char *)g_files[i].data;
            *out_len = g_files[i].len;
            return 0;
        }
    }
    return -1;
}

static int sh_host_write_file(void *ud, const char *path, const uint8_t *data, size_t len)
{
    (void)ud;
    (void)path;
    free(g_out_buf);
    g_out_buf = (uint8_t *)malloc(len > 0u ? len : 1u);
    if (g_out_buf == NULL) return -1;
    if (len > 0u && data != NULL) memcpy(g_out_buf, data, len);
    g_out_len = len;
    return 0;
}

WASMICC_EXPORT("sh_reset")
void sh_reset(void)
{
    int i;
    for (i = 0; i < SH_MAX_FILES; ++i) {
        if (g_files[i].used) {
            free(g_files[i].data);
            g_files[i].data = NULL;
            g_files[i].len = 0u;
            g_files[i].used = 0;
        }
    }
    free(g_out_buf);
    g_out_buf = NULL;
    g_out_len = 0u;
    g_err_len = 0u;
    if (g_err_buf != NULL) g_err_buf[0] = '\0';
}

WASMICC_EXPORT("sh_alloc")
void *sh_alloc(size_t n)
{
    return malloc(n > 0u ? n : 1u);
}

WASMICC_EXPORT("sh_add_file")
int sh_add_file(const char *path, const uint8_t *data, size_t len)
{
    int i;
    for (i = 0; i < SH_MAX_FILES; ++i) {
        if (!g_files[i].used) {
            size_t plen = strlen(path);
            if (plen >= SH_MAX_PATH) plen = SH_MAX_PATH - 1u;
            memcpy(g_files[i].path, path, plen);
            g_files[i].path[plen] = '\0';
            g_files[i].data = (uint8_t *)malloc(len + 1u);
            if (g_files[i].data == NULL) return -1;
            if (len > 0u && data != NULL) memcpy(g_files[i].data, data, len);
            g_files[i].data[len] = '\0';
            g_files[i].len = len;
            g_files[i].used = 1;
            return 0;
        }
    }
    return -1;
}

WASMICC_EXPORT("sh_run_compile")
int sh_run_compile(const char *in_path, const char *out_path)
{
    wasmicc_host host;
    const wasmicc_frontend *frontends[1];
    const char *argv[4];

    memset(&host, 0, sizeof(host));
    host.write = sh_host_write;
    host.read_file = sh_host_read_file;
    host.write_file = sh_host_write_file;
    host.user_data = NULL;

    frontends[0] = wasmicc_c_frontend();
    argv[0] = "wasmicc";
    argv[1] = in_path;
    argv[2] = "-o";
    argv[3] = out_path;

    return wasmicc_driver_run(&host, frontends, 1u, 4, argv);
}

WASMICC_EXPORT("sh_out_ptr")
const uint8_t *sh_out_ptr(void) { return g_out_buf; }

WASMICC_EXPORT("sh_out_len")
size_t sh_out_len(void) { return g_out_len; }

WASMICC_EXPORT("sh_err_ptr")
const char *sh_err_ptr(void) { return g_err_buf != NULL ? g_err_buf : ""; }

WASMICC_EXPORT("sh_err_len")
size_t sh_err_len(void) { return g_err_len; }
