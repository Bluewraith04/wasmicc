#include "wasm_link/wasm_link.h"

#include <stdint.h>
#include <string.h>

typedef struct wasmicc_sym_def {
    const char *name;
    size_t mod_idx;
    uint32_t item_idx;
    int is_func;
} wasmicc_sym_def;

typedef struct wasmicc_unres_entry {
    const char *name;
    const char **refs;
    size_t ref_count;
    size_t ref_cap;
} wasmicc_unres_entry;

typedef struct wasmicc_func_ref_pair {
    size_t mod_idx;
    uint32_t func_idx;
} wasmicc_func_ref_pair;

static void link_err_str(wasmicc_write_fn w, void *ud, const char *s)
{
    if (w != NULL && s != NULL) {
        w(ud, 1, s, strlen(s));
    }
}

static const wasmicc_sym_def *find_sym_def(
    const wasmicc_sym_def *defs,
    size_t def_count,
    const char *name,
    int is_func
)
{
    size_t i;
    if (name == NULL) return NULL;
    for (i = 0u; i < def_count; ++i) {
        if (defs[i].is_func == is_func && defs[i].name != NULL &&
            strcmp(defs[i].name, name) == 0) {
            return &defs[i];
        }
    }
    return NULL;
}

static void record_unresolved(
    wasmicc_arena *arena,
    wasmicc_unres_entry **list,
    size_t *count,
    size_t *cap,
    const char *sym_name,
    const char *filename
)
{
    size_t i, j;
    wasmicc_unres_entry *ent = NULL;
    if (sym_name == NULL) sym_name = "<unknown>";
    if (filename == NULL) filename = "<input>";

    for (i = 0u; i < *count; ++i) {
        if (strcmp((*list)[i].name, sym_name) == 0) {
            ent = &(*list)[i];
            break;
        }
    }
    if (ent == NULL) {
        if (*count == *cap) {
            size_t nc = *cap == 0u ? 8u : *cap * 2u;
            wasmicc_unres_entry *nl = (wasmicc_unres_entry *)wasmicc_arena_alloc(
                arena, nc * sizeof(wasmicc_unres_entry));
            if (nl == NULL) return;
            if (*count > 0u) memcpy(nl, *list, *count * sizeof(wasmicc_unres_entry));
            *list = nl;
            *cap = nc;
        }
        ent = &(*list)[(*count)++];
        memset(ent, 0, sizeof(*ent));
        ent->name = sym_name;
    }
    for (j = 0u; j < ent->ref_count; ++j) {
        if (strcmp(ent->refs[j], filename) == 0) {
            return;
        }
    }
    if (ent->ref_count == ent->ref_cap) {
        size_t nc = ent->ref_cap == 0u ? 4u : ent->ref_cap * 2u;
        const char **nr = (const char **)wasmicc_arena_alloc(arena, nc * sizeof(const char *));
        if (nr == NULL) return;
        if (ent->ref_count > 0u) memcpy(nr, ent->refs, ent->ref_count * sizeof(const char *));
        ent->refs = nr;
        ent->ref_cap = nc;
    }
    ent->refs[ent->ref_count++] = filename;
}

/** True when atexit or the stdio module (the one defining fflush) is reachable: libc's exit hook has work. */
static int wasmicc_link_needs_finish(const wasmicc_link_input *inputs, size_t input_count, uint8_t **func_reach)
{
    size_t m, i;
    for (m = 0u; m < input_count; ++m) {
        const wasmicc_ir_module *mod = inputs[m].mod;
        int is_stdio = 0, any_reach = 0;
        if (mod == NULL || !inputs[m].is_library) continue;
        for (i = 0u; i < mod->func_count; ++i) {
            const wasmicc_ir_func *fn = mod->funcs[i];
            if (fn->is_extern || fn->name == NULL) continue;
            if (strcmp(fn->name, "fflush") == 0) is_stdio = 1;
            if (func_reach[m][i]) {
                if (strcmp(fn->name, "atexit") == 0) return 1;
                any_reach = 1;
            }
        }
        if (is_stdio && any_reach) return 1;
    }
    return 0;
}

