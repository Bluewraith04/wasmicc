#include "ir/ir.h"

#include <string.h>

#define WASMICC_IR_DATA_BASE 0x10000u

static uint32_t wasmicc_ir_align_up(uint32_t v, uint32_t align)
{
    if (align <= 1u) {
        return v;
    }
    return (v + align - 1u) & ~(align - 1u);
}

void wasmicc_ir_module_init(wasmicc_ir_module *mod, wasmicc_arena *arena)
{
    if (mod == NULL) {
        return;
    }
    memset(mod, 0, sizeof(*mod));
    mod->arena = arena;
    mod->data_base = WASMICC_IR_DATA_BASE;
}

static wasmicc_ir_func *wasmicc_ir_alloc_func(
    wasmicc_ir_module *mod,
    const char *name,
    const wasmicc_ir_vtype *param_types,
    size_t param_count,
    wasmicc_ir_vtype ret_type
)
{
    wasmicc_ir_func *fn;
    if (mod == NULL || mod->arena == NULL) {
        return NULL;
    }
    fn = (wasmicc_ir_func *)wasmicc_arena_calloc(mod->arena, 1u, sizeof(wasmicc_ir_func));
    if (fn == NULL) {
        return NULL;
    }
    fn->name = name;
    fn->ret_type = ret_type;
    fn->param_count = param_count;
    if (param_count > 0u && param_types != NULL) {
        fn->param_types = (wasmicc_ir_vtype *)wasmicc_arena_alloc(
            mod->arena, param_count * sizeof(wasmicc_ir_vtype));
        if (fn->param_types != NULL) {
            memcpy(fn->param_types, param_types, param_count * sizeof(wasmicc_ir_vtype));
        }
    }

    if (mod->func_count == mod->func_cap) {
        size_t nc = mod->func_cap == 0u ? 16u : mod->func_cap * 2u;
        wasmicc_ir_func **nf = (wasmicc_ir_func **)wasmicc_arena_alloc(
            mod->arena, nc * sizeof(wasmicc_ir_func *));
        if (nf == NULL) {
            return NULL;
        }
        if (mod->func_count > 0u) {
            memcpy(nf, mod->funcs, mod->func_count * sizeof(wasmicc_ir_func *));
        }
        mod->funcs = nf;
        mod->func_cap = nc;
    }

    fn->index = (uint32_t)mod->func_count;
    fn->local_cap = 256u;
    fn->local_types = (wasmicc_ir_vtype *)wasmicc_arena_alloc(
        mod->arena, fn->local_cap * sizeof(wasmicc_ir_vtype));
    mod->funcs[mod->func_count++] = fn;
    return fn;
}

wasmicc_ir_func *wasmicc_ir_add_import(
    wasmicc_ir_module *mod,
    const char *name,
    const char *import_module,
    const char *import_name,
    const wasmicc_ir_vtype *param_types,
    size_t param_count,
    wasmicc_ir_vtype ret_type
)
{
    wasmicc_ir_func *fn = wasmicc_ir_alloc_func(mod, name, param_types, param_count, ret_type);
    if (fn != NULL) {
        fn->is_import = 1;
        fn->import_module = import_module;
        fn->import_name = import_name;
    }
    return fn;
}

wasmicc_ir_func *wasmicc_ir_add_func(
    wasmicc_ir_module *mod,
    const char *name,
    const char *export_name,
    const wasmicc_ir_vtype *param_types,
    size_t param_count,
    wasmicc_ir_vtype ret_type
)
{
    wasmicc_ir_func *fn = wasmicc_ir_alloc_func(mod, name, param_types, param_count, ret_type);
    if (fn != NULL) {
        fn->is_import = 0;
        fn->export_name = export_name;
    }
    return fn;
}

wasmicc_ir_func *wasmicc_ir_add_extern_func(
    wasmicc_ir_module *mod,
    const char *name,
    const wasmicc_ir_vtype *param_types,
    size_t param_count,
    wasmicc_ir_vtype ret_type
)
{
    wasmicc_ir_func *fn = wasmicc_ir_alloc_func(mod, name, param_types, param_count, ret_type);
    if (fn != NULL) {
        fn->is_extern = 1;
    }
    return fn;
}

