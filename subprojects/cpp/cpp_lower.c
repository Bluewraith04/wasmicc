#include "cpp_lower.h"

#include <string.h>

typedef struct cpp_sym_map {
    const wasmicc_cpp_sym *sym;
    uint32_t id;
    int is_frame;
    int is_ref_local;
} cpp_sym_map;

typedef struct cpp_vtable_map {
    const wasmicc_cpp_type *cls;
    uint32_t data_id;
} cpp_vtable_map;

typedef struct cpp_dtor_entry {
    uint32_t frame_off;
    uint32_t dtor_func_idx;
    uint32_t scope_depth;
} cpp_dtor_entry;

typedef struct cpp_loop_ctx {
    uint32_t break_depth;
    uint32_t cont_depth;
    uint32_t scope_depth;
} cpp_loop_ctx;

typedef struct cpp_lower_ctx {
    wasmicc_arena *arena;
    wasmicc_diag_list *diags;
    wasmicc_ir_module *mod;
    wasmicc_ir_func *cur_fn;
    const wasmicc_cpp_type *cur_ret_type;
    int has_this;
    uint32_t this_local;
    int has_sret;
    uint32_t sret_local;

    cpp_sym_map *maps;
    size_t map_count;
    size_t map_cap;

    cpp_vtable_map *vtables;
    size_t vtable_count;

    cpp_dtor_entry dtor_stack[128];
    size_t dtor_count;
    uint32_t scope_depth;

    cpp_loop_ctx loops[32];
    size_t loop_depth;
    uint32_t block_depth;
    int suppress_ref_deref;
} cpp_lower_ctx;

static wasmicc_ir_vtype type_to_ir(const wasmicc_cpp_type *ty)
{
    if (ty == NULL) return WASMICC_IR_I32;
    if (ty->kind == WASMICC_CPPTYPE_VOID) return WASMICC_IR_VOID;
    if (ty->kind == WASMICC_CPPTYPE_LLONG || ty->kind == WASMICC_CPPTYPE_ULLONG) return WASMICC_IR_I64;
    if (ty->kind == WASMICC_CPPTYPE_FLOAT) return WASMICC_IR_F32;
    if (ty->kind == WASMICC_CPPTYPE_DOUBLE) return WASMICC_IR_F64;
    return WASMICC_IR_I32;
}

static int is_class_ret(const wasmicc_cpp_type *ty)
{
    return ty != NULL && ty->kind == WASMICC_CPPTYPE_CLASS;
}

static cpp_sym_map *find_sym_map(cpp_lower_ctx *ctx, const wasmicc_cpp_sym *sym)
{
    size_t i;
    if (sym == NULL) return NULL;
    for (i = ctx->map_count; i > 0u; --i) {
        if (ctx->maps[i - 1u].sym == sym) return &ctx->maps[i - 1u];
    }
    return NULL;
}

static cpp_sym_map *add_sym_map(cpp_lower_ctx *ctx, const wasmicc_cpp_sym *sym, uint32_t id, int is_frame, int is_ref_local)
{
    cpp_sym_map *ex = find_sym_map(ctx, sym);
    if (ex != NULL) {
        ex->id = id;
        ex->is_frame = is_frame;
        ex->is_ref_local = is_ref_local;
        return ex;
    }
    if (ctx->map_count == ctx->map_cap) {
        size_t nc = ctx->map_cap == 0u ? 64u : ctx->map_cap * 2u;
        cpp_sym_map *nm = (cpp_sym_map *)wasmicc_arena_alloc(ctx->arena, nc * sizeof(cpp_sym_map));
        if (nm == NULL) return NULL;
        if (ctx->map_count > 0u) memcpy(nm, ctx->maps, ctx->map_count * sizeof(cpp_sym_map));
        ctx->maps = nm;
        ctx->map_cap = nc;
    }
    {
        cpp_sym_map *m = &ctx->maps[ctx->map_count++];
        m->sym = sym;
        m->id = id;
        m->is_frame = is_frame;
        m->is_ref_local = is_ref_local;
        return m;
    }
}

static uint32_t find_vtable_data(const cpp_lower_ctx *ctx, const wasmicc_cpp_type *cls)
{
    size_t i;
    for (i = 0u; i < ctx->vtable_count; ++i) {
        if (ctx->vtables[i].cls == cls) return ctx->vtables[i].data_id;
    }
    return UINT32_MAX;
}

static uint32_t find_dtor_func(cpp_lower_ctx *ctx, const wasmicc_cpp_type *ty)
{
    size_t i;
    if (ty == NULL || ty->kind != WASMICC_CPPTYPE_CLASS) return UINT32_MAX;
    for (i = 0u; i < ty->method_count; ++i) {
        if (ty->methods[i].is_dtor && ty->methods[i].sym != NULL) {
            cpp_sym_map *m = find_sym_map(ctx, ty->methods[i].sym);
            if (m != NULL) return m->id;
        }
    }
    if (ty->base_class != NULL) return find_dtor_func(ctx, ty->base_class);
    return UINT32_MAX;
}

static void emit_load_for_type(cpp_lower_ctx *ctx, const wasmicc_cpp_type *ty)
{
    if (ty == NULL) { wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_I32); return; }
    switch (ty->kind) {
    case WASMICC_CPPTYPE_BOOL:
    case WASMICC_CPPTYPE_UCHAR:  wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_I8_U); break;
    case WASMICC_CPPTYPE_CHAR:   wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_I8_S); break;
    case WASMICC_CPPTYPE_USHORT: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_I16_U); break;
    case WASMICC_CPPTYPE_SHORT:  wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_I16_S); break;
    case WASMICC_CPPTYPE_LLONG:
    case WASMICC_CPPTYPE_ULLONG: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_I64); break;
    case WASMICC_CPPTYPE_FLOAT:  wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_F32); break;
    case WASMICC_CPPTYPE_DOUBLE: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_F64); break;
    default:                     wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_I32); break;
    }
}

static void emit_store_for_type(cpp_lower_ctx *ctx, const wasmicc_cpp_type *ty)
{
    if (ty == NULL) { wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_STORE_I32); return; }
    switch (ty->kind) {
    case WASMICC_CPPTYPE_BOOL:
    case WASMICC_CPPTYPE_CHAR:
    case WASMICC_CPPTYPE_UCHAR:  wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_STORE_I8); break;
    case WASMICC_CPPTYPE_SHORT:
    case WASMICC_CPPTYPE_USHORT: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_STORE_I16); break;
    case WASMICC_CPPTYPE_LLONG:
    case WASMICC_CPPTYPE_ULLONG: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_STORE_I64); break;
    case WASMICC_CPPTYPE_FLOAT:  wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_STORE_F32); break;
    case WASMICC_CPPTYPE_DOUBLE: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_STORE_F64); break;
    default:                     wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_STORE_I32); break;
    }
}

static void emit_dtors_down_to(cpp_lower_ctx *ctx, uint32_t target_scope, int pop_entries)
{
    size_t i = ctx->dtor_count;
    while (i > 0u && ctx->dtor_stack[i - 1u].scope_depth >= target_scope) {
        cpp_dtor_entry ent = ctx->dtor_stack[i - 1u];
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, ent.frame_off);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_CALL, ent.dtor_func_idx);
        i--;
    }
    if (pop_entries) ctx->dtor_count = i;
}

static void lower_expr(cpp_lower_ctx *ctx, const wasmicc_cpp_expr *e);

