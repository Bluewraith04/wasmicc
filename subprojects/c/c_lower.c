#include "c_lower.h"

#include <string.h>

typedef struct wasmicc_c_sym_map {
    const wasmicc_c_sym *sym;
    uint32_t id; /* func index, data addr, local idx, or frame offset */
    int is_frame;
} wasmicc_c_sym_map;

typedef struct wasmicc_c_loop_ctx {
    uint32_t break_depth;
    uint32_t cont_depth;
} wasmicc_c_loop_ctx;

typedef struct wasmicc_c_lower_ctx {
    wasmicc_arena *arena;
    wasmicc_diag_list *diags;
    wasmicc_ir_module *mod;
    wasmicc_ir_func *cur_fn;

    wasmicc_c_sym_map *maps;
    size_t map_count;
    size_t map_cap;

    uint32_t block_depth;
    wasmicc_c_loop_ctx loop_stack[64];
    size_t loop_depth;
} wasmicc_c_lower_ctx;

static wasmicc_ir_vtype type_to_ir(const wasmicc_c_type *ty)
{
    if (ty == NULL) {
        return WASMICC_IR_I32;
    }
    switch (ty->kind) {
    case WASMICC_CTYPE_VOID:   return WASMICC_IR_VOID;
    case WASMICC_CTYPE_LLONG:
    case WASMICC_CTYPE_ULLONG: return WASMICC_IR_I64;
    case WASMICC_CTYPE_FLOAT:  return WASMICC_IR_F32;
    case WASMICC_CTYPE_DOUBLE: return WASMICC_IR_F64;
    default:                   return WASMICC_IR_I32;
    }
}

static wasmicc_c_sym_map *find_sym_map(wasmicc_c_lower_ctx *ctx, const wasmicc_c_sym *sym)
{
    size_t i;
    for (i = 0u; i < ctx->map_count; ++i) {
        if (ctx->maps[i].sym == sym) {
            return &ctx->maps[i];
        }
    }
    return NULL;
}

static wasmicc_c_sym_map *add_sym_map(
    wasmicc_c_lower_ctx *ctx,
    const wasmicc_c_sym *sym,
    uint32_t id,
    int is_frame
)
{
    wasmicc_c_sym_map *existing = find_sym_map(ctx, sym);
    if (existing != NULL) {
        existing->id = id;
        existing->is_frame = is_frame;
        return existing;
    }
    if (ctx->map_count == ctx->map_cap) {
        size_t nc = ctx->map_cap == 0u ? 64u : ctx->map_cap * 2u;
        wasmicc_c_sym_map *nm = (wasmicc_c_sym_map *)wasmicc_arena_alloc(
            ctx->arena, nc * sizeof(wasmicc_c_sym_map));
        if (nm == NULL) {
            return NULL;
        }
        if (ctx->map_count > 0u) {
            memcpy(nm, ctx->maps, ctx->map_count * sizeof(wasmicc_c_sym_map));
        }
        ctx->maps = nm;
        ctx->map_cap = nc;
    }
    {
        wasmicc_c_sym_map *m = &ctx->maps[ctx->map_count++];
        m->sym = sym;
        m->id = id;
        m->is_frame = is_frame;
        return m;
    }
}

static void emit_load_for_type(wasmicc_c_lower_ctx *ctx, const wasmicc_c_type *ty)
{
    if (ty == NULL) {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_I32);
        return;
    }
    switch (ty->kind) {
    case WASMICC_CTYPE_BOOL:
    case WASMICC_CTYPE_UCHAR:  wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_I8_U); break;
    case WASMICC_CTYPE_CHAR:   wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_I8_S); break;
    case WASMICC_CTYPE_USHORT: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_I16_U); break;
    case WASMICC_CTYPE_SHORT:  wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_I16_S); break;
    case WASMICC_CTYPE_LLONG:
    case WASMICC_CTYPE_ULLONG: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_I64); break;
    default:                   wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_I32); break;
    }
}

static void emit_store_for_type(wasmicc_c_lower_ctx *ctx, const wasmicc_c_type *ty)
{
    if (ty == NULL) {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_STORE_I32);
        return;
    }
    switch (ty->kind) {
    case WASMICC_CTYPE_BOOL:
    case WASMICC_CTYPE_CHAR:
    case WASMICC_CTYPE_UCHAR:  wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_STORE_I8); break;
    case WASMICC_CTYPE_SHORT:
    case WASMICC_CTYPE_USHORT: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_STORE_I16); break;
    case WASMICC_CTYPE_LLONG:
    case WASMICC_CTYPE_ULLONG: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_STORE_I64); break;
    default:                   wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_STORE_I32); break;
    }
}

