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

uint32_t wasmicc_ir_add_data(
    wasmicc_ir_module *mod,
    const void *bytes,
    size_t len,
    uint32_t align
)
{
    uint32_t aligned_off;
    size_t needed;
    uint32_t addr;

    if (mod == NULL || mod->arena == NULL) {
        return 0u;
    }
    aligned_off = wasmicc_ir_align_up((uint32_t)mod->data_len, align);
    needed = (size_t)aligned_off + len;

    if (needed > mod->data_cap) {
        size_t nc = mod->data_cap == 0u ? 256u : mod->data_cap * 2u;
        uint8_t *nb;
        while (nc < needed) {
            nc *= 2u;
        }
        nb = (uint8_t *)wasmicc_arena_calloc(mod->arena, nc, 1u);
        if (nb == NULL) {
            return 0u;
        }
        if (mod->data_len > 0u) {
            memcpy(nb, mod->data_bytes, mod->data_len);
        }
        mod->data_bytes = nb;
        mod->data_cap = nc;
    }

    if (len > 0u && bytes != NULL) {
        memcpy(mod->data_bytes + aligned_off, bytes, len);
    }
    addr = mod->data_base + aligned_off;
    mod->data_len = needed;
    return addr;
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

void wasmicc_ir_emit_block(wasmicc_ir_module *mod, wasmicc_ir_func *fn, wasmicc_ir_op_kind kind, wasmicc_ir_vtype bt)
{
    wasmicc_ir_op op;
    memset(&op, 0, sizeof(op));
    op.kind = kind;
    op.imm.block_type = bt;
    wasmicc_ir_push_op(mod, fn, op);
}