static int lower_lvalue(cpp_lower_ctx *ctx, const wasmicc_cpp_expr *e)
{
    if (e == NULL) return 0;
    if (e->kind == WASMICC_CPPEXPR_IDENT && e->as.ident.sym != NULL) {
        const wasmicc_cpp_sym *sym = e->as.ident.sym;
        cpp_sym_map *m = find_sym_map(ctx, sym);
        if (m == NULL) return 0;
        if (sym->kind == WASMICC_CPPSYM_GLOBAL) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_DATA_ADDR, m->id);
            return 1;
        }
        if (m->is_ref_local) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, m->id);
            return 1;
        }
        if (m->is_frame) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, m->id);
            return 1;
        }
        return 0;
    }
    if (e->kind == WASMICC_CPPEXPR_MEMBER && e->as.member.field != NULL) {
        if (e->as.member.is_arrow) {
            lower_expr(ctx, e->as.member.base);
        } else if (!lower_lvalue(ctx, e->as.member.base)) {
            return 0;
        }
        if (e->as.member.field->offset > 0u) {
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)e->as.member.field->offset);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_ADD);
        }
        return 1;
    }
    if (e->kind == WASMICC_CPPEXPR_INDEX) {
        const wasmicc_cpp_type *bt = wasmicc_cpp_type_strip_ref(e->as.index_op.base->type);
        uint32_t esz = 4u;
        if (bt != NULL && bt->kind == WASMICC_CPPTYPE_PTR && bt->pointee != NULL && bt->pointee->size > 0u) {
            esz = bt->pointee->size;
        } else if (bt != NULL && bt->kind == WASMICC_CPPTYPE_ARRAY && bt->elem != NULL && bt->elem->size > 0u) {
            esz = bt->elem->size;
        }
        if (bt != NULL && bt->kind == WASMICC_CPPTYPE_ARRAY) {
            if (!lower_lvalue(ctx, e->as.index_op.base)) return 0;
        } else {
            lower_expr(ctx, e->as.index_op.base);
        }
        lower_expr(ctx, e->as.index_op.index);
        if (esz != 1u) {
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)esz);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_MUL);
        }
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_ADD);
        return 1;
    }
    if (e->kind == WASMICC_CPPEXPR_UNARY && e->as.unary.op == WASMICC_CPPUNOP_DEREF) {
        lower_expr(ctx, e->as.unary.operand);
        return 1;
    }
    if (e->kind == WASMICC_CPPEXPR_CAST && wasmicc_cpp_type_is_ref(e->type)) {
        return lower_lvalue(ctx, e->as.cast.expr);
    }
    if (e->kind == WASMICC_CPPEXPR_CONSTRUCT ||
        e->kind == WASMICC_CPPEXPR_INIT_LIST) {
        lower_expr(ctx, e);
        return 1;
    }
    if ((e->kind == WASMICC_CPPEXPR_CALL || e->kind == WASMICC_CPPEXPR_METHOD_CALL) &&
        e->type != NULL &&
        (wasmicc_cpp_type_is_ref(e->type) || e->type->kind == WASMICC_CPPTYPE_CLASS)) {
        int prev_sup = ctx->suppress_ref_deref;
        ctx->suppress_ref_deref = 1;
        lower_expr(ctx, e);
        ctx->suppress_ref_deref = prev_sup;
        return 1;
    }
    if (e->kind == WASMICC_CPPEXPR_TERNARY && wasmicc_cpp_type_is_ref(e->type)) {
        uint32_t res_local = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
        lower_expr(ctx, e->as.ternary.cond);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_IF, 0x40u);
        if (!lower_lvalue(ctx, e->as.ternary.then_e)) lower_expr(ctx, e->as.ternary.then_e);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, res_local);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_ELSE);
        if (!lower_lvalue(ctx, e->as.ternary.else_e)) lower_expr(ctx, e->as.ternary.else_e);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, res_local);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, res_local);
        return 1;
    }
    return 0;
}

static void lower_arg_for_param(cpp_lower_ctx *ctx, const wasmicc_cpp_expr *arg, const wasmicc_cpp_type *param_ty)
{
    if (param_ty != NULL && (param_ty->kind == WASMICC_CPPTYPE_LREF || param_ty->kind == WASMICC_CPPTYPE_RREF)) {
        if (lower_lvalue(ctx, arg)) return;
        {
            const wasmicc_cpp_type *pt = wasmicc_cpp_type_strip_ref(param_ty);
            uint32_t sz = (pt != NULL && pt->size > 0u) ? pt->size : 4u;
            uint32_t al = (pt != NULL && pt->align > 0u) ? pt->align : 4u;
            uint32_t off = wasmicc_ir_func_alloc_frame(ctx->cur_fn, sz, al);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, off);
            lower_expr(ctx, arg);
            emit_store_for_type(ctx, pt);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, off);
        }
        return;
    }
    lower_expr(ctx, arg);
}

