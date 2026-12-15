#ifndef WASMICC_DRIVER_H
#define WASMICC_DRIVER_H

#include "ir/ir.h"
#include "source/arena.h"
#include "source/diag.h"
#include "source/source.h"

#include <stddef.h>
#include <stdint.h>

#define WASMICC_VERSION_MAJOR 0
#define WASMICC_VERSION_MINOR 1
#define WASMICC_VERSION_PATCH 0
#define WASMICC_VERSION_STRING "0.1.0"

typedef void (*wasmicc_diag_cb)(
    void *user_data,
    int severity,
    const char *file,
    uint32_t line,
    uint32_t col,
    uint32_t length,
    const char *message,
    const char *fix
);

typedef struct wasmicc_host {
    void (*write)(void *user_data, int is_error, const char *text, size_t len);
    int (*read_file)(void *user_data, const char *path, const char **out_data, size_t *out_len);
    int (*write_file)(void *user_data, const char *path, const uint8_t *data, size_t len);
    wasmicc_diag_cb on_diag;
    void *user_data;
} wasmicc_host;

typedef struct wasmicc_define_arg {
    const char *name;
    const char *value;
} wasmicc_define_arg;

typedef struct wasmicc_compile_req {
    wasmicc_arena *arena;
    wasmicc_source_mgr *src;
    wasmicc_diag_list *diags;
    wasmicc_file_id main_file;
    const char *const *include_dirs;
    size_t include_dir_count;
    const wasmicc_define_arg *defines;
    size_t define_count;
    const char *const *undefines;
    size_t undefine_count;
    const char *std_name;
    int debug_info;
    int trap_signed_overflow;
    int simd128;
    int preprocess_only;
    int dump_macros;         /* -dM: with preprocess_only, print macros instead of tokens */
    const char *prelude;     /* -D/-U/-include as #define/#undef/#include lines, in command-line order */
    wasmicc_write_fn write_fn;
    void *write_user_data;
} wasmicc_compile_req;

typedef struct wasmicc_frontend {
    const char *name;
    const char *const *extensions;
    size_t extension_count;
    int (*compile)(const wasmicc_compile_req *req, uint8_t **out_bytes, size_t *out_len);
    int (*compile_to_ir)(const wasmicc_compile_req *req, wasmicc_ir_module *out_mod);
} wasmicc_frontend;

int wasmicc_driver_run(
    const wasmicc_host *host,
    const wasmicc_frontend *const *frontends,
    size_t frontend_count,
    int argc,
    const char *const *argv
);

#endif /* WASMICC_DRIVER_H */