uint32_t wasmicc_ir_add_data_obj(
    wasmicc_ir_module *mod,
    const char *name,
    int is_static,
    int is_extern,
    const void *bytes,
    size_t len,
    uint32_t align
)
{
    uint32_t id;
    wasmicc_ir_data_obj *obj;

    if (mod == NULL || mod->arena == NULL) {
        return 0u;
    }
    if (mod->data_obj_count == mod->data_obj_cap) {
        size_t nc = mod->data_obj_cap == 0u ? 16u : mod->data_obj_cap * 2u;
        wasmicc_ir_data_obj *no = (wasmicc_ir_data_obj *)wasmicc_arena_alloc(
            mod->arena, nc * sizeof(wasmicc_ir_data_obj));
        if (no == NULL) {
            return 0u;
        }
        if (mod->data_obj_count > 0u) {
            memcpy(no, mod->data_objs, mod->data_obj_count * sizeof(wasmicc_ir_data_obj));
        }
        mod->data_objs = no;
        mod->data_obj_cap = nc;
    }

    id = (uint32_t)mod->data_obj_count;
    obj = &mod->data_objs[mod->data_obj_count++];
    memset(obj, 0, sizeof(*obj));
    obj->id = id;
    obj->name = name;
    obj->is_static = is_static;
    obj->is_extern = is_extern;
    obj->align = align > 0u ? align : 1u;
    obj->size = (uint32_t)len;
    if (!is_extern && len > 0u && bytes != NULL) {
        obj->bytes = (uint8_t *)wasmicc_arena_alloc(mod->arena, len);
        if (obj->bytes != NULL) {
            memcpy(obj->bytes, bytes, len);
        }
    }
    return id;
}

uint32_t wasmicc_ir_add_data(
    wasmicc_ir_module *mod,
    const void *bytes,
    size_t len,
    uint32_t align
)
{
    return wasmicc_ir_add_data_obj(mod, NULL, 1, 0, bytes, len, align);
}

void wasmicc_ir_data_add_reloc(
    wasmicc_ir_module *mod,
    uint32_t data_id,
    uint32_t offset,
    wasmicc_ir_reloc_kind kind,
    uint32_t target_id,
    uint32_t addend
)
{
    wasmicc_ir_data_obj *obj;
    if (mod == NULL || mod->arena == NULL || data_id >= mod->data_obj_count) {
        return;
    }
    obj = &mod->data_objs[data_id];
    if (obj->reloc_count == obj->reloc_cap) {
        size_t nc = obj->reloc_cap == 0u ? 8u : obj->reloc_cap * 2u;
        wasmicc_ir_reloc *nr = (wasmicc_ir_reloc *)wasmicc_arena_alloc(
            mod->arena, nc * sizeof(wasmicc_ir_reloc));
        if (nr == NULL) return;
        if (obj->reloc_count > 0u) {
            memcpy(nr, obj->relocs, obj->reloc_count * sizeof(wasmicc_ir_reloc));
        }
        obj->relocs = nr;
        obj->reloc_cap = nc;
    }
    obj->relocs[obj->reloc_count].offset = offset;
    obj->relocs[obj->reloc_count].kind = kind;
    obj->relocs[obj->reloc_count].target_id = target_id;
    obj->relocs[obj->reloc_count].addend = addend;
    obj->reloc_count++;
}

uint32_t wasmicc_ir_func_add_local(wasmicc_ir_func *fn, wasmicc_ir_vtype ty)
{
    /* Caller passes arena via module during emit; use a static-free growth?
     * Note: ir_func doesn't hold arena, so let's store a small inline buffer or require arena.
     * Wait: let's check: we can't grow without arena unless we have arena!
     * Actually, let's fix: wasmicc_ir_func_add_local can't realloc without arena if it exceeds cap!
     * Let's store arena on wasmicc_ir_func or pre-size, or pass module. Better: add wasmicc_arena *arena to ir_func? No, let's check ir.h!
     * Let's allocate a 64-local fixed capacity in wasmicc_ir_alloc_func? Or even better, let's add `wasmicc_arena *arena` or keep `wasmicc_ir_func_add_local(wasmicc_ir_module *mod, wasmicc_ir_func *fn, ...)`?
     * Let's keep ir.h exact signature and pre-allocate 256 locals in alloc_func? No, 64 locals in alloc_func is tiny, or we can just pass mod? Wait: ir.h already declared `wasmicc_ir_func_add_local(wasmicc_ir_func *fn, wasmicc_ir_vtype ty)`. Let's pre-allocate 256 locals in `wasmicc_ir_alloc_func` (256 * 4 = 1 KB per non-import func)! */
    if (fn == NULL || fn->local_count >= fn->local_cap) {
        return 0u;
    }
    {
        uint32_t idx = (uint32_t)(fn->param_count + fn->local_count);
        fn->local_types[fn->local_count++] = ty;
        return idx;
    }
}