static void lower_expr(cpp_lower_ctx *ctx, const wasmicc_cpp_expr *e)
{
    if (e == NULL) return;
    switch (e->kind) {
    case WASMICC_CPPEXPR_INT_LIT:
        wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)e->as.int_lit.val);
        break;
    case WASMICC_CPPEXPR_FLOAT_LIT:
        if (e->type != NULL && e->type->kind == WASMICC_CPPTYPE_FLOAT) {
            wasmicc_ir_emit_f32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_F32, (float)e->as.float_lit.val);
        } else {
            wasmicc_ir_emit_f64(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_F64, e->as.float_lit.val);
        }
        break;
    case WASMICC_CPPEXPR_NULLPTR:
        wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 0);
        break;
    case WASMICC_CPPEXPR_STR_LIT: {
        uint32_t did = wasmicc_ir_add_data_obj(
            ctx->mod, NULL, 1, 0, e->as.str_lit.bytes, (uint32_t)e->as.str_lit.len, 1u);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_DATA_ADDR, did);
        break;
    }
    case WASMICC_CPPEXPR_THIS:
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, ctx->this_local);
        break;
    case WASMICC_CPPEXPR_SIZEOF:
        wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)e->as.sizeof_expr.size_val);
        break;
    case WASMICC_CPPEXPR_IDENT: {
        const wasmicc_cpp_sym *sym = e->as.ident.sym;
        cpp_sym_map *m = find_sym_map(ctx, sym);
        if (m == NULL) {
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 0);
            break;
        }
        if (sym->kind == WASMICC_CPPSYM_FUNC) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FUNC_ADDR, m->id);
            break;
        }
        if (sym->kind == WASMICC_CPPSYM_GLOBAL) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_DATA_ADDR, m->id);
            if (sym->type != NULL && sym->type->kind != WASMICC_CPPTYPE_ARRAY &&
                sym->type->kind != WASMICC_CPPTYPE_CLASS) {
                emit_load_for_type(ctx, sym->type);
            }
            break;
        }
        if (m->is_ref_local) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, m->id);
            if (sym->type != NULL && wasmicc_cpp_type_strip_ref(sym->type)->kind != WASMICC_CPPTYPE_CLASS) {
                emit_load_for_type(ctx, wasmicc_cpp_type_strip_ref(sym->type));
            }
            break;
        }
        if (m->is_frame) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, m->id);
            if (sym->type != NULL && sym->type->kind != WASMICC_CPPTYPE_ARRAY &&
                sym->type->kind != WASMICC_CPPTYPE_CLASS) {
                emit_load_for_type(ctx, sym->type);
            }
            break;
        }
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, m->id);
        break;
    }
    case WASMICC_CPPEXPR_CAST:
        lower_expr(ctx, e->as.cast.expr);
        break;
    case WASMICC_CPPEXPR_MEMBER: {
        if (!lower_lvalue(ctx, e)) {
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 0);
            break;
        }
        if (e->type != NULL && e->type->kind != WASMICC_CPPTYPE_CLASS &&
            e->type->kind != WASMICC_CPPTYPE_ARRAY) {
            emit_load_for_type(ctx, e->type);
        }
        break;
    }
    case WASMICC_CPPEXPR_INDEX: {
        if (!lower_lvalue(ctx, e)) {
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 0);
            break;
        }
        if (e->type != NULL && e->type->kind != WASMICC_CPPTYPE_CLASS &&
            e->type->kind != WASMICC_CPPTYPE_ARRAY) {
            emit_load_for_type(ctx, e->type);
        }
        break;
    }
    case WASMICC_CPPEXPR_UNARY: {
        wasmicc_cpp_unop op = e->as.unary.op;
        if (op == WASMICC_CPPUNOP_ADDR) {
            if (!lower_lvalue(ctx, e->as.unary.operand)) {
                wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 0);
            }
            break;
        }
        if (op == WASMICC_CPPUNOP_DEREF) {
            lower_expr(ctx, e->as.unary.operand);
            if (e->type != NULL && e->type->kind != WASMICC_CPPTYPE_CLASS &&
                e->type->kind != WASMICC_CPPTYPE_ARRAY) {
                emit_load_for_type(ctx, e->type);
            }
            break;
        }
        if (op == WASMICC_CPPUNOP_PRE_INC || op == WASMICC_CPPUNOP_PRE_DEC ||
            op == WASMICC_CPPUNOP_POST_INC || op == WASMICC_CPPUNOP_POST_DEC) {
            int is_inc = (op == WASMICC_CPPUNOP_PRE_INC || op == WASMICC_CPPUNOP_POST_INC);
            int is_pre = (op == WASMICC_CPPUNOP_PRE_INC || op == WASMICC_CPPUNOP_PRE_DEC);
            const wasmicc_cpp_type *op_t = (e->as.unary.operand != NULL)
                ? wasmicc_cpp_type_strip_ref(e->as.unary.operand->type) : NULL;
            uint32_t step = (op_t != NULL && op_t->kind == WASMICC_CPPTYPE_PTR &&
                             op_t->pointee != NULL && op_t->pointee->size > 0u)
                ? op_t->pointee->size : 1u;
            if (e->as.unary.operand != NULL && e->as.unary.operand->kind == WASMICC_CPPEXPR_IDENT) {
                cpp_sym_map *m = find_sym_map(ctx, e->as.unary.operand->as.ident.sym);
                if (m != NULL && !m->is_frame && !m->is_ref_local &&
                    e->as.unary.operand->as.ident.sym->kind != WASMICC_CPPSYM_GLOBAL) {
                    if (!is_pre) wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, m->id);
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, m->id);
                    wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)step);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_inc ? WASMICC_OP_I32_ADD : WASMICC_OP_I32_SUB);
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, m->id);
                    if (is_pre) wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, m->id);
                    break;
                }
            }
            {
                uint32_t addr_l = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
                uint32_t old_l = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
                uint32_t new_l = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
                (void)lower_lvalue(ctx, e->as.unary.operand);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_TEE, addr_l);
                emit_load_for_type(ctx, e->type);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_TEE, old_l);
                wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)step);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_inc ? WASMICC_OP_I32_ADD : WASMICC_OP_I32_SUB);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, new_l);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, addr_l);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, new_l);
                emit_store_for_type(ctx, e->type);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, is_pre ? new_l : old_l);
            }
            break;
        }
        lower_expr(ctx, e->as.unary.operand);
        if (op == WASMICC_CPPUNOP_NEG) {
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, -1);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_MUL);
        } else if (op == WASMICC_CPPUNOP_BITNOT) {
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, -1);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_XOR);
        } else if (op == WASMICC_CPPUNOP_LOGNOT) {
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQZ);
        }
        break;
    }
    case WASMICC_CPPEXPR_BINARY: {
        wasmicc_cpp_binop op = e->as.binary.op;
        if (op == WASMICC_CPPBIN_ASSIGN || op == WASMICC_CPPBIN_ADD_ASSIGN ||
            op == WASMICC_CPPBIN_SUB_ASSIGN || op == WASMICC_CPPBIN_MUL_ASSIGN ||
            op == WASMICC_CPPBIN_DIV_ASSIGN) {
            int is_comp = (op != WASMICC_CPPBIN_ASSIGN);
            if (e->as.binary.lhs != NULL && e->as.binary.lhs->kind == WASMICC_CPPEXPR_IDENT) {
                const wasmicc_cpp_sym *lsym = e->as.binary.lhs->as.ident.sym;
                cpp_sym_map *m = find_sym_map(ctx, lsym);
                if (m != NULL && !m->is_frame && !m->is_ref_local && lsym->kind != WASMICC_CPPSYM_GLOBAL) {
                    if (is_comp) wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, m->id);
                    lower_expr(ctx, e->as.binary.rhs);
                    if (op == WASMICC_CPPBIN_ADD_ASSIGN) wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_ADD);
                    else if (op == WASMICC_CPPBIN_SUB_ASSIGN) wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_SUB);
                    else if (op == WASMICC_CPPBIN_MUL_ASSIGN) wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_MUL);
                    else if (op == WASMICC_CPPBIN_DIV_ASSIGN) wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_DIV_S);
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_TEE, m->id);
                    break;
                }
            }
            {
                uint32_t addr_l = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
                wasmicc_ir_vtype vt = type_to_ir(e->type);
                uint32_t val_l = wasmicc_ir_func_add_local(ctx->cur_fn, vt == WASMICC_IR_VOID ? WASMICC_IR_I32 : vt);
                (void)lower_lvalue(ctx, e->as.binary.lhs);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, addr_l);
                if (e->type != NULL && e->type->kind == WASMICC_CPPTYPE_CLASS) {
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, addr_l);
                    lower_expr(ctx, e->as.binary.rhs);
                    wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)e->type->size);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_MEMORY_COPY);
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, addr_l);
                    break;
                }
                if (is_comp) {
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, addr_l);
                    emit_load_for_type(ctx, e->type);
                }
                lower_expr(ctx, e->as.binary.rhs);
                if (op == WASMICC_CPPBIN_ADD_ASSIGN) wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_ADD);
                else if (op == WASMICC_CPPBIN_SUB_ASSIGN) wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_SUB);
                else if (op == WASMICC_CPPBIN_MUL_ASSIGN) wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_MUL);
                else if (op == WASMICC_CPPBIN_DIV_ASSIGN) wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_DIV_S);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, val_l);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, addr_l);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, val_l);
                emit_store_for_type(ctx, e->type);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, val_l);
            }
            break;
        }
        if (op == WASMICC_CPPBIN_LOGAND) {
            uint32_t res_local = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
            lower_expr(ctx, e->as.binary.lhs);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQZ);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQZ);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_IF, 0x40u);
            lower_expr(ctx, e->as.binary.rhs);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQZ);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQZ);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, res_local);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_ELSE);
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 0);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, res_local);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, res_local);
            break;
        }
        if (op == WASMICC_CPPBIN_LOGOR) {
            uint32_t res_local = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
            lower_expr(ctx, e->as.binary.lhs);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQZ);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQZ);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_IF, 0x40u);
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 1);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, res_local);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_ELSE);
            lower_expr(ctx, e->as.binary.rhs);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQZ);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQZ);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, res_local);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, res_local);
            break;
        }
        {
            const wasmicc_cpp_type *lt = wasmicc_cpp_type_strip_ref(e->as.binary.lhs->type);
            const wasmicc_cpp_type *rt = wasmicc_cpp_type_strip_ref(e->as.binary.rhs->type);
            int lptr = (lt != NULL && lt->kind == WASMICC_CPPTYPE_PTR && lt->pointee != NULL);
            int rptr = (rt != NULL && rt->kind == WASMICC_CPPTYPE_PTR && rt->pointee != NULL);
            if ((op == WASMICC_CPPBIN_ADD || op == WASMICC_CPPBIN_SUB) && lptr && !rptr) {
                uint32_t esz = lt->pointee->size > 0u ? lt->pointee->size : 4u;
                lower_expr(ctx, e->as.binary.lhs);
                lower_expr(ctx, e->as.binary.rhs);
                if (esz != 1u) {
                    wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)esz);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_MUL);
                }
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn,
                    op == WASMICC_CPPBIN_ADD ? WASMICC_OP_I32_ADD : WASMICC_OP_I32_SUB);
                break;
            }
            if (op == WASMICC_CPPBIN_SUB && lptr && rptr) {
                uint32_t esz = lt->pointee->size > 0u ? lt->pointee->size : 4u;
                lower_expr(ctx, e->as.binary.lhs);
                lower_expr(ctx, e->as.binary.rhs);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_SUB);
                if (esz > 1u) {
                    wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)esz);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_DIV_S);
                }
                break;
            }
        }
        lower_expr(ctx, e->as.binary.lhs);
        lower_expr(ctx, e->as.binary.rhs);
        {
            int is_f64 = (e->as.binary.lhs != NULL &&
                          type_to_ir(e->as.binary.lhs->type) == WASMICC_IR_F64);
            switch (op) {
            case WASMICC_CPPBIN_ADD:    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_f64 ? WASMICC_OP_F64_ADD : WASMICC_OP_I32_ADD); break;
            case WASMICC_CPPBIN_SUB:    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_f64 ? WASMICC_OP_F64_SUB : WASMICC_OP_I32_SUB); break;
            case WASMICC_CPPBIN_MUL:    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_f64 ? WASMICC_OP_F64_MUL : WASMICC_OP_I32_MUL); break;
            case WASMICC_CPPBIN_DIV:    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_f64 ? WASMICC_OP_F64_DIV : WASMICC_OP_I32_DIV_S); break;
            case WASMICC_CPPBIN_MOD:    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_REM_S); break;
            case WASMICC_CPPBIN_SHL:    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_SHL); break;
            case WASMICC_CPPBIN_SHR:    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_SHR_S); break;
            case WASMICC_CPPBIN_BITAND: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_AND); break;
            case WASMICC_CPPBIN_BITXOR: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_XOR); break;
            case WASMICC_CPPBIN_BITOR:  wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_OR); break;
            case WASMICC_CPPBIN_EQ:     wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_f64 ? WASMICC_OP_F64_EQ : WASMICC_OP_I32_EQ); break;
            case WASMICC_CPPBIN_NE:     wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_f64 ? WASMICC_OP_F64_NE : WASMICC_OP_I32_NE); break;
            case WASMICC_CPPBIN_LT:     wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_f64 ? WASMICC_OP_F64_LT : WASMICC_OP_I32_LT_S); break;
            case WASMICC_CPPBIN_LE:     wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_f64 ? WASMICC_OP_F64_LE : WASMICC_OP_I32_LE_S); break;
            case WASMICC_CPPBIN_GT:     wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_f64 ? WASMICC_OP_F64_GT : WASMICC_OP_I32_GT_S); break;
            case WASMICC_CPPBIN_GE:     wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_f64 ? WASMICC_OP_F64_GE : WASMICC_OP_I32_GE_S); break;
            default: break;
            }
        }
        break;
    }
    case WASMICC_CPPEXPR_TERNARY: {
        wasmicc_ir_vtype vt = type_to_ir(e->type);
        uint32_t res_local = 0u;
        if (vt != WASMICC_IR_VOID) {
            res_local = wasmicc_ir_func_add_local(ctx->cur_fn, vt);
        }
        lower_expr(ctx, e->as.ternary.cond);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_IF, 0x40u);
        lower_expr(ctx, e->as.ternary.then_e);
        if (vt != WASMICC_IR_VOID) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, res_local);
        }
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_ELSE);
        lower_expr(ctx, e->as.ternary.else_e);
        if (vt != WASMICC_IR_VOID) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, res_local);
        }
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
        if (vt != WASMICC_IR_VOID) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, res_local);
        }
        break;
    }
    case WASMICC_CPPEXPR_CALL: {
        const wasmicc_cpp_sym *rs = e->as.call.resolved_sym;
        cpp_sym_map *m = find_sym_map(ctx, rs);
        const wasmicc_cpp_type *ft = (rs != NULL) ? rs->type : NULL;
        uint32_t sret_off = 0u;
        int ret_cls = is_class_ret(e->type);
        size_t i;

        if (ret_cls) {
            sret_off = wasmicc_ir_func_alloc_frame(ctx->cur_fn, e->type->size, e->type->align);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, sret_off);
        }
        for (i = 0u; i < e->as.call.arg_count; ++i) {
            const wasmicc_cpp_type *pt = (ft != NULL && i < ft->param_count) ? ft->params[i] : NULL;
            lower_arg_for_param(ctx, e->as.call.args[i], pt);
        }
        if (m != NULL) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_CALL, m->id);
        }
        if (ret_cls) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, sret_off);
        } else if (!ctx->suppress_ref_deref && wasmicc_cpp_type_is_ref(e->type)) {
            const wasmicc_cpp_type *pt = wasmicc_cpp_type_strip_ref(e->type);
            if (pt != NULL && pt->kind != WASMICC_CPPTYPE_CLASS) {
                emit_load_for_type(ctx, pt);
            }
        }
        break;
    }
    case WASMICC_CPPEXPR_METHOD_CALL: {
        wasmicc_cpp_method *meth = e->as.method_call.method;
        cpp_sym_map *m = (meth != NULL) ? find_sym_map(ctx, meth->sym) : NULL;
        uint32_t sret_off = 0u;
        int ret_cls = is_class_ret(e->type);
        size_t i;
        uint32_t obj_local = 0u;

        if (ret_cls) {
            sret_off = wasmicc_ir_func_alloc_frame(ctx->cur_fn, e->type->size, e->type->align);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, sret_off);
        }
        if (meth != NULL && !meth->is_static && e->as.method_call.obj != NULL) {
            if (e->as.method_call.is_arrow) {
                lower_expr(ctx, e->as.method_call.obj);
            } else if (!lower_lvalue(ctx, e->as.method_call.obj)) {
                lower_expr(ctx, e->as.method_call.obj);
            }
            if (e->as.method_call.is_virtual_dispatch && e->as.method_call.vtable_slot >= 0) {
                obj_local = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_TEE, obj_local);
            }
        }
        for (i = 0u; i < e->as.method_call.arg_count; ++i) {
            const wasmicc_cpp_type *pt = (meth != NULL && meth->func_type != NULL && i < meth->func_type->param_count)
                ? meth->func_type->params[i] : NULL;
            lower_arg_for_param(ctx, e->as.method_call.args[i], pt);
        }
        if (e->as.method_call.is_virtual_dispatch && e->as.method_call.vtable_slot >= 0 && meth != NULL) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, obj_local);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_I32); /* load vptr */
            if (e->as.method_call.vtable_slot > 0) {
                wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, e->as.method_call.vtable_slot * 4);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_ADD);
            }
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_I32); /* load func table idx */
            if (m != NULL) {
                wasmicc_ir_func *tfn = ctx->mod->funcs[m->id];
                uint32_t sig = wasmicc_ir_add_indirect_sig(
                    ctx->mod, tfn->param_types, tfn->param_count, tfn->ret_type);
                wasmicc_ir_emit_call_indirect(ctx->mod, ctx->cur_fn, sig);
            } else {
                wasmicc_ir_vtype ptypes[24];
                size_t pc = 0u;
                const wasmicc_cpp_type *ft = meth->func_type;
                wasmicc_ir_vtype rt = ret_cls ? WASMICC_IR_VOID
                    : (ft != NULL ? type_to_ir(ft->ret) : WASMICC_IR_VOID);
                if (ret_cls && pc < 24u) ptypes[pc++] = WASMICC_IR_I32;
                if (!meth->is_static && pc < 24u) ptypes[pc++] = WASMICC_IR_I32;
                if (ft != NULL) {
                    size_t k;
                    for (k = 0u; k < ft->param_count && pc < 24u; ++k) {
                        const wasmicc_cpp_type *pt = ft->params[k];
                        ptypes[pc++] = wasmicc_cpp_type_is_ref(pt) ||
                            (pt != NULL && wasmicc_cpp_type_strip_ref(pt)->kind == WASMICC_CPPTYPE_CLASS)
                            ? WASMICC_IR_I32 : type_to_ir(pt);
                    }
                }
                {
                    uint32_t sig = wasmicc_ir_add_indirect_sig(ctx->mod, ptypes, pc, rt);
                    wasmicc_ir_emit_call_indirect(ctx->mod, ctx->cur_fn, sig);
                }
            }
        } else if (m != NULL) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_CALL, m->id);
        }
        if (ret_cls) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, sret_off);
        } else if (!ctx->suppress_ref_deref && wasmicc_cpp_type_is_ref(e->type)) {
            const wasmicc_cpp_type *pt = wasmicc_cpp_type_strip_ref(e->type);
            if (pt != NULL && pt->kind != WASMICC_CPPTYPE_CLASS) {
                emit_load_for_type(ctx, pt);
            }
        }
        break;
    }
    case WASMICC_CPPEXPR_CONSTRUCT: {
        const wasmicc_cpp_type *ct = e->as.construct.cls_type;
        uint32_t off = wasmicc_ir_func_alloc_frame(ctx->cur_fn, ct->size, ct->align);
        wasmicc_cpp_method *ctor = e->as.construct.ctor;
        cpp_sym_map *m = ctor != NULL ? find_sym_map(ctx, ctor->sym) : NULL;
        if (m != NULL) {
            size_t i;
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, off);
            for (i = 0u; i < e->as.construct.arg_count; ++i) {
                const wasmicc_cpp_type *pt = (ctor->func_type != NULL && i < ctor->func_type->param_count)
                    ? ctor->func_type->params[i] : NULL;
                lower_arg_for_param(ctx, e->as.construct.args[i], pt);
            }
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_CALL, m->id);
        }
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, off);
        break;
    }
    case WASMICC_CPPEXPR_INIT_LIST: {
        const wasmicc_cpp_type *ct = e->type;
        uint32_t sz = (ct != NULL && ct->size > 0u) ? ct->size : 4u;
        uint32_t al = (ct != NULL && ct->align > 0u) ? ct->align : 4u;
        uint32_t off = wasmicc_ir_func_alloc_frame(ctx->cur_fn, sz, al);
        size_t k;
        if (ct != NULL && ct->kind == WASMICC_CPPTYPE_CLASS) {
            for (k = 0u; k < e->as.init_list.item_count && k < ct->field_count; ++k) {
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, off + ct->fields[k].offset);
                lower_expr(ctx, e->as.init_list.items[k]);
                emit_store_for_type(ctx, ct->fields[k].type);
            }
        }
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, off);
        break;
    }
    case WASMICC_CPPEXPR_NEW: {
        const wasmicc_cpp_type *at = e->as.new_expr.alloc_type;
        uint32_t sz = (at != NULL && at->size > 0u) ? at->size : 4u;
        uint32_t ptr_loc = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
        uint32_t alloc_id = (uint32_t)-1;
        size_t fi;
        for (fi = 0u; fi < ctx->mod->func_count; ++fi) {
            if (ctx->mod->funcs[fi]->name != NULL && strcmp(ctx->mod->funcs[fi]->name, "_Znwm") == 0) {
                alloc_id = ctx->mod->funcs[fi]->index;
                break;
            }
        }
        if (alloc_id == (uint32_t)-1) {
            wasmicc_ir_vtype pt = WASMICC_IR_I32;
            wasmicc_ir_func *fn = wasmicc_ir_add_extern_func(ctx->mod, "_Znwm", &pt, 1u, WASMICC_IR_I32);
            alloc_id = fn != NULL ? fn->index : 0u;
        }
        wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)sz);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_CALL, alloc_id);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, ptr_loc);
        if (e->as.new_expr.ctor != NULL) {
            cpp_sym_map *cm = find_sym_map(ctx, e->as.new_expr.ctor->sym);
            if (cm != NULL) {
                size_t ai;
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, ptr_loc);
                for (ai = 0u; ai < e->as.new_expr.arg_count; ++ai) {
                    const wasmicc_cpp_type *pt = (e->as.new_expr.ctor->func_type != NULL &&
                        ai < e->as.new_expr.ctor->func_type->param_count)
                        ? e->as.new_expr.ctor->func_type->params[ai] : NULL;
                    lower_arg_for_param(ctx, e->as.new_expr.args[ai], pt);
                }
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_CALL, cm->id);
            }
        } else if (e->as.new_expr.arg_count == 1u && e->as.new_expr.args != NULL) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, ptr_loc);
            lower_expr(ctx, e->as.new_expr.args[0]);
            emit_store_for_type(ctx, at);
        }
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, ptr_loc);
        break;
    }
    case WASMICC_CPPEXPR_DELETE: {
        uint32_t ptr_loc = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
        uint32_t free_id = (uint32_t)-1;
        size_t fi;
        for (fi = 0u; fi < ctx->mod->func_count; ++fi) {
            if (ctx->mod->funcs[fi]->name != NULL && strcmp(ctx->mod->funcs[fi]->name, "_ZdlPv") == 0) {
                free_id = ctx->mod->funcs[fi]->index;
                break;
            }
        }
        if (free_id == (uint32_t)-1) {
            wasmicc_ir_vtype pt = WASMICC_IR_I32;
            wasmicc_ir_func *fn = wasmicc_ir_add_extern_func(ctx->mod, "_ZdlPv", &pt, 1u, WASMICC_IR_VOID);
            free_id = fn != NULL ? fn->index : 0u;
        }
        lower_expr(ctx, e->as.del_expr.ptr);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_TEE, ptr_loc);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_IF, 0x40u);
        if (e->as.del_expr.elem_type != NULL && e->as.del_expr.elem_type->kind == WASMICC_CPPTYPE_CLASS) {
            const wasmicc_cpp_type *et = e->as.del_expr.elem_type;
            size_t mi;
            for (mi = 0u; mi < et->method_count; ++mi) {
                if (et->methods[mi].is_dtor && et->methods[mi].sym != NULL) {
                    cpp_sym_map *dm = find_sym_map(ctx, et->methods[mi].sym);
                    if (dm != NULL) {
                        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, ptr_loc);
                        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_CALL, dm->id);
                    }
                    break;
                }
            }
        }
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, ptr_loc);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_CALL, free_id);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
        break;
    }
    case WASMICC_CPPEXPR_TRAP:
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_UNREACHABLE);
        break;
    default:
        wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 0);
        break;
    }
}

