#include "driver/driver.h"

#include <string.h>

static void wasmicc_write_str(const wasmicc_host *host, int is_error, const char *s)
{
    if (host != NULL && host->write != NULL && s != NULL) {
        host->write(host->user_data, is_error, s, strlen(s));
    }
}

int wasmicc_driver_run(
    const wasmicc_host *host,
    const wasmicc_frontend *const *frontends,
    size_t frontend_count,
    int argc,
    const char *const *argv
)
{
    (void)frontends;
    (void)frontend_count;

    if (argc <= 1 || argv == NULL) {
        wasmicc_write_str(host, 1, "wasmicc: error: no input files\n");
        return 1;
    }

    if (strcmp(argv[1], "--version") == 0 || strcmp(argv[1], "-v") == 0) {
        wasmicc_write_str(host, 0, "wasmicc " WASMICC_VERSION_STRING "\n");
        return 0;
    }

    if (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0) {
        wasmicc_write_str(host, 0, "usage: wasmicc [options] file...\n");
        return 0;
    }

    wasmicc_write_str(host, 1, "wasmicc: error: compilation is not implemented yet\n");
    return 1;
}
