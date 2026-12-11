#ifndef WASMICC_DRIVER_H
#define WASMICC_DRIVER_H

#include <stddef.h>

#define WASMICC_VERSION_MAJOR 0
#define WASMICC_VERSION_MINOR 1
#define WASMICC_VERSION_PATCH 0
#define WASMICC_VERSION_STRING "0.1.0"

typedef struct wasmicc_host {
    void (*write)(void *user_data, int is_error, const char *text, size_t len);
    void *user_data;
} wasmicc_host;

typedef struct wasmicc_frontend {
    const char *name;
    const char *const *extensions;
    size_t extension_count;
} wasmicc_frontend;

int wasmicc_driver_run(
    const wasmicc_host *host,
    const wasmicc_frontend *const *frontends,
    size_t frontend_count,
    int argc,
    const char *const *argv
);

#endif /* WASMICC_DRIVER_H */