uint32_t wasmicc_ir_func_alloc_frame(wasmicc_ir_func *fn, uint32_t size, uint32_t align)
{
    uint32_t off;
    if (fn == NULL) {
        return 0u;
    }
    off = wasmicc_ir_align_up(fn->frame_size, align);
    fn->frame_size = off + (size > 0u ? size : 1u);
    return off;
}

void wasmicc_ir_func_add_frame_var(
    wasmicc_ir_module *mod,
    wasmicc_ir_func *fn,
    const char *name,
    uint32_t offset,
    uint32_t size,
    const char *type_name
)
{
    wasmicc_ir_frame_var *fv;
    if (mod == NULL || mod->arena == NULL || fn == NULL || name == NULL) {
        return;
    }
    if (fn->frame_var_count == fn->frame_var_cap) {
        size_t nc = fn->frame_var_cap == 0u ? 8u : fn->frame_var_cap * 2u;
        wasmicc_ir_frame_var *nf = (wasmicc_ir_frame_var *)wasmicc_arena_alloc(
            mod->arena, nc * sizeof(wasmicc_ir_frame_var));
        if (nf == NULL) return;
        if (fn->frame_var_count > 0u) {
            memcpy(nf, fn->frame_vars, fn->frame_var_count * sizeof(wasmicc_ir_frame_var));
        }
        fn->frame_vars = nf;
        fn->frame_var_cap = nc;
    }
    fv = &fn->frame_vars[fn->frame_var_count++];
    fv->name = wasmicc_arena_strndup(mod->arena, name, strlen(name));
    fv->offset = offset;
    fv->size = size;
    fv->type_name = type_name != NULL
        ? wasmicc_arena_strndup(mod->arena, type_name, strlen(type_name)) : NULL;
}

static void wasmicc_ir_push_op(wasmicc_ir_module *mod, wasmicc_ir_func *fn, wasmicc_ir_op op)
{
    if (mod == NULL || mod->arena == NULL || fn == NULL) {
        return;
    }
    if (fn->op_count == fn->op_cap) {
        size_t nc = fn->op_cap == 0u ? 64u : fn->op_cap * 2u;
        wasmicc_ir_op *no = (wasmicc_ir_op *)wasmicc_arena_alloc(
            mod->arena, nc * sizeof(wasmicc_ir_op));
        if (no == NULL) {
            return;
        }
        if (fn->op_count > 0u) {
            memcpy(no, fn->ops, fn->op_count * sizeof(wasmicc_ir_op));
        }
        fn->ops = no;
        fn->op_cap = nc;
    }
    fn->ops[fn->op_count++] = op;
}

void wasmicc_ir_emit(wasmicc_ir_module *mod, wasmicc_ir_func *fn, wasmicc_ir_op_kind kind)
{
    wasmicc_ir_op op;
    memset(&op, 0, sizeof(op));
    op.kind = kind;
    wasmicc_ir_push_op(mod, fn, op);
}

void wasmicc_ir_emit_i32(wasmicc_ir_module *mod, wasmicc_ir_func *fn, wasmicc_ir_op_kind kind, int32_t val)
{
    wasmicc_ir_op op;
    memset(&op, 0, sizeof(op));
    op.kind = kind;
    op.imm.i32 = val;
    wasmicc_ir_push_op(mod, fn, op);
}