int wasmicc_link(
    wasmicc_arena *arena,
    const wasmicc_link_input *inputs,
    size_t input_count,
    wasmicc_ir_module *out_mod,
    wasmicc_write_fn err_write,
    void *err_user_data
)
{
    wasmicc_sym_def *defs = NULL;
    size_t def_count = 0u;
    size_t def_cap = 0u;
    int has_error = 0;
    int has_main = 0;
    int finish_pending = 0;
    size_t finish_m = 0u, finish_i = 0u;

    uint8_t **func_reach = NULL;
    uint8_t **data_reach = NULL;
    uint32_t **func_remap = NULL;
    uint32_t **data_remap = NULL;
    uint32_t **sig_remap = NULL;

    wasmicc_func_ref_pair *queue = NULL;
    size_t q_head = 0u;
    size_t q_tail = 0u;
    size_t q_cap = 0u;

    wasmicc_unres_entry *unres = NULL;
    size_t unres_count = 0u;
    size_t unres_cap = 0u;
    size_t m, i;

    if (arena == NULL || inputs == NULL || out_mod == NULL) {
        return 0;
    }
    wasmicc_ir_module_init(out_mod, arena);
    if (input_count == 0u) {
        return 1;
    }

    /* 1. Collect global definitions and check for duplicates. */
    for (m = 0u; m < input_count; ++m) {
        const wasmicc_ir_module *mod = inputs[m].mod;
        const char *fname = inputs[m].filename != NULL ? inputs[m].filename : "<input>";
        if (mod == NULL) continue;

        for (i = 0u; i < mod->func_count; ++i) {
            const wasmicc_ir_func *fn = mod->funcs[i];
            const wasmicc_sym_def *prev;
            if (fn->is_extern || fn->is_static || fn->name == NULL) continue;
            prev = find_sym_def(defs, def_count, fn->name, 1);
            if (prev != NULL && inputs[m].is_library) continue; /* user (or earlier library) definition wins */
            if (prev != NULL && fn->is_import) {
                /* The same host import declared in two files is not a conflict. */
                const wasmicc_ir_func *pfn = inputs[prev->mod_idx].mod->funcs[prev->item_idx];
                if (pfn->is_import && pfn->import_module != NULL && fn->import_module != NULL &&
                    pfn->import_name != NULL && fn->import_name != NULL &&
                    strcmp(pfn->import_module, fn->import_module) == 0 &&
                    strcmp(pfn->import_name, fn->import_name) == 0) {
                    continue;
                }
            }
            if (prev != NULL) {
                const char *pf = inputs[prev->mod_idx].filename != NULL
                    ? inputs[prev->mod_idx].filename : "<input>";
                link_err_str(err_write, err_user_data, "wasmicc: error: duplicate symbol '");
                link_err_str(err_write, err_user_data, fn->name);
                link_err_str(err_write, err_user_data, "' defined in ");
                link_err_str(err_write, err_user_data, pf);
                link_err_str(err_write, err_user_data, " and ");
                link_err_str(err_write, err_user_data, fname);
                link_err_str(err_write, err_user_data, "\n");
                has_error = 1;
                continue;
            }
            if (def_count == def_cap) {
                size_t nc = def_cap == 0u ? 32u : def_cap * 2u;
                wasmicc_sym_def *nd = (wasmicc_sym_def *)wasmicc_arena_alloc(
                    arena, nc * sizeof(wasmicc_sym_def));
                if (nd == NULL) return 0;
                if (def_count > 0u) memcpy(nd, defs, def_count * sizeof(wasmicc_sym_def));
                defs = nd;
                def_cap = nc;
            }
            defs[def_count].name = fn->name;
            defs[def_count].mod_idx = m;
            defs[def_count].item_idx = (uint32_t)i;
            defs[def_count].is_func = 1;
            def_count++;
        }

        for (i = 0u; i < mod->data_obj_count; ++i) {
            const wasmicc_ir_data_obj *obj = &mod->data_objs[i];
            const wasmicc_sym_def *prev;
            if (obj->is_extern || obj->is_static || obj->name == NULL) continue;
            prev = find_sym_def(defs, def_count, obj->name, 0);
            if (prev != NULL && inputs[m].is_library) continue;
            if (prev != NULL) {
                const char *pf = inputs[prev->mod_idx].filename != NULL
                    ? inputs[prev->mod_idx].filename : "<input>";
                link_err_str(err_write, err_user_data, "wasmicc: error: duplicate symbol '");
                link_err_str(err_write, err_user_data, obj->name);
                link_err_str(err_write, err_user_data, "' defined in ");
                link_err_str(err_write, err_user_data, pf);
                link_err_str(err_write, err_user_data, " and ");
                link_err_str(err_write, err_user_data, fname);
                link_err_str(err_write, err_user_data, "\n");
                has_error = 1;
                continue;
            }
            if (def_count == def_cap) {
                size_t nc = def_cap == 0u ? 32u : def_cap * 2u;
                wasmicc_sym_def *nd = (wasmicc_sym_def *)wasmicc_arena_alloc(
                    arena, nc * sizeof(wasmicc_sym_def));
                if (nd == NULL) return 0;
                if (def_count > 0u) memcpy(nd, defs, def_count * sizeof(wasmicc_sym_def));
                defs = nd;
                def_cap = nc;
            }
            defs[def_count].name = obj->name;
            defs[def_count].mod_idx = m;
            defs[def_count].item_idx = (uint32_t)i;
            defs[def_count].is_func = 0;
            def_count++;
        }
    }
    if (has_error) {
        return 0;
    }

    /* 2. Allocate reachability & remap tables. */
    func_reach = (uint8_t **)wasmicc_arena_calloc(arena, input_count, sizeof(uint8_t *));
    data_reach = (uint8_t **)wasmicc_arena_calloc(arena, input_count, sizeof(uint8_t *));
    func_remap = (uint32_t **)wasmicc_arena_calloc(arena, input_count, sizeof(uint32_t *));
    data_remap = (uint32_t **)wasmicc_arena_calloc(arena, input_count, sizeof(uint32_t *));
    sig_remap = (uint32_t **)wasmicc_arena_calloc(arena, input_count, sizeof(uint32_t *));

    q_cap = 64u;
    queue = (wasmicc_func_ref_pair *)wasmicc_arena_alloc(arena, q_cap * sizeof(wasmicc_func_ref_pair));

    for (m = 0u; m < input_count && !has_main; ++m) {
        const wasmicc_ir_module *mod = inputs[m].mod;
        if (mod == NULL) continue;
        for (i = 0u; i < mod->func_count; ++i) {
            const wasmicc_ir_func *fn = mod->funcs[i];
            if (!fn->is_extern && !fn->is_import && fn->export_name != NULL && strcmp(fn->export_name, "main") == 0) {
                has_main = 1;
                break;
            }
        }
    }

    for (m = 0u; m < input_count; ++m) {
        const wasmicc_ir_module *mod = inputs[m].mod;
        size_t fc = (mod != NULL && mod->func_count > 0u) ? mod->func_count : 1u;
        size_t dc = (mod != NULL && mod->data_obj_count > 0u) ? mod->data_obj_count : 1u;
        size_t sc = (mod != NULL && mod->indirect_sig_count > 0u) ? mod->indirect_sig_count : 1u;
        func_reach[m] = (uint8_t *)wasmicc_arena_calloc(arena, fc, 1u);
        data_reach[m] = (uint8_t *)wasmicc_arena_calloc(arena, dc, 1u);
        func_remap[m] = (uint32_t *)wasmicc_arena_calloc(arena, fc, sizeof(uint32_t));
        data_remap[m] = (uint32_t *)wasmicc_arena_calloc(arena, dc, sizeof(uint32_t));
        sig_remap[m] = (uint32_t *)wasmicc_arena_calloc(arena, sc, sizeof(uint32_t));

        if (mod == NULL) continue;
        for (i = 0u; i < mod->func_count; ++i) {
            const wasmicc_ir_func *fn = mod->funcs[i];
            if (!fn->is_extern && !fn->is_import && fn->export_name != NULL) {
                /* libc's exit hook is rooted later, only if the program uses stdio or atexit. */
                if (strcmp(fn->export_name, "__wasmicc_finish") == 0) {
                    if (has_main) { finish_m = m; finish_i = i; finish_pending = 1; }
                    continue;
                }
                func_reach[m][i] = 1u;
                if (q_tail == q_cap) {
                    size_t nc = q_cap * 2u;
                    wasmicc_func_ref_pair *nq = (wasmicc_func_ref_pair *)wasmicc_arena_alloc(
                        arena, nc * sizeof(wasmicc_func_ref_pair));
                    if (nq == NULL) return 0;
                    memcpy(nq, queue, q_tail * sizeof(wasmicc_func_ref_pair));
                    queue = nq;
                    q_cap = nc;
                }
                queue[q_tail].mod_idx = m;
                queue[q_tail].func_idx = (uint32_t)i;
                q_tail++;
            }
        }
    }

    /* 3. Reachability BFS from exported functions (and data relocations). */
    {
        uint8_t **data_scanned = (uint8_t **)wasmicc_arena_calloc(arena, input_count, sizeof(uint8_t *));
        for (m = 0u; m < input_count; ++m) {
            const wasmicc_ir_module *mod = inputs[m].mod;
            size_t dc = (mod != NULL && mod->data_obj_count > 0u) ? mod->data_obj_count : 1u;
            data_scanned[m] = (uint8_t *)wasmicc_arena_calloc(arena, dc, 1u);
        }

        for (;;) {
            int progress = 0;
            while (q_head < q_tail) {
                wasmicc_func_ref_pair cur = queue[q_head++];
                const wasmicc_ir_module *mod = inputs[cur.mod_idx].mod;
                const wasmicc_ir_func *fn = mod->funcs[cur.func_idx];
                const char *cur_file = inputs[cur.mod_idx].filename;
                size_t opi;

                if (fn->is_import || fn->is_extern) continue;
                for (opi = 0u; opi < fn->op_count; ++opi) {
                    const wasmicc_ir_op *op = &fn->ops[opi];
                    if (op->kind == WASMICC_OP_CALL || op->kind == WASMICC_OP_FUNC_ADDR) {
                        uint32_t fid = op->imm.u32;
                        const wasmicc_ir_func *tfn;
                        size_t tm = cur.mod_idx;
                        uint32_t ti = fid;
                        if (fid >= mod->func_count) continue;
                        tfn = mod->funcs[fid];
                        if (tfn->is_extern) {
                            const wasmicc_sym_def *d = find_sym_def(defs, def_count, tfn->name, 1);
                            if (d == NULL) {
                                record_unresolved(arena, &unres, &unres_count, &unres_cap, tfn->name, cur_file);
                                continue;
                            }
                            tm = d->mod_idx;
                            ti = d->item_idx;
                        }
                        if (!func_reach[tm][ti]) {
                            func_reach[tm][ti] = 1u;
                            if (q_tail == q_cap) {
                                size_t nc = q_cap * 2u;
                                wasmicc_func_ref_pair *nq = (wasmicc_func_ref_pair *)wasmicc_arena_alloc(
                                    arena, nc * sizeof(wasmicc_func_ref_pair));
                                if (nq == NULL) return 0;
                                memcpy(nq, queue, q_tail * sizeof(wasmicc_func_ref_pair));
                                queue = nq;
                                q_cap = nc;
                            }
                            queue[q_tail].mod_idx = tm;
                            queue[q_tail].func_idx = ti;
                            q_tail++;
                            progress = 1;
                        }
                    } else if (op->kind == WASMICC_OP_DATA_ADDR) {
                        uint32_t did = op->imm.u32;
                        const wasmicc_ir_data_obj *dobj;
                        size_t tm = cur.mod_idx;
                        uint32_t ti = did;
                        if (did >= mod->data_obj_count) continue;
                        dobj = &mod->data_objs[did];
                        if (dobj->is_extern) {
                            const wasmicc_sym_def *d = find_sym_def(defs, def_count, dobj->name, 0);
                            if (d == NULL) {
                                record_unresolved(arena, &unres, &unres_count, &unres_cap, dobj->name, cur_file);
                                continue;
                            }
                            tm = d->mod_idx;
                            ti = d->item_idx;
                        }
                        if (!data_reach[tm][ti]) {
                            data_reach[tm][ti] = 1u;
                            progress = 1;
                        }
                    }
                }
            }

            for (m = 0u; m < input_count; ++m) {
                const wasmicc_ir_module *mod = inputs[m].mod;
                const char *cur_file = inputs[m].filename;
                if (mod == NULL) continue;
                for (i = 0u; i < mod->data_obj_count; ++i) {
                    const wasmicc_ir_data_obj *obj = &mod->data_objs[i];
                    size_t rk;
                    if (!data_reach[m][i] || data_scanned[m][i]) continue;
                    data_scanned[m][i] = 1u;
                    for (rk = 0u; rk < obj->reloc_count; ++rk) {
                        const wasmicc_ir_reloc *rel = &obj->relocs[rk];
                        if (rel->kind == WASMICC_RELOC_FUNC) {
                            uint32_t fid = rel->target_id;
                            const wasmicc_ir_func *tfn;
                            size_t tm = m;
                            uint32_t ti = fid;
                            if (fid >= mod->func_count) continue;
                            tfn = mod->funcs[fid];
                            if (tfn->is_extern) {
                                const wasmicc_sym_def *d = find_sym_def(defs, def_count, tfn->name, 1);
                                if (d == NULL) {
                                    record_unresolved(arena, &unres, &unres_count, &unres_cap, tfn->name, cur_file);
                                    continue;
                                }
                                tm = d->mod_idx;
                                ti = d->item_idx;
                            }
                            if (!func_reach[tm][ti]) {
                                func_reach[tm][ti] = 1u;
                                if (q_tail == q_cap) {
                                    size_t nc = q_cap * 2u;
                                    wasmicc_func_ref_pair *nq = (wasmicc_func_ref_pair *)wasmicc_arena_alloc(
                                        arena, nc * sizeof(wasmicc_func_ref_pair));
                                    if (nq == NULL) return 0;
                                    memcpy(nq, queue, q_tail * sizeof(wasmicc_func_ref_pair));
                                    queue = nq;
                                    q_cap = nc;
                                }
                                queue[q_tail].mod_idx = tm;
                                queue[q_tail].func_idx = ti;
                                q_tail++;
                                progress = 1;
                            }
                        } else {
                            uint32_t did = rel->target_id;
                            const wasmicc_ir_data_obj *dobj;
                            size_t tm = m;
                            uint32_t ti = did;
                            if (did >= mod->data_obj_count) continue;
                            dobj = &mod->data_objs[did];
                            if (dobj->is_extern) {
                                const wasmicc_sym_def *d = find_sym_def(defs, def_count, dobj->name, 0);
                                if (d == NULL) {
                                    record_unresolved(arena, &unres, &unres_count, &unres_cap, dobj->name, cur_file);
                                    continue;
                                }
                                tm = d->mod_idx;
                                ti = d->item_idx;
                            }
                            if (!data_reach[tm][ti]) {
                                data_reach[tm][ti] = 1u;
                                progress = 1;
                            }
                        }
                    }
                }
            }

            if (!progress && q_head == q_tail) {
                if (finish_pending && wasmicc_link_needs_finish(inputs, input_count, func_reach)) {
                    finish_pending = 0;
                    func_reach[finish_m][finish_i] = 1u;
                    q_head = 0u;
                    q_tail = 0u;
                    queue[q_tail].mod_idx = finish_m;
                    queue[q_tail].func_idx = (uint32_t)finish_i;
                    q_tail++;
                    continue;
                }
                break;
            }
        }
    }

    if (unres_count > 0u) {
        for (i = 0u; i < unres_count; ++i) {
            size_t j;
            link_err_str(err_write, err_user_data, "wasmicc: error: unresolved symbol '");
            link_err_str(err_write, err_user_data, unres[i].name);
            link_err_str(err_write, err_user_data, "' referenced by ");
            for (j = 0u; j < unres[i].ref_count; ++j) {
                if (j > 0u) link_err_str(err_write, err_user_data, ", ");
                link_err_str(err_write, err_user_data, unres[i].refs[j]);
            }
            link_err_str(err_write, err_user_data, "\n");
        }
        return 0;
    }

    /* 4. Emit reachable data objects, indirect sigs, and functions into out_mod. */
    for (m = 0u; m < input_count; ++m) {
        const wasmicc_ir_module *mod = inputs[m].mod;
        if (mod == NULL) continue;
        if (mod->debug_info) {
            out_mod->debug_info = 1;
            for (i = 0u; i < mod->debug_ext_count; ++i) {
                wasmicc_ir_add_debug_ext(
                    out_mod,
                    mod->debug_ext[i].kind,
                    mod->debug_ext[i].name,
                    mod->debug_ext[i].detail
                );
            }
        }
        for (i = 0u; i < mod->data_obj_count; ++i) {
            const wasmicc_ir_data_obj *obj = &mod->data_objs[i];
            if (!obj->is_extern && data_reach[m][i]) {
                uint32_t ndid = wasmicc_ir_add_data_obj(
                    out_mod, obj->name, obj->is_static, 0, obj->bytes, obj->size, obj->align);
                data_remap[m][i] = ndid;
                if (ndid < out_mod->data_obj_count) {
                    out_mod->data_objs[ndid].type_name = obj->type_name;
                }
            }
        }
        for (i = 0u; i < mod->indirect_sig_count; ++i) {
            sig_remap[m][i] = UINT32_MAX; /* added on first use by a kept function (step 5) */
        }
        for (i = 0u; i < mod->func_count; ++i) {
            const wasmicc_ir_func *fn = mod->funcs[i];
            wasmicc_ir_func *nfn;
            if (fn->is_extern || !func_reach[m][i]) continue;
            if (fn->is_import) {
                nfn = wasmicc_ir_add_import(
                    out_mod, fn->name, fn->import_module, fn->import_name,
                    fn->param_types, fn->param_count, fn->ret_type);
            } else {
                nfn = wasmicc_ir_add_func(
                    out_mod, fn->name, fn->export_name,
                    fn->param_types, fn->param_count, fn->ret_type);
            }
            if (nfn != NULL) {
                size_t fvi;
                nfn->is_static = fn->is_static;
                for (fvi = 0u; fvi < fn->frame_var_count; ++fvi) {
                    wasmicc_ir_func_add_frame_var(
                        out_mod, nfn, fn->frame_vars[fvi].name,
                        fn->frame_vars[fvi].offset, fn->frame_vars[fvi].size,
                        fn->frame_vars[fvi].type_name);
                }
                func_remap[m][i] = nfn->index;
            }
        }
    }

    /* 5. Copy and remap data relocations and function bodies. */
    for (m = 0u; m < input_count; ++m) {
        const wasmicc_ir_module *mod = inputs[m].mod;
        if (mod == NULL) continue;
        for (i = 0u; i < mod->data_obj_count; ++i) {
            const wasmicc_ir_data_obj *obj = &mod->data_objs[i];
            size_t rk;
            if (obj->is_extern || !data_reach[m][i]) continue;
            for (rk = 0u; rk < obj->reloc_count; ++rk) {
                const wasmicc_ir_reloc *rel = &obj->relocs[rk];
                uint32_t new_tid = 0u;
                if (rel->kind == WASMICC_RELOC_FUNC) {
                    const wasmicc_ir_func *tfn = mod->funcs[rel->target_id];
                    if (tfn->is_extern) {
                        const wasmicc_sym_def *d = find_sym_def(defs, def_count, tfn->name, 1);
                        new_tid = func_remap[d->mod_idx][d->item_idx];
                    } else {
                        new_tid = func_remap[m][rel->target_id];
                    }
                } else {
                    const wasmicc_ir_data_obj *dobj = &mod->data_objs[rel->target_id];
                    if (dobj->is_extern) {
                        const wasmicc_sym_def *d = find_sym_def(defs, def_count, dobj->name, 0);
                        new_tid = data_remap[d->mod_idx][d->item_idx];
                    } else {
                        new_tid = data_remap[m][rel->target_id];
                    }
                }
                wasmicc_ir_data_add_reloc(
                    out_mod, data_remap[m][i], rel->offset, rel->kind, new_tid, rel->addend);
            }
        }
    }

    for (m = 0u; m < input_count; ++m) {
        const wasmicc_ir_module *mod = inputs[m].mod;
        if (mod == NULL) continue;
        for (i = 0u; i < mod->func_count; ++i) {
            const wasmicc_ir_func *fn = mod->funcs[i];
            wasmicc_ir_func *nfn;
            size_t k;
            if (fn->is_extern || fn->is_import || !func_reach[m][i]) continue;
            nfn = out_mod->funcs[func_remap[m][i]];
            for (k = 0u; k < fn->local_count; ++k) {
                wasmicc_ir_func_add_local(nfn, fn->local_types[k]);
            }
            nfn->frame_size = fn->frame_size;
            nfn->op_count = fn->op_count;
            nfn->op_cap = fn->op_count > 0u ? fn->op_count : 1u;
            if (fn->op_count > 0u) {
                nfn->ops = (wasmicc_ir_op *)wasmicc_arena_alloc(
                    arena, fn->op_count * sizeof(wasmicc_ir_op));
                memcpy(nfn->ops, fn->ops, fn->op_count * sizeof(wasmicc_ir_op));
                for (k = 0u; k < nfn->op_count; ++k) {
                    wasmicc_ir_op *op = &nfn->ops[k];
                    if (op->kind == WASMICC_OP_CALL || op->kind == WASMICC_OP_FUNC_ADDR) {
                        uint32_t fid = op->imm.u32;
                        const wasmicc_ir_func *tfn = mod->funcs[fid];
                        if (tfn->is_extern) {
                            const wasmicc_sym_def *d = find_sym_def(defs, def_count, tfn->name, 1);
                            op->imm.u32 = func_remap[d->mod_idx][d->item_idx];
                        } else {
                            op->imm.u32 = func_remap[m][fid];
                        }
                    } else if (op->kind == WASMICC_OP_DATA_ADDR) {
                        uint32_t did = op->imm.u32;
                        const wasmicc_ir_data_obj *dobj = &mod->data_objs[did];
                        if (dobj->is_extern) {
                            const wasmicc_sym_def *d = find_sym_def(defs, def_count, dobj->name, 0);
                            op->imm.u32 = data_remap[d->mod_idx][d->item_idx];
                        } else {
                            op->imm.u32 = data_remap[m][did];
                        }
                    } else if (op->kind == WASMICC_OP_CALL_INDIRECT) {
                        uint32_t sid = op->imm.u32;
                        if (sig_remap[m][sid] == UINT32_MAX) {
                            const wasmicc_ir_sig *sig = &mod->indirect_sigs[sid];
                            sig_remap[m][sid] = wasmicc_ir_add_indirect_sig(
                                out_mod, sig->params, sig->param_count, sig->ret_type);
                        }
                        op->imm.u32 = sig_remap[m][sid];
                    }
                }
            }
        }
    }

    return 1;
}
