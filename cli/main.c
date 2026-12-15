#define _CRT_SECURE_NO_WARNINGS
#include "driver/driver.h"
#include "c_frontend.h"
#if WASMICC_WITH_CPP
#include "cpp_frontend.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct wasmicc_cli_buf {
    char *data;
    struct wasmicc_cli_buf *next;
} wasmicc_cli_buf;

typedef struct wasmicc_cli_ctx {
    wasmicc_cli_buf *bufs;
} wasmicc_cli_ctx;

static void wasmicc_cli_write(void *user_data, int is_error, const char *text, size_t len)
{
    FILE *stream = is_error ? stderr : stdout;
    (void)user_data;
    if (text != NULL && len > 0u) {
        fwrite(text, 1u, len, stream);
    }
}

static int wasmicc_cli_read_file(void *user_data, const char *path, const char **out_data, size_t *out_len)
{
    wasmicc_cli_ctx *ctx = (wasmicc_cli_ctx *)user_data;
    FILE *f;
    long sz;
    char *buf;
    size_t nread;
    wasmicc_cli_buf *node;

    if (path == NULL || out_data == NULL || out_len == NULL) {
        return -1;
    }
    f = fopen(path, "rb");
    if (f == NULL) {
        return -1;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return -1;
    }
    sz = ftell(f);
    if (sz < 0 || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return -1;
    }

    buf = (char *)malloc((size_t)sz + 1u);
    if (buf == NULL) {
        fclose(f);
        return -1;
    }
    nread = sz > 0 ? fread(buf, 1u, (size_t)sz, f) : 0u;
    fclose(f);
    buf[nread] = '\0';

    node = (wasmicc_cli_buf *)malloc(sizeof(wasmicc_cli_buf));
    if (node != NULL && ctx != NULL) {
        node->data = buf;
        node->next = ctx->bufs;
        ctx->bufs = node;
    }

    *out_data = buf;
    *out_len = nread;
    return 0;
}

static int wasmicc_cli_write_file(void *user_data, const char *path, const uint8_t *data, size_t len)
{
    FILE *f;
    size_t written;
    (void)user_data;

    if (path == NULL) {
        return -1;
    }
    f = fopen(path, "wb");
    if (f == NULL) {
        return -1;
    }
    written = len > 0u && data != NULL ? fwrite(data, 1u, len, f) : 0u;
    fclose(f);
    return written == len ? 0 : -1;
}

static int wasmicc_cli_file_exists(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) return 0;
    fclose(f);
    return 1;
}

/** Default sysroot: $WASMICC_SYSROOT, else sysroot/ or dist/sysroot/ in the executable's directory or a parent. */
static const char *wasmicc_cli_find_sysroot(const char *argv0, char *buf, size_t cap)
{
    const char *env = getenv("WASMICC_SYSROOT");
    static const char *const subdirs[] = { "sysroot", "dist/sysroot" };
    size_t dlen;
    int up, k;
    if (env != NULL && env[0] != '\0') return env;
    if (argv0 == NULL) return NULL;
    dlen = strlen(argv0);
    if (dlen + 64u >= cap) return NULL;
    memcpy(buf, argv0, dlen + 1u);
    for (up = 0; up < 6; ++up) {
        char *s1 = strrchr(buf, '/');
        char *s2 = strrchr(buf, '\\');
        char *sep = s1 > s2 ? s1 : s2;
        if (sep == NULL) return NULL;
        *sep = '\0';
        dlen = strlen(buf);
        for (k = 0; k < 2; ++k) {
            size_t sl = strlen(subdirs[k]);
            buf[dlen] = '/';
            memcpy(buf + dlen + 1u, subdirs[k], sl);
            memcpy(buf + dlen + 1u + sl, "/include/stdio.h", 17u);
            if (wasmicc_cli_file_exists(buf)) {
                buf[dlen + 1u + sl] = '\0';
                return buf;
            }
            buf[dlen] = '\0';
        }
    }
    return NULL;
}

int main(int argc, char **argv)
{
    wasmicc_cli_ctx ctx;
    wasmicc_host host;
    static char sysroot_buf[4096];
    const char **args = NULL;
    int has_sysroot = 0, k;
#if WASMICC_WITH_CPP
    const wasmicc_frontend *frontends[2];
#else
    const wasmicc_frontend *frontends[1];
#endif
    int rc;

    ctx.bufs = NULL;
    host.write = wasmicc_cli_write;
    host.read_file = wasmicc_cli_read_file;
    host.write_file = wasmicc_cli_write_file;
    host.on_diag = NULL;
    host.user_data = &ctx;

    frontends[0] = wasmicc_c_frontend();
#if WASMICC_WITH_CPP
    frontends[1] = wasmicc_cpp_frontend();
#endif

    for (k = 1; k < argc; ++k) {
        if (strncmp(argv[k], "--sysroot", 9) == 0) has_sysroot = 1;
    }
    if (!has_sysroot) {
        const char *sr = wasmicc_cli_find_sysroot(argv[0], sysroot_buf, sizeof(sysroot_buf));
        if (sr != NULL) {
            args = (const char **)malloc(sizeof(const char *) * (size_t)(argc + 2));
            if (args != NULL) {
                for (k = 0; k < argc; ++k) args[k] = argv[k];
                args[argc] = "--sysroot";
                args[argc + 1] = sr;
            }
        }
    }

    rc = wasmicc_driver_run(
        &host,
        frontends,
        sizeof(frontends) / sizeof(frontends[0]),
        args != NULL ? argc + 2 : argc,
        args != NULL ? args : (const char *const *)argv
    );
    free((void *)args);

    while (ctx.bufs != NULL) {
        wasmicc_cli_buf *next = ctx.bufs->next;
        free(ctx.bufs->data);
        free(ctx.bufs);
        ctx.bufs = next;
    }

    return rc;
}