void wasmicc_ir_emit_i64(wasmicc_ir_module *mod, wasmicc_ir_func *fn, wasmicc_ir_op_kind kind, int64_t val)
{
    wasmicc_ir_op op;
    memset(&op, 0, sizeof(op));
    op.kind = kind;
    op.imm.i64 = val;
    wasmicc_ir_push_op(mod, fn, op);
}

void wasmicc_ir_emit_u32(wasmicc_ir_module *mod, wasmicc_ir_func *fn, wasmicc_ir_op_kind kind, uint32_t val)
{
    wasmicc_ir_op op;
    memset(&op, 0, sizeof(op));
    op.kind = kind;
    op.imm.u32 = val;
    wasmicc_ir_push_op(mod, fn, op);
}

void wasmicc_ir_emit_f32(wasmicc_ir_module *mod, wasmicc_ir_func *fn, wasmicc_ir_op_kind kind, float val)
{
    wasmicc_ir_op op;
    memset(&op, 0, sizeof(op));
    op.kind = kind;
    op.imm.f32 = val;
    wasmicc_ir_push_op(mod, fn, op);
}

void wasmicc_ir_emit_f64(wasmicc_ir_module *mod, wasmicc_ir_func *fn, wasmicc_ir_op_kind kind, double val)
{
    wasmicc_ir_op op;
    memset(&op, 0, sizeof(op));
    op.kind = kind;
    op.imm.f64 = val;
    wasmicc_ir_push_op(mod, fn, op);
}

void wasmicc_ir_emit_block(wasmicc_ir_module *mod, wasmicc_ir_func *fn, wasmicc_ir_op_kind kind, wasmicc_ir_vtype bt)
{
    wasmicc_ir_op op;
    memset(&op, 0, sizeof(op));
    op.kind = kind;
    op.imm.block_type = bt;
    wasmicc_ir_push_op(mod, fn, op);
}

void wasmicc_ir_emit_br_table(
    wasmicc_ir_module *mod,
    wasmicc_ir_func *fn,
    const uint32_t *targets,
    uint32_t target_count,
    uint32_t default_target
)
{
    wasmicc_ir_op op;
    uint32_t *copy = NULL;
    if (mod == NULL || mod->arena == NULL) {
        return;
    }
    if (target_count > 0u && targets != NULL) {
        copy = (uint32_t *)wasmicc_arena_alloc(mod->arena, (size_t)target_count * sizeof(uint32_t));
        if (copy != NULL) {
            memcpy(copy, targets, (size_t)target_count * sizeof(uint32_t));
        }
    }
    memset(&op, 0, sizeof(op));
    op.kind = WASMICC_OP_BR_TABLE;
    op.imm.br_table.targets = copy;
    op.imm.br_table.target_count = target_count;
    op.imm.br_table.default_target = default_target;
    wasmicc_ir_push_op(mod, fn, op);
}

void wasmicc_ir_emit_call_indirect(wasmicc_ir_module *mod, wasmicc_ir_func *fn, uint32_t sig_idx)
{
    wasmicc_ir_emit_u32(mod, fn, WASMICC_OP_CALL_INDIRECT, sig_idx);
}

void wasmicc_ir_emit_simd16(wasmicc_ir_module *mod, wasmicc_ir_func *fn, uint16_t sub_opcode, const uint8_t bytes[16])
{
    wasmicc_ir_op op;
    uint8_t *copy;
    if (mod == NULL || mod->arena == NULL || bytes == NULL) {
        return;
    }
    copy = (uint8_t *)wasmicc_arena_alloc(mod->arena, 18u);
    if (copy == NULL) {
        return;
    }
    copy[0] = (uint8_t)(sub_opcode & 0xffu);
    copy[1] = (uint8_t)((sub_opcode >> 8u) & 0xffu);
    memcpy(copy + 2, bytes, 16u);
    memset(&op, 0, sizeof(op));
    op.kind = WASMICC_OP_SIMD_CONST16;
    op.imm.simd16 = copy;
    wasmicc_ir_push_op(mod, fn, op);
}