static void emit_bool_norm(wasmicc_c_lower_ctx *ctx, const wasmicc_c_type *ty)
{
    if (type_to_ir(ty) == WASMICC_IR_I64) {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_EQZ);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQZ);
    } else {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQZ);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQZ);
    }
}

static void emit_to_cond_i32(wasmicc_c_lower_ctx *ctx, const wasmicc_c_type *ty)
{
    if (type_to_ir(ty) == WASMICC_IR_I64) {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_EQZ);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQZ);
    }
}

static void emit_cast(wasmicc_c_lower_ctx *ctx, const wasmicc_c_type *from, const wasmicc_c_type *to)
{
    wasmicc_ir_vtype fir = type_to_ir(from);
    wasmicc_ir_vtype tir = type_to_ir(to);
    if (fir == tir) {
        if (to != NULL && to->kind == WASMICC_CTYPE_CHAR) {
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EXTEND8_S);
        } else if (to != NULL && to->kind == WASMICC_CTYPE_SHORT) {
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EXTEND16_S);
        } else if (to != NULL && to->kind == WASMICC_CTYPE_UCHAR) {
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 0xff);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_AND);
        } else if (to != NULL && to->kind == WASMICC_CTYPE_USHORT) {
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 0xffff);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_AND);
        }
        return;
    }
    if (fir == WASMICC_IR_I32 && tir == WASMICC_IR_I64) {
        wasmicc_ir_emit(
            ctx->mod,
            ctx->cur_fn,
            wasmicc_c_type_is_signed(from) ? WASMICC_OP_I64_EXTEND_I32_S : WASMICC_OP_I64_EXTEND_I32_U
        );
    } else if (fir == WASMICC_IR_I64 && tir == WASMICC_IR_I32) {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_WRAP_I64);
    }
}

static void lower_expr(wasmicc_c_lower_ctx *ctx, const wasmicc_c_expr *e);

static int lower_lvalue(wasmicc_c_lower_ctx *ctx, const wasmicc_c_expr *e)
{
    if (e == NULL) {
        return 0;
    }
    switch (e->kind) {
    case WASMICC_CEXPR_IDENT: {
        wasmicc_c_sym_map *m = find_sym_map(ctx, e->as.ident.sym);
        if (m == NULL) return 0;
        if (e->as.ident.sym->kind == WASMICC_CSYM_GLOBAL) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_DATA_ADDR, m->id);
            return 1;
        }
        if (m->is_frame) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, m->id);
            return 1;
        }
        return 0; /* Non-escaping Wasm local */
    }
    case WASMICC_CEXPR_UNARY:
        if (e->as.unary.op == WASMICC_CUNOP_DEREF) {
            lower_expr(ctx, e->as.unary.operand);
            return 1;
        }
        return 0;
    case WASMICC_CEXPR_INDEX: {
        uint32_t esize = (e->type != NULL && e->type->size > 0u) ? e->type->size : 1u;
        lower_expr(ctx, e->as.index_op.base);
        lower_expr(ctx, e->as.index_op.index);
        if (esize != 1u) {
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)esize);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_MUL);
        }
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_ADD);
        return 1;
    }
    case WASMICC_CEXPR_MEMBER: {
        uint32_t off = e->as.member.field != NULL ? e->as.member.field->offset : 0u;
        if (e->as.member.is_arrow) {
            lower_expr(ctx, e->as.member.base);
        } else {
            if (!lower_lvalue(ctx, e->as.member.base)) {
                return 0;
            }
        }
        if (off != 0u) {
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)off);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_ADD);
        }
        return 1;
    }
    default:
        return 0;
    }
}

