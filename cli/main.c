#define _CRT_SECURE_NO_WARNINGS
#include "driver/driver.h"
#include "c_frontend.h"
#if WASMICC_WITH_CPP
#include "cpp_frontend.h"
#endif

#include <stdio.h>
#include <stdlib.h>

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

int main(int argc, char **argv)
{
    wasmicc_cli_ctx ctx;
    wasmicc_host host;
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

    rc = wasmicc_driver_run(
        &host,
        frontends,
        sizeof(frontends) / sizeof(frontends[0]),
        argc,
        (const char *const *)argv
    );

    while (ctx.bufs != NULL) {
        wasmicc_cli_buf *next = ctx.bufs->next;
        free(ctx.bufs->data);
        free(ctx.bufs);
        ctx.bufs = next;
    }

    return rc;
}
