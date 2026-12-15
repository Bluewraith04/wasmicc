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
        link_inputs[*link_count].is_library = 1;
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

/** Map a -std= value (including GCC aliases) to the name the frontends know; NULL if unknown. */
static const char *wasmicc_canonical_std(const char *s)
{
    static const char *const map[][2] = {
        { "c99", "c99" }, { "c9x", "c99" }, { "iso9899:1999", "c99" }, { "iso9899:199x", "c99" },
        { "gnu99", "gnu99" }, { "gnu9x", "gnu99" },
        { "c11", "c11" }, { "c1x", "c11" }, { "iso9899:2011", "c11" },
        { "gnu11", "gnu11" }, { "gnu1x", "gnu11" },
        { "c17", "c17" }, { "c18", "c17" }, { "iso9899:2017", "c17" }, { "iso9899:2018", "c17" },
        { "gnu17", "gnu17" }, { "gnu18", "gnu17" },
        { "c23", "c23" }, { "c2x", "c23" }, { "iso9899:2024", "c23" },
        { "gnu23", "gnu23" }, { "gnu2x", "gnu23" },
        { "c++98", "c++98" }, { "c++03", "c++03" }, { "c++11", "c++11" }, { "c++0x", "c++11" },
        { "c++14", "c++14" }, { "c++1y", "c++14" }, { "c++17", "c++17" }, { "c++1z", "c++17" },
        { "c++20", "c++20" }, { "c++2a", "c++20" }, { "c++23", "c++23" }, { "c++2b", "c++23" },
        { "gnu++98", "c++98" }, { "gnu++03", "c++03" }, { "gnu++11", "c++11" }, { "gnu++0x", "c++11" },
        { "gnu++14", "c++14" }, { "gnu++1y", "c++14" }, { "gnu++17", "c++17" }, { "gnu++1z", "c++17" },
        { "gnu++20", "c++20" }, { "gnu++2a", "c++20" }, { "gnu++23", "c++23" }, { "gnu++2b", "c++23" }
    };
    size_t k;
    for (k = 0u; k < sizeof(map) / sizeof(map[0]); ++k) {
        if (strcmp(s, map[k][0]) == 0) return map[k][1];
    }
    return NULL;
}

/** GCC/Clang flags that have no effect on wasm32 output (or match wasmicc's fixed behaviour). */
static int wasmicc_is_ignored_flag(const char *arg)
{
    static const char *const exact[] = {
        "-w", "-pedantic", "-pedantic-errors", "-Wpedantic", "-pipe", "-ffreestanding", "-fhosted",
        "-fno-builtin", "-fbuiltin", "-fPIC", "-fpic", "-fPIE", "-fpie", "-fno-pic", "-fno-pie", "-no-pie",
        "-fno-common", "-fcommon", "-fno-strict-aliasing", "-fstrict-aliasing", "-fwrapv",
        "-fno-exceptions", "-fno-cxx-exceptions", "-fno-rtti", "-frtti", "-fsigned-char",
        "-fno-omit-frame-pointer", "-fomit-frame-pointer", "-ffunction-sections", "-fdata-sections",
        "-fno-asynchronous-unwind-tables", "-fno-unwind-tables", "-fno-stack-protector",
        "-fstack-protector", "-fstack-protector-strong", "-fstack-protector-all", "-fno-plt",
        "-fno-ident", "-ffast-math", "-fno-fast-math", "-fno-math-errno", "-fmath-errno",
        "-fcolor-diagnostics", "-fno-color-diagnostics", "-fdiagnostics-color", "-fno-diagnostics-color",
        "-fno-delete-null-pointer-checks", "-fno-strict-overflow", "-fno-inline", "-finline-functions",
        "-fvisibility-inlines-hidden", "-fno-semantic-interposition", "-fno-threadsafe-statics",
        "-nostartfiles", "-static", "-shared-libgcc", "-static-libgcc", "-pthread", "-mbulk-memory",
        "-mno-bulk-memory", "-msign-ext", "-mno-sign-ext", "-mnontrapping-fptoint",
        "-mno-nontrapping-fptoint", "-mmutable-globals", "-mmultivalue", "-mno-multivalue",
        "-mreference-types", "-mno-reference-types", "-mno-exception-handling"
    };
    static const char *const prefix[] = {
        "-W", "-O", "-mcpu=", "-march=", "-mtune=", "-fvisibility=", "-fdiagnostics-color=",
        "-fmessage-length=", "-fdebug-prefix-map=", "-ffile-prefix-map=", "-fmacro-prefix-map=",
        "-fno-sanitize", "-fsanitize-trap", "-ftemplate-depth=", "-fconstexpr-depth="
    };
    size_t k;
    for (k = 0u; k < sizeof(exact) / sizeof(exact[0]); ++k) {
        if (strcmp(arg, exact[k]) == 0) return 1;
    }
    for (k = 0u; k < sizeof(prefix) / sizeof(prefix[0]); ++k) {
        if (strncmp(arg, prefix[k], strlen(prefix[k])) == 0) return 1;
    }
    return 0;
}