static void lower_expr(wasmicc_c_lower_ctx *ctx, const wasmicc_c_expr *e)
{
    if (e == NULL) {
        return;
    }
    switch (e->kind) {
    case WASMICC_CEXPR_INT_LIT:
        if (type_to_ir(e->type) == WASMICC_IR_I64) {
            wasmicc_ir_emit_i64(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I64, e->as.int_lit.val);
        } else {
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)e->as.int_lit.val);
        }
        break;
    case WASMICC_CEXPR_STR_LIT: {
        uint32_t addr = wasmicc_ir_add_data(
            ctx->mod, e->as.str_lit.bytes, e->as.str_lit.len + 1u, 1u);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_DATA_ADDR, addr);
        break;
    }
    case WASMICC_CEXPR_SIZEOF_TYPE: {
        uint32_t sz = e->as.sizeof_op.target_type != NULL ? e->as.sizeof_op.target_type->size : 0u;
        wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)sz);
        break;
    }
    case WASMICC_CEXPR_SIZEOF_EXPR: {
        uint32_t sz = (e->as.sizeof_op.expr != NULL && e->as.sizeof_op.expr->type != NULL)
            ? e->as.sizeof_op.expr->type->size : 0u;
        wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)sz);
        break;
    }
    case WASMICC_CEXPR_IDENT: {
        wasmicc_c_sym_map *m = find_sym_map(ctx, e->as.ident.sym);
        if (m == NULL) {
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 0);
            break;
        }
        if (e->as.ident.sym->kind == WASMICC_CSYM_GLOBAL) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_DATA_ADDR, m->id);
            if (e->as.ident.sym->type == NULL || e->as.ident.sym->type->kind != WASMICC_CTYPE_ARRAY) {
                emit_load_for_type(ctx, e->type);
            }
        } else if (m->is_frame) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, m->id);
            if (e->as.ident.sym->type == NULL || e->as.ident.sym->type->kind != WASMICC_CTYPE_ARRAY) {
                emit_load_for_type(ctx, e->type);
            }
        } else {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, m->id);
        }
        break;
    }
    case WASMICC_CEXPR_CAST:
        lower_expr(ctx, e->as.cast.expr);
        emit_cast(ctx, e->as.cast.expr->type, e->as.cast.target_type);
        break;
    case WASMICC_CEXPR_UNARY:
        switch (e->as.unary.op) {
        case WASMICC_CUNOP_POS:
            lower_expr(ctx, e->as.unary.operand);
            break;
        case WASMICC_CUNOP_NEG:
            if (type_to_ir(e->type) == WASMICC_IR_I64) {
                wasmicc_ir_emit_i64(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I64, 0);
                lower_expr(ctx, e->as.unary.operand);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_SUB);
            } else {
                wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 0);
                lower_expr(ctx, e->as.unary.operand);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_SUB);
            }
            break;
        case WASMICC_CUNOP_NOT:
            lower_expr(ctx, e->as.unary.operand);
            if (type_to_ir(e->as.unary.operand->type) == WASMICC_IR_I64) {
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_EQZ);
            } else {
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQZ);
            }
            break;
        case WASMICC_CUNOP_BITNOT:
            lower_expr(ctx, e->as.unary.operand);
            if (type_to_ir(e->type) == WASMICC_IR_I64) {
                wasmicc_ir_emit_i64(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I64, -1);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_XOR);
            } else {
                wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, -1);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_XOR);
            }
            break;
        case WASMICC_CUNOP_ADDR:
            lower_lvalue(ctx, e->as.unary.operand);
            break;
        case WASMICC_CUNOP_DEREF:
            lower_expr(ctx, e->as.unary.operand);
            emit_load_for_type(ctx, e->type);
            break;
        case WASMICC_CUNOP_PRE_INC:
        case WASMICC_CUNOP_PRE_DEC:
        case WASMICC_CUNOP_POST_INC:
        case WASMICC_CUNOP_POST_DEC: {
            const wasmicc_c_expr *opnd = e->as.unary.operand;
            int is_inc = (e->as.unary.op == WASMICC_CUNOP_PRE_INC || e->as.unary.op == WASMICC_CUNOP_POST_INC);
            int is_pre = (e->as.unary.op == WASMICC_CUNOP_PRE_INC || e->as.unary.op == WASMICC_CUNOP_PRE_DEC);
            int32_t step = (e->type != NULL && e->type->kind == WASMICC_CTYPE_PTR && e->type->pointee != NULL && e->type->pointee->size > 0u)
                ? (int32_t)e->type->pointee->size : 1;
            if (opnd->kind == WASMICC_CEXPR_IDENT) {
                wasmicc_c_sym_map *m = find_sym_map(ctx, opnd->as.ident.sym);
                if (m != NULL && !m->is_frame && opnd->as.ident.sym->kind != WASMICC_CSYM_GLOBAL) {
                    if (!is_pre) {
                        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, m->id);
                    }
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, m->id);
                    wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, step);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_inc ? WASMICC_OP_I32_ADD : WASMICC_OP_I32_SUB);
                    if (is_pre) {
                        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_TEE, m->id);
                    } else {
                        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, m->id);
                    }
                    break;
                }
            }
            {
                uint32_t addr_tmp = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
                uint32_t val_tmp = wasmicc_ir_func_add_local(ctx->cur_fn, type_to_ir(e->type));
                lower_lvalue(ctx, opnd);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_TEE, addr_tmp);
                emit_load_for_type(ctx, e->type);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, val_tmp);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, addr_tmp);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, val_tmp);
                wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, step);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_inc ? WASMICC_OP_I32_ADD : WASMICC_OP_I32_SUB);
                emit_store_for_type(ctx, e->type);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, val_tmp);
                if (is_pre) {
                    wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, step);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_inc ? WASMICC_OP_I32_ADD : WASMICC_OP_I32_SUB);
                }
            }
            break;
        }
        }
        break;
    case WASMICC_CEXPR_INDEX:
        lower_lvalue(ctx, e);
        if (e->type == NULL || e->type->kind != WASMICC_CTYPE_ARRAY) {
            emit_load_for_type(ctx, e->type);
        }
        break;
    case WASMICC_CEXPR_MEMBER:
        lower_lvalue(ctx, e);
        if (e->as.member.field == NULL || e->as.member.field->type == NULL ||
            e->as.member.field->type->kind != WASMICC_CTYPE_ARRAY) {
            emit_load_for_type(ctx, e->type);
        }
        break;
    case WASMICC_CEXPR_CALL: {
        size_t i;
        const wasmicc_c_type *fty = e->as.call.callee->type;
        if (fty != NULL && fty->kind == WASMICC_CTYPE_PTR) {
            fty = fty->pointee;
        }
        for (i = 0u; i < e->as.call.arg_count; ++i) {
            lower_expr(ctx, e->as.call.args[i]);
            if (fty != NULL && fty->kind == WASMICC_CTYPE_FUNC && i < fty->param_count) {
                emit_cast(ctx, e->as.call.args[i]->type, fty->params[i]);
            }
        }
        if (e->as.call.callee->kind == WASMICC_CEXPR_IDENT) {
            wasmicc_c_sym_map *m = find_sym_map(ctx, e->as.call.callee->as.ident.sym);
            if (m != NULL) {
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_CALL, m->id);
            }
        }
        break;
    }
    case WASMICC_CEXPR_TERNARY: {
        wasmicc_ir_vtype vt = type_to_ir(e->type);
        lower_expr(ctx, e->as.ternary.cond);
        emit_to_cond_i32(ctx, e->as.ternary.cond->type);
        wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_IF, vt);
        ctx->block_depth++;
        lower_expr(ctx, e->as.ternary.then_expr);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_ELSE);
        lower_expr(ctx, e->as.ternary.else_expr);
        ctx->block_depth--;
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
        break;
    }
    case WASMICC_CEXPR_BINARY: {
        wasmicc_c_binop op = e->as.binary.op;
        const wasmicc_c_expr *lhs = e->as.binary.lhs;
        const wasmicc_c_expr *rhs = e->as.binary.rhs;

        if (op == WASMICC_CBIN_COMMA) {
            lower_expr(ctx, lhs);
            if (type_to_ir(lhs->type) != WASMICC_IR_VOID) {
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_DROP);
            }
            lower_expr(ctx, rhs);
            break;
        }
        if (op == WASMICC_CBIN_LOGAND) {
            lower_expr(ctx, lhs);
            emit_to_cond_i32(ctx, lhs->type);
            wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_IF, WASMICC_IR_I32);
            ctx->block_depth++;
            lower_expr(ctx, rhs);
            emit_bool_norm(ctx, rhs->type);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_ELSE);
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 0);
            ctx->block_depth--;
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
            break;
        }
        if (op == WASMICC_CBIN_LOGOR) {
            lower_expr(ctx, lhs);
            emit_to_cond_i32(ctx, lhs->type);
            wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_IF, WASMICC_IR_I32);
            ctx->block_depth++;
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 1);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_ELSE);
            lower_expr(ctx, rhs);
            emit_bool_norm(ctx, rhs->type);
            ctx->block_depth--;
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
            break;
        }

        if (op >= WASMICC_CBIN_ASSIGN && op <= WASMICC_CBIN_MOD_ASSIGN) {
            int is_compound = (op != WASMICC_CBIN_ASSIGN);
            wasmicc_ir_op_kind cop = WASMICC_OP_I32_ADD;
            if (op == WASMICC_CBIN_SUB_ASSIGN) cop = WASMICC_OP_I32_SUB;
            else if (op == WASMICC_CBIN_MUL_ASSIGN) cop = WASMICC_OP_I32_MUL;
            else if (op == WASMICC_CBIN_DIV_ASSIGN) cop = WASMICC_OP_I32_DIV_S;
            else if (op == WASMICC_CBIN_MOD_ASSIGN) cop = WASMICC_OP_I32_REM_S;

            if (lhs->kind == WASMICC_CEXPR_IDENT) {
                wasmicc_c_sym_map *m = find_sym_map(ctx, lhs->as.ident.sym);
                if (m != NULL && !m->is_frame && lhs->as.ident.sym->kind != WASMICC_CSYM_GLOBAL) {
                    if (is_compound) {
                        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, m->id);
                        lower_expr(ctx, rhs);
                        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, cop);
                    } else {
                        lower_expr(ctx, rhs);
                        emit_cast(ctx, rhs->type, lhs->type);
                    }
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_TEE, m->id);
                    break;
                }
            }
            {
                uint32_t addr_tmp = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
                uint32_t val_tmp = wasmicc_ir_func_add_local(ctx->cur_fn, type_to_ir(lhs->type));
                lower_lvalue(ctx, lhs);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_TEE, addr_tmp);
                if (is_compound) {
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, addr_tmp);
                    emit_load_for_type(ctx, lhs->type);
                    lower_expr(ctx, rhs);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, cop);
                } else {
                    lower_expr(ctx, rhs);
                    emit_cast(ctx, rhs->type, lhs->type);
                }
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_TEE, val_tmp);
                emit_store_for_type(ctx, lhs->type);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, val_tmp);
            }
            break;
        }

        /* Pointer arithmetic scaling */
        if (lhs->type != NULL && lhs->type->kind == WASMICC_CTYPE_PTR &&
            (op == WASMICC_CBIN_ADD || op == WASMICC_CBIN_SUB) &&
            (rhs->type == NULL || rhs->type->kind != WASMICC_CTYPE_PTR)) {
            uint32_t esize = (lhs->type->pointee != NULL && lhs->type->pointee->size > 0u)
                ? lhs->type->pointee->size : 1u;
            lower_expr(ctx, lhs);
            lower_expr(ctx, rhs);
            if (esize != 1u) {
                wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)esize);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_MUL);
            }
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, op == WASMICC_CBIN_ADD ? WASMICC_OP_I32_ADD : WASMICC_OP_I32_SUB);
            break;
        }

        {
            int is_i64 = (type_to_ir(lhs->type) == WASMICC_IR_I64 || type_to_ir(rhs->type) == WASMICC_IR_I64);
            int is_signed = wasmicc_c_type_is_signed(lhs->type) && wasmicc_c_type_is_signed(rhs->type);
            lower_expr(ctx, lhs);
            if (is_i64 && type_to_ir(lhs->type) == WASMICC_IR_I32) {
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn,
                    wasmicc_c_type_is_signed(lhs->type) ? WASMICC_OP_I64_EXTEND_I32_S : WASMICC_OP_I64_EXTEND_I32_U);
            }
            lower_expr(ctx, rhs);
            if (is_i64 && type_to_ir(rhs->type) == WASMICC_IR_I32) {
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn,
                    wasmicc_c_type_is_signed(rhs->type) ? WASMICC_OP_I64_EXTEND_I32_S : WASMICC_OP_I64_EXTEND_I32_U);
            }

            if (is_i64) {
                switch (op) {
                case WASMICC_CBIN_ADD:    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_ADD); break;
                case WASMICC_CBIN_SUB:    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_SUB); break;
                case WASMICC_CBIN_MUL:    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_MUL); break;
                case WASMICC_CBIN_DIV:    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_signed ? WASMICC_OP_I64_DIV_S : WASMICC_OP_I64_DIV_U); break;
                case WASMICC_CBIN_MOD:    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_signed ? WASMICC_OP_I64_REM_S : WASMICC_OP_I64_REM_U); break;
                case WASMICC_CBIN_SHL:    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_SHL); break;
                case WASMICC_CBIN_SHR:    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_signed ? WASMICC_OP_I64_SHR_S : WASMICC_OP_I64_SHR_U); break;
                case WASMICC_CBIN_BITAND: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_AND); break;
                case WASMICC_CBIN_BITOR:  wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_OR); break;
                case WASMICC_CBIN_BITXOR: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_XOR); break;
                case WASMICC_CBIN_EQ:     wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_EQ); break;
                case WASMICC_CBIN_NE:     wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_NE); break;
                case WASMICC_CBIN_LT:     wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_signed ? WASMICC_OP_I64_LT_S : WASMICC_OP_I64_LT_U); break;
                case WASMICC_CBIN_LE:     wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_signed ? WASMICC_OP_I64_LE_S : WASMICC_OP_I64_LE_U); break;
                case WASMICC_CBIN_GT:     wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_signed ? WASMICC_OP_I64_GT_S : WASMICC_OP_I64_GT_U); break;
                case WASMICC_CBIN_GE:     wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_signed ? WASMICC_OP_I64_GE_S : WASMICC_OP_I64_GE_U); break;
                default: break;
                }
            } else {
                switch (op) {
                case WASMICC_CBIN_ADD:    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_ADD); break;
                case WASMICC_CBIN_SUB:    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_SUB); break;
                case WASMICC_CBIN_MUL:    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_MUL); break;
                case WASMICC_CBIN_DIV:    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_signed ? WASMICC_OP_I32_DIV_S : WASMICC_OP_I32_DIV_U); break;
                case WASMICC_CBIN_MOD:    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_signed ? WASMICC_OP_I32_REM_S : WASMICC_OP_I32_REM_U); break;
                case WASMICC_CBIN_SHL:    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_SHL); break;
                case WASMICC_CBIN_SHR:    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_signed ? WASMICC_OP_I32_SHR_S : WASMICC_OP_I32_SHR_U); break;
                case WASMICC_CBIN_BITAND: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_AND); break;
                case WASMICC_CBIN_BITOR:  wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_OR); break;
                case WASMICC_CBIN_BITXOR: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_XOR); break;
                case WASMICC_CBIN_EQ:     wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQ); break;
                case WASMICC_CBIN_NE:     wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_NE); break;
                case WASMICC_CBIN_LT:     wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_signed ? WASMICC_OP_I32_LT_S : WASMICC_OP_I32_LT_U); break;
                case WASMICC_CBIN_LE:     wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_signed ? WASMICC_OP_I32_LE_S : WASMICC_OP_I32_LE_U); break;
                case WASMICC_CBIN_GT:     wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_signed ? WASMICC_OP_I32_GT_S : WASMICC_OP_I32_GT_U); break;
                case WASMICC_CBIN_GE:     wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_signed ? WASMICC_OP_I32_GE_S : WASMICC_OP_I32_GE_U); break;
                default: break;
                }
            }
        }
        break;
    }
    }
}

