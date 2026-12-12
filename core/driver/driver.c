#include "driver/driver.h"
#include "wasm_emit/wasm_emit.h"
#include "wasm_link/wasm_link.h"
#include "wasm_link/wasm_obj.h"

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
    const char *path,
    const char *forced_lang
)
{
    size_t i;
    size_t j;
    if (forced_lang != NULL && strcmp(forced_lang, "none") != 0) {
        for (i = 0u; i < frontend_count; ++i) {
            if (frontends[i] != NULL && frontends[i]->name != NULL &&
                strcmp(frontends[i]->name, forced_lang) == 0) {
                return frontends[i];
            }
        }
    }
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

static const char *wasmicc_default_obj_name(wasmicc_arena *arena, const char *path)
{
    const char *slash = strrchr(path, '/');
    const char *bslash = strrchr(path, '\\');
    const char *base = path;
    const char *dot;
    size_t stem_len;
    char *out;

    if (slash != NULL && (bslash == NULL || slash > bslash)) base = slash + 1;
    else if (bslash != NULL) base = bslash + 1;

    dot = strrchr(base, '.');
    stem_len = dot != NULL ? (size_t)(dot - base) : strlen(base);
    out = (char *)wasmicc_arena_alloc(arena, stem_len + 3u);
    if (out == NULL) return "a.o";
    memcpy(out, base, stem_len);
    out[stem_len] = '.';
    out[stem_len + 1u] = 'o';
    out[stem_len + 2u] = '\0';
    return out;
}

static const char *wasmicc_join_path(wasmicc_arena *arena, const char *dir, const char *file)
{
    size_t dlen = strlen(dir);
    size_t flen = strlen(file);
    int need_sep = (dlen > 0u && dir[dlen - 1u] != '/' && dir[dlen - 1u] != '\\');
    char *out = (char *)wasmicc_arena_alloc(arena, dlen + flen + (need_sep ? 2u : 1u));
    if (out == NULL) return NULL;
    memcpy(out, dir, dlen);
    if (need_sep) {
        out[dlen] = '/';
        memcpy(out + dlen + 1u, file, flen + 1u);
    } else {
        memcpy(out + dlen, file, flen + 1u);
    }
    return out;
}

static void wasmicc_emit_structured_diags(
    const wasmicc_host *host,
    const wasmicc_source_mgr *src,
    const wasmicc_diag_list *diags
)
{
    size_t i;
    size_t count;
    if (host == NULL || host->on_diag == NULL || diags == NULL) {
        return;
    }
    count = wasmicc_diag_count(diags);
    for (i = 0u; i < count; ++i) {
        const wasmicc_diag *d = wasmicc_diag_get(diags, i);
        wasmicc_loc loc;
        if (d == NULL) continue;
        loc = wasmicc_source_locate(src, d->span);
        host->on_diag(
            host->user_data,
            (int)d->severity,
            loc.filename != NULL ? loc.filename : "<unknown>",
            loc.line,
            loc.col,
            d->span.length,
            d->message != NULL ? d->message : "",
            d->fix
        );
    }
}

static int wasmicc_load_obj_file(
    wasmicc_arena *arena,
    const wasmicc_host *host,
    const char *path,
    wasmicc_link_input *link_inputs,
    size_t *link_count
)
{
    const char *obj_data = NULL;
    size_t obj_len = 0u;
    wasmicc_ir_module *obj_mod;
    const char *obj_err = NULL;

    if (host == NULL || host->read_file == NULL ||
        host->read_file(host->user_data, path, &obj_data, &obj_len) != 0) {
        return -1;
    }
    obj_mod = (wasmicc_ir_module *)wasmicc_arena_calloc(arena, 1u, sizeof(wasmicc_ir_module));
    if (obj_mod == NULL ||
        !wasmicc_obj_read(arena, (const uint8_t *)obj_data, obj_len, obj_mod, &obj_err)) {
        wasmicc_write_str(host, 1, "wasmicc: error: ");
        wasmicc_write_str(host, 1, path);
        wasmicc_write_str(host, 1, ": ");
        wasmicc_write_str(host, 1, obj_err != NULL ? obj_err : "invalid object file");
        wasmicc_write_str(host, 1, "\n");
        return -2;
    }
    if (*link_count < 192u) {
        link_inputs[*link_count].filename = path;
        link_inputs[*link_count].mod = obj_mod;
        (*link_count)++;
    }
    return 0;
}

static int wasmicc_try_lib_index(
    wasmicc_arena *arena,
    const wasmicc_host *host,
    const char *lib_dir,
    const char *lname,
    wasmicc_link_input *link_inputs,
    size_t *link_count
)
{
    const char *idx_path = wasmicc_join_path(arena, lib_dir, "index");
    const char *idx_data = NULL;
    size_t idx_len = 0u;
    size_t lname_len = strlen(lname);
    size_t pos = 0u;

    if (idx_path == NULL || host == NULL || host->read_file == NULL ||
        host->read_file(host->user_data, idx_path, &idx_data, &idx_len) != 0) {
        return 0;
    }
    while (pos < idx_len) {
        size_t line_start = pos;
        size_t line_end;
        size_t p;
        while (pos < idx_len && idx_data[pos] != '\n') pos++;
        line_end = pos;
        if (pos < idx_len && idx_data[pos] == '\n') pos++;
        while (line_start < line_end &&
               (idx_data[line_start] == ' ' || idx_data[line_start] == '\t' || idx_data[line_start] == '\r')) {
            line_start++;
        }
        if (line_start >= line_end || idx_data[line_start] == '#') continue;
        if (line_end - line_start > lname_len &&
            memcmp(idx_data + line_start, lname, lname_len) == 0 &&
            idx_data[line_start + lname_len] == ':') {
            p = line_start + lname_len + 1u;
            while (p < line_end) {
                size_t tok_start;
                size_t tok_len;
                char *entry;
                const char *cand;
                int rc;
                while (p < line_end && (idx_data[p] == ' ' || idx_data[p] == '\t' || idx_data[p] == '\r')) p++;
                if (p >= line_end) break;
                tok_start = p;
                while (p < line_end && idx_data[p] != ' ' && idx_data[p] != '\t' && idx_data[p] != '\r') p++;
                tok_len = p - tok_start;
                if (tok_len == 0u) continue;
                entry = wasmicc_arena_strndup(arena, idx_data + tok_start, tok_len);
                if (entry == NULL) return -1;
                cand = (entry[0] == '/') ? entry : wasmicc_join_path(arena, lib_dir, entry);
                if (cand == NULL) return -1;
                rc = wasmicc_load_obj_file(arena, host, cand, link_inputs, link_count);
                if (rc != 0) {
                    if (rc == -1) {
                        wasmicc_write_str(host, 1, "wasmicc: error: cannot read object file '");
                        wasmicc_write_str(host, 1, cand);
                        wasmicc_write_str(host, 1, "'\n");
                    }
                    return -1;
                }
            }
            return 1;
        }
    }
    return 0;
}

int wasmicc_driver_run(
    const wasmicc_host *host,
    const wasmicc_frontend *const *frontends,
    size_t frontend_count,
    int argc,
    const char *const *argv
)
{
    const char *inputs[128];
    const char *input_langs[128];
    size_t input_count = 0u;
    const char *lib_names[64];
    size_t lib_count = 0u;
    const char *lib_dirs[64];
    size_t lib_dir_count = 0u;
    const char *inc_dirs[64];
    size_t inc_count = 0u;
    wasmicc_define_arg defines[64];
    size_t def_count = 0u;
    const char *undefines[64];
    size_t undef_count = 0u;

    const char *output_path = NULL;
    const char *sysroot = NULL;
    const char *std_name = NULL;
    const char *cur_lang = NULL;
    int preprocess_only = 0;
    int compile_only = 0;
    int debug_info = 0;
    int trap_signed_overflow = 0;
    int simd128 = 0;
    uint32_t max_errors = 0u;
    int i;

    wasmicc_arena arena;
    wasmicc_loader loader;
    wasmicc_source_mgr src;
    wasmicc_diag_list diags;
    wasmicc_link_input link_inputs[192];
    size_t link_count = 0u;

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
        if (strcmp(arg, "-c") == 0) {
            compile_only = 1;
            continue;
        }
        if (strcmp(arg, "-g") == 0) {
            debug_info = 1;
            continue;
        }
        if (strcmp(arg, "-o") == 0 && i + 1 < argc) {
            output_path = argv[++i];
            continue;
        }
        if (strncmp(arg, "-I", 2) == 0) {
            const char *dir = arg[2] != '\0' ? arg + 2 : (i + 1 < argc ? argv[++i] : NULL);
            if (dir != NULL && inc_count < 64u) inc_dirs[inc_count++] = dir;
            continue;
        }
        if (strncmp(arg, "-D", 2) == 0) {
            const char *def = arg[2] != '\0' ? arg + 2 : (i + 1 < argc ? argv[++i] : NULL);
            if (def != NULL && def_count < 64u) {
                const char *eq = strchr(def, '=');
                if (eq != NULL) {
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
        if (strncmp(arg, "-U", 2) == 0) {
            const char *u = arg[2] != '\0' ? arg + 2 : (i + 1 < argc ? argv[++i] : NULL);
            if (u != NULL && undef_count < 64u) undefines[undef_count++] = u;
            continue;
        }
        if (strncmp(arg, "-L", 2) == 0) {
            const char *dir = arg[2] != '\0' ? arg + 2 : (i + 1 < argc ? argv[++i] : NULL);
            if (dir != NULL && lib_dir_count < 64u) lib_dirs[lib_dir_count++] = dir;
            continue;
        }
        if (strncmp(arg, "-l", 2) == 0) {
            const char *lib = arg[2] != '\0' ? arg + 2 : (i + 1 < argc ? argv[++i] : NULL);
            if (lib != NULL && lib_count < 64u) lib_names[lib_count++] = lib;
            continue;
        }
        if (strncmp(arg, "-x", 2) == 0) {
            const char *lang = arg[2] != '\0' ? arg + 2 : (i + 1 < argc ? argv[++i] : NULL);
            cur_lang = (lang != NULL && strcmp(lang, "none") == 0) ? NULL : lang;
            continue;
        }
        if (strncmp(arg, "-std=", 5) == 0) {
            std_name = arg + 5;
            if (strcmp(std_name, "c99") != 0 && strcmp(std_name, "gnu99") != 0 &&
                strcmp(std_name, "c11") != 0 && strcmp(std_name, "gnu11") != 0 &&
                strcmp(std_name, "c17") != 0 && strcmp(std_name, "c18") != 0 &&
                strcmp(std_name, "gnu17") != 0 && strcmp(std_name, "c23") != 0 &&
                strcmp(std_name, "gnu23") != 0) {
                wasmicc_write_str(host, 1, "wasmicc: error: unknown language standard '");
                wasmicc_write_str(host, 1, std_name);
                wasmicc_write_str(host, 1, "'\n");
                return 1;
            }
            continue;
        }
        if (strncmp(arg, "--sysroot=", 10) == 0) {
            sysroot = arg + 10;
            continue;
        }
        if (strcmp(arg, "--sysroot") == 0 && i + 1 < argc) {
            sysroot = argv[++i];
            continue;
        }
        if (strcmp(arg, "-ftrapv") == 0 ||
            strcmp(arg, "-fsanitize=signed-integer-overflow") == 0) {
            trap_signed_overflow = 1;
            continue;
        }
        if (strcmp(arg, "-msimd128") == 0) {
            simd128 = 1;
            continue;
        }
        if (strcmp(arg, "-mno-simd128") == 0) {
            simd128 = 0;
            continue;
        }
        if (strncmp(arg, "-ferror-limit=", 14) == 0) {
            const char *val = arg + 14;
            uint32_t n = 0u;
            while (*val >= '0' && *val <= '9') {
                n = n * 10u + (uint32_t)(*val - '0');
                val++;
            }
            max_errors = (n > 0u) ? n : 1u;
            continue;
        }
        if (strncmp(arg, "-W", 2) == 0 || strncmp(arg, "-O", 2) == 0) {
            continue;
        }
        if (arg[0] == '-') {
            wasmicc_write_str(host, 1, "wasmicc: error: unknown option '");
            wasmicc_write_str(host, 1, arg);
            wasmicc_write_str(host, 1, "'\n");
            return 1;
        }
        if (input_count < 128u) {
            inputs[input_count] = arg;
            input_langs[input_count] = cur_lang;
            input_count++;
        }
    }

    if (input_count == 0u) {
        wasmicc_write_str(host, 1, "wasmicc: error: no input files\n");
        return 1;
    }

    wasmicc_arena_init(&arena, 0u);
    loader.read_file = host != NULL ? host->read_file : NULL;
    loader.user_data = host != NULL ? host->user_data : NULL;
    wasmicc_source_init(&src, &arena, &loader);
    wasmicc_diag_init(&diags, &arena, max_errors);

    if (sysroot != NULL) {
        if (inc_count < 64u) {
            inc_dirs[inc_count++] = wasmicc_join_path(&arena, sysroot, "include");
        }
        if (lib_dir_count < 64u) {
            lib_dirs[lib_dir_count++] = wasmicc_join_path(&arena, sysroot, "lib");
        }
    } else {
        if (inc_count < 64u) {
            inc_dirs[inc_count++] = "/wasmicc/include";
        }
        if (lib_dir_count < 64u) {
            lib_dirs[lib_dir_count++] = "/wasmicc/lib";
        }
    }

    /* Normalize -D name=value strings in arena. */
    for (i = 0; i < (int)def_count; ++i) {
        const char *eq = strchr(defines[i].name, '=');
        if (eq != NULL) {
            defines[i].name = wasmicc_arena_strndup(
                &arena, defines[i].name, (size_t)(eq - defines[i].name));
        }
    }

    /* Process each input file. */
    for (i = 0; i < (int)input_count; ++i) {
        const char *path = inputs[i];
        const char *forced = input_langs[i];
        int is_obj = (forced == NULL && wasmicc_has_ext(path, ".o"));

        if (is_obj) {
            const char *obj_data = NULL;
            size_t obj_len = 0u;
            wasmicc_ir_module *obj_mod;
            const char *obj_err = NULL;

            if (compile_only || preprocess_only) {
                continue;
            }
            if (host == NULL || host->read_file == NULL ||
                host->read_file(host->user_data, path, &obj_data, &obj_len) != 0) {
                wasmicc_write_str(host, 1, "wasmicc: error: cannot read object file '");
                wasmicc_write_str(host, 1, path);
                wasmicc_write_str(host, 1, "'\n");
                wasmicc_arena_destroy(&arena);
                return 1;
            }
            obj_mod = (wasmicc_ir_module *)wasmicc_arena_calloc(&arena, 1u, sizeof(wasmicc_ir_module));
            if (obj_mod == NULL ||
                !wasmicc_obj_read(&arena, (const uint8_t *)obj_data, obj_len, obj_mod, &obj_err)) {
                wasmicc_write_str(host, 1, "wasmicc: error: ");
                wasmicc_write_str(host, 1, path);
                wasmicc_write_str(host, 1, ": ");
                wasmicc_write_str(host, 1, obj_err != NULL ? obj_err : "invalid object file");
                wasmicc_write_str(host, 1, "\n");
                wasmicc_arena_destroy(&arena);
                return 1;
            }
            link_inputs[link_count].filename = path;
            link_inputs[link_count].mod = obj_mod;
            link_count++;
        } else {
            const wasmicc_frontend *fe = wasmicc_find_frontend_for_file(
                frontends, frontend_count, path, forced);
            wasmicc_file_id fid;
            wasmicc_compile_req req;
            wasmicc_ir_module *ir_mod;
            int ok;

            if (fe == NULL) {
                if (wasmicc_is_cpp_ext(path)) {
                    wasmicc_write_str(host, 1, "wasmicc: error: C++ is not included in this build; use wasmicc++\n");
                } else {
                    wasmicc_write_str(host, 1, "wasmicc: error: unrecognized file type\n");
                }
                wasmicc_arena_destroy(&arena);
                return 1;
            }

            fid = wasmicc_source_load(&src, path);
            if (fid == WASMICC_FILE_INVALID) {
                wasmicc_write_str(host, 1, "wasmicc: error: cannot read input file '");
                wasmicc_write_str(host, 1, path);
                wasmicc_write_str(host, 1, "'\n");
                wasmicc_arena_destroy(&arena);
                return 1;
            }

            memset(&req, 0, sizeof(req));
            req.arena = &arena;
            req.src = &src;
            req.diags = &diags;
            req.main_file = fid;
            req.include_dirs = inc_dirs;
            req.include_dir_count = inc_count;
            req.defines = defines;
            req.define_count = def_count;
            req.undefines = undefines;
            req.undefine_count = undef_count;
            req.std_name = std_name;
            req.debug_info = debug_info;
            req.trap_signed_overflow = trap_signed_overflow;
            req.simd128 = simd128;
            req.preprocess_only = preprocess_only;
            req.write_fn = host != NULL ? host->write : NULL;
            req.write_user_data = host != NULL ? host->user_data : NULL;

            ir_mod = (wasmicc_ir_module *)wasmicc_arena_calloc(&arena, 1u, sizeof(wasmicc_ir_module));
            ok = (ir_mod != NULL && fe->compile_to_ir != NULL)
                ? fe->compile_to_ir(&req, ir_mod) : 0;

            if (host != NULL && host->write != NULL) {
                wasmicc_diag_format_all(&src, &diags, host->write, host->user_data);
            }
            wasmicc_emit_structured_diags(host, &src, &diags);
            if (!ok || wasmicc_diag_error_count(&diags) > 0u) {
                wasmicc_arena_destroy(&arena);
                return 1;
            }

            if (preprocess_only) {
                continue;
            }
            if (compile_only) {
                uint8_t *obj_bytes = NULL;
                size_t obj_len = 0u;
                const char *out_o = (output_path != NULL && input_count == 1u)
                    ? output_path : wasmicc_default_obj_name(&arena, path);
                if (!wasmicc_obj_write(&arena, ir_mod, &obj_bytes, &obj_len) ||
                    host == NULL || host->write_file == NULL ||
                    host->write_file(host->user_data, out_o, obj_bytes, obj_len) != 0) {
                    wasmicc_write_str(host, 1, "wasmicc: error: failed to write object file\n");
                    wasmicc_arena_destroy(&arena);
                    return 1;
                }
            } else {
                link_inputs[link_count].filename = path;
                link_inputs[link_count].mod = ir_mod;
                link_count++;
            }
        }
    }

    if (preprocess_only || compile_only) {
        wasmicc_arena_destroy(&arena);
        return 0;
    }

    /* Resolve -l<name> object files from -L / sysroot lib dirs (index first, then lib<name>.o / <name>.o). */
    for (i = 0; i < (int)lib_count && link_count < 192u; ++i) {
        const char *lname = lib_names[i];
        size_t d;
        int found = 0;
        for (d = 0u; d < lib_dir_count && !found; ++d) {
            int idx_rc = wasmicc_try_lib_index(&arena, host, lib_dirs[d], lname, link_inputs, &link_count);
            if (idx_rc < 0) {
                wasmicc_arena_destroy(&arena);
                return 1;
            }
            if (idx_rc > 0) {
                found = 1;
                break;
            }
            {
                size_t llen = strlen(lname);
                char *fname1 = (char *)wasmicc_arena_alloc(&arena, llen + 6u);
                const char *cand;
                int rc;
                if (fname1 == NULL) continue;
                memcpy(fname1, "lib", 3u);
                memcpy(fname1 + 3u, lname, llen);
                memcpy(fname1 + 3u + llen, ".o", 3u);
                cand = wasmicc_join_path(&arena, lib_dirs[d], fname1);
                if (cand != NULL) {
                    rc = wasmicc_load_obj_file(&arena, host, cand, link_inputs, &link_count);
                    if (rc == -2) {
                        wasmicc_arena_destroy(&arena);
                        return 1;
                    }
                    if (rc == 0) {
                        found = 1;
                        break;
                    }
                }
                memcpy(fname1, lname, llen);
                memcpy(fname1 + llen, ".o", 3u);
                cand = wasmicc_join_path(&arena, lib_dirs[d], fname1);
                if (cand != NULL) {
                    rc = wasmicc_load_obj_file(&arena, host, cand, link_inputs, &link_count);
                    if (rc == -2) {
                        wasmicc_arena_destroy(&arena);
                        return 1;
                    }
                    if (rc == 0) {
                        found = 1;
                        break;
                    }
                }
            }
        }
        if (!found) {
            wasmicc_write_str(host, 1, "wasmicc: error: cannot find -l");
            wasmicc_write_str(host, 1, lname);
            wasmicc_write_str(host, 1, "\n");
            wasmicc_arena_destroy(&arena);
            return 1;
        }
    }

    /* Link and emit .wasm */
    {
        wasmicc_ir_module linked_mod;
        uint8_t *wasm_bytes = NULL;
        size_t wasm_len = 0u;
        const char *out_w = output_path != NULL ? output_path : "a.wasm";
        int ok;

        if (link_count == 1u) {
            /* Single-TU fast path: still run linker to strip dead code/data and check unresolved! */
            ok = wasmicc_link(
                &arena, link_inputs, link_count, &linked_mod,
                host != NULL ? host->write : NULL, host != NULL ? host->user_data : NULL);
        } else {
            ok = wasmicc_link(
                &arena, link_inputs, link_count, &linked_mod,
                host != NULL ? host->write : NULL, host != NULL ? host->user_data : NULL);
        }
        if (!ok || !wasmicc_wasm_emit(&arena, &linked_mod, &wasm_bytes, &wasm_len)) {
            wasmicc_arena_destroy(&arena);
            return 1;
        }
        if (host == NULL || host->write_file == NULL ||
            host->write_file(host->user_data, out_w, wasm_bytes, wasm_len) != 0) {
            wasmicc_write_str(host, 1, "wasmicc: error: failed to write output file\n");
            wasmicc_arena_destroy(&arena);
            return 1;
        }
    }

    wasmicc_arena_destroy(&arena);
    return 0;
}