static void lower_stmt(cpp_lower_ctx *ctx, const wasmicc_cpp_stmt *s)
{
    if (s == NULL) return;
    switch (s->kind) {
    case WASMICC_CPPSTMT_EMPTY:
        break;
    case WASMICC_CPPSTMT_BLOCK: {
        size_t i;
        ctx->scope_depth++;
        for (i = 0u; i < s->as.block.count; ++i) {
            lower_stmt(ctx, s->as.block.stmts[i]);
        }
        emit_dtors_down_to(ctx, ctx->scope_depth, 1);
        ctx->scope_depth--;
        break;
    }
    case WASMICC_CPPSTMT_VAR_DECL: {
        const wasmicc_cpp_sym *sym = s->as.var_decl.sym;
        if (sym == NULL) break;
        if (wasmicc_cpp_type_is_ref(sym->type)) {
            uint32_t loc = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
            add_sym_map(ctx, sym, loc, 0, 1);
            if (s->as.var_decl.init != NULL) {
                if (!lower_lvalue(ctx, s->as.var_decl.init)) {
                    lower_expr(ctx, s->as.var_decl.init);
                }
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, loc);
            }
            break;
        }
        if (sym->addr_taken || (sym->type != NULL && !wasmicc_cpp_type_is_scalar(sym->type))) {
            uint32_t sz = (sym->type != NULL && sym->type->size > 0u) ? sym->type->size : 4u;
            uint32_t al = (sym->type != NULL && sym->type->align > 0u) ? sym->type->align : 4u;
            uint32_t off = wasmicc_ir_func_alloc_frame(ctx->cur_fn, sz, al);
            uint32_t dtor_idx;
            add_sym_map(ctx, sym, off, 1, 0);

            if (s->as.var_decl.ctor != NULL) {
                cpp_sym_map *cm = find_sym_map(ctx, s->as.var_decl.ctor->sym);
                if (cm != NULL) {
                    size_t i;
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, off);
                    for (i = 0u; i < s->as.var_decl.ctor_arg_count; ++i) {
                        const wasmicc_cpp_type *pt = (s->as.var_decl.ctor->func_type != NULL &&
                            i < s->as.var_decl.ctor->func_type->param_count)
                            ? s->as.var_decl.ctor->func_type->params[i] : NULL;
                        lower_arg_for_param(ctx, s->as.var_decl.ctor_args[i], pt);
                    }
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_CALL, cm->id);
                }
            } else if (s->as.var_decl.init != NULL) {
                if (sym->type != NULL && sym->type->kind == WASMICC_CPPTYPE_CLASS &&
                    s->as.var_decl.init->kind == WASMICC_CPPEXPR_INIT_LIST) {
                    size_t k;
                    if (sym->type->field_count == 1u &&
                        sym->type->fields[0].type != NULL &&
                        sym->type->fields[0].type->kind == WASMICC_CPPTYPE_ARRAY) {
                        const wasmicc_cpp_type *at = sym->type->fields[0].type;
                        uint32_t esz = at->elem != NULL && at->elem->size > 0u ? at->elem->size : 4u;
                        for (k = 0u; k < s->as.var_decl.init->as.init_list.item_count; ++k) {
                            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR,
                                off + sym->type->fields[0].offset + (uint32_t)k * esz);
                            lower_expr(ctx, s->as.var_decl.init->as.init_list.items[k]);
                            emit_store_for_type(ctx, at->elem);
                        }
                    } else {
                        for (k = 0u; k < s->as.var_decl.init->as.init_list.item_count && k < sym->type->field_count; ++k) {
                            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, off + sym->type->fields[k].offset);
                            lower_expr(ctx, s->as.var_decl.init->as.init_list.items[k]);
                            emit_store_for_type(ctx, sym->type->fields[k].type);
                        }
                    }
                } else if (sym->type != NULL && sym->type->kind == WASMICC_CPPTYPE_CLASS) {
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, off);
                    lower_expr(ctx, s->as.var_decl.init);
                    wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)sz);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_MEMORY_COPY);
                } else if (s->as.var_decl.init->kind == WASMICC_CPPEXPR_INIT_LIST &&
                           sym->type != NULL && sym->type->kind == WASMICC_CPPTYPE_ARRAY) {
                    uint32_t esz = sym->type->elem != NULL && sym->type->elem->size > 0u ? sym->type->elem->size : 4u;
                    size_t k;
                    for (k = 0u; k < s->as.var_decl.init->as.init_list.item_count; ++k) {
                        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, off + (uint32_t)k * esz);
                        lower_expr(ctx, s->as.var_decl.init->as.init_list.items[k]);
                        emit_store_for_type(ctx, sym->type->elem);
                    }
                } else {
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, off);
                    lower_expr(ctx, s->as.var_decl.init);
                    emit_store_for_type(ctx, sym->type);
                }
            } else if (sym->type != NULL && sym->type->kind == WASMICC_CPPTYPE_CLASS && sym->type->has_vptr) {
                uint32_t vt = find_vtable_data(ctx, sym->type);
                if (vt != UINT32_MAX) {
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, off);
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_DATA_ADDR, vt);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_STORE_I32);
                }
            }

            dtor_idx = find_dtor_func(ctx, sym->type);
            if (dtor_idx != UINT32_MAX && ctx->dtor_count < 128u) {
                ctx->dtor_stack[ctx->dtor_count].frame_off = off;
                ctx->dtor_stack[ctx->dtor_count].dtor_func_idx = dtor_idx;
                ctx->dtor_stack[ctx->dtor_count].scope_depth = ctx->scope_depth;
                ctx->dtor_count++;
            }
        } else {
            wasmicc_ir_vtype vt = type_to_ir(sym->type);
            uint32_t loc = wasmicc_ir_func_add_local(ctx->cur_fn, vt == WASMICC_IR_VOID ? WASMICC_IR_I32 : vt);
            add_sym_map(ctx, sym, loc, 0, 0);
            if (s->as.var_decl.init != NULL) {
                lower_expr(ctx, s->as.var_decl.init);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, loc);
            }
        }
        break;
    }
    case WASMICC_CPPSTMT_EXPR:
        if (s->as.expr_stmt.expr != NULL) {
            if (s->as.expr_stmt.expr->kind == WASMICC_CPPEXPR_INT_LIT &&
                s->as.expr_stmt.expr->type != NULL &&
                s->as.expr_stmt.expr->type->kind == WASMICC_CPPTYPE_VOID) {
                break;
            }
            lower_expr(ctx, s->as.expr_stmt.expr);
            if (s->as.expr_stmt.expr->type != NULL && s->as.expr_stmt.expr->type->kind != WASMICC_CPPTYPE_VOID) {
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_DROP);
            }
        }
        break;
    case WASMICC_CPPSTMT_IF:
        lower_expr(ctx, s->as.if_stmt.cond);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_IF, 0x40u);
        ctx->block_depth++;
        lower_stmt(ctx, s->as.if_stmt.then_b);
        if (s->as.if_stmt.else_b != NULL) {
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_ELSE);
            lower_stmt(ctx, s->as.if_stmt.else_b);
        }
        ctx->block_depth--;
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
        break;
    case WASMICC_CPPSTMT_WHILE: {
        uint32_t outer_d, loop_d;
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BLOCK, 0x40u);
        outer_d = ctx->block_depth++;
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOOP, 0x40u);
        loop_d = ctx->block_depth++;
        ctx->loops[ctx->loop_depth].break_depth = outer_d;
        ctx->loops[ctx->loop_depth].cont_depth = loop_d;
        ctx->loops[ctx->loop_depth].scope_depth = ctx->scope_depth;
        ctx->loop_depth++;
        lower_expr(ctx, s->as.while_stmt.cond);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQZ);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BR_IF, ctx->block_depth - 1u - outer_d);
        lower_stmt(ctx, s->as.while_stmt.body);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BR, ctx->block_depth - 1u - loop_d);
        ctx->loop_depth--;
        ctx->block_depth -= 2u;
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
        break;
    }
    case WASMICC_CPPSTMT_DO_WHILE: {
        /* block(break) { loop { block(continue) { body } cond; br_if loop } } */
        uint32_t outer_d, loop_d, cont_d;
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BLOCK, 0x40u);
        outer_d = ctx->block_depth++;
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOOP, 0x40u);
        loop_d = ctx->block_depth++;
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BLOCK, 0x40u);
        cont_d = ctx->block_depth++;
        ctx->loops[ctx->loop_depth].break_depth = outer_d;
        ctx->loops[ctx->loop_depth].cont_depth = cont_d;
        ctx->loops[ctx->loop_depth].scope_depth = ctx->scope_depth;
        ctx->loop_depth++;
        lower_stmt(ctx, s->as.while_stmt.body);
        ctx->loop_depth--;
        ctx->block_depth--;
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
        lower_expr(ctx, s->as.while_stmt.cond);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BR_IF, ctx->block_depth - 1u - loop_d);
        ctx->block_depth -= 2u;
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
        break;
    }
    case WASMICC_CPPSTMT_FOR: {
        uint32_t outer_d, loop_d;
        ctx->scope_depth++;
        if (s->as.for_stmt.init != NULL) lower_stmt(ctx, s->as.for_stmt.init);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BLOCK, 0x40u);
        outer_d = ctx->block_depth++;
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOOP, 0x40u);
        loop_d = ctx->block_depth++;
        ctx->loops[ctx->loop_depth].break_depth = outer_d;
        ctx->loops[ctx->loop_depth].cont_depth = loop_d;
        ctx->loops[ctx->loop_depth].scope_depth = ctx->scope_depth;
        ctx->loop_depth++;
        if (s->as.for_stmt.cond != NULL) {
            lower_expr(ctx, s->as.for_stmt.cond);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQZ);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BR_IF, ctx->block_depth - 1u - outer_d);
        }
        lower_stmt(ctx, s->as.for_stmt.body);
        if (s->as.for_stmt.post != NULL) {
            lower_expr(ctx, s->as.for_stmt.post);
            if (s->as.for_stmt.post->type != NULL && s->as.for_stmt.post->type->kind != WASMICC_CPPTYPE_VOID) {
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_DROP);
            }
        }
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BR, ctx->block_depth - 1u - loop_d);
        ctx->loop_depth--;
        ctx->block_depth -= 2u;
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
        emit_dtors_down_to(ctx, ctx->scope_depth, 1);
        ctx->scope_depth--;
        break;
    }
    case WASMICC_CPPSTMT_BREAK:
        if (ctx->loop_depth > 0u) {
            cpp_loop_ctx lc = ctx->loops[ctx->loop_depth - 1u];
            emit_dtors_down_to(ctx, lc.scope_depth + 1u, 0);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BR, ctx->block_depth - 1u - lc.break_depth);
        }
        break;
    case WASMICC_CPPSTMT_CONTINUE:
        if (ctx->loop_depth > 0u) {
            cpp_loop_ctx lc = ctx->loops[ctx->loop_depth - 1u];
            emit_dtors_down_to(ctx, lc.scope_depth + 1u, 0);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BR, ctx->block_depth - 1u - lc.cont_depth);
        }
        break;
    case WASMICC_CPPSTMT_RETURN: {
        if (ctx->has_sret && s->as.ret_stmt.expr != NULL && ctx->cur_ret_type != NULL) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, ctx->sret_local);
            lower_expr(ctx, s->as.ret_stmt.expr);
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)ctx->cur_ret_type->size);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_MEMORY_COPY);
            emit_dtors_down_to(ctx, 1u, 0);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_RETURN);
        } else if (s->as.ret_stmt.expr != NULL && ctx->cur_ret_type != NULL &&
                   ctx->cur_ret_type->kind != WASMICC_CPPTYPE_VOID) {
            wasmicc_ir_vtype vt = wasmicc_cpp_type_is_ref(ctx->cur_ret_type)
                ? WASMICC_IR_I32 : type_to_ir(ctx->cur_ret_type);
            uint32_t tmp = wasmicc_ir_func_add_local(ctx->cur_fn, vt);
            if (wasmicc_cpp_type_is_ref(ctx->cur_ret_type)) {
                if (!lower_lvalue(ctx, s->as.ret_stmt.expr)) {
                    lower_expr(ctx, s->as.ret_stmt.expr);
                }
            } else {
                lower_expr(ctx, s->as.ret_stmt.expr);
            }
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, tmp);
            emit_dtors_down_to(ctx, 1u, 0);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, tmp);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_RETURN);
        } else {
            emit_dtors_down_to(ctx, 1u, 0);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_RETURN);
        }
        break;
    }
    default:
        break;
    }
}