static void lower_stmt(wasmicc_c_lower_ctx *ctx, const wasmicc_c_stmt *s)
{
    if (s == NULL) {
        return;
    }
    switch (s->kind) {
    case WASMICC_CSTMT_EMPTY:
        break;
    case WASMICC_CSTMT_EXPR:
        if (s->as.expr_stmt.expr != NULL) {
            lower_expr(ctx, s->as.expr_stmt.expr);
            if (type_to_ir(s->as.expr_stmt.expr->type) != WASMICC_IR_VOID) {
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_DROP);
            }
        }
        break;
    case WASMICC_CSTMT_BLOCK: {
        size_t i;
        for (i = 0u; i < s->as.block.count; ++i) {
            lower_stmt(ctx, s->as.block.stmts[i]);
        }
        break;
    }
    case WASMICC_CSTMT_VAR_DECL: {
        const wasmicc_c_sym *sym = s->as.var_decl.sym;
        if (sym == NULL) break;
        if (sym->addr_taken || (sym->type != NULL && !wasmicc_c_type_is_scalar(sym->type))) {
            uint32_t sz = (sym->type != NULL && sym->type->size > 0u) ? sym->type->size : 4u;
            uint32_t al = (sym->type != NULL && sym->type->align > 0u) ? sym->type->align : 4u;
            uint32_t off = wasmicc_ir_func_alloc_frame(ctx->cur_fn, sz, al);
            add_sym_map(ctx, sym, off, 1);
            if (s->as.var_decl.init != NULL) {
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, off);
                lower_expr(ctx, s->as.var_decl.init);
                emit_cast(ctx, s->as.var_decl.init->type, sym->type);
                emit_store_for_type(ctx, sym->type);
            }
        } else {
            uint32_t lidx = wasmicc_ir_func_add_local(ctx->cur_fn, type_to_ir(sym->type));
            add_sym_map(ctx, sym, lidx, 0);
            if (s->as.var_decl.init != NULL) {
                lower_expr(ctx, s->as.var_decl.init);
                emit_cast(ctx, s->as.var_decl.init->type, sym->type);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, lidx);
            }
        }
        break;
    }
    case WASMICC_CSTMT_IF:
        lower_expr(ctx, s->as.if_stmt.cond);
        emit_to_cond_i32(ctx, s->as.if_stmt.cond->type);
        wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_IF, WASMICC_IR_VOID);
        ctx->block_depth++;
        lower_stmt(ctx, s->as.if_stmt.then_branch);
        if (s->as.if_stmt.else_branch != NULL) {
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_ELSE);
            lower_stmt(ctx, s->as.if_stmt.else_branch);
        }
        ctx->block_depth--;
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
        break;
    case WASMICC_CSTMT_WHILE: {
        uint32_t break_d, cont_d;
        wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_BLOCK, WASMICC_IR_VOID);
        ctx->block_depth++;
        break_d = ctx->block_depth;
        wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_LOOP, WASMICC_IR_VOID);
        ctx->block_depth++;
        cont_d = ctx->block_depth;

        lower_expr(ctx, s->as.while_stmt.cond);
        emit_to_cond_i32(ctx, s->as.while_stmt.cond->type);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQZ);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BR_IF, 1u);

        ctx->loop_stack[ctx->loop_depth].break_depth = break_d;
        ctx->loop_stack[ctx->loop_depth].cont_depth = cont_d;
        ctx->loop_depth++;
        lower_stmt(ctx, s->as.while_stmt.body);
        ctx->loop_depth--;

        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BR, 0u);
        ctx->block_depth--;
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
        ctx->block_depth--;
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
        break;
    }
    case WASMICC_CSTMT_DO_WHILE: {
        uint32_t break_d, cont_d;
        wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_BLOCK, WASMICC_IR_VOID);
        ctx->block_depth++;
        break_d = ctx->block_depth;
        wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_LOOP, WASMICC_IR_VOID);
        ctx->block_depth++;
        wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_BLOCK, WASMICC_IR_VOID);
        ctx->block_depth++;
        cont_d = ctx->block_depth;

        ctx->loop_stack[ctx->loop_depth].break_depth = break_d;
        ctx->loop_stack[ctx->loop_depth].cont_depth = cont_d;
        ctx->loop_depth++;
        lower_stmt(ctx, s->as.while_stmt.body);
        ctx->loop_depth--;

        ctx->block_depth--;
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);

        lower_expr(ctx, s->as.while_stmt.cond);
        emit_to_cond_i32(ctx, s->as.while_stmt.cond->type);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BR_IF, 0u);

        ctx->block_depth--;
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
        ctx->block_depth--;
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
        break;
    }
    case WASMICC_CSTMT_FOR: {
        uint32_t break_d, cont_d;
        if (s->as.for_stmt.init != NULL) {
            lower_stmt(ctx, s->as.for_stmt.init);
        }
        wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_BLOCK, WASMICC_IR_VOID);
        ctx->block_depth++;
        break_d = ctx->block_depth;
        wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_LOOP, WASMICC_IR_VOID);
        ctx->block_depth++;

        if (s->as.for_stmt.cond != NULL) {
            lower_expr(ctx, s->as.for_stmt.cond);
            emit_to_cond_i32(ctx, s->as.for_stmt.cond->type);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQZ);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BR_IF, 1u);
        }

        wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_BLOCK, WASMICC_IR_VOID);
        ctx->block_depth++;
        cont_d = ctx->block_depth;

        ctx->loop_stack[ctx->loop_depth].break_depth = break_d;
        ctx->loop_stack[ctx->loop_depth].cont_depth = cont_d;
        ctx->loop_depth++;
        lower_stmt(ctx, s->as.for_stmt.body);
        ctx->loop_depth--;

        ctx->block_depth--;
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);

        if (s->as.for_stmt.step != NULL) {
            lower_expr(ctx, s->as.for_stmt.step);
            if (type_to_ir(s->as.for_stmt.step->type) != WASMICC_IR_VOID) {
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_DROP);
            }
        }
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BR, 0u);

        ctx->block_depth--;
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
        ctx->block_depth--;
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
        break;
    }
    case WASMICC_CSTMT_BREAK:
        if (ctx->loop_depth > 0u) {
            uint32_t target = ctx->loop_stack[ctx->loop_depth - 1u].break_depth;
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BR, ctx->block_depth - target);
        }
        break;
    case WASMICC_CSTMT_CONTINUE:
        if (ctx->loop_depth > 0u) {
            uint32_t target = ctx->loop_stack[ctx->loop_depth - 1u].cont_depth;
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BR, ctx->block_depth - target);
        }
        break;
    case WASMICC_CSTMT_RETURN:
        if (s->as.ret_stmt.expr != NULL) {
            lower_expr(ctx, s->as.ret_stmt.expr);
        }
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_RETURN);
        break;
    }
}