uint32_t wasmicc_ir_add_table_func(wasmicc_ir_module *mod, uint32_t func_idx)
{
    size_t i;
    if (mod == NULL || mod->arena == NULL) {
        return 0u;
    }
    for (i = 0u; i < mod->table_func_count; ++i) {
        if (mod->table_funcs[i] == func_idx) {
            return (uint32_t)(i + 1u);
        }
    }
    if (mod->table_func_count == mod->table_func_cap) {
        size_t nc = mod->table_func_cap == 0u ? 16u : mod->table_func_cap * 2u;
        uint32_t *nt = (uint32_t *)wasmicc_arena_alloc(mod->arena, nc * sizeof(uint32_t));
        if (nt == NULL) {
            return 0u;
        }
        if (mod->table_func_count > 0u) {
            memcpy(nt, mod->table_funcs, mod->table_func_count * sizeof(uint32_t));
        }
        mod->table_funcs = nt;
        mod->table_func_cap = nc;
    }
    mod->table_funcs[mod->table_func_count++] = func_idx;
    return (uint32_t)mod->table_func_count; /* 1-based; slot 0 reserved for NULL */
}

uint32_t wasmicc_ir_add_indirect_sig(
    wasmicc_ir_module *mod,
    const wasmicc_ir_vtype *params,
    size_t param_count,
    wasmicc_ir_vtype ret_type
)
{
    size_t i;
    if (mod == NULL || mod->arena == NULL) {
        return 0u;
    }
    for (i = 0u; i < mod->indirect_sig_count; ++i) {
        if (mod->indirect_sigs[i].param_count == param_count &&
            mod->indirect_sigs[i].ret_type == ret_type) {
            if (param_count == 0u ||
                memcmp(mod->indirect_sigs[i].params, params, param_count * sizeof(wasmicc_ir_vtype)) == 0) {
                return (uint32_t)i;
            }
        }
    }
    if (mod->indirect_sig_count == mod->indirect_sig_cap) {
        size_t nc = mod->indirect_sig_cap == 0u ? 16u : mod->indirect_sig_cap * 2u;
        wasmicc_ir_sig *ns = (wasmicc_ir_sig *)wasmicc_arena_alloc(mod->arena, nc * sizeof(wasmicc_ir_sig));
        if (ns == NULL) {
            return 0u;
        }
        if (mod->indirect_sig_count > 0u) {
            memcpy(ns, mod->indirect_sigs, mod->indirect_sig_count * sizeof(wasmicc_ir_sig));
        }
        mod->indirect_sigs = ns;
        mod->indirect_sig_cap = nc;
    }
    {
        wasmicc_ir_sig *s = &mod->indirect_sigs[mod->indirect_sig_count];
        s->param_count = param_count;
        s->ret_type = ret_type;
        if (param_count > 0u && params != NULL) {
            s->params = (wasmicc_ir_vtype *)wasmicc_arena_alloc(
                mod->arena, param_count * sizeof(wasmicc_ir_vtype));
            if (s->params != NULL) {
                memcpy(s->params, params, param_count * sizeof(wasmicc_ir_vtype));
            }
        } else {
            s->params = NULL;
        }
    }
    return (uint32_t)mod->indirect_sig_count++;
}

void wasmicc_ir_add_debug_ext(
    wasmicc_ir_module *mod,
    uint8_t kind,
    const char *name,
    const char *detail
)
{
    if (mod == NULL || mod->arena == NULL) {
        return;
    }
    if (mod->debug_ext_count == mod->debug_ext_cap) {
        size_t nc = mod->debug_ext_cap == 0u ? 16u : mod->debug_ext_cap * 2u;
        void *nr = wasmicc_arena_alloc(mod->arena, nc * sizeof(*mod->debug_ext));
        if (nr == NULL) {
            return;
        }
        if (mod->debug_ext_count > 0u && mod->debug_ext != NULL) {
            memcpy(nr, mod->debug_ext, mod->debug_ext_count * sizeof(*mod->debug_ext));
        }
        mod->debug_ext = (wasmicc_ir_debug_ext *)nr;
        mod->debug_ext_cap = nc;
    }
    mod->debug_ext[mod->debug_ext_count].kind = kind;
    mod->debug_ext[mod->debug_ext_count].name = name;
    mod->debug_ext[mod->debug_ext_count].detail = detail;
    mod->debug_ext_count++;
}
