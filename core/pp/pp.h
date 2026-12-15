#ifndef WASMICC_PP_H
#define WASMICC_PP_H

#include "pp/token.h"
#include "source/arena.h"
#include "source/diag.h"
#include "source/source.h"

#include <stddef.h>
#include <stdint.h>

#define WASMICC_PP_MAX_INCLUDE_DEPTH 64u
#define WASMICC_PP_MAX_MACRO_DEPTH 64u
#define WASMICC_PP_MAX_IF_DEPTH 128u

typedef const char *(*wasmicc_pp_extra_header_fn)(const char *name, size_t *out_len);

typedef struct wasmicc_pp_opts {
    const wasmicc_lex_tables *tables;
    const char *const *include_dirs;
    size_t include_dir_count;
    const char *std_name;
    int debug_info;
    wasmicc_pp_extra_header_fn extra_header_lookup;
} wasmicc_pp_opts;

typedef struct wasmicc_macro wasmicc_macro;

typedef struct wasmicc_if_frame {
    int active;
    int any_taken;
    int parent_active;
} wasmicc_if_frame;

typedef struct wasmicc_pp {
    wasmicc_arena *arena;
    wasmicc_source_mgr *src;
    wasmicc_diag_list *diags;
    wasmicc_pp_opts opts;

    wasmicc_macro *macros;
    size_t macro_count;
    size_t macro_cap;

    wasmicc_file_id *once_files;
    size_t once_count;
    size_t once_cap;

    uint32_t include_depth;
    uint32_t macro_depth;
    int32_t line_bias;
    wasmicc_file_id prelude_file; /* command-line -D/-U/-include buffer, processed before the main file */
    const char *file_override;       /* #line N "name" */
    wasmicc_file_id file_override_fid;

    wasmicc_if_frame if_stack[WASMICC_PP_MAX_IF_DEPTH];
    size_t if_depth;
} wasmicc_pp;

void wasmicc_pp_init(
    wasmicc_pp *pp,
    wasmicc_arena *arena,
    wasmicc_source_mgr *src,
    wasmicc_diag_list *diags,
    const wasmicc_pp_opts *opts
);

int wasmicc_pp_define(wasmicc_pp *pp, const char *name, const char *value);
void wasmicc_pp_undef(wasmicc_pp *pp, const char *name);

int wasmicc_pp_process_file(
    wasmicc_pp *pp,
    wasmicc_file_id file_id,
    wasmicc_tok **out_tokens,
    size_t *out_count
);

void wasmicc_pp_dump(
    const wasmicc_tok *tokens,
    size_t count,
    wasmicc_write_fn write_fn,
    void *user_data
);

/** Print every defined macro as a #define line (-dM -E). */
void wasmicc_pp_dump_macros(const wasmicc_pp *pp, wasmicc_write_fn write_fn, void *user_data);

/** Apply command-line text (#define/#undef/#include lines) before the main file; NULL is a no-op. */
void wasmicc_pp_set_prelude(wasmicc_pp *pp, const char *text);

#endif /* WASMICC_PP_H */
