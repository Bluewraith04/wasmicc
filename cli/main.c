#include "driver/driver.h"
#include "c_frontend.h"

#include <stdio.h>

static void wasmicc_cli_write(void *user_data, int is_error, const char *text, size_t len)
{
    FILE *stream = is_error ? stderr : stdout;
    (void)user_data;
    if (text != NULL && len > 0) {
        fwrite(text, 1, len, stream);
    }
}

int main(int argc, char **argv)
{
    wasmicc_host host;
    const wasmicc_frontend *frontends[1];

    host.write = wasmicc_cli_write;
    host.user_data = NULL;

    frontends[0] = wasmicc_c_frontend();

    return wasmicc_driver_run(
        &host,
        frontends,
        sizeof(frontends) / sizeof(frontends[0]),
        argc,
        (const char *const *)argv
    );
}
