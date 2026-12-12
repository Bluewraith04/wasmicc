#include "cpp_frontend.h"
#include "cpp_ast.h"
#include "cpp_headers.h"
#include "cpp_lex_tables.h"
#include "cpp_lower.h"
#include "cpp_parser.h"
#include "ir/ir.h"
#include "pp/pp.h"
#include "wasm_emit/wasm_emit.h"

#include <string.h>

static int wasmicc_cpp_compile_to_ir(const wasmicc_compile_req *req, wasmicc_ir_module *out_mod)
{
    wasmicc_pp pp;
    wasmicc_pp_opts opts;
    wasmicc_tok *toks = NULL;
    size_t tok_count = 0u;
    wasmicc_cpp_tu tu;
    size_t i;

    if (req == NULL || req->arena == NULL || req->src == NULL || out_mod == NULL) {
        return 0;
    }

    memset(&opts, 0, sizeof(opts));
    opts.tables = wasmicc_cpp_lex_tables();
    opts.include_dirs = req->include_dirs;
    opts.include_dir_count = req->include_dir_count;
    opts.std_name = req->std_name;
    opts.debug_info = req->debug_info;
    opts.extra_header_lookup = wasmicc_cpp_header_lookup;
    wasmicc_pp_init(&pp, req->arena, req->src, req->diags, &opts);
    wasmicc_pp_define(&pp, "__cplusplus", "202002L");
    if (req->simd128) {
        wasmicc_pp_define(&pp, "__wasm_simd128__", "1");
    }

    for (i = 0u; i < req->define_count; ++i) {
        wasmicc_pp_define(&pp, req->defines[i].name, req->defines[i].value);
    }
    for (i = 0u; i < req->undefine_count; ++i) {
        wasmicc_pp_undef(&pp, req->undefines[i]);
    }

    if (!wasmicc_pp_process_file(&pp, req->main_file, &toks, &tok_count)) {
        return 0;
    }

    if (req->preprocess_only) {
        wasmicc_pp_dump(toks, tok_count, req->write_fn, req->write_user_data);
        return 1;
    }

    if (!wasmicc_cpp_parse(req->arena, req->diags, toks, tok_count, &tu)) {
        return 0;
    }

    return wasmicc_cpp_lower(req->arena, req->diags, &tu, req->debug_info, req->trap_signed_overflow, out_mod);
}

static int wasmicc_cpp_compile(const wasmicc_compile_req *req, uint8_t **out_bytes, size_t *out_len)
{
    wasmicc_ir_module ir_mod;
    if (!wasmicc_cpp_compile_to_ir(req, &ir_mod)) {
        return 0;
    }
    if (req->preprocess_only) {
        return 1;
    }
    return wasmicc_wasm_emit(req->arena, &ir_mod, out_bytes, out_len);
}

static const char *const wasmicc_cpp_extensions[] = {
    ".cpp", ".cc", ".cxx", ".C"
};

static const wasmicc_frontend wasmicc_cpp_frontend_desc = {
    "c++",
    wasmicc_cpp_extensions,
    sizeof(wasmicc_cpp_extensions) / sizeof(wasmicc_cpp_extensions[0]),
    wasmicc_cpp_compile,
    wasmicc_cpp_compile_to_ir
};

const wasmicc_frontend *wasmicc_cpp_frontend(void)
{
    return &wasmicc_cpp_frontend_desc;
}