int wasmicc_c_lower(
    wasmicc_arena *arena,
    wasmicc_diag_list *diags,
    const wasmicc_c_tu *tu,
    wasmicc_ir_module *out_mod
)
{
    wasmicc_c_lower_ctx ctx;
    size_t i;

    if (arena == NULL || tu == NULL || out_mod == NULL) {
        return 0;
    }
    memset(&ctx, 0, sizeof(ctx));
    ctx.arena = arena;
    ctx.diags = diags;
    ctx.mod = out_mod;
    wasmicc_ir_module_init(out_mod, arena);

    /* Pass 1: register globals and functions/imports. */
    for (i = 0u; i < tu->decl_count; ++i) {
        const wasmicc_c_decl *d = tu->decls[i];
        if (d->kind == WASMICC_CDECL_GLOBAL_VAR && d->sym != NULL) {
            uint32_t sz = (d->sym->type != NULL && d->sym->type->size > 0u) ? d->sym->type->size : 4u;
            uint32_t al = (d->sym->type != NULL && d->sym->type->align > 0u) ? d->sym->type->align : 4u;
            uint8_t zero[64];
            uint32_t addr;
            memset(zero, 0, sizeof(zero));
            if (sz <= sizeof(zero)) {
                if (d->init != NULL && d->init->kind == WASMICC_CEXPR_INT_LIT) {
                    int64_t v = d->init->as.int_lit.val;
                    memcpy(zero, &v, sz <= 8u ? sz : 8u);
                }
                addr = wasmicc_ir_add_data(out_mod, zero, sz, al);
            } else {
                uint8_t *buf = (uint8_t *)wasmicc_arena_calloc(arena, sz, 1u);
                addr = wasmicc_ir_add_data(out_mod, buf, sz, al);
            }
            add_sym_map(&ctx, d->sym, addr, 0);
        } else if (d->kind == WASMICC_CDECL_FUNC && d->sym != NULL) {
            const wasmicc_c_type *fty = d->sym->type;
            wasmicc_ir_vtype *ptypes = NULL;
            size_t pcount = fty != NULL ? fty->param_count : 0u;
            wasmicc_ir_vtype rtype = fty != NULL ? type_to_ir(fty->ret) : WASMICC_IR_VOID;
            size_t p;
            wasmicc_ir_func *fn;

            if (pcount > 0u) {
                ptypes = (wasmicc_ir_vtype *)wasmicc_arena_alloc(
                    arena, pcount * sizeof(wasmicc_ir_vtype));
                for (p = 0u; p < pcount; ++p) {
                    ptypes[p] = type_to_ir(fty->params[p]);
                }
            }

            if (d->body == NULL && d->import_module != NULL && d->import_name != NULL) {
                fn = wasmicc_ir_add_import(
                    out_mod, d->sym->name, d->import_module, d->import_name, ptypes, pcount, rtype);
            } else {
                const char *exp = d->export_name;
                if (exp == NULL && !d->sym->is_static && strcmp(d->sym->name, "main") == 0) {
                    exp = "main";
                }
                fn = wasmicc_ir_add_func(out_mod, d->sym->name, exp, ptypes, pcount, rtype);
            }
            if (fn != NULL) {
                add_sym_map(&ctx, d->sym, fn->index, 0);
            }
        }
    }

    /* Pass 2: lower function bodies. */
    for (i = 0u; i < tu->decl_count; ++i) {
        const wasmicc_c_decl *d = tu->decls[i];
        if (d->kind == WASMICC_CDECL_FUNC && d->body != NULL && d->sym != NULL) {
            wasmicc_c_sym_map *fmap = find_sym_map(&ctx, d->sym);
            size_t p;
            if (fmap == NULL) continue;
            ctx.cur_fn = out_mod->funcs[fmap->id];
            ctx.block_depth = 0u;
            ctx.loop_depth = 0u;

            for (p = 0u; p < d->param_count; ++p) {
                const wasmicc_c_sym *psym = d->params[p];
                if (psym == NULL) continue;
                if (psym->addr_taken) {
                    uint32_t sz = (psym->type != NULL && psym->type->size > 0u) ? psym->type->size : 4u;
                    uint32_t al = (psym->type != NULL && psym->type->align > 0u) ? psym->type->align : 4u;
                    uint32_t off = wasmicc_ir_func_alloc_frame(ctx.cur_fn, sz, al);
                    add_sym_map(&ctx, psym, off, 1);
                    wasmicc_ir_emit_u32(out_mod, ctx.cur_fn, WASMICC_OP_FRAME_ADDR, off);
                    wasmicc_ir_emit_u32(out_mod, ctx.cur_fn, WASMICC_OP_LOCAL_GET, (uint32_t)p);
                    emit_store_for_type(&ctx, psym->type);
                } else {
                    add_sym_map(&ctx, psym, (uint32_t)p, 0);
                }
            }

            lower_stmt(&ctx, d->body);
        }
    }

    return diags == NULL || wasmicc_diag_error_count(diags) == 0u;
}