static size_t dbg_append_str(char *buf, size_t pos, size_t cap, const char *s)
{
    size_t n;
    if (s == NULL) return pos;
    n = strlen(s);
    if (pos + n + 1u > cap) return pos;
    memcpy(buf + pos, s, n);
    buf[pos + n] = '\0';
    return pos + n;
}

static size_t dbg_append_u32(char *buf, size_t pos, size_t cap, uint32_t v)
{
    char tmp[16];
    size_t k = 0u;
    if (v == 0u) return dbg_append_str(buf, pos, cap, "0");
    while (v > 0u && k < sizeof(tmp)) {
        tmp[k++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (k > 0u && pos + 2u <= cap) {
        buf[pos++] = tmp[--k];
        buf[pos] = '\0';
    }
    return pos;
}

static void emit_cpp_class_debug_records(wasmicc_arena *arena, wasmicc_ir_module *out_mod, const wasmicc_cpp_type *cls)
{
    char *detail;
    size_t pos = 0u;
    size_t cap = 512u;
    size_t k;
    if (!out_mod->debug_info || cls == NULL || cls->tag == NULL) return;

    detail = (char *)wasmicc_arena_alloc(arena, cap);
    if (detail != NULL) {
        detail[0] = '\0';
        pos = dbg_append_str(detail, pos, cap, "size=");
        pos = dbg_append_u32(detail, pos, cap, cls->size);
        pos = dbg_append_str(detail, pos, cap, ";fields=");
        for (k = 0u; k < cls->field_count; ++k) {
            if (k > 0u) pos = dbg_append_str(detail, pos, cap, ",");
            pos = dbg_append_str(detail, pos, cap, cls->fields[k].name != NULL ? cls->fields[k].name : "_");
            pos = dbg_append_str(detail, pos, cap, "@");
            pos = dbg_append_u32(detail, pos, cap, cls->fields[k].offset);
        }
        wasmicc_ir_add_debug_ext(out_mod, 1u, cls->tag, detail);
    }

    if (cls->has_vptr && cls->vtable_count > 0u) {
        char *vdet = (char *)wasmicc_arena_alloc(arena, cap);
        size_t vp = 0u;
        if (vdet != NULL) {
            vdet[0] = '\0';
            for (k = 0u; k < cls->vtable_count; ++k) {
                const wasmicc_cpp_method *m = cls->vtable[k].impl_method;
                if (k > 0u) vp = dbg_append_str(vdet, vp, cap, ",");
                vp = dbg_append_str(vdet, vp, cap, "slot");
                vp = dbg_append_u32(vdet, vp, cap, (uint32_t)k);
                vp = dbg_append_str(vdet, vp, cap, ":");
                vp = dbg_append_str(vdet, vp, cap, (m != NULL && m->name != NULL) ? m->name : "dtor");
            }
            wasmicc_ir_add_debug_ext(out_mod, 2u, cls->tag, vdet);
        }
    }

    if (strncmp(cls->tag, "vector", 6u) == 0 ||
        strncmp(cls->tag, "string", 6u) == 0 ||
        strncmp(cls->tag, "unique_ptr", 10u) == 0) {
        wasmicc_ir_add_debug_ext(out_mod, 4u, cls->tag, "container");
    }
}

int wasmicc_cpp_lower(
    wasmicc_arena *arena,
    wasmicc_diag_list *diags,
    const wasmicc_cpp_tu *tu,
    int debug_info,
    int trap_signed_overflow,
    wasmicc_ir_module *out_mod
)
{
    cpp_lower_ctx ctx;
    size_t i;
    (void)trap_signed_overflow;

    if (arena == NULL || tu == NULL || out_mod == NULL) return 0;
    wasmicc_ir_module_init(out_mod, arena);
    out_mod->debug_info = debug_info;
    memset(&ctx, 0, sizeof(ctx));
    ctx.arena = arena;
    ctx.diags = diags;
    ctx.mod = out_mod;

    if (tu->class_count > 0u) {
        ctx.vtables = (cpp_vtable_map *)wasmicc_arena_calloc(
            arena, tu->class_count, sizeof(cpp_vtable_map));
    }

    /* Pass 1: register all functions & global variables */
    for (i = 0u; i < tu->decl_count; ++i) {
        const wasmicc_cpp_decl *d = tu->decls[i];
        if (d->kind == WASMICC_CPPDECL_GLOBAL_VAR && d->sym != NULL) {
            uint32_t sz = (d->sym->type != NULL && d->sym->type->size > 0u) ? d->sym->type->size : 4u;
            uint32_t al = (d->sym->type != NULL && d->sym->type->align > 0u) ? d->sym->type->align : 4u;
            uint8_t *buf = (uint8_t *)wasmicc_arena_calloc(arena, sz, 1u);
            uint32_t addr;
            if (d->init != NULL && d->init->kind == WASMICC_CPPEXPR_INT_LIT && sz >= 4u) {
                int32_t v = (int32_t)d->init->as.int_lit.val;
                memcpy(buf, &v, 4u);
            }
            addr = wasmicc_ir_add_data_obj(out_mod, d->sym->mangled_name, d->sym->is_static, d->sym->is_extern, buf, sz, al);
            add_sym_map(&ctx, d->sym, addr, 0, 0);
        } else if (d->kind == WASMICC_CPPDECL_FUNC && d->sym != NULL) {
            wasmicc_ir_vtype param_vts[34];
            size_t pcount = 0u;
            wasmicc_ir_vtype ret_vt = WASMICC_IR_VOID;
            const wasmicc_cpp_type *ret_ty = (d->sym->type != NULL && d->sym->type->kind == WASMICC_CPPTYPE_FUNC)
                ? d->sym->type->ret : NULL;
            int has_sret = is_class_ret(ret_ty);
            int has_this = (d->cls_type != NULL && (d->method_desc == NULL || !d->method_desc->is_static));
            size_t k;
            wasmicc_ir_func *fn;

            if (has_sret) param_vts[pcount++] = WASMICC_IR_I32;
            else if (ret_ty != NULL) ret_vt = type_to_ir(ret_ty);

            if (has_this) param_vts[pcount++] = WASMICC_IR_I32;
            for (k = 0u; k < d->param_count && pcount < 34u; ++k) {
                param_vts[pcount++] = (d->params[k] != NULL && wasmicc_cpp_type_is_ref(d->params[k]->type))
                    ? WASMICC_IR_I32
                    : type_to_ir(d->params[k] != NULL ? d->params[k]->type : NULL);
            }
            if (d->body == NULL) {
                if (d->sym->import_module != NULL && d->sym->import_name != NULL) {
                    fn = wasmicc_ir_add_import(
                        out_mod,
                        d->sym->mangled_name,
                        d->sym->import_module,
                        d->sym->import_name,
                        pcount > 0u ? param_vts : NULL,
                        pcount,
                        ret_vt
                    );
                } else {
                    fn = wasmicc_ir_add_extern_func(
                        out_mod,
                        d->sym->mangled_name,
                        pcount > 0u ? param_vts : NULL,
                        pcount,
                        ret_vt
                    );
                }
            } else {
                const char *exp_name = NULL;
                if (d->sym->export_name != NULL) {
                    exp_name = d->sym->export_name;
                } else if (d->sym->is_extern_c && !d->sym->is_static) {
                    exp_name = d->sym->mangled_name;
                } else if (strcmp(d->sym->mangled_name, "main") == 0) {
                    exp_name = "main";
                }
                fn = wasmicc_ir_add_func(
                    out_mod,
                    d->sym->mangled_name,
                    exp_name,
                    pcount > 0u ? param_vts : NULL,
                    pcount,
                    ret_vt
                );
                if (fn != NULL) fn->is_static = d->sym->is_static;
            }
            if (fn != NULL) {
                add_sym_map(&ctx, d->sym, fn->index, 0, 0);
            }
        }
    }

    /* Pass 1B: emit vtables for polymorphic classes and class debug records */
    for (i = 0u; i < tu->class_count; ++i) {
        const wasmicc_cpp_type *cls = tu->classes[i];
        emit_cpp_class_debug_records(arena, out_mod, cls);
        if (cls != NULL && cls->has_vptr && cls->vtable_count > 0u) {
            uint32_t vsz = (uint32_t)cls->vtable_count * 4u;
            uint8_t *vbuf = (uint8_t *)wasmicc_arena_calloc(arena, vsz, 1u);
            uint32_t did = wasmicc_ir_add_data_obj(out_mod, NULL, 1, 0, vbuf, vsz, 4u);
            size_t s;
            ctx.vtables[ctx.vtable_count].cls = cls;
            ctx.vtables[ctx.vtable_count].data_id = did;
            ctx.vtable_count++;
            for (s = 0u; s < cls->vtable_count; ++s) {
                const wasmicc_cpp_method *m = cls->vtable[s].impl_method;
                if (m != NULL && !m->is_pure_virtual && m->sym != NULL) {
                    cpp_sym_map *mm = find_sym_map(&ctx, m->sym);
                    if (mm != NULL) {
                        wasmicc_ir_data_add_reloc(out_mod, did, (uint32_t)s * 4u, WASMICC_RELOC_FUNC, mm->id, 0u);
                    }
                }
            }
        }
    }

    /* Pass 2: lower function & method bodies */
    for (i = 0u; i < tu->decl_count; ++i) {
        const wasmicc_cpp_decl *d = tu->decls[i];
        cpp_sym_map *fm;
        size_t p_ir = 0u;
        size_t k;

        if (d->kind != WASMICC_CPPDECL_FUNC || d->body == NULL || d->sym == NULL) continue;
        fm = find_sym_map(&ctx, d->sym);
        if (fm == NULL) continue;
        ctx.cur_fn = out_mod->funcs[fm->id];
        ctx.cur_ret_type = (d->sym->type != NULL && d->sym->type->kind == WASMICC_CPPTYPE_FUNC)
            ? d->sym->type->ret : NULL;
        ctx.has_sret = is_class_ret(ctx.cur_ret_type);
        ctx.has_this = (d->cls_type != NULL && (d->method_desc == NULL || !d->method_desc->is_static));
        ctx.dtor_count = 0u;
        ctx.scope_depth = 0u;
        ctx.loop_depth = 0u;
        ctx.block_depth = 0u;

        if (ctx.has_sret) ctx.sret_local = (uint32_t)(p_ir++);
        if (ctx.has_this) {
            ctx.this_local = (uint32_t)(p_ir++);
            if (out_mod->debug_info) {
                wasmicc_ir_add_debug_ext(
                    out_mod, 3u, d->sym->mangled_name,
                    d->cls_type->tag != NULL ? d->cls_type->tag : "this");
            }
        }
        for (k = 0u; k < d->param_count; ++k) {
            uint32_t loc = (uint32_t)(p_ir++);
            int is_r = (d->params[k] != NULL && d->params[k]->type != NULL &&
                (wasmicc_cpp_type_is_ref(d->params[k]->type) ||
                 d->params[k]->type->kind == WASMICC_CPPTYPE_CLASS));
            add_sym_map(&ctx, d->params[k], loc, 0, is_r);
        }

        /* Constructor prolog: base ctor, vptr init, member initializers */
        if (d->method_desc != NULL && d->method_desc->is_ctor && d->cls_type != NULL) {
            if (d->cls_type->base_class != NULL) {
                for (k = 0u; k < d->mem_init_count; ++k) {
                    if (d->mem_inits[k].base_ctor != NULL && d->mem_inits[k].base_ctor->sym != NULL) {
                        cpp_sym_map *bm = find_sym_map(&ctx, d->mem_inits[k].base_ctor->sym);
                        if (bm != NULL) {
                            size_t a;
                            wasmicc_ir_emit_u32(out_mod, ctx.cur_fn, WASMICC_OP_LOCAL_GET, ctx.this_local);
                            for (a = 0u; a < d->mem_inits[k].arg_count; ++a) {
                                lower_expr(&ctx, d->mem_inits[k].args[a]);
                            }
                            wasmicc_ir_emit_u32(out_mod, ctx.cur_fn, WASMICC_OP_CALL, bm->id);
                        }
                    }
                }
            }
            if (d->cls_type->has_vptr) {
                uint32_t vt = find_vtable_data(&ctx, d->cls_type);
                if (vt != UINT32_MAX) {
                    wasmicc_ir_emit_u32(out_mod, ctx.cur_fn, WASMICC_OP_LOCAL_GET, ctx.this_local);
                    wasmicc_ir_emit_u32(out_mod, ctx.cur_fn, WASMICC_OP_DATA_ADDR, vt);
                    wasmicc_ir_emit(out_mod, ctx.cur_fn, WASMICC_OP_STORE_I32);
                }
            }
            for (k = 0u; k < d->mem_init_count; ++k) {
                if (d->mem_inits[k].field != NULL && d->mem_inits[k].arg_count > 0u) {
                    wasmicc_ir_emit_u32(out_mod, ctx.cur_fn, WASMICC_OP_LOCAL_GET, ctx.this_local);
                    if (d->mem_inits[k].field->offset > 0u) {
                        wasmicc_ir_emit_i32(out_mod, ctx.cur_fn, WASMICC_OP_CONST_I32, (int32_t)d->mem_inits[k].field->offset);
                        wasmicc_ir_emit(out_mod, ctx.cur_fn, WASMICC_OP_I32_ADD);
                    }
                    lower_expr(&ctx, d->mem_inits[k].args[0]);
                    emit_store_for_type(&ctx, d->mem_inits[k].field->type);
                }
            }
        }

        lower_stmt(&ctx, d->body);
        emit_dtors_down_to(&ctx, 1u, 1);
        if (ctx.cur_fn->ret_type != WASMICC_IR_VOID) {
            wasmicc_ir_emit_i32(out_mod, ctx.cur_fn, WASMICC_OP_CONST_I32, 0);
        }
    }

    return diags == NULL || wasmicc_diag_error_count(diags) == 0u;
}
