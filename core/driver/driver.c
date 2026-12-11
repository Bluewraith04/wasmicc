#include "driver/driver.h"

#include <string.h>

static void wasmicc_write_str(const wasmicc_host *host, int is_error, const char *s)
{
    if (host != NULL && host->write != NULL && s != NULL) {
        host->write(host->user_data, is_error, s, strlen(s));
    }
}

static int wasmicc_has_ext(const char *path, const char *ext)
{
    size_t plen = strlen(path);
    size_t elen = strlen(ext);
    if (plen < elen) {
        return 0;
    }
    return strcmp(path + plen - elen, ext) == 0;
}

static const wasmicc_frontend *wasmicc_find_frontend_for_file(
    const wasmicc_frontend *const *frontends,
    size_t frontend_count,
    const char *path
)
{
    size_t i;
    size_t j;
    for (i = 0u; i < frontend_count; ++i) {
        const wasmicc_frontend *fe = frontends[i];
        if (fe == NULL || fe->extensions == NULL) continue;
        for (j = 0u; j < fe->extension_count; ++j) {
            if (wasmicc_has_ext(path, fe->extensions[j])) {
                return fe;
            }
        }
    }
    return NULL;
}

static int wasmicc_is_cpp_ext(const char *path)
{
    return wasmicc_has_ext(path, ".cpp") ||
           wasmicc_has_ext(path, ".cc") ||
           wasmicc_has_ext(path, ".cxx") ||
           wasmicc_has_ext(path, ".C");
}

int wasmicc_driver_run(
    const wasmicc_host *host,
    const wasmicc_frontend *const *frontends,
    size_t frontend_count,
    int argc,
    const char *const *argv
)
{
    const char *input_path = NULL;
    const char *output_path = "a.wasm";
    const char *inc_dirs[64];
    size_t inc_count = 0u;
    wasmicc_define_arg defines[64];
    size_t def_count = 0u;
    int preprocess_only = 0;
    int i;
    const wasmicc_frontend *fe;
    wasmicc_arena arena;
    wasmicc_loader loader;
    wasmicc_source_mgr src;
    wasmicc_diag_list diags;
    wasmicc_file_id main_fid;
    wasmicc_compile_req req;
    uint8_t *out_bytes = NULL;
    size_t out_len = 0u;
    int ok;

    if (argc <= 1 || argv == NULL) {
        wasmicc_write_str(host, 1, "wasmicc: error: no input files\n");
        return 1;
    }

    for (i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (strcmp(arg, "--version") == 0 || strcmp(arg, "-v") == 0) {
            wasmicc_write_str(host, 0, "wasmicc " WASMICC_VERSION_STRING "\n");
            return 0;
        }
        if (strcmp(arg, "--help") == 0 || strcmp(arg, "-h") == 0) {
            wasmicc_write_str(host, 0, "usage: wasmicc [options] file...\n");
            return 0;
        }
        if (strcmp(arg, "-E") == 0) {
            preprocess_only = 1;
            continue;
        }
        if (strcmp(arg, "-o") == 0 && i + 1 < argc) {
            output_path = argv[++i];
            continue;
        }
        if (strncmp(arg, "-I", 2) == 0) {
            const char *dir = arg[2] != '\0' ? arg + 2 : (i + 1 < argc ? argv[++i] : NULL);
            if (dir != NULL && inc_count < 64u) {
                inc_dirs[inc_count++] = dir;
            }
            continue;
        }
        if (strncmp(arg, "-D", 2) == 0) {
            const char *def = arg[2] != '\0' ? arg + 2 : (i + 1 < argc ? argv[++i] : NULL);
            if (def != NULL && def_count < 64u) {
                const char *eq = strchr(def, '=');
                if (eq != NULL) {
                    /* NUL-terminated copy happens in pp_define; store slice? Wait: argv is NUL-terminated.
                     * If '=' present, store name length? Simpler: pp_define takes C string; we'll use arena below or skip '='. */
                    defines[def_count].name = def;
                    defines[def_count].value = eq + 1;
                } else {
                    defines[def_count].name = def;
                    defines[def_count].value = "1";
                }
                def_count++;
            }
            continue;
        }
        if (strncmp(arg, "-W", 2) == 0 || strncmp(arg, "-O", 2) == 0 || strcmp(arg, "-g") == 0) {
            continue;
        }
        if (arg[0] == '-') {
            wasmicc_write_str(host, 1, "wasmicc: error: unknown option '");
            wasmicc_write_str(host, 1, arg);
            wasmicc_write_str(host, 1, "'\n");
            return 1;
        }
        input_path = arg;
    }

    if (input_path == NULL) {
        wasmicc_write_str(host, 1, "wasmicc: error: no input files\n");
        return 1;
    }

    fe = wasmicc_find_frontend_for_file(frontends, frontend_count, input_path);
    if (fe == NULL) {
        if (wasmicc_is_cpp_ext(input_path)) {
            wasmicc_write_str(host, 1, "wasmicc: error: C++ is not included in this build; use wasmicc++\n");
        } else {
            wasmicc_write_str(host, 1, "wasmicc: error: unrecognized file type\n");
        }
        return 1;
    }

    wasmicc_arena_init(&arena, 0u);
    loader.read_file = host != NULL ? host->read_file : NULL;
    loader.user_data = host != NULL ? host->user_data : NULL;
    wasmicc_source_init(&src, &arena, &loader);
    wasmicc_diag_init(&diags, &arena, 0u);

    /* Normalize -D name=value strings in arena. */
    {
        size_t d;
        for (d = 0u; d < def_count; ++d) {
            const char *eq = strchr(defines[d].name, '=');
            if (eq != NULL) {
                defines[d].name = wasmicc_arena_strndup(
                    &arena, defines[d].name, (size_t)(eq - defines[d].name));
            }
        }
    }

    main_fid = wasmicc_source_load(&src, input_path);
    if (main_fid == WASMICC_FILE_INVALID) {
        wasmicc_write_str(host, 1, "wasmicc: error: cannot read input file '");
        wasmicc_write_str(host, 1, input_path);
        wasmicc_write_str(host, 1, "'\n");
        wasmicc_arena_destroy(&arena);
        return 1;
    }

    memset(&req, 0, sizeof(req));
    req.arena = &arena;
    req.src = &src;
    req.diags = &diags;
    req.main_file = main_fid;
    req.include_dirs = inc_dirs;
    req.include_dir_count = inc_count;
    req.defines = defines;
    req.define_count = def_count;
    req.preprocess_only = preprocess_only;
    req.write_fn = host != NULL ? host->write : NULL;
    req.write_user_data = host != NULL ? host->user_data : NULL;

    ok = fe->compile != NULL ? fe->compile(&req, &out_bytes, &out_len) : 0;

    if (host != NULL && host->write != NULL) {
        wasmicc_diag_format_all(&src, &diags, host->write, host->user_data);
    }

    if (!ok || wasmicc_diag_error_count(&diags) > 0u) {
        wasmicc_arena_destroy(&arena);
        return 1;
    }

    if (!preprocess_only) {
        if (host == NULL || host->write_file == NULL ||
            host->write_file(host->user_data, output_path, out_bytes, out_len) != 0) {
            wasmicc_write_str(host, 1, "wasmicc: error: failed to write output file\n");
            wasmicc_arena_destroy(&arena);
            return 1;
        }
    }

    wasmicc_arena_destroy(&arena);
    return 0;
}