/** Path with its extension replaced (or appended) by ext. */
static const char *wasmicc_replace_ext(wasmicc_arena *arena, const char *path, const char *ext)
{
    const char *slash = strrchr(path, '/');
    const char *bslash = strrchr(path, '\\');
    const char *base = slash > bslash ? slash : bslash;
    const char *dot = strrchr(path, '.');
    size_t stem = (dot != NULL && (base == NULL || dot > base)) ? (size_t)(dot - path) : strlen(path);
    size_t elen = strlen(ext);
    char *out = (char *)wasmicc_arena_alloc(arena, stem + elen + 1u);
    if (out == NULL) return NULL;
    memcpy(out, path, stem);
    memcpy(out + stem, ext, elen + 1u);
    return out;
}

/** Build "target: deps" Make rules for files [first, last) of the source manager. */
static int wasmicc_write_deps(
    wasmicc_arena *arena,
    const wasmicc_host *host,
    const wasmicc_source_mgr *src,
    size_t first,
    size_t last,
    const char *target,
    const char *dep_path,
    int user_only,
    int phony,
    const char *sysroot
)
{
    size_t cap = 256u, len = 0u, f, pass;
    char *buf = (char *)wasmicc_arena_alloc(arena, cap);
    if (buf == NULL) return 0;
    for (pass = 0u; pass < 2u; ++pass) {
        size_t written = 0u;
        if (pass == 1u && !phony) break;
        for (f = first; f < last; ++f) {
            const char *name = src->files[f].filename;
            const char *parts[4];
            size_t np = 0u, p;
            if (name == NULL || name[0] == '<') continue;
            if (strchr(name, '/') == NULL && strchr(name, '\\') == NULL && f != first) continue; /* embedded */
            if (user_only && f != first && sysroot != NULL && strncmp(name, sysroot, strlen(sysroot)) == 0) continue;
            if (pass == 0u) {
                if (written == 0u) { parts[np++] = target; parts[np++] = ":"; }
                parts[np++] = " ";
                parts[np++] = name;
            } else {
                if (f == first) continue;
                parts[np++] = "\n";
                parts[np++] = name;
                parts[np++] = ":\n";
            }
            for (p = 0u; p < np; ++p) {
                size_t pl = strlen(parts[p]);
                if (len + pl + 2u > cap) {
                    size_t nc = cap * 2u;
                    char *nb;
                    while (nc < len + pl + 2u) nc *= 2u;
                    nb = (char *)wasmicc_arena_alloc(arena, nc);
                    if (nb == NULL) return 0;
                    memcpy(nb, buf, len);
                    buf = nb;
                    cap = nc;
                }
                memcpy(buf + len, parts[p], pl);
                len += pl;
            }
            written++;
        }
        if (pass == 0u) buf[len++] = '\n';
    }
    if (dep_path == NULL) {
        if (host != NULL && host->write != NULL) host->write(host->user_data, 0, buf, len);
        return 1;
    }
    return host != NULL && host->write_file != NULL &&
           host->write_file(host->user_data, dep_path, (const uint8_t *)buf, len) == 0;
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
    int verbose = 0;
    int dump_macros = 0;
    int syntax_only = 0;
    int no_default_libs = 0;
    int deps_mode = 0;      /* 1 = -MD/-M (all headers), 2 = -MMD/-MM (user headers) */
    int deps_only = 0;      /* -M/-MM: print dependencies instead of compiling */
    int deps_phony = 0;
    const char *deps_file = NULL;
    const char *deps_target = NULL;
    int pre_kind[128];      /* 0 = -D, 1 = -U, 2 = -include */
    const char *pre_text[128];
    size_t pre_count = 0u;
    const char *prelude = NULL;
    size_t first_implicit_lib = 0u;
    int any_cpp = 0;
    int has_cpp = wasmicc_find_frontend_for_file(frontends, frontend_count, "x.cpp", NULL) != NULL;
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
        if (strcmp(arg, "--version") == 0) {
            wasmicc_write_str(host, 0, has_cpp
                ? "wasmicc++ " WASMICC_VERSION_STRING " (C++ support is experimental)\n"
                : "wasmicc " WASMICC_VERSION_STRING "\n");
            return 0;
        }
        if (strcmp(arg, "-v") == 0) {
            /* GCC: print the version and keep going. */
            wasmicc_write_str(host, 1, has_cpp
                ? "wasmicc++ version " WASMICC_VERSION_STRING " (target wasm32, C++ support is experimental)\n"
                : "wasmicc version " WASMICC_VERSION_STRING " (target wasm32)\n");
            verbose = 1;
            continue;
        }
        if (strcmp(arg, "--help") == 0 || strcmp(arg, "-h") == 0) {
            wasmicc_write_str(host, 0, has_cpp
                ? "usage: wasmicc++ [options] file...\nnote: C++ support is experimental; many C++ features and library headers do not work yet\n"
                : "usage: wasmicc [options] file...\n");
            return 0;
        }
        if (strcmp(arg, "-E") == 0) {
            preprocess_only = 1;
            continue;
        }
        if (strcmp(arg, "-dM") == 0) {
            dump_macros = 1;
            continue;
        }
        if (strcmp(arg, "-c") == 0) {
            compile_only = 1;
            continue;
        }
        if (strcmp(arg, "-fsyntax-only") == 0) {
            syntax_only = 1;
            continue;
        }
        if (strcmp(arg, "-g") == 0 || (arg[1] == 'g' && arg[2] >= '0' && arg[2] <= '3' && arg[3] == '\0')) {
            debug_info = arg[2] != '0';
            continue;
        }
        if (strcmp(arg, "-o") == 0 && i + 1 < argc) {
            output_path = argv[++i];
            continue;
        }
        if (strncmp(arg, "-o", 2) == 0 && arg[2] != '\0') {
            output_path = arg + 2;
            continue;
        }
        if (strncmp(arg, "-I", 2) == 0 || strcmp(arg, "-isystem") == 0 ||
            strcmp(arg, "-iquote") == 0 || strcmp(arg, "-idirafter") == 0) {
            /* -iquote/-isystem/-idirafter all join the one search list (quote dirs are searched for <> too). */
            const char *dir = (arg[1] == 'I' && arg[2] != '\0') ? arg + 2 : (i + 1 < argc ? argv[++i] : NULL);
            if (dir != NULL && inc_count < 64u) inc_dirs[inc_count++] = dir;
            continue;
        }
        if (strncmp(arg, "-D", 2) == 0 || strncmp(arg, "-U", 2) == 0 || strcmp(arg, "-include") == 0) {
            int kind = arg[1] == 'D' ? 0 : (arg[1] == 'U' ? 1 : 2);
            const char *val = (kind < 2 && arg[2] != '\0') ? arg + 2 : (i + 1 < argc ? argv[++i] : NULL);
            if (val != NULL && pre_count < 128u) {
                pre_kind[pre_count] = kind;
                pre_text[pre_count] = val;
                pre_count++;
            }
            continue;
        }
        if (strncmp(arg, "-L", 2) == 0) {
            const char *dir = arg[2] != '\0' ? arg + 2 : (i + 1 < argc ? argv[++i] : NULL);
            if (dir != NULL && lib_dir_count < 64u) lib_dirs[lib_dir_count++] = dir;
            continue;
        }
        if (strncmp(arg, "-l", 2) == 0) {
            const char *lib = arg[2] != '\0' ? arg + 2 : (i + 1 < argc ? argv[++i] : NULL);
            size_t k;
            int dup = 0;
            /* libm, libpthread, libdl and librt live inside libc here. */
            if (lib != NULL && (strcmp(lib, "m") == 0 || strcmp(lib, "pthread") == 0 ||
                                strcmp(lib, "dl") == 0 || strcmp(lib, "rt") == 0)) {
                lib = "c";
            }
            for (k = 0u; lib != NULL && k < lib_count; ++k) if (strcmp(lib_names[k], lib) == 0) dup = 1;
            if (lib != NULL && !dup && lib_count < 64u) lib_names[lib_count++] = lib;
            continue;
        }
        if (strcmp(arg, "-nostdlib") == 0 || strcmp(arg, "-nodefaultlibs") == 0 ||
            strcmp(arg, "-nolibc") == 0) {
            no_default_libs = 1;
            continue;
        }
        if (strcmp(arg, "-x") == 0 || strncmp(arg, "-x", 2) == 0) {
            const char *lang = arg[2] != '\0' ? arg + 2 : (i + 1 < argc ? argv[++i] : NULL);
            cur_lang = (lang != NULL && strcmp(lang, "none") == 0) ? NULL : lang;
            continue;
        }
        if (strncmp(arg, "-std=", 5) == 0) {
            std_name = wasmicc_canonical_std(arg + 5);
            if (std_name == NULL) {
                wasmicc_write_str(host, 1, "wasmicc: error: unknown language standard '");
                wasmicc_write_str(host, 1, arg + 5);
                wasmicc_write_str(host, 1, "'\n");
                return 1;
            }
            continue;
        }
        if (strcmp(arg, "-MD") == 0 || strcmp(arg, "-MMD") == 0) {
            deps_mode = arg[2] == 'M' ? 2 : 1;
            continue;
        }
        if (strcmp(arg, "-M") == 0 || strcmp(arg, "-MM") == 0) {
            deps_mode = arg[2] == 'M' ? 2 : 1;
            deps_only = 1;
            continue;
        }
        if (strcmp(arg, "-MP") == 0) {
            deps_phony = 1;
            continue;
        }
        if ((strcmp(arg, "-MF") == 0 || strcmp(arg, "-MT") == 0 || strcmp(arg, "-MQ") == 0) && i + 1 < argc) {
            if (arg[2] == 'F') deps_file = argv[++i];
            else deps_target = argv[++i];
            continue;
        }
        if (strncmp(arg, "--target=", 9) == 0 || (strcmp(arg, "-target") == 0 && i + 1 < argc)) {
            const char *t = arg[1] == '-' ? arg + 9 : argv[++i];
            if (strncmp(t, "wasm32", 6) != 0) {
                wasmicc_write_str(host, 1, "wasmicc: error: unsupported target '");
                wasmicc_write_str(host, 1, t);
                wasmicc_write_str(host, 1, "'; wasmicc only targets wasm32\n");
                return 1;
            }
            continue;
        }
        if (strcmp(arg, "-fexceptions") == 0 || strcmp(arg, "-fcxx-exceptions") == 0) {
            wasmicc_write_str(host, 1, "wasmicc: error: exceptions are not supported (");
            wasmicc_write_str(host, 1, arg);
            wasmicc_write_str(host, 1, "); build without them\n");
            return 1;
        }
        if (wasmicc_is_ignored_flag(arg)) {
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
        if (strncmp(arg, "-ferror-limit=", 14) == 0 || strncmp(arg, "-fmax-errors=", 13) == 0) {
            const char *val = strchr(arg, '=') + 1;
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
        if (verbose) return 0;
        wasmicc_write_str(host, 1, "wasmicc: error: no input files\n");
        return 1;
    }
    if (dump_macros && !preprocess_only) {
        dump_macros = 0; /* GCC ignores -dM without -E */
    }
    if (deps_only) {
        preprocess_only = 1;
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

    /* -D/-U/-include become #define/#undef/#include lines, applied in command-line order. */
    if (pre_count > 0u) {
        size_t total = 1u, k, pos = 0u;
        char *buf;
        for (k = 0u; k < pre_count; ++k) total += strlen(pre_text[k]) + 16u;
        buf = (char *)wasmicc_arena_alloc(&arena, total);
        if (buf != NULL) {
            for (k = 0u; k < pre_count; ++k) {
                const char *t = pre_text[k];
                const char *eq = strchr(t, '=');
                const char *head = pre_kind[k] == 0 ? "#define " : (pre_kind[k] == 1 ? "#undef " : "#include \"");
                size_t hl = strlen(head);
                memcpy(buf + pos, head, hl);
                pos += hl;
                if (pre_kind[k] == 0 && eq != NULL) {
                    memcpy(buf + pos, t, (size_t)(eq - t));
                    pos += (size_t)(eq - t);
                    buf[pos++] = ' ';
                    memcpy(buf + pos, eq + 1, strlen(eq + 1));
                    pos += strlen(eq + 1);
                } else {
                    memcpy(buf + pos, t, strlen(t));
                    pos += strlen(t);
                    if (pre_kind[k] == 0) { memcpy(buf + pos, " 1", 2u); pos += 2u; }
                    if (pre_kind[k] == 2) buf[pos++] = '"';
                }
                buf[pos++] = '\n';
            }
            buf[pos] = '\0';
            prelude = buf;
        }
    }
    (void)defines;
    (void)undefines;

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
            link_inputs[link_count].is_library = 0;
            link_count++;
        } else {
            const wasmicc_frontend *fe = wasmicc_find_frontend_for_file(
                frontends, frontend_count, path, forced);
            wasmicc_file_id fid;
            wasmicc_compile_req req;
            wasmicc_ir_module *ir_mod;
            size_t first_src_file;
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

            if (strcmp(fe->name, "c") != 0) any_cpp = 1;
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
            /* A C++ -std on a C file (or the reverse) is ignored, as GCC does with a warning. */
            req.std_name = (std_name != NULL &&
                            ((strstr(std_name, "++") != NULL) == (strcmp(fe->name, "c") != 0)))
                ? std_name : NULL;
            req.debug_info = debug_info;
            req.trap_signed_overflow = trap_signed_overflow;
            req.simd128 = simd128;
            req.preprocess_only = preprocess_only;
            req.dump_macros = dump_macros;
            req.prelude = prelude;
            req.write_fn = (host != NULL && !deps_only) ? host->write : NULL;
            req.write_user_data = host != NULL ? host->user_data : NULL;

            first_src_file = (size_t)(fid - 1u);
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

            if (deps_mode != 0) {
                /* Target: -MT, else the object (-c) or output name; file: -MF, else stdout (-M) or <out>.d. */
                const char *obj_name = (compile_only && output_path != NULL && input_count == 1u)
                    ? output_path : wasmicc_default_obj_name(&arena, path);
                const char *target = deps_target != NULL ? deps_target : obj_name;
                const char *dpath = deps_file;
                if (dpath == NULL && !deps_only) {
                    dpath = wasmicc_replace_ext(&arena,
                        (compile_only || output_path == NULL || input_count > 1u) ? obj_name : output_path, ".d");
                }
                if (!wasmicc_write_deps(&arena, host, &src, first_src_file, src.file_count, target, dpath,
                                        deps_mode == 2, deps_phony, sysroot)) {
                    wasmicc_write_str(host, 1, "wasmicc: error: failed to write dependency file\n");
                    wasmicc_arena_destroy(&arena);
                    return 1;
                }
            }
            if (preprocess_only || syntax_only) {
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
                link_inputs[link_count].is_library = 0;
                link_count++;
            }
        }
    }

    if (preprocess_only || compile_only || syntax_only) {
        wasmicc_arena_destroy(&arena);
        return 0;
    }

    /* Default libraries (GCC links libc, g++ also its C++ runtime); skipped quietly when absent. */
    first_implicit_lib = lib_count;
    if (!no_default_libs) {
        const char *defaults[2];
        size_t nd = 0u, k, j;
        if (any_cpp) defaults[nd++] = "stl_rt";
        defaults[nd++] = "c";
        for (k = 0u; k < nd; ++k) {
            int have = 0;
            for (j = 0u; j < lib_count; ++j) if (strcmp(lib_names[j], defaults[k]) == 0) have = 1;
            if (!have && lib_count < 64u) lib_names[lib_count++] = defaults[k];
        }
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
        if (!found && (size_t)i >= first_implicit_lib) {
            continue;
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
        const char *out_w = output_path != NULL ? output_path : "a.out";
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
