#include "c_lower.h"

#include <string.h>

typedef struct wasmicc_c_sym_map {
    const wasmicc_c_sym *sym;
    uint32_t id; /* func index, data addr, local idx, or frame offset */
    int is_frame;
    int is_static_data;
    int is_vla;
    uint32_t vla_size_local;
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
    uint32_t break_stack[64];
    size_t break_depth;
    uint32_t cur_va_param;
    int cur_sret_active;
    const wasmicc_c_type *cur_ret_type;
    int debug_info;
    int trap_signed_overflow;
} wasmicc_c_lower_ctx;

static const char *c_type_name(const wasmicc_c_type *ty)
{
    if (ty == NULL) return "int";
    switch (ty->kind) {
    case WASMICC_CTYPE_VOID:   return "void";
    case WASMICC_CTYPE_BOOL:   return "bool";
    case WASMICC_CTYPE_CHAR:   return "char";
    case WASMICC_CTYPE_UCHAR:  return "uchar";
    case WASMICC_CTYPE_SHORT:  return "short";
    case WASMICC_CTYPE_USHORT: return "ushort";
    case WASMICC_CTYPE_INT:    return "int";
    case WASMICC_CTYPE_UINT:   return "uint";
    case WASMICC_CTYPE_LONG:   return "long";
    case WASMICC_CTYPE_ULONG:  return "ulong";
    case WASMICC_CTYPE_LLONG:  return "llong";
    case WASMICC_CTYPE_ULLONG: return "ullong";
    case WASMICC_CTYPE_FLOAT:  return "float";
    case WASMICC_CTYPE_DOUBLE: return "double";
    case WASMICC_CTYPE_PTR:    return "ptr";
    case WASMICC_CTYPE_ARRAY:  return "array";
    case WASMICC_CTYPE_STRUCT: return "struct";
    case WASMICC_CTYPE_UNION:  return "union";
    case WASMICC_CTYPE_FUNC:   return "func";
    case WASMICC_CTYPE_V128:   return "v128";
    default:                   return "unknown";
    }
}

static int is_promoted_signed(const wasmicc_c_type *ty)
{
    if (ty == NULL) return 1;
    if (ty->kind >= WASMICC_CTYPE_BOOL && ty->kind <= WASMICC_CTYPE_USHORT) return 1;
    return wasmicc_c_type_is_signed(ty);
}

/* Traps on null/guard-zone dereference (addr < 16) and detectable use-after-return (49152 <= addr < SP). */
static void emit_ptr_check(wasmicc_c_lower_ctx *ctx)
{
    uint32_t tmp;
    if (!ctx->debug_info) {
        return;
    }
    tmp = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_TEE, tmp);
    wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 16);
    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_LT_U);
    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, tmp);
    wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 49152);
    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_GE_U);
    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, tmp);
    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_SP_GET);
    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_LT_U);
    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_AND);
    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_OR);
    wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_IF, WASMICC_IR_VOID);
    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_UNREACHABLE);
    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, tmp);
}

static void lower_expr(wasmicc_c_lower_ctx *ctx, const wasmicc_c_expr *e);

static void emit_simd_ptr_check(
    wasmicc_c_lower_ctx *ctx,
    const wasmicc_c_expr *ptr_expr,
    uint32_t access_bytes
)
{
    const wasmicc_c_expr *arr_expr = NULL;
    if (!ctx->debug_info) {
        return;
    }
    emit_ptr_check(ctx);
    if (ptr_expr == NULL) {
        return;
    }
    if (ptr_expr->kind == WASMICC_CEXPR_CAST) {
        ptr_expr = ptr_expr->as.cast.expr;
    }
    if (ptr_expr->kind == WASMICC_CEXPR_IDENT &&
        ptr_expr->as.ident.sym != NULL &&
        ptr_expr->as.ident.sym->type != NULL &&
        ptr_expr->as.ident.sym->type->kind == WASMICC_CTYPE_ARRAY) {
        if (access_bytes > ptr_expr->as.ident.sym->type->size) {
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_UNREACHABLE);
        }
        return;
    }
    if (ptr_expr->kind == WASMICC_CEXPR_BINARY && ptr_expr->as.binary.op == WASMICC_CBIN_ADD &&
        ptr_expr->as.binary.lhs != NULL &&
        ptr_expr->as.binary.lhs->kind == WASMICC_CEXPR_IDENT &&
        ptr_expr->as.binary.lhs->as.ident.sym != NULL &&
        ptr_expr->as.binary.lhs->as.ident.sym->type != NULL &&
        ptr_expr->as.binary.lhs->as.ident.sym->type->kind == WASMICC_CTYPE_ARRAY) {
        arr_expr = ptr_expr->as.binary.lhs;
    } else if (ptr_expr->kind == WASMICC_CEXPR_UNARY && ptr_expr->as.unary.op == WASMICC_CUNOP_ADDR &&
               ptr_expr->as.unary.operand != NULL &&
               ptr_expr->as.unary.operand->kind == WASMICC_CEXPR_INDEX &&
               ptr_expr->as.unary.operand->as.index_op.base != NULL &&
               ptr_expr->as.unary.operand->as.index_op.base->kind == WASMICC_CEXPR_IDENT &&
               ptr_expr->as.unary.operand->as.index_op.base->as.ident.sym != NULL &&
               ptr_expr->as.unary.operand->as.index_op.base->as.ident.sym->type != NULL &&
               ptr_expr->as.unary.operand->as.index_op.base->as.ident.sym->type->kind == WASMICC_CTYPE_ARRAY) {
        arr_expr = ptr_expr->as.unary.operand->as.index_op.base;
    }
    if (arr_expr != NULL) {
        uint32_t arr_bytes = arr_expr->as.ident.sym->type->size;
        uint32_t tmp = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_TEE, tmp);
        lower_expr(ctx, arr_expr);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_SUB);
        wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)access_bytes);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_ADD);
        wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)arr_bytes);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_GT_U);
        wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_IF, WASMICC_IR_VOID);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_UNREACHABLE);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, tmp);
    }
}

static int is_aggregate_type(const wasmicc_c_type *ty)
{
    return ty != NULL && (ty->kind == WASMICC_CTYPE_STRUCT || ty->kind == WASMICC_CTYPE_UNION);
}

/** Element type of an index expression, taken from its (decayed) base pointer. */
static const wasmicc_c_type *index_elem_type(const wasmicc_c_expr *e)
{
    const wasmicc_c_expr *b = e->as.index_op.base;
    if (b != NULL && b->type != NULL && b->type->kind == WASMICC_CTYPE_PTR && b->type->pointee != NULL) {
        return b->type->pointee;
    }
    return e->type;
}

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
    case WASMICC_CTYPE_V128:   return WASMICC_IR_V128;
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
        existing->is_static_data = 0;
        existing->is_vla = 0;
        existing->vla_size_local = 0u;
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
        m->is_static_data = 0;
        m->is_vla = 0;
        m->vla_size_local = 0u;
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
    case WASMICC_CTYPE_FLOAT:  wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_F32); break;
    case WASMICC_CTYPE_DOUBLE: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_F64); break;
    case WASMICC_CTYPE_V128:   wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_SIMD_MEM, 0x00u | (4u << 16u)); break;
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
    case WASMICC_CTYPE_FLOAT:  wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_STORE_F32); break;
    case WASMICC_CTYPE_DOUBLE: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_STORE_F64); break;
    case WASMICC_CTYPE_V128:   wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_SIMD_MEM, 0x0bu | (4u << 16u)); break;
    default:                   wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_STORE_I32); break;
    }
}

static void emit_bool_norm(wasmicc_c_lower_ctx *ctx, const wasmicc_c_type *ty)
{
    wasmicc_ir_vtype vt = type_to_ir(ty);
    if (vt == WASMICC_IR_I64) {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_EQZ);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQZ);
    } else if (vt == WASMICC_IR_F32) {
        wasmicc_ir_emit_f32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_F32, 0.0f);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F32_NE);
    } else if (vt == WASMICC_IR_F64) {
        wasmicc_ir_emit_f64(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_F64, 0.0);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F64_NE);
    } else {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQZ);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQZ);
    }
}

static void emit_to_cond_i32(wasmicc_c_lower_ctx *ctx, const wasmicc_c_type *ty)
{
    wasmicc_ir_vtype vt = type_to_ir(ty);
    if (vt == WASMICC_IR_I64) {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_EQZ);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQZ);
    } else if (vt == WASMICC_IR_F32) {
        wasmicc_ir_emit_f32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_F32, 0.0f);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F32_NE);
    } else if (vt == WASMICC_IR_F64) {
        wasmicc_ir_emit_f64(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_F64, 0.0);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F64_NE);
    }
}

/** Truncates an i32 value to a char or short target type. */
static void emit_narrow_int(wasmicc_c_lower_ctx *ctx, const wasmicc_c_type *to)
{
    if (to == NULL) return;
    if (to->kind == WASMICC_CTYPE_CHAR) {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EXTEND8_S);
    } else if (to->kind == WASMICC_CTYPE_SHORT) {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EXTEND16_S);
    } else if (to->kind == WASMICC_CTYPE_UCHAR) {
        wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 0xff);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_AND);
    } else if (to->kind == WASMICC_CTYPE_USHORT) {
        wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 0xffff);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_AND);
    }
}

static void emit_cast(wasmicc_c_lower_ctx *ctx, const wasmicc_c_type *from, const wasmicc_c_type *to);
static void lower_expr(wasmicc_c_lower_ctx *ctx, const wasmicc_c_expr *e);

/**
 * Finishes a compound assignment: the current lhs value (of type lt) is on the stack.
 * Computes lhs op rhs in the common type and converts the result back to lt.
 */
static void emit_compound_arith(wasmicc_c_lower_ctx *ctx, wasmicc_c_binop op,
                                const wasmicc_c_type *lt, const wasmicc_c_expr *rhs)
{
    int is_shift = (op == WASMICC_CBIN_SHL_ASSIGN || op == WASMICC_CBIN_SHR_ASSIGN);
    const wasmicc_c_type *ct = is_shift ? wasmicc_c_type_promote(lt) : wasmicc_c_type_usual_arith(lt, rhs->type);
    wasmicc_ir_vtype vt = type_to_ir(ct);
    int sg = wasmicc_c_type_is_signed(ct);
    wasmicc_ir_op_kind o = WASMICC_OP_I32_ADD;
    int have = 1;
    emit_cast(ctx, lt, ct);
    lower_expr(ctx, rhs);
    if (is_shift) {
        wasmicc_ir_vtype rv = type_to_ir(rhs->type);
        if (vt == WASMICC_IR_I64 && rv == WASMICC_IR_I32) wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_EXTEND_I32_U);
        else if (vt == WASMICC_IR_I32 && rv == WASMICC_IR_I64) wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_WRAP_I64);
    } else {
        emit_cast(ctx, rhs->type, ct);
    }
    if (vt == WASMICC_IR_F64 || vt == WASMICC_IR_F32) {
        int d = (vt == WASMICC_IR_F64);
        switch (op) {
        case WASMICC_CBIN_ADD_ASSIGN: o = d ? WASMICC_OP_F64_ADD : WASMICC_OP_F32_ADD; break;
        case WASMICC_CBIN_SUB_ASSIGN: o = d ? WASMICC_OP_F64_SUB : WASMICC_OP_F32_SUB; break;
        case WASMICC_CBIN_MUL_ASSIGN: o = d ? WASMICC_OP_F64_MUL : WASMICC_OP_F32_MUL; break;
        case WASMICC_CBIN_DIV_ASSIGN: o = d ? WASMICC_OP_F64_DIV : WASMICC_OP_F32_DIV; break;
        default: have = 0; break;
        }
    } else if (vt == WASMICC_IR_I64) {
        switch (op) {
        case WASMICC_CBIN_ADD_ASSIGN: o = WASMICC_OP_I64_ADD; break;
        case WASMICC_CBIN_SUB_ASSIGN: o = WASMICC_OP_I64_SUB; break;
        case WASMICC_CBIN_MUL_ASSIGN: o = WASMICC_OP_I64_MUL; break;
        case WASMICC_CBIN_DIV_ASSIGN: o = sg ? WASMICC_OP_I64_DIV_S : WASMICC_OP_I64_DIV_U; break;
        case WASMICC_CBIN_MOD_ASSIGN: o = sg ? WASMICC_OP_I64_REM_S : WASMICC_OP_I64_REM_U; break;
        case WASMICC_CBIN_SHL_ASSIGN: o = WASMICC_OP_I64_SHL; break;
        case WASMICC_CBIN_SHR_ASSIGN: o = sg ? WASMICC_OP_I64_SHR_S : WASMICC_OP_I64_SHR_U; break;
        case WASMICC_CBIN_AND_ASSIGN: o = WASMICC_OP_I64_AND; break;
        case WASMICC_CBIN_XOR_ASSIGN: o = WASMICC_OP_I64_XOR; break;
        case WASMICC_CBIN_OR_ASSIGN:  o = WASMICC_OP_I64_OR; break;
        default: have = 0; break;
        }
    } else {
        switch (op) {
        case WASMICC_CBIN_ADD_ASSIGN: o = WASMICC_OP_I32_ADD; break;
        case WASMICC_CBIN_SUB_ASSIGN: o = WASMICC_OP_I32_SUB; break;
        case WASMICC_CBIN_MUL_ASSIGN: o = WASMICC_OP_I32_MUL; break;
        case WASMICC_CBIN_DIV_ASSIGN: o = sg ? WASMICC_OP_I32_DIV_S : WASMICC_OP_I32_DIV_U; break;
        case WASMICC_CBIN_MOD_ASSIGN: o = sg ? WASMICC_OP_I32_REM_S : WASMICC_OP_I32_REM_U; break;
        case WASMICC_CBIN_SHL_ASSIGN: o = WASMICC_OP_I32_SHL; break;
        case WASMICC_CBIN_SHR_ASSIGN: o = sg ? WASMICC_OP_I32_SHR_S : WASMICC_OP_I32_SHR_U; break;
        case WASMICC_CBIN_AND_ASSIGN: o = WASMICC_OP_I32_AND; break;
        case WASMICC_CBIN_XOR_ASSIGN: o = WASMICC_OP_I32_XOR; break;
        case WASMICC_CBIN_OR_ASSIGN:  o = WASMICC_OP_I32_OR; break;
        default: have = 0; break;
        }
    }
    if (have) wasmicc_ir_emit(ctx->mod, ctx->cur_fn, o);
    emit_cast(ctx, ct, lt);
}

static void emit_cast(wasmicc_c_lower_ctx *ctx, const wasmicc_c_type *from, const wasmicc_c_type *to)
{
    wasmicc_ir_vtype fir = type_to_ir(from);
    wasmicc_ir_vtype tir = type_to_ir(to);
    int is_sig = wasmicc_c_type_is_signed(from);

    if (tir == WASMICC_IR_VOID) {
        if (fir != WASMICC_IR_VOID) {
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_DROP);
        }
        return;
    }
    int to_sig = wasmicc_c_type_is_signed(to);
    if (to != NULL && to->kind == WASMICC_CTYPE_BOOL) {
        /* Any nonzero value converts to 1 (C99 6.3.1.2). */
        if (from != NULL && from->kind == WASMICC_CTYPE_BOOL) return;
        switch (fir) {
        case WASMICC_IR_I64:
            wasmicc_ir_emit_i64(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I64, 0);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_NE);
            break;
        case WASMICC_IR_F32:
            wasmicc_ir_emit_f32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_F32, 0.0f);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F32_NE);
            break;
        case WASMICC_IR_F64:
            wasmicc_ir_emit_f64(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_F64, 0.0);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F64_NE);
            break;
        default:
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 0);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_NE);
            break;
        }
        return;
    }
    if (fir == tir) {
        emit_narrow_int(ctx, to);
        return;
    }
    if (fir == WASMICC_IR_I32 && tir == WASMICC_IR_I64) {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_sig ? WASMICC_OP_I64_EXTEND_I32_S : WASMICC_OP_I64_EXTEND_I32_U);
    } else if (fir == WASMICC_IR_I64 && tir == WASMICC_IR_I32) {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_WRAP_I64);
    } else if (fir == WASMICC_IR_I32 && tir == WASMICC_IR_F32) {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_sig ? WASMICC_OP_F32_CONVERT_I32_S : WASMICC_OP_F32_CONVERT_I32_U);
    } else if (fir == WASMICC_IR_I64 && tir == WASMICC_IR_F32) {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_sig ? WASMICC_OP_F32_CONVERT_I64_S : WASMICC_OP_F32_CONVERT_I64_U);
    } else if (fir == WASMICC_IR_I32 && tir == WASMICC_IR_F64) {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_sig ? WASMICC_OP_F64_CONVERT_I32_S : WASMICC_OP_F64_CONVERT_I32_U);
    } else if (fir == WASMICC_IR_I64 && tir == WASMICC_IR_F64) {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_sig ? WASMICC_OP_F64_CONVERT_I64_S : WASMICC_OP_F64_CONVERT_I64_U);
    } else if (fir == WASMICC_IR_F32 && tir == WASMICC_IR_F64) {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F64_PROMOTE_F32);
    } else if (fir == WASMICC_IR_F64 && tir == WASMICC_IR_F32) {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F32_DEMOTE_F64);
    } else if (fir == WASMICC_IR_F32 && tir == WASMICC_IR_I32) {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, to_sig ? WASMICC_OP_I32_TRUNC_SAT_F32_S : WASMICC_OP_I32_TRUNC_SAT_F32_U);
    } else if (fir == WASMICC_IR_F64 && tir == WASMICC_IR_I32) {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, to_sig ? WASMICC_OP_I32_TRUNC_SAT_F64_S : WASMICC_OP_I32_TRUNC_SAT_F64_U);
    } else if (fir == WASMICC_IR_F32 && tir == WASMICC_IR_I64) {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, to_sig ? WASMICC_OP_I64_TRUNC_SAT_F32_S : WASMICC_OP_I64_TRUNC_SAT_F32_U);
    } else if (fir == WASMICC_IR_F64 && tir == WASMICC_IR_I64) {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, to_sig ? WASMICC_OP_I64_TRUNC_SAT_F64_S : WASMICC_OP_I64_TRUNC_SAT_F64_U);
    }
    if (tir == WASMICC_IR_I32) emit_narrow_int(ctx, to);
}

static void write_global_scalar(
    wasmicc_c_lower_ctx *ctx,
    uint32_t data_id,
    uint8_t *buf,
    uint32_t buf_sz,
    uint32_t offset,
    const wasmicc_c_field *field,
    const wasmicc_c_type *ty,
    const wasmicc_c_expr *val
);

static void emit_bitfield_load(wasmicc_c_lower_ctx *ctx, const wasmicc_c_field *f)
{
    int is_64 = (type_to_ir(f->type) == WASMICC_IR_I64);
    uint32_t w = is_64 ? 64u : 32u;
    uint32_t shl_amt = w - ((uint32_t)f->bit_offset + (uint32_t)f->bit_width);
    uint32_t shr_amt = w - (uint32_t)f->bit_width;
    int is_signed = wasmicc_c_type_is_signed(f->type);

    if (is_64) {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_I64);
        if (shl_amt > 0u) {
            wasmicc_ir_emit_i64(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I64, (int64_t)shl_amt);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_SHL);
        }
        if (shr_amt > 0u) {
            wasmicc_ir_emit_i64(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I64, (int64_t)shr_amt);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_signed ? WASMICC_OP_I64_SHR_S : WASMICC_OP_I64_SHR_U);
        }
    } else {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_I32);
        if (shl_amt > 0u) {
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)shl_amt);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_SHL);
        }
        if (shr_amt > 0u) {
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)shr_amt);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_signed ? WASMICC_OP_I32_SHR_S : WASMICC_OP_I32_SHR_U);
        }
    }
}

static void emit_bitfield_store(
    wasmicc_c_lower_ctx *ctx,
    const wasmicc_c_field *f,
    uint32_t addr_tmp,
    uint32_t val_tmp
)
{
    int is_64 = (type_to_ir(f->type) == WASMICC_IR_I64);
    uint32_t w = is_64 ? 64u : 32u;
    uint64_t val_mask = (f->bit_width >= w) ? ~0ULL : ((1ULL << f->bit_width) - 1ULL);
    uint64_t field_mask = val_mask << f->bit_offset;

    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, addr_tmp);
    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, addr_tmp);
    if (is_64) {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_I64);
        wasmicc_ir_emit_i64(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I64, (int64_t)(~field_mask));
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_AND);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, val_tmp);
        wasmicc_ir_emit_i64(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I64, (int64_t)val_mask);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_AND);
        if (f->bit_offset > 0u) {
            wasmicc_ir_emit_i64(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I64, (int64_t)f->bit_offset);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_SHL);
        }
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_OR);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_STORE_I64);
    } else {
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_I32);
        wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)(uint32_t)(~field_mask));
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_AND);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, val_tmp);
        wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)(uint32_t)val_mask);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_AND);
        if (f->bit_offset > 0u) {
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)f->bit_offset);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_SHL);
        }
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_OR);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_STORE_I32);
    }
}

static void lower_expr(wasmicc_c_lower_ctx *ctx, const wasmicc_c_expr *e);

static void emit_init_into_addr(
    wasmicc_c_lower_ctx *ctx,
    uint32_t addr_tmp,
    const wasmicc_c_type *target_ty,
    const wasmicc_c_expr *init_expr
)
{
    if (init_expr == NULL) {
        return;
    }
    if (init_expr->kind == WASMICC_CEXPR_INIT_LIST) {
        uint32_t total_sz = target_ty != NULL ? target_ty->size : 0u;
        size_t i;
        if (total_sz > 0u) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, addr_tmp);
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 0);
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)total_sz);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_MEMORY_FILL);
        }
        for (i = 0u; i < init_expr->as.init_list.item_count; ++i) {
            const wasmicc_c_init_item *it = &init_expr->as.init_list.items[i];
            if (it->field != NULL && it->field->is_bitfield) {
                uint32_t fa = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
                uint32_t fv = wasmicc_ir_func_add_local(ctx->cur_fn, type_to_ir(it->target_type));
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, addr_tmp);
                if (it->offset != 0u) {
                    wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)it->offset);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_ADD);
                }
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, fa);
                lower_expr(ctx, it->value);
                emit_cast(ctx, it->value->type, it->target_type);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, fv);
                emit_bitfield_store(ctx, it->field, fa, fv);
            } else if (it->value != NULL && it->value->kind == WASMICC_CEXPR_STR_LIT &&
                       it->target_type != NULL && it->target_type->kind == WASMICC_CTYPE_ARRAY) {
                uint32_t csz = (uint32_t)(it->value->as.str_lit.len + 1u);
                if (it->target_type->size > 0u && csz > it->target_type->size) {
                    csz = it->target_type->size;
                }
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, addr_tmp);
                if (it->offset != 0u) {
                    wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)it->offset);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_ADD);
                }
                lower_expr(ctx, it->value);
                wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)csz);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_MEMORY_COPY);
            } else if (is_aggregate_type(it->target_type)) {
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, addr_tmp);
                if (it->offset != 0u) {
                    wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)it->offset);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_ADD);
                }
                lower_expr(ctx, it->value);
                wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)it->target_type->size);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_MEMORY_COPY);
            } else {
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, addr_tmp);
                if (it->offset != 0u) {
                    wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)it->offset);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_ADD);
                }
                lower_expr(ctx, it->value);
                emit_cast(ctx, it->value->type, it->target_type);
                emit_store_for_type(ctx, it->target_type);
            }
        }
        return;
    }

    if (init_expr->kind == WASMICC_CEXPR_STR_LIT &&
        target_ty != NULL && target_ty->kind == WASMICC_CTYPE_ARRAY) {
        uint32_t csz = (uint32_t)(init_expr->as.str_lit.len + 1u);
        if (target_ty->size > 0u) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, addr_tmp);
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 0);
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)target_ty->size);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_MEMORY_FILL);
            if (csz > target_ty->size) {
                csz = target_ty->size;
            }
        }
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, addr_tmp);
        lower_expr(ctx, init_expr);
        wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)csz);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_MEMORY_COPY);
        return;
    }

    if (is_aggregate_type(target_ty)) {
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, addr_tmp);
        lower_expr(ctx, init_expr);
        wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)target_ty->size);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_MEMORY_COPY);
        return;
    }

    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, addr_tmp);
    lower_expr(ctx, init_expr);
    emit_cast(ctx, init_expr->type, target_ty);
    emit_store_for_type(ctx, target_ty);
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
        if (e->as.ident.sym != NULL && e->as.ident.sym->kind == WASMICC_CSYM_GLOBAL &&
            e->as.ident.sym->is_extern && e->as.ident.sym->name != NULL) {
            if (strcmp(e->as.ident.sym->name, "__heap_base") == 0) {
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_HEAP_BASE);
                return 1;
            }
            if (strcmp(e->as.ident.sym->name, "__data_end") == 0) {
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_DATA_END);
                return 1;
            }
        }
        if (m == NULL) return 0;
        if (e->as.ident.sym->kind == WASMICC_CSYM_FUNC) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FUNC_ADDR, m->id);
            return 1;
        }
        if (e->as.ident.sym->kind == WASMICC_CSYM_GLOBAL || m->is_static_data) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_DATA_ADDR, m->id);
            return 1;
        }
        if (m->is_vla) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, m->id);
            return 1;
        }
        if (m->is_frame) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, m->id);
            return 1;
        }
        return 0; /* Non-escaping Wasm local */
    }
    case WASMICC_CEXPR_INIT_LIST:
        return 0;
    case WASMICC_CEXPR_COMPOUND_LIT: {
        const wasmicc_c_type *ty = e->as.compound_lit.target_type;
        uint32_t sz = (ty != NULL && ty->size > 0u) ? ty->size : 4u;
        uint32_t al = (ty != NULL && ty->align > 0u) ? ty->align : 4u;
        uint32_t off = wasmicc_ir_func_alloc_frame(ctx->cur_fn, sz, al);
        uint32_t addr_tmp = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, off);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, addr_tmp);
        emit_init_into_addr(ctx, addr_tmp, ty, e->as.compound_lit.init);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, addr_tmp);
        return 1;
    }
    case WASMICC_CEXPR_UNARY:
        if (e->as.unary.op == WASMICC_CUNOP_DEREF) {
            lower_expr(ctx, e->as.unary.operand);
            emit_ptr_check(ctx);
            return 1;
        }
        return 0;
    case WASMICC_CEXPR_INDEX: {
        /* The element type comes from the base: decay_array may have rewritten e->type to a pointer. */
        const wasmicc_c_type *ety = index_elem_type(e);
        uint32_t esize = (ety != NULL && ety->size > 0u) ? ety->size : 1u;
        uint32_t known_len = 0u;
        if (ctx->debug_info && e->as.index_op.base != NULL) {
            const wasmicc_c_expr *b = e->as.index_op.base;
            if (b->kind == WASMICC_CEXPR_IDENT && b->as.ident.sym != NULL &&
                b->as.ident.sym->type != NULL && b->as.ident.sym->type->kind == WASMICC_CTYPE_ARRAY) {
                known_len = b->as.ident.sym->type->array_len;
            } else if (b->kind == WASMICC_CEXPR_MEMBER && b->as.member.field != NULL &&
                       b->as.member.field->type != NULL &&
                       b->as.member.field->type->kind == WASMICC_CTYPE_ARRAY) {
                known_len = b->as.member.field->type->array_len;
            }
        }
        lower_expr(ctx, e->as.index_op.base);
        lower_expr(ctx, e->as.index_op.index);
        emit_cast(ctx, e->as.index_op.index->type, wasmicc_c_type_prim(WASMICC_CTYPE_INT));
        if (known_len > 0u) {
            uint32_t itmp = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_TEE, itmp);
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)known_len);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_GE_U);
            wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_IF, WASMICC_IR_VOID);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_UNREACHABLE);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, itmp);
        }
        if (esize != 1u) {
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)esize);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_MUL);
        }
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_ADD);
        if (ctx->debug_info && known_len == 0u) {
            emit_ptr_check(ctx);
        }
        return 1;
    }
    case WASMICC_CEXPR_MEMBER: {
        uint32_t off = e->as.member.field != NULL ? e->as.member.field->offset : 0u;
        if (e->as.member.is_arrow) {
            lower_expr(ctx, e->as.member.base);
            emit_ptr_check(ctx);
        } else if (!lower_lvalue(ctx, e->as.member.base)) {
            if (is_aggregate_type(e->as.member.base->type)) {
                lower_expr(ctx, e->as.member.base);
            } else {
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
    case WASMICC_CEXPR_FLOAT_LIT:
        if (type_to_ir(e->type) == WASMICC_IR_F32) {
            wasmicc_ir_emit_f32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_F32, (float)e->as.float_lit.val);
        } else {
            wasmicc_ir_emit_f64(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_F64, e->as.float_lit.val);
        }
        break;
    case WASMICC_CEXPR_STR_LIT: {
        uint32_t al = 1u;
        if (e->type != NULL) {
            const wasmicc_c_type *et = (e->type->kind == WASMICC_CTYPE_ARRAY) ? e->type->elem :
                (e->type->kind == WASMICC_CTYPE_PTR ? e->type->pointee : NULL);
            if (et != NULL && (et->size == 2u || et->size == 4u)) {
                al = et->size;
            }
        }
        {
            uint32_t addr = wasmicc_ir_add_data(
                ctx->mod, e->as.str_lit.bytes, e->as.str_lit.len + 1u, al);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_DATA_ADDR, addr);
        }
        break;
    }
    case WASMICC_CEXPR_SIZEOF_TYPE: {
        uint32_t sz = e->as.sizeof_op.target_type != NULL ? e->as.sizeof_op.target_type->size : 0u;
        wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)sz);
        break;
    }
    case WASMICC_CEXPR_SIZEOF_EXPR: {
        if (e->as.sizeof_op.expr != NULL && e->as.sizeof_op.expr->kind == WASMICC_CEXPR_IDENT) {
            wasmicc_c_sym_map *m = find_sym_map(ctx, e->as.sizeof_op.expr->as.ident.sym);
            if (m != NULL && m->is_vla) {
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, m->vla_size_local);
                break;
            }
        }
        {
            uint32_t sz = (e->as.sizeof_op.expr != NULL && e->as.sizeof_op.expr->type != NULL)
                ? e->as.sizeof_op.expr->type->size : 0u;
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)sz);
        }
        break;
    }
    case WASMICC_CEXPR_IDENT: {
        wasmicc_c_sym_map *m = find_sym_map(ctx, e->as.ident.sym);
        if (e->as.ident.sym != NULL && e->as.ident.sym->kind == WASMICC_CSYM_GLOBAL &&
            e->as.ident.sym->is_extern && e->as.ident.sym->name != NULL) {
            if (strcmp(e->as.ident.sym->name, "__heap_base") == 0) {
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_HEAP_BASE);
                break;
            }
            if (strcmp(e->as.ident.sym->name, "__data_end") == 0) {
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_DATA_END);
                break;
            }
        }
        if (m == NULL) {
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 0);
            break;
        }
        if (e->as.ident.sym->kind == WASMICC_CSYM_FUNC) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FUNC_ADDR, m->id);
            break;
        }
        if (m->is_vla) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, m->id);
            break;
        }
        if (e->as.ident.sym->kind == WASMICC_CSYM_GLOBAL || m->is_static_data) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_DATA_ADDR, m->id);
            if ((e->as.ident.sym->type == NULL || e->as.ident.sym->type->kind != WASMICC_CTYPE_ARRAY) &&
                !is_aggregate_type(e->type)) {
                emit_load_for_type(ctx, e->type);
            }
        } else if (m->is_frame) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, m->id);
            if ((e->as.ident.sym->type == NULL || e->as.ident.sym->type->kind != WASMICC_CTYPE_ARRAY) &&
                !is_aggregate_type(e->type)) {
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
            if (type_to_ir(e->type) == WASMICC_IR_F32) {
                lower_expr(ctx, e->as.unary.operand);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F32_NEG);
            } else if (type_to_ir(e->type) == WASMICC_IR_F64) {
                lower_expr(ctx, e->as.unary.operand);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F64_NEG);
            } else if (type_to_ir(e->type) == WASMICC_IR_I64) {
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
            if (type_to_ir(e->as.unary.operand->type) == WASMICC_IR_F32) {
                wasmicc_ir_emit_f32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_F32, 0.0f);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F32_EQ);
            } else if (type_to_ir(e->as.unary.operand->type) == WASMICC_IR_F64) {
                wasmicc_ir_emit_f64(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_F64, 0.0);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F64_EQ);
            } else if (type_to_ir(e->as.unary.operand->type) == WASMICC_IR_I64) {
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
        case WASMICC_CUNOP_DEREF: {
            const wasmicc_c_type *pt = e->as.unary.operand != NULL ? e->as.unary.operand->type : NULL;
            const wasmicc_c_type *ety = (pt != NULL && pt->kind == WASMICC_CTYPE_PTR && pt->pointee != NULL) ? pt->pointee : e->type;
            lower_expr(ctx, e->as.unary.operand);
            emit_ptr_check(ctx);
            if (!is_aggregate_type(ety) && (ety == NULL || ety->kind != WASMICC_CTYPE_ARRAY)) {
                emit_load_for_type(ctx, ety);
            }
            break;
        }
        case WASMICC_CUNOP_PRE_INC:
        case WASMICC_CUNOP_PRE_DEC:
        case WASMICC_CUNOP_POST_INC:
        case WASMICC_CUNOP_POST_DEC: {
            const wasmicc_c_expr *opnd = e->as.unary.operand;
            int is_inc = (e->as.unary.op == WASMICC_CUNOP_PRE_INC || e->as.unary.op == WASMICC_CUNOP_POST_INC);
            int is_pre = (e->as.unary.op == WASMICC_CUNOP_PRE_INC || e->as.unary.op == WASMICC_CUNOP_PRE_DEC);
            int is_i64 = (type_to_ir(e->type) == WASMICC_IR_I64);
            int32_t step = (e->type != NULL && e->type->kind == WASMICC_CTYPE_PTR && e->type->pointee != NULL && e->type->pointee->size > 0u)
                ? (int32_t)e->type->pointee->size : 1;
            if (opnd->kind == WASMICC_CEXPR_IDENT) {
                wasmicc_c_sym_map *m = find_sym_map(ctx, opnd->as.ident.sym);
                if (m != NULL && !m->is_frame && !m->is_static_data && opnd->as.ident.sym->kind != WASMICC_CSYM_GLOBAL) {
                    if (!is_pre) {
                        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, m->id);
                    }
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, m->id);
                    if (is_i64) {
                        wasmicc_ir_emit_i64(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I64, (int64_t)step);
                        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_inc ? WASMICC_OP_I64_ADD : WASMICC_OP_I64_SUB);
                    } else {
                        wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, step);
                        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_inc ? WASMICC_OP_I32_ADD : WASMICC_OP_I32_SUB);
                    }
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
                if (is_i64) {
                    wasmicc_ir_emit_i64(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I64, (int64_t)step);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_inc ? WASMICC_OP_I64_ADD : WASMICC_OP_I64_SUB);
                } else {
                    wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, step);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_inc ? WASMICC_OP_I32_ADD : WASMICC_OP_I32_SUB);
                }
                emit_store_for_type(ctx, e->type);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, val_tmp);
                if (is_pre) {
                    if (is_i64) {
                        wasmicc_ir_emit_i64(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I64, (int64_t)step);
                        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_inc ? WASMICC_OP_I64_ADD : WASMICC_OP_I64_SUB);
                    } else {
                        wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, step);
                        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_inc ? WASMICC_OP_I32_ADD : WASMICC_OP_I32_SUB);
                    }
                }
            }
            break;
        }
        }
        break;
    case WASMICC_CEXPR_INDEX: {
        const wasmicc_c_type *ety = index_elem_type(e);
        lower_lvalue(ctx, e);
        if ((ety == NULL || ety->kind != WASMICC_CTYPE_ARRAY) && !is_aggregate_type(ety)) {
            emit_load_for_type(ctx, ety);
        }
        break;
    }
    case WASMICC_CEXPR_MEMBER:
        lower_lvalue(ctx, e);
        if (e->as.member.field != NULL && e->as.member.field->is_bitfield) {
            emit_bitfield_load(ctx, e->as.member.field);
        } else if ((e->as.member.field == NULL || e->as.member.field->type == NULL ||
                    e->as.member.field->type->kind != WASMICC_CTYPE_ARRAY) &&
                   !is_aggregate_type(e->type)) {
            emit_load_for_type(ctx, e->type);
        }
        break;
    case WASMICC_CEXPR_INIT_LIST:
        break;
    case WASMICC_CEXPR_COMPOUND_LIT: {
        const wasmicc_c_type *ty = e->as.compound_lit.target_type;
        uint32_t sz = (ty != NULL && ty->size > 0u) ? ty->size : 4u;
        uint32_t al = (ty != NULL && ty->align > 0u) ? ty->align : 4u;
        uint32_t off = wasmicc_ir_func_alloc_frame(ctx->cur_fn, sz, al);
        uint32_t addr_tmp = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, off);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, addr_tmp);
        emit_init_into_addr(ctx, addr_tmp, ty, e->as.compound_lit.init);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, addr_tmp);
        if (!is_aggregate_type(ty) && (ty == NULL || ty->kind != WASMICC_CTYPE_ARRAY)) {
            emit_load_for_type(ctx, ty);
        }
        break;
    }
    case WASMICC_CEXPR_CALL: {
        size_t i;
        const wasmicc_c_type *fty = e->as.call.callee->type;
        int is_direct_func = (e->as.call.callee->kind == WASMICC_CEXPR_IDENT &&
                              e->as.call.callee->as.ident.sym != NULL &&
                              e->as.call.callee->as.ident.sym->kind == WASMICC_CSYM_FUNC);
        int has_sret = 0;
        uint32_t sret_off = 0u;
        if (fty != NULL && fty->kind == WASMICC_CTYPE_PTR) {
            fty = fty->pointee;
        }
        if (fty != NULL && fty->kind == WASMICC_CTYPE_FUNC && is_aggregate_type(fty->ret)) {
            uint32_t rsz = fty->ret->size > 0u ? fty->ret->size : 4u;
            uint32_t ral = fty->ret->align > 0u ? fty->ret->align : 4u;
            has_sret = 1;
            sret_off = wasmicc_ir_func_alloc_frame(ctx->cur_fn, rsz, ral);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, sret_off);
        }

        if (fty != NULL && fty->kind == WASMICC_CTYPE_FUNC && fty->is_variadic) {
            size_t fixed = fty->param_count;
            uint32_t va_sz = 0u;
            uint32_t va_off = 0u;
            uint32_t offsets[64];
            for (i = 0u; i < fixed && i < e->as.call.arg_count; ++i) {
                lower_expr(ctx, e->as.call.args[i]);
                emit_cast(ctx, e->as.call.args[i]->type, fty->params[i]);
            }
            for (i = fixed; i < e->as.call.arg_count && i - fixed < 64u; ++i) {
                const wasmicc_c_type *at = e->as.call.args[i]->type;
                wasmicc_ir_vtype vt = type_to_ir(at);
                uint32_t al = (vt == WASMICC_IR_I64 || vt == WASMICC_IR_F64 || vt == WASMICC_IR_F32) ? 8u : 4u;
                uint32_t sz = (vt == WASMICC_IR_I64 || vt == WASMICC_IR_F64 || vt == WASMICC_IR_F32) ? 8u : 4u;
                va_sz = (va_sz + al - 1u) & ~(al - 1u);
                offsets[i - fixed] = va_sz;
                va_sz += sz;
            }
            if (va_sz == 0u) va_sz = 4u;
            va_off = wasmicc_ir_func_alloc_frame(ctx->cur_fn, va_sz, 8u);
            for (i = fixed; i < e->as.call.arg_count && i - fixed < 64u; ++i) {
                const wasmicc_c_type *at = e->as.call.args[i]->type;
                wasmicc_ir_vtype vt = type_to_ir(at);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, va_off + offsets[i - fixed]);
                lower_expr(ctx, e->as.call.args[i]);
                if (vt == WASMICC_IR_F32) {
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F64_PROMOTE_F32);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_STORE_F64);
                } else if (vt == WASMICC_IR_F64) {
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_STORE_F64);
                } else if (vt == WASMICC_IR_I64) {
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_STORE_I64);
                } else {
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_STORE_I32);
                }
            }
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, va_off);
        } else {
            for (i = 0u; i < e->as.call.arg_count; ++i) {
                lower_expr(ctx, e->as.call.args[i]);
                if (fty != NULL && fty->kind == WASMICC_CTYPE_FUNC && i < fty->param_count) {
                    emit_cast(ctx, e->as.call.args[i]->type, fty->params[i]);
                }
            }
        }

        if (is_direct_func) {
            wasmicc_c_sym_map *m = find_sym_map(ctx, e->as.call.callee->as.ident.sym);
            if (m != NULL) {
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_CALL, m->id);
            }
        } else {
            const wasmicc_c_expr *callee = e->as.call.callee;
            wasmicc_ir_vtype ptypes[32];
            size_t pcount = 0u;
            wasmicc_ir_vtype rtype = WASMICC_IR_VOID;
            uint32_t sig_idx;
            if (callee->kind == WASMICC_CEXPR_UNARY && callee->as.unary.op == WASMICC_CUNOP_DEREF) {
                callee = callee->as.unary.operand;
            }
            lower_expr(ctx, callee);
            if (fty != NULL && fty->kind == WASMICC_CTYPE_FUNC) {
                rtype = has_sret ? WASMICC_IR_VOID : type_to_ir(fty->ret);
                if (has_sret) {
                    ptypes[pcount++] = WASMICC_IR_I32;
                }
                for (i = 0u; i < fty->param_count && pcount < 31u; ++i) {
                    ptypes[pcount++] = type_to_ir(fty->params[i]);
                }
                if (fty->is_variadic && pcount < 32u) {
                    ptypes[pcount++] = WASMICC_IR_I32;
                }
            } else {
                rtype = has_sret ? WASMICC_IR_VOID : type_to_ir(e->type);
                if (has_sret) {
                    ptypes[pcount++] = WASMICC_IR_I32;
                }
                for (i = 0u; i < e->as.call.arg_count && pcount < 32u; ++i) {
                    ptypes[pcount++] = type_to_ir(e->as.call.args[i]->type);
                }
            }
            sig_idx = wasmicc_ir_add_indirect_sig(ctx->mod, ptypes, pcount, rtype);
            wasmicc_ir_emit_call_indirect(ctx->mod, ctx->cur_fn, sig_idx);
        }
        if (has_sret) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, sret_off);
        }
        break;
    }
    case WASMICC_CEXPR_VA_START: {
        const wasmicc_c_expr *ap = e->as.va_op.ap;
        if (ap->kind == WASMICC_CEXPR_IDENT) {
            wasmicc_c_sym_map *m = find_sym_map(ctx, ap->as.ident.sym);
            if (m != NULL && !m->is_frame && ap->as.ident.sym->kind != WASMICC_CSYM_GLOBAL) {
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, ctx->cur_va_param);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, m->id);
                break;
            }
        }
        lower_lvalue(ctx, ap);
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, ctx->cur_va_param);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_STORE_I32);
        break;
    }
    case WASMICC_CEXPR_VA_ARG: {
        const wasmicc_c_expr *ap = e->as.va_op.ap;
        const wasmicc_c_type *at = e->as.va_op.arg_type;
        wasmicc_ir_vtype vt = type_to_ir(at);
        uint32_t sz = (vt == WASMICC_IR_I64 || vt == WASMICC_IR_F64 || vt == WASMICC_IR_F32) ? 8u : 4u;
        uint32_t ptr_tmp = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
        uint32_t ap_addr_tmp = 0u;
        int is_local = 0;
        wasmicc_c_sym_map *m = NULL;

        if (ap->kind == WASMICC_CEXPR_IDENT) {
            m = find_sym_map(ctx, ap->as.ident.sym);
            if (m != NULL && !m->is_frame && ap->as.ident.sym->kind != WASMICC_CSYM_GLOBAL) {
                is_local = 1;
            }
        }
        if (is_local) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, m->id);
        } else {
            ap_addr_tmp = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
            lower_lvalue(ctx, ap);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_TEE, ap_addr_tmp);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_I32);
        }
        if (sz == 8u) {
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 7);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_ADD);
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, -8);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_AND);
        }
        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_TEE, ptr_tmp);
        if (is_local) {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, ptr_tmp);
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)sz);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_ADD);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, m->id);
        } else {
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, ap_addr_tmp);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, ptr_tmp);
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)sz);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_ADD);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_STORE_I32);
        }
        /* Load value from ptr_tmp (note: floats in varargs are promoted to f64) */
        if (vt == WASMICC_IR_F32) {
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_LOAD_F64);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F32_DEMOTE_F64);
        } else {
            emit_load_for_type(ctx, at);
        }
        break;
    }
    case WASMICC_CEXPR_VA_END:
        break;
    case WASMICC_CEXPR_VA_COPY: {
        const wasmicc_c_expr *dst = e->as.va_op.ap;
        const wasmicc_c_expr *src = e->as.va_op.arg2;
        if (dst->kind == WASMICC_CEXPR_IDENT) {
            wasmicc_c_sym_map *m = find_sym_map(ctx, dst->as.ident.sym);
            if (m != NULL && !m->is_frame && dst->as.ident.sym->kind != WASMICC_CSYM_GLOBAL) {
                lower_expr(ctx, src);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, m->id);
                break;
            }
        }
        lower_lvalue(ctx, dst);
        lower_expr(ctx, src);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_STORE_I32);
        break;
    }
    case WASMICC_CEXPR_BUILTIN_MEM_SIZE:
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_MEMORY_SIZE);
        break;
    case WASMICC_CEXPR_BUILTIN_MEM_GROW:
        lower_expr(ctx, e->as.unary.operand);
        emit_cast(ctx, e->as.unary.operand->type, wasmicc_c_type_prim(WASMICC_CTYPE_INT));
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_MEMORY_GROW);
        break;
    case WASMICC_CEXPR_BUILTIN_MEM_COPY:
        lower_expr(ctx, e->as.mem_op.dst);
        lower_expr(ctx, e->as.mem_op.src);
        lower_expr(ctx, e->as.mem_op.len);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_MEMORY_COPY);
        break;
    case WASMICC_CEXPR_BUILTIN_MEM_FILL:
        lower_expr(ctx, e->as.mem_op.dst);
        lower_expr(ctx, e->as.mem_op.src);
        lower_expr(ctx, e->as.mem_op.len);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_MEMORY_FILL);
        break;
    case WASMICC_CEXPR_BUILTIN_TRAP:
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_UNREACHABLE);
        break;
    case WASMICC_CEXPR_BUILTIN_FP: {
        static const wasmicc_ir_op_kind op64[8] = {
            WASMICC_OP_F64_SQRT, WASMICC_OP_F64_FLOOR, WASMICC_OP_F64_CEIL, WASMICC_OP_F64_TRUNC,
            WASMICC_OP_F64_NEAREST, WASMICC_OP_F64_NEAREST, WASMICC_OP_F64_ABS, WASMICC_OP_F64_COPYSIGN
        };
        static const wasmicc_ir_op_kind op32[8] = {
            WASMICC_OP_F32_SQRT, WASMICC_OP_F32_FLOOR, WASMICC_OP_F32_CEIL, WASMICC_OP_F32_TRUNC,
            WASMICC_OP_F32_NEAREST, WASMICC_OP_F32_NEAREST, WASMICC_OP_F32_ABS, WASMICC_OP_F32_COPYSIGN
        };
        int fi = (e->as.fp_op.op >= 0 && e->as.fp_op.op < 8) ? e->as.fp_op.op : 0;
        int is_f32 = e->type != NULL && e->type->kind == WASMICC_CTYPE_FLOAT;
        lower_expr(ctx, e->as.fp_op.a);
        emit_cast(ctx, e->as.fp_op.a->type, e->type);
        if (e->as.fp_op.b != NULL) {
            lower_expr(ctx, e->as.fp_op.b);
            emit_cast(ctx, e->as.fp_op.b->type, e->type);
        }
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, is_f32 ? op32[fi] : op64[fi]);
        break;
    }
    case WASMICC_CEXPR_SIMD: {
        uint32_t sop = (uint32_t)e->as.simd.sub_op;
        uint32_t al = (uint32_t)e->as.simd.align_log2;
        uint32_t ln = (uint32_t)e->as.simd.lane;
        switch (e->as.simd.kind) {
        case WASMICC_CSIMD_UNARY:
        case WASMICC_CSIMD_SPLAT:
            lower_expr(ctx, e->as.simd.a);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_SIMD_OP, sop);
            break;
        case WASMICC_CSIMD_BINARY:
        case WASMICC_CSIMD_SHIFT:
            lower_expr(ctx, e->as.simd.a);
            lower_expr(ctx, e->as.simd.b);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_SIMD_OP, sop);
            break;
        case WASMICC_CSIMD_TERNARY:
            lower_expr(ctx, e->as.simd.a);
            lower_expr(ctx, e->as.simd.b);
            lower_expr(ctx, e->as.simd.c);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_SIMD_OP, sop);
            break;
        case WASMICC_CSIMD_EXTRACT:
            lower_expr(ctx, e->as.simd.a);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_SIMD_LANE, sop | (ln << 16u));
            break;
        case WASMICC_CSIMD_REPLACE:
            lower_expr(ctx, e->as.simd.a);
            lower_expr(ctx, e->as.simd.b);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_SIMD_LANE, sop | (ln << 16u));
            break;
        case WASMICC_CSIMD_LOAD: {
            uint32_t acc = 16u;
            if (sop >= 0x01u && sop <= 0x06u) acc = 8u;
            else if (sop == 0x07u) acc = 1u;
            else if (sop == 0x08u) acc = 2u;
            else if (sop == 0x09u || sop == 0x5cu) acc = 4u;
            else if (sop == 0x0au || sop == 0x5du) acc = 8u;
            lower_expr(ctx, e->as.simd.a);
            emit_simd_ptr_check(ctx, e->as.simd.a, acc);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_SIMD_MEM, sop | (al << 16u));
            break;
        }
        case WASMICC_CSIMD_STORE:
            lower_expr(ctx, e->as.simd.a);
            emit_simd_ptr_check(ctx, e->as.simd.a, 16u);
            lower_expr(ctx, e->as.simd.b);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_SIMD_MEM, sop | (al << 16u));
            break;
        case WASMICC_CSIMD_LOAD_LANE:
        case WASMICC_CSIMD_STORE_LANE:
            lower_expr(ctx, e->as.simd.a);
            emit_simd_ptr_check(ctx, e->as.simd.a, 1u << al);
            lower_expr(ctx, e->as.simd.b);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_SIMD_MEM_LANE, sop | (al << 16u) | (ln << 20u));
            break;
        case WASMICC_CSIMD_CONST16:
            wasmicc_ir_emit_simd16(ctx->mod, ctx->cur_fn, (uint16_t)sop, e->as.simd.bytes16);
            break;
        case WASMICC_CSIMD_SHUFFLE:
            lower_expr(ctx, e->as.simd.a);
            lower_expr(ctx, e->as.simd.b);
            wasmicc_ir_emit_simd16(ctx->mod, ctx->cur_fn, (uint16_t)sop, e->as.simd.bytes16);
            break;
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
        emit_cast(ctx, e->as.ternary.then_expr->type, e->type);
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_ELSE);
        lower_expr(ctx, e->as.ternary.else_expr);
        emit_cast(ctx, e->as.ternary.else_expr->type, e->type);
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

        if (op >= WASMICC_CBIN_ASSIGN && op <= WASMICC_CBIN_OR_ASSIGN) {
            int is_compound = (op != WASMICC_CBIN_ASSIGN);
            wasmicc_ir_vtype lvt = type_to_ir(lhs->type);
            int is_signed = wasmicc_c_type_is_signed(lhs->type);
            int is_ptr_step = (lhs->type != NULL && lhs->type->kind == WASMICC_CTYPE_PTR &&
                               (op == WASMICC_CBIN_ADD_ASSIGN || op == WASMICC_CBIN_SUB_ASSIGN));
            uint32_t ptr_step = (is_ptr_step && lhs->type->pointee != NULL && lhs->type->pointee->size > 0u)
                ? lhs->type->pointee->size : 1u;
            wasmicc_ir_op_kind cop = WASMICC_OP_I32_ADD;
            if (lvt == WASMICC_IR_F64) {
                if (op == WASMICC_CBIN_ADD_ASSIGN) cop = WASMICC_OP_F64_ADD;
                else if (op == WASMICC_CBIN_SUB_ASSIGN) cop = WASMICC_OP_F64_SUB;
                else if (op == WASMICC_CBIN_MUL_ASSIGN) cop = WASMICC_OP_F64_MUL;
                else if (op == WASMICC_CBIN_DIV_ASSIGN) cop = WASMICC_OP_F64_DIV;
            } else if (lvt == WASMICC_IR_F32) {
                if (op == WASMICC_CBIN_ADD_ASSIGN) cop = WASMICC_OP_F32_ADD;
                else if (op == WASMICC_CBIN_SUB_ASSIGN) cop = WASMICC_OP_F32_SUB;
                else if (op == WASMICC_CBIN_MUL_ASSIGN) cop = WASMICC_OP_F32_MUL;
                else if (op == WASMICC_CBIN_DIV_ASSIGN) cop = WASMICC_OP_F32_DIV;
            } else if (lvt == WASMICC_IR_I64) {
                if (op == WASMICC_CBIN_ADD_ASSIGN) cop = WASMICC_OP_I64_ADD;
                else if (op == WASMICC_CBIN_SUB_ASSIGN) cop = WASMICC_OP_I64_SUB;
                else if (op == WASMICC_CBIN_MUL_ASSIGN) cop = WASMICC_OP_I64_MUL;
                else if (op == WASMICC_CBIN_DIV_ASSIGN) cop = is_signed ? WASMICC_OP_I64_DIV_S : WASMICC_OP_I64_DIV_U;
                else if (op == WASMICC_CBIN_MOD_ASSIGN) cop = is_signed ? WASMICC_OP_I64_REM_S : WASMICC_OP_I64_REM_U;
                else if (op == WASMICC_CBIN_SHL_ASSIGN) cop = WASMICC_OP_I64_SHL;
                else if (op == WASMICC_CBIN_SHR_ASSIGN) cop = is_signed ? WASMICC_OP_I64_SHR_S : WASMICC_OP_I64_SHR_U;
                else if (op == WASMICC_CBIN_AND_ASSIGN) cop = WASMICC_OP_I64_AND;
                else if (op == WASMICC_CBIN_XOR_ASSIGN) cop = WASMICC_OP_I64_XOR;
                else if (op == WASMICC_CBIN_OR_ASSIGN)  cop = WASMICC_OP_I64_OR;
            } else {
                if (op == WASMICC_CBIN_SUB_ASSIGN) cop = WASMICC_OP_I32_SUB;
                else if (op == WASMICC_CBIN_MUL_ASSIGN) cop = WASMICC_OP_I32_MUL;
                else if (op == WASMICC_CBIN_DIV_ASSIGN) cop = is_signed ? WASMICC_OP_I32_DIV_S : WASMICC_OP_I32_DIV_U;
                else if (op == WASMICC_CBIN_MOD_ASSIGN) cop = is_signed ? WASMICC_OP_I32_REM_S : WASMICC_OP_I32_REM_U;
                else if (op == WASMICC_CBIN_SHL_ASSIGN) cop = WASMICC_OP_I32_SHL;
                else if (op == WASMICC_CBIN_SHR_ASSIGN) cop = is_signed ? WASMICC_OP_I32_SHR_S : WASMICC_OP_I32_SHR_U;
                else if (op == WASMICC_CBIN_AND_ASSIGN) cop = WASMICC_OP_I32_AND;
                else if (op == WASMICC_CBIN_XOR_ASSIGN) cop = WASMICC_OP_I32_XOR;
                else if (op == WASMICC_CBIN_OR_ASSIGN)  cop = WASMICC_OP_I32_OR;
            }

            if (!is_compound && is_aggregate_type(lhs->type)) {
                uint32_t dst_tmp = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
                uint32_t sz = lhs->type->size;
                lower_lvalue(ctx, lhs);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_TEE, dst_tmp);
                lower_expr(ctx, rhs);
                wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)sz);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_MEMORY_COPY);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, dst_tmp);
                break;
            }

            if (lhs->kind == WASMICC_CEXPR_MEMBER && lhs->as.member.field != NULL &&
                lhs->as.member.field->is_bitfield) {
                const wasmicc_c_field *bf = lhs->as.member.field;
                uint32_t addr_tmp = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
                uint32_t val_tmp = wasmicc_ir_func_add_local(ctx->cur_fn, type_to_ir(bf->type));
                lower_lvalue(ctx, lhs);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, addr_tmp);
                if (is_compound) {
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, addr_tmp);
                    emit_bitfield_load(ctx, bf);
                    emit_compound_arith(ctx, op, bf->type, rhs);
                } else {
                    lower_expr(ctx, rhs);
                    emit_cast(ctx, rhs->type, bf->type);
                }
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, val_tmp);
                emit_bitfield_store(ctx, bf, addr_tmp, val_tmp);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, val_tmp);
                break;
            }

            if (lhs->kind == WASMICC_CEXPR_IDENT) {
                wasmicc_c_sym_map *m = find_sym_map(ctx, lhs->as.ident.sym);
                if (m != NULL && !m->is_frame && !m->is_static_data && lhs->as.ident.sym->kind != WASMICC_CSYM_GLOBAL) {
                    if (is_compound) {
                        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, m->id);
                        if (is_ptr_step) {
                            lower_expr(ctx, rhs);
                            emit_cast(ctx, rhs->type, wasmicc_c_type_prim(WASMICC_CTYPE_INT));
                            if (ptr_step != 1u) {
                                wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)ptr_step);
                                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_MUL);
                            }
                            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, cop);
                        } else {
                            emit_compound_arith(ctx, op, lhs->type, rhs);
                        }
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
                    if (is_ptr_step) {
                        lower_expr(ctx, rhs);
                        emit_cast(ctx, rhs->type, wasmicc_c_type_prim(WASMICC_CTYPE_INT));
                        if (ptr_step != 1u) {
                            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)ptr_step);
                            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_MUL);
                        }
                        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, cop);
                    } else {
                        emit_compound_arith(ctx, op, lhs->type, rhs);
                    }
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

        /* Pointer arithmetic scaling & pointer difference */
        if (lhs->type != NULL && lhs->type->kind == WASMICC_CTYPE_PTR &&
            rhs->type != NULL && rhs->type->kind == WASMICC_CTYPE_PTR &&
            op == WASMICC_CBIN_SUB) {
            uint32_t esize = (lhs->type->pointee != NULL && lhs->type->pointee->size > 0u)
                ? lhs->type->pointee->size : 1u;
            lower_expr(ctx, lhs);
            lower_expr(ctx, rhs);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_SUB);
            if (esize > 1u) {
                wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)esize);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_DIV_S);
            }
            break;
        }
        if (lhs->type != NULL && lhs->type->kind == WASMICC_CTYPE_PTR &&
            (op == WASMICC_CBIN_ADD || op == WASMICC_CBIN_SUB) &&
            (rhs->type == NULL || rhs->type->kind != WASMICC_CTYPE_PTR)) {
            uint32_t esize = (lhs->type->pointee != NULL && lhs->type->pointee->size > 0u)
                ? lhs->type->pointee->size : 1u;
            lower_expr(ctx, lhs);
            lower_expr(ctx, rhs);
            emit_cast(ctx, rhs->type, wasmicc_c_type_prim(WASMICC_CTYPE_INT));
            if (esize != 1u) {
                wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)esize);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_MUL);
            }
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, op == WASMICC_CBIN_ADD ? WASMICC_OP_I32_ADD : WASMICC_OP_I32_SUB);
            break;
        }
        if (rhs->type != NULL && rhs->type->kind == WASMICC_CTYPE_PTR &&
            op == WASMICC_CBIN_ADD &&
            (lhs->type == NULL || lhs->type->kind != WASMICC_CTYPE_PTR)) {
            uint32_t esize = (rhs->type->pointee != NULL && rhs->type->pointee->size > 0u)
                ? rhs->type->pointee->size : 1u;
            lower_expr(ctx, lhs);
            emit_cast(ctx, lhs->type, wasmicc_c_type_prim(WASMICC_CTYPE_INT));
            if (esize != 1u) {
                wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)esize);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_MUL);
            }
            lower_expr(ctx, rhs);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_ADD);
            break;
        }

        {
            wasmicc_ir_vtype lvt = type_to_ir(lhs->type);
            wasmicc_ir_vtype rvt = type_to_ir(rhs->type);
            int is_f64 = (lvt == WASMICC_IR_F64 || rvt == WASMICC_IR_F64);
            int is_f32 = (!is_f64 && (lvt == WASMICC_IR_F32 || rvt == WASMICC_IR_F32));
            int is_shift = (op == WASMICC_CBIN_SHL || op == WASMICC_CBIN_SHR);
            int is_i64 = (!is_f64 && !is_f32 &&
                          (is_shift ? (lvt == WASMICC_IR_I64) : (lvt == WASMICC_IR_I64 || rvt == WASMICC_IR_I64)));
            int is_signed = is_shift
                ? is_promoted_signed(lhs->type)
                : ((wasmicc_c_type_is_int(lhs->type) && wasmicc_c_type_is_int(rhs->type))
                    ? wasmicc_c_type_is_signed(wasmicc_c_type_usual_arith(lhs->type, rhs->type))
                    : (is_promoted_signed(lhs->type) && is_promoted_signed(rhs->type)));
            const wasmicc_c_type *common_ty = is_f64
                ? wasmicc_c_type_prim(WASMICC_CTYPE_DOUBLE)
                : (is_f32 ? wasmicc_c_type_prim(WASMICC_CTYPE_FLOAT) : NULL);

            lower_expr(ctx, lhs);
            if (common_ty != NULL) {
                emit_cast(ctx, lhs->type, common_ty);
            } else if (is_i64 && lvt == WASMICC_IR_I32) {
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn,
                    wasmicc_c_type_is_signed(lhs->type) ? WASMICC_OP_I64_EXTEND_I32_S : WASMICC_OP_I64_EXTEND_I32_U);
            }
            lower_expr(ctx, rhs);
            if (common_ty != NULL) {
                emit_cast(ctx, rhs->type, common_ty);
            } else if (is_i64 && rvt == WASMICC_IR_I32) {
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn,
                    wasmicc_c_type_is_signed(rhs->type) ? WASMICC_OP_I64_EXTEND_I32_S : WASMICC_OP_I64_EXTEND_I32_U);
            } else if (!is_i64 && rvt == WASMICC_IR_I64) {
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_WRAP_I64);
            }

            if (is_f64) {
                switch (op) {
                case WASMICC_CBIN_ADD: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F64_ADD); break;
                case WASMICC_CBIN_SUB: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F64_SUB); break;
                case WASMICC_CBIN_MUL: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F64_MUL); break;
                case WASMICC_CBIN_DIV: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F64_DIV); break;
                case WASMICC_CBIN_EQ:  wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F64_EQ); break;
                case WASMICC_CBIN_NE:  wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F64_NE); break;
                case WASMICC_CBIN_LT:  wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F64_LT); break;
                case WASMICC_CBIN_LE:  wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F64_LE); break;
                case WASMICC_CBIN_GT:  wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F64_GT); break;
                case WASMICC_CBIN_GE:  wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F64_GE); break;
                default: break;
                }
            } else if (is_f32) {
                switch (op) {
                case WASMICC_CBIN_ADD: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F32_ADD); break;
                case WASMICC_CBIN_SUB: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F32_SUB); break;
                case WASMICC_CBIN_MUL: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F32_MUL); break;
                case WASMICC_CBIN_DIV: wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F32_DIV); break;
                case WASMICC_CBIN_EQ:  wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F32_EQ); break;
                case WASMICC_CBIN_NE:  wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F32_NE); break;
                case WASMICC_CBIN_LT:  wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F32_LT); break;
                case WASMICC_CBIN_LE:  wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F32_LE); break;
                case WASMICC_CBIN_GT:  wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F32_GT); break;
                case WASMICC_CBIN_GE:  wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_F32_GE); break;
                default: break;
                }
            } else if (is_i64) {
                if (ctx->trap_signed_overflow && is_signed &&
                    (op == WASMICC_CBIN_ADD || op == WASMICC_CBIN_SUB)) {
                    uint32_t rt = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I64);
                    uint32_t lt = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I64);
                    uint32_t res = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I64);
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, rt);
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, lt);
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, lt);
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, rt);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn,
                        op == WASMICC_CBIN_ADD ? WASMICC_OP_I64_ADD : WASMICC_OP_I64_SUB);
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_TEE, res);
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, lt);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_XOR);
                    if (op == WASMICC_CBIN_ADD) {
                        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, rt);
                        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, res);
                    } else {
                        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, lt);
                        wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, rt);
                    }
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_XOR);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_AND);
                    wasmicc_ir_emit_i64(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I64, 0);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_LT_S);
                    wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_IF, WASMICC_IR_VOID);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_UNREACHABLE);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, res);
                    break;
                }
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
                if (ctx->trap_signed_overflow && is_signed &&
                    (op == WASMICC_CBIN_ADD || op == WASMICC_CBIN_SUB || op == WASMICC_CBIN_MUL)) {
                    uint32_t rt = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
                    uint32_t lt = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
                    uint32_t res64 = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I64);
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, rt);
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, lt);
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, lt);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_EXTEND_I32_S);
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, rt);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_EXTEND_I32_S);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn,
                        op == WASMICC_CBIN_ADD ? WASMICC_OP_I64_ADD :
                        (op == WASMICC_CBIN_SUB ? WASMICC_OP_I64_SUB : WASMICC_OP_I64_MUL));
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_TEE, res64);
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, res64);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_WRAP_I64);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_EXTEND_I32_S);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I64_NE);
                    wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_IF, WASMICC_IR_VOID);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_UNREACHABLE);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, res64);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_WRAP_I64);
                    break;
                }
                if (ctx->trap_signed_overflow && is_signed &&
                    (op == WASMICC_CBIN_DIV || op == WASMICC_CBIN_MOD)) {
                    uint32_t rt = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
                    uint32_t lt = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, rt);
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, lt);
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, lt);
                    wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)0x80000000U);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQ);
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, rt);
                    wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, -1);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQ);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_AND);
                    wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_IF, WASMICC_IR_VOID);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_UNREACHABLE);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, lt);
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, rt);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn,
                        op == WASMICC_CBIN_DIV ? WASMICC_OP_I32_DIV_S : WASMICC_OP_I32_REM_S);
                    break;
                }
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
        if (sym->is_static && !sym->is_extern) {
            uint32_t sz = (sym->type != NULL && sym->type->size > 0u) ? sym->type->size : 4u;
            uint32_t al = (sym->type != NULL && sym->type->align > 0u) ? sym->type->align : 4u;
            uint8_t *buf;
            uint32_t addr;
            wasmicc_c_sym_map *m;
            if (sym->explicit_align > al) al = sym->explicit_align;
            buf = (uint8_t *)wasmicc_arena_calloc(ctx->arena, sz, 1u);
            addr = wasmicc_ir_add_data_obj(ctx->mod, NULL, 1, 0, buf, sz, al);
            m = add_sym_map(ctx, sym, addr, 0);
            if (m != NULL) m->is_static_data = 1;
            if (s->as.var_decl.init != NULL && addr < ctx->mod->data_obj_count &&
                ctx->mod->data_objs[addr].bytes != NULL) {
                const wasmicc_c_expr *init_e = s->as.var_decl.init;
                uint8_t *dbuf = ctx->mod->data_objs[addr].bytes;
                if (init_e->kind == WASMICC_CEXPR_INIT_LIST) {
                    size_t k;
                    for (k = 0u; k < init_e->as.init_list.item_count; ++k) {
                        const wasmicc_c_init_item *it = &init_e->as.init_list.items[k];
                        write_global_scalar(
                            ctx, addr, dbuf, sz, it->offset, it->field, it->target_type, it->value);
                    }
                } else {
                    write_global_scalar(ctx, addr, dbuf, sz, 0u, NULL, sym->type, init_e);
                }
            }
        } else if (sym->vla_len_expr != NULL) {
            uint32_t esize = (sym->type != NULL && sym->type->elem != NULL && sym->type->elem->size > 0u)
                ? sym->type->elem->size : 1u;
            uint32_t size_local = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
            uint32_t ptr_local = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
            wasmicc_c_sym_map *m;
            if (ctx->cur_fn->frame_size == 0u) {
                ctx->cur_fn->frame_size = 16u;
            }
            lower_expr(ctx, sym->vla_len_expr);
            emit_cast(ctx, sym->vla_len_expr->type, wasmicc_c_type_prim(WASMICC_CTYPE_INT));
            if (esize != 1u) {
                wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)esize);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_MUL);
            }
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_TEE, size_local);
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 15);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_ADD);
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, -16);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_AND);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, ptr_local);
            if (ctx->debug_info) {
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_SP_GET);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, ptr_local);
                wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 16);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_ADD);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_LT_U);
                wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_IF, WASMICC_IR_VOID);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_UNREACHABLE);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
            }
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_SP_GET);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, ptr_local);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_SUB);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_TEE, ptr_local);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_SP_SET);
            m = add_sym_map(ctx, sym, ptr_local, 0);
            if (m != NULL) {
                m->is_vla = 1;
                m->vla_size_local = size_local;
            }
        } else if (sym->addr_taken || (sym->type != NULL && !wasmicc_c_type_is_scalar(sym->type))) {
            uint32_t sz = (sym->type != NULL && sym->type->size > 0u) ? sym->type->size : 4u;
            uint32_t al = (sym->type != NULL && sym->type->align > 0u) ? sym->type->align : 4u;
            uint32_t off;
            if (sym->explicit_align > al) al = sym->explicit_align;
            off = wasmicc_ir_func_alloc_frame(ctx->cur_fn, sz, al);
            if (ctx->debug_info) {
                wasmicc_ir_func_add_frame_var(
                    ctx->mod, ctx->cur_fn, sym->name, off, sz, c_type_name(sym->type));
            }
            add_sym_map(ctx, sym, off, 1);
            if (s->as.var_decl.init != NULL) {
                uint32_t addr_tmp = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_FRAME_ADDR, off);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, addr_tmp);
                emit_init_into_addr(ctx, addr_tmp, sym->type, s->as.var_decl.init);
            }
        } else {
            uint32_t lidx = wasmicc_ir_func_add_local(ctx->cur_fn, type_to_ir(sym->type));
            add_sym_map(ctx, sym, lidx, 0);
            if (s->as.var_decl.init != NULL) {
                const wasmicc_c_expr *init_e = s->as.var_decl.init;
                if (init_e->kind == WASMICC_CEXPR_INIT_LIST) {
                    if (init_e->as.init_list.item_count > 0u &&
                        init_e->as.init_list.items[0].value != NULL) {
                        const wasmicc_c_expr *v = init_e->as.init_list.items[0].value;
                        lower_expr(ctx, v);
                        emit_cast(ctx, v->type, sym->type);
                    } else {
                        wasmicc_ir_vtype vt = type_to_ir(sym->type);
                        if (vt == WASMICC_IR_I64) wasmicc_ir_emit_i64(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I64, 0);
                        else if (vt == WASMICC_IR_F32) wasmicc_ir_emit_f32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_F32, 0.0f);
                        else if (vt == WASMICC_IR_F64) wasmicc_ir_emit_f64(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_F64, 0.0);
                        else wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 0);
                    }
                } else {
                    lower_expr(ctx, init_e);
                    emit_cast(ctx, init_e->type, sym->type);
                }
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
        ctx->break_stack[ctx->break_depth++] = break_d;
        lower_stmt(ctx, s->as.while_stmt.body);
        ctx->break_depth--;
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
        ctx->break_stack[ctx->break_depth++] = break_d;
        lower_stmt(ctx, s->as.while_stmt.body);
        ctx->break_depth--;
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
        ctx->break_stack[ctx->break_depth++] = break_d;
        lower_stmt(ctx, s->as.for_stmt.body);
        ctx->break_depth--;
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
    case WASMICC_CSTMT_SWITCH: {
        typedef struct sw_item {
            int is_label;
            int is_default;
            int64_t val;
            const wasmicc_c_stmt *stmt;
        } sw_item;
        sw_item *items = NULL;
        size_t item_count = 0u;
        size_t item_cap = 0u;
        size_t *label_indices = NULL;
        size_t label_count = 0u;
        size_t label_cap = 0u;
        int default_label = -1;
        const wasmicc_c_stmt *body = s->as.switch_stmt.body;
        const wasmicc_c_stmt *const *raw_stmts = NULL;
        size_t raw_count = 0u;
        size_t i;
        uint32_t break_d;
        uint32_t scrut_local;

        if (body != NULL && body->kind == WASMICC_CSTMT_BLOCK) {
            raw_stmts = (const wasmicc_c_stmt *const *)body->as.block.stmts;
            raw_count = body->as.block.count;
        } else if (body != NULL) {
            raw_stmts = &body;
            raw_count = 1u;
        }

        for (i = 0u; i < raw_count; ++i) {
            const wasmicc_c_stmt *cur = raw_stmts[i];
            while (cur != NULL && cur->kind == WASMICC_CSTMT_CASE) {
                if (label_count == label_cap) {
                    size_t nc = label_cap == 0u ? 32u : label_cap * 2u;
                    size_t *nl = (size_t *)wasmicc_arena_alloc(ctx->arena, nc * sizeof(size_t));
                    if (nl == NULL) break;
                    if (label_count > 0u) memcpy(nl, label_indices, label_count * sizeof(size_t));
                    label_indices = nl;
                    label_cap = nc;
                }
                if (item_count == item_cap) {
                    size_t nc = item_cap == 0u ? 64u : item_cap * 2u;
                    sw_item *ni = (sw_item *)wasmicc_arena_alloc(ctx->arena, nc * sizeof(sw_item));
                    if (ni == NULL) break;
                    if (item_count > 0u) memcpy(ni, items, item_count * sizeof(sw_item));
                    items = ni;
                    item_cap = nc;
                }
                if (cur->as.case_stmt.is_default) {
                    default_label = (int)label_count;
                }
                label_indices[label_count++] = item_count;
                items[item_count].is_label = 1;
                items[item_count].is_default = cur->as.case_stmt.is_default;
                items[item_count].val = cur->as.case_stmt.val;
                items[item_count].stmt = NULL;
                item_count++;
                cur = cur->as.case_stmt.stmt;
            }
            if (cur != NULL) {
                if (item_count == item_cap) {
                    size_t nc = item_cap == 0u ? 64u : item_cap * 2u;
                    sw_item *ni = (sw_item *)wasmicc_arena_alloc(ctx->arena, nc * sizeof(sw_item));
                    if (ni == NULL) break;
                    if (item_count > 0u) memcpy(ni, items, item_count * sizeof(sw_item));
                    items = ni;
                    item_cap = nc;
                }
                items[item_count].is_label = 0;
                items[item_count].stmt = cur;
                item_count++;
            }
        }

        wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_BLOCK, WASMICC_IR_VOID);
        ctx->block_depth++;
        break_d = ctx->block_depth;
        ctx->break_stack[ctx->break_depth++] = break_d;

        if (label_count == 0u) {
            lower_expr(ctx, s->as.switch_stmt.expr);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_DROP);
        } else {
            size_t j;
            scrut_local = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
            lower_expr(ctx, s->as.switch_stmt.expr);
            emit_cast(ctx, s->as.switch_stmt.expr->type, wasmicc_c_type_prim(WASMICC_CTYPE_INT));
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, scrut_local);

            for (j = 0u; j < label_count; ++j) {
                wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_BLOCK, WASMICC_IR_VOID);
                ctx->block_depth++;
            }
            for (j = 0u; j < label_count; ++j) {
                const sw_item *lbl = &items[label_indices[j]];
                if (!lbl->is_default) {
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, scrut_local);
                    wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)lbl->val);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQ);
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BR_IF, (uint32_t)j);
                }
            }
            if (default_label >= 0) {
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BR, (uint32_t)default_label);
            } else {
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BR, (uint32_t)label_count);
            }

            for (j = 0u; j < label_count; ++j) {
                size_t start = label_indices[j] + 1u;
                size_t end = (j + 1u < label_count) ? label_indices[j + 1u] : item_count;
                size_t k;
                ctx->block_depth--;
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
                for (k = start; k < end; ++k) {
                    if (!items[k].is_label) {
                        lower_stmt(ctx, items[k].stmt);
                    }
                }
            }
        }

        ctx->break_depth--;
        ctx->block_depth--;
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
        break;
    }
    case WASMICC_CSTMT_CASE:
        if (s->as.case_stmt.stmt != NULL) {
            lower_stmt(ctx, s->as.case_stmt.stmt);
        }
        break;
    case WASMICC_CSTMT_BREAK:
        if (ctx->break_depth > 0u) {
            uint32_t target = ctx->break_stack[ctx->break_depth - 1u];
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BR, ctx->block_depth - target);
        }
        break;
    case WASMICC_CSTMT_CONTINUE:
        if (ctx->loop_depth > 0u) {
            uint32_t target = ctx->loop_stack[ctx->loop_depth - 1u].cont_depth;
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BR, ctx->block_depth - target);
        }
        break;
    case WASMICC_CSTMT_LABEL:
        if (s->as.label_stmt.stmt != NULL) {
            lower_stmt(ctx, s->as.label_stmt.stmt);
        }
        break;
    case WASMICC_CSTMT_GOTO:
        break;
    case WASMICC_CSTMT_RETURN:
        if (ctx->cur_sret_active) {
            if (s->as.ret_stmt.expr != NULL && ctx->cur_ret_type != NULL) {
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, 0u);
                lower_expr(ctx, s->as.ret_stmt.expr);
                wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)ctx->cur_ret_type->size);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_MEMORY_COPY);
            }
        } else if (s->as.ret_stmt.expr != NULL) {
            lower_expr(ctx, s->as.ret_stmt.expr);
            if (ctx->cur_ret_type != NULL) {
                emit_cast(ctx, s->as.ret_stmt.expr->type, ctx->cur_ret_type);
            }
        }
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_RETURN);
        break;
    }
}

/* ---------- CFG flattener for goto / irreducible flow / nested switch cases ---------- */

static int stmt_has_nested_case(const wasmicc_c_stmt *s, int in_nested)
{
    size_t i;
    if (s == NULL) return 0;
    switch (s->kind) {
    case WASMICC_CSTMT_CASE:
        return in_nested || stmt_has_nested_case(s->as.case_stmt.stmt, in_nested);
    case WASMICC_CSTMT_BLOCK:
        for (i = 0u; i < s->as.block.count; ++i) {
            if (stmt_has_nested_case(s->as.block.stmts[i], 1)) return 1;
        }
        return 0;
    case WASMICC_CSTMT_IF:
        return stmt_has_nested_case(s->as.if_stmt.then_branch, 1) ||
               stmt_has_nested_case(s->as.if_stmt.else_branch, 1);
    case WASMICC_CSTMT_WHILE:
    case WASMICC_CSTMT_DO_WHILE:
        return stmt_has_nested_case(s->as.while_stmt.body, 1);
    case WASMICC_CSTMT_FOR:
        return stmt_has_nested_case(s->as.for_stmt.body, 1);
    default:
        return 0;
    }
}

static int func_needs_cfg(const wasmicc_c_stmt *s)
{
    size_t i;
    if (s == NULL) return 0;
    switch (s->kind) {
    case WASMICC_CSTMT_GOTO:
    case WASMICC_CSTMT_LABEL:
        return 1;
    case WASMICC_CSTMT_SWITCH: {
        const wasmicc_c_stmt *b = s->as.switch_stmt.body;
        if (b != NULL && b->kind == WASMICC_CSTMT_BLOCK) {
            for (i = 0u; i < b->as.block.count; ++i) {
                const wasmicc_c_stmt *item = b->as.block.stmts[i];
                const wasmicc_c_stmt *unwrapped = item;
                while (unwrapped != NULL && unwrapped->kind == WASMICC_CSTMT_CASE) {
                    unwrapped = unwrapped->as.case_stmt.stmt;
                }
                if (unwrapped != NULL && stmt_has_nested_case(unwrapped, 1)) {
                    return 1;
                }
                if (func_needs_cfg(item)) return 1;
            }
            return 0;
        }
        return func_needs_cfg(b);
    }
    case WASMICC_CSTMT_BLOCK:
        for (i = 0u; i < s->as.block.count; ++i) {
            if (func_needs_cfg(s->as.block.stmts[i])) return 1;
        }
        return 0;
    case WASMICC_CSTMT_IF:
        return func_needs_cfg(s->as.if_stmt.then_branch) ||
               func_needs_cfg(s->as.if_stmt.else_branch);
    case WASMICC_CSTMT_WHILE:
    case WASMICC_CSTMT_DO_WHILE:
        return func_needs_cfg(s->as.while_stmt.body);
    case WASMICC_CSTMT_FOR:
        return func_needs_cfg(s->as.for_stmt.body);
    case WASMICC_CSTMT_CASE:
        return func_needs_cfg(s->as.case_stmt.stmt);
    default:
        return 0;
    }
}

typedef enum wasmicc_cfg_term {
    WASMICC_TERM_NONE = 0,
    WASMICC_TERM_JUMP,
    WASMICC_TERM_BRANCH,
    WASMICC_TERM_SWITCH,
    WASMICC_TERM_RETURN
} wasmicc_cfg_term;

typedef struct wasmicc_cfg_bb {
    const wasmicc_c_stmt **stmts;
    size_t stmt_count;
    size_t stmt_cap;
    wasmicc_cfg_term term;
    uint32_t target;
    uint32_t else_target;
    const wasmicc_c_expr *expr;
    int64_t *sw_vals;
    uint32_t *sw_bbs;
    size_t sw_count;
    uint32_t sw_default;
} wasmicc_cfg_bb;

typedef struct wasmicc_cfg_sw_ctx {
    uint32_t disp_bb;
    int64_t vals[128];
    uint32_t bbs[128];
    size_t count;
    int has_default;
    uint32_t default_bb;
} wasmicc_cfg_sw_ctx;

typedef struct wasmicc_cfg_builder {
    wasmicc_c_lower_ctx *lctx;
    wasmicc_cfg_bb bbs[512];
    size_t bb_count;
    uint32_t cur_bb;

    const char *label_names[128];
    uint32_t label_bbs[128];
    size_t label_count;

    uint32_t break_bbs[64];
    size_t break_depth;
    uint32_t cont_bbs[64];
    size_t cont_depth;

    wasmicc_cfg_sw_ctx *sw_stack[16];
    size_t sw_depth;
} wasmicc_cfg_builder;

static uint32_t cfg_new_bb(wasmicc_cfg_builder *b)
{
    uint32_t id = (uint32_t)b->bb_count;
    if (b->bb_count < 512u) {
        memset(&b->bbs[id], 0, sizeof(wasmicc_cfg_bb));
        b->bb_count++;
    }
    return id;
}

static void cfg_add_stmt(wasmicc_cfg_builder *b, const wasmicc_c_stmt *s)
{
    wasmicc_cfg_bb *bb = &b->bbs[b->cur_bb];
    if (bb->term != WASMICC_TERM_NONE) {
        return;
    }
    if (bb->stmt_count == bb->stmt_cap) {
        size_t nc = bb->stmt_cap == 0u ? 16u : bb->stmt_cap * 2u;
        const wasmicc_c_stmt **ns = (const wasmicc_c_stmt **)wasmicc_arena_alloc(
            b->lctx->arena, nc * sizeof(const wasmicc_c_stmt *));
        if (ns == NULL) return;
        if (bb->stmt_count > 0u) memcpy(ns, bb->stmts, bb->stmt_count * sizeof(const wasmicc_c_stmt *));
        bb->stmts = ns;
        bb->stmt_cap = nc;
    }
    bb->stmts[bb->stmt_count++] = s;
}

static uint32_t cfg_get_label_bb(wasmicc_cfg_builder *b, const char *name)
{
    size_t i;
    for (i = 0u; i < b->label_count; ++i) {
        if (strcmp(b->label_names[i], name) == 0) {
            return b->label_bbs[i];
        }
    }
    {
        uint32_t id = cfg_new_bb(b);
        if (b->label_count < 128u) {
            b->label_names[b->label_count] = name;
            b->label_bbs[b->label_count] = id;
            b->label_count++;
        }
        return id;
    }
}

static void cfg_finish_jump(wasmicc_cfg_builder *b, uint32_t target)
{
    if (b->bbs[b->cur_bb].term == WASMICC_TERM_NONE) {
        b->bbs[b->cur_bb].term = WASMICC_TERM_JUMP;
        b->bbs[b->cur_bb].target = target;
    }
}

static void cfg_lower_stmt(wasmicc_cfg_builder *b, const wasmicc_c_stmt *s)
{
    if (s == NULL) return;
    switch (s->kind) {
    case WASMICC_CSTMT_EMPTY:
        break;
    case WASMICC_CSTMT_EXPR:
    case WASMICC_CSTMT_VAR_DECL:
        cfg_add_stmt(b, s);
        break;
    case WASMICC_CSTMT_BLOCK: {
        size_t i;
        for (i = 0u; i < s->as.block.count; ++i) {
            cfg_lower_stmt(b, s->as.block.stmts[i]);
        }
        break;
    }
    case WASMICC_CSTMT_RETURN:
        if (b->bbs[b->cur_bb].term == WASMICC_TERM_NONE) {
            b->bbs[b->cur_bb].term = WASMICC_TERM_RETURN;
            b->bbs[b->cur_bb].expr = s->as.ret_stmt.expr;
        }
        b->cur_bb = cfg_new_bb(b);
        break;
    case WASMICC_CSTMT_BREAK:
        if (b->break_depth > 0u) {
            cfg_finish_jump(b, b->break_bbs[b->break_depth - 1u]);
        }
        b->cur_bb = cfg_new_bb(b);
        break;
    case WASMICC_CSTMT_CONTINUE:
        if (b->cont_depth > 0u) {
            cfg_finish_jump(b, b->cont_bbs[b->cont_depth - 1u]);
        }
        b->cur_bb = cfg_new_bb(b);
        break;
    case WASMICC_CSTMT_GOTO:
        if (s->as.goto_stmt.label != NULL) {
            uint32_t t = cfg_get_label_bb(b, s->as.goto_stmt.label);
            cfg_finish_jump(b, t);
        }
        b->cur_bb = cfg_new_bb(b);
        break;
    case WASMICC_CSTMT_LABEL: {
        uint32_t lbb = cfg_get_label_bb(b, s->as.label_stmt.name);
        cfg_finish_jump(b, lbb);
        b->cur_bb = lbb;
        cfg_lower_stmt(b, s->as.label_stmt.stmt);
        break;
    }
    case WASMICC_CSTMT_IF: {
        uint32_t then_bb = cfg_new_bb(b);
        uint32_t join_bb = cfg_new_bb(b);
        uint32_t else_bb = s->as.if_stmt.else_branch != NULL ? cfg_new_bb(b) : join_bb;
        if (b->bbs[b->cur_bb].term == WASMICC_TERM_NONE) {
            b->bbs[b->cur_bb].term = WASMICC_TERM_BRANCH;
            b->bbs[b->cur_bb].expr = s->as.if_stmt.cond;
            b->bbs[b->cur_bb].target = then_bb;
            b->bbs[b->cur_bb].else_target = else_bb;
        }
        b->cur_bb = then_bb;
        cfg_lower_stmt(b, s->as.if_stmt.then_branch);
        cfg_finish_jump(b, join_bb);
        if (s->as.if_stmt.else_branch != NULL) {
            b->cur_bb = else_bb;
            cfg_lower_stmt(b, s->as.if_stmt.else_branch);
            cfg_finish_jump(b, join_bb);
        }
        b->cur_bb = join_bb;
        break;
    }
    case WASMICC_CSTMT_WHILE: {
        uint32_t cond_bb = cfg_new_bb(b);
        uint32_t body_bb = cfg_new_bb(b);
        uint32_t exit_bb = cfg_new_bb(b);
        cfg_finish_jump(b, cond_bb);
        b->bbs[cond_bb].term = WASMICC_TERM_BRANCH;
        b->bbs[cond_bb].expr = s->as.while_stmt.cond;
        b->bbs[cond_bb].target = body_bb;
        b->bbs[cond_bb].else_target = exit_bb;

        b->break_bbs[b->break_depth++] = exit_bb;
        b->cont_bbs[b->cont_depth++] = cond_bb;
        b->cur_bb = body_bb;
        cfg_lower_stmt(b, s->as.while_stmt.body);
        cfg_finish_jump(b, cond_bb);
        b->cont_depth--;
        b->break_depth--;
        b->cur_bb = exit_bb;
        break;
    }
    case WASMICC_CSTMT_DO_WHILE: {
        uint32_t body_bb = cfg_new_bb(b);
        uint32_t cond_bb = cfg_new_bb(b);
        uint32_t exit_bb = cfg_new_bb(b);
        cfg_finish_jump(b, body_bb);

        b->break_bbs[b->break_depth++] = exit_bb;
        b->cont_bbs[b->cont_depth++] = cond_bb;
        b->cur_bb = body_bb;
        cfg_lower_stmt(b, s->as.while_stmt.body);
        cfg_finish_jump(b, cond_bb);
        b->cont_depth--;
        b->break_depth--;

        b->bbs[cond_bb].term = WASMICC_TERM_BRANCH;
        b->bbs[cond_bb].expr = s->as.while_stmt.cond;
        b->bbs[cond_bb].target = body_bb;
        b->bbs[cond_bb].else_target = exit_bb;
        b->cur_bb = exit_bb;
        break;
    }
    case WASMICC_CSTMT_FOR: {
        uint32_t cond_bb = cfg_new_bb(b);
        uint32_t body_bb = cfg_new_bb(b);
        uint32_t step_bb = cfg_new_bb(b);
        uint32_t exit_bb = cfg_new_bb(b);
        if (s->as.for_stmt.init != NULL) {
            cfg_lower_stmt(b, s->as.for_stmt.init);
        }
        cfg_finish_jump(b, cond_bb);
        if (s->as.for_stmt.cond != NULL) {
            b->bbs[cond_bb].term = WASMICC_TERM_BRANCH;
            b->bbs[cond_bb].expr = s->as.for_stmt.cond;
            b->bbs[cond_bb].target = body_bb;
            b->bbs[cond_bb].else_target = exit_bb;
        } else {
            b->bbs[cond_bb].term = WASMICC_TERM_JUMP;
            b->bbs[cond_bb].target = body_bb;
        }

        b->break_bbs[b->break_depth++] = exit_bb;
        b->cont_bbs[b->cont_depth++] = step_bb;
        b->cur_bb = body_bb;
        cfg_lower_stmt(b, s->as.for_stmt.body);
        cfg_finish_jump(b, step_bb);
        b->cont_depth--;
        b->break_depth--;

        b->cur_bb = step_bb;
        if (s->as.for_stmt.step != NULL) {
            wasmicc_c_stmt *es = (wasmicc_c_stmt *)wasmicc_arena_calloc(
                b->lctx->arena, 1u, sizeof(wasmicc_c_stmt));
            if (es != NULL) {
                es->kind = WASMICC_CSTMT_EXPR;
                es->as.expr_stmt.expr = s->as.for_stmt.step;
                cfg_add_stmt(b, es);
            }
        }
        cfg_finish_jump(b, cond_bb);
        b->cur_bb = exit_bb;
        break;
    }
    case WASMICC_CSTMT_SWITCH: {
        uint32_t disp_bb = cfg_new_bb(b);
        uint32_t exit_bb = cfg_new_bb(b);
        wasmicc_cfg_sw_ctx *sw = (wasmicc_cfg_sw_ctx *)wasmicc_arena_calloc(
            b->lctx->arena, 1u, sizeof(wasmicc_cfg_sw_ctx));
        sw->disp_bb = disp_bb;
        sw->default_bb = exit_bb;

        cfg_finish_jump(b, disp_bb);
        b->break_bbs[b->break_depth++] = exit_bb;
        b->sw_stack[b->sw_depth++] = sw;
        b->cur_bb = cfg_new_bb(b);
        cfg_lower_stmt(b, s->as.switch_stmt.body);
        cfg_finish_jump(b, exit_bb);
        b->sw_depth--;
        b->break_depth--;

        b->bbs[disp_bb].term = WASMICC_TERM_SWITCH;
        b->bbs[disp_bb].expr = s->as.switch_stmt.expr;
        b->bbs[disp_bb].sw_count = sw->count;
        b->bbs[disp_bb].sw_default = sw->default_bb;
        if (sw->count > 0u) {
            b->bbs[disp_bb].sw_vals = (int64_t *)wasmicc_arena_alloc(
                b->lctx->arena, sw->count * sizeof(int64_t));
            b->bbs[disp_bb].sw_bbs = (uint32_t *)wasmicc_arena_alloc(
                b->lctx->arena, sw->count * sizeof(uint32_t));
            memcpy(b->bbs[disp_bb].sw_vals, sw->vals, sw->count * sizeof(int64_t));
            memcpy(b->bbs[disp_bb].sw_bbs, sw->bbs, sw->count * sizeof(uint32_t));
        }
        b->cur_bb = exit_bb;
        break;
    }
    case WASMICC_CSTMT_CASE: {
        uint32_t cbb = cfg_new_bb(b);
        cfg_finish_jump(b, cbb);
        if (b->sw_depth > 0u) {
            wasmicc_cfg_sw_ctx *sw = b->sw_stack[b->sw_depth - 1u];
            if (s->as.case_stmt.is_default) {
                sw->has_default = 1;
                sw->default_bb = cbb;
            } else if (sw->count < 128u) {
                sw->vals[sw->count] = s->as.case_stmt.val;
                sw->bbs[sw->count] = cbb;
                sw->count++;
            }
        }
        b->cur_bb = cbb;
        cfg_lower_stmt(b, s->as.case_stmt.stmt);
        break;
    }
    }
}

static void lower_func_cfg(wasmicc_c_lower_ctx *ctx, const wasmicc_c_stmt *body)
{
    wasmicc_cfg_builder *b = (wasmicc_cfg_builder *)wasmicc_arena_calloc(
        ctx->arena, 1u, sizeof(wasmicc_cfg_builder));
    uint32_t pc_local;
    uint32_t exit_depth;
    uint32_t loop_depth;
    uint32_t *targets;
    size_t i;

    if (b == NULL) return;
    b->lctx = ctx;
    b->cur_bb = cfg_new_bb(b);
    cfg_lower_stmt(b, body);

    pc_local = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
    wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, 0);
    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, pc_local);

    /* Outer exit block */
    wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_BLOCK, WASMICC_IR_VOID);
    ctx->block_depth++;
    exit_depth = ctx->block_depth;

    /* Dispatch loop */
    wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_LOOP, WASMICC_IR_VOID);
    ctx->block_depth++;
    loop_depth = ctx->block_depth;

    /* Nested blocks for each basic block */
    for (i = 0u; i < b->bb_count; ++i) {
        wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_BLOCK, WASMICC_IR_VOID);
        ctx->block_depth++;
    }

    targets = (uint32_t *)wasmicc_arena_alloc(ctx->arena, b->bb_count * sizeof(uint32_t));
    for (i = 0u; i < b->bb_count; ++i) {
        targets[i] = (uint32_t)i;
    }
    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, pc_local);
    wasmicc_ir_emit_br_table(ctx->mod, ctx->cur_fn, targets, (uint32_t)b->bb_count, (uint32_t)(b->bb_count + 1u));

    for (i = 0u; i < b->bb_count; ++i) {
        const wasmicc_cfg_bb *bb = &b->bbs[i];
        size_t s;
        ctx->block_depth--;
        wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);

        for (s = 0u; s < bb->stmt_count; ++s) {
            lower_stmt(ctx, bb->stmts[s]);
        }

        switch (bb->term) {
        case WASMICC_TERM_NONE:
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BR, ctx->block_depth - exit_depth);
            break;
        case WASMICC_TERM_JUMP:
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)bb->target);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, pc_local);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BR, ctx->block_depth - loop_depth);
            break;
        case WASMICC_TERM_BRANCH:
            lower_expr(ctx, bb->expr);
            emit_to_cond_i32(ctx, bb->expr->type);
            wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_IF, WASMICC_IR_I32);
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)bb->target);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_ELSE);
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)bb->else_target);
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, pc_local);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BR, ctx->block_depth - loop_depth);
            break;
        case WASMICC_TERM_SWITCH: {
            uint32_t scrut = wasmicc_ir_func_add_local(ctx->cur_fn, WASMICC_IR_I32);
            size_t c;
            lower_expr(ctx, bb->expr);
            emit_cast(ctx, bb->expr->type, wasmicc_c_type_prim(WASMICC_CTYPE_INT));
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, scrut);
            for (c = 0u; c < bb->sw_count; ++c) {
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, scrut);
                wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)bb->sw_vals[c]);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_I32_EQ);
                wasmicc_ir_emit_block(ctx->mod, ctx->cur_fn, WASMICC_OP_IF, WASMICC_IR_VOID);
                wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)bb->sw_bbs[c]);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, pc_local);
                wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BR, (ctx->block_depth + 1u) - loop_depth);
                wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END);
            }
            wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)bb->sw_default);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_SET, pc_local);
            wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_BR, ctx->block_depth - loop_depth);
            break;
        }
        case WASMICC_TERM_RETURN:
            if (ctx->cur_sret_active) {
                if (bb->expr != NULL && ctx->cur_ret_type != NULL) {
                    wasmicc_ir_emit_u32(ctx->mod, ctx->cur_fn, WASMICC_OP_LOCAL_GET, 0u);
                    lower_expr(ctx, bb->expr);
                    wasmicc_ir_emit_i32(ctx->mod, ctx->cur_fn, WASMICC_OP_CONST_I32, (int32_t)ctx->cur_ret_type->size);
                    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_MEMORY_COPY);
                }
            } else if (bb->expr != NULL) {
                lower_expr(ctx, bb->expr);
                if (ctx->cur_ret_type != NULL) {
                    emit_cast(ctx, bb->expr->type, ctx->cur_ret_type);
                }
            }
            wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_RETURN);
            break;
        }
    }

    ctx->block_depth--;
    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END); /* end loop */
    ctx->block_depth--;
    wasmicc_ir_emit(ctx->mod, ctx->cur_fn, WASMICC_OP_END); /* end exit block */
}

static int eval_global_int(const wasmicc_c_expr *e, int64_t *out)
{
    int64_t l = 0, r = 0;
    if (e == NULL || out == NULL) return 0;
    switch (e->kind) {
    case WASMICC_CEXPR_INT_LIT:
        *out = e->as.int_lit.val;
        return 1;
    case WASMICC_CEXPR_SIZEOF_TYPE:
        *out = e->as.sizeof_op.target_type != NULL ? (int64_t)e->as.sizeof_op.target_type->size : 0;
        return 1;
    case WASMICC_CEXPR_SIZEOF_EXPR:
        *out = (e->as.sizeof_op.expr != NULL && e->as.sizeof_op.expr->type != NULL)
            ? (int64_t)e->as.sizeof_op.expr->type->size : 0;
        return 1;
    case WASMICC_CEXPR_CAST:
        return eval_global_int(e->as.cast.expr, out);
    case WASMICC_CEXPR_TERNARY:
        if (!eval_global_int(e->as.ternary.cond, &l)) return 0;
        return eval_global_int(l ? e->as.ternary.then_expr : e->as.ternary.else_expr, out);
    case WASMICC_CEXPR_UNARY:
        if (!eval_global_int(e->as.unary.operand, &l)) return 0;
        if (e->as.unary.op == WASMICC_CUNOP_POS) { *out = l; return 1; }
        if (e->as.unary.op == WASMICC_CUNOP_NEG) { *out = -l; return 1; }
        if (e->as.unary.op == WASMICC_CUNOP_NOT) { *out = !l; return 1; }
        if (e->as.unary.op == WASMICC_CUNOP_BITNOT) { *out = ~l; return 1; }
        return 0;
    case WASMICC_CEXPR_BINARY:
        if (!eval_global_int(e->as.binary.lhs, &l) || !eval_global_int(e->as.binary.rhs, &r)) return 0;
        switch (e->as.binary.op) {
        case WASMICC_CBIN_ADD: *out = l + r; return 1;
        case WASMICC_CBIN_SUB: *out = l - r; return 1;
        case WASMICC_CBIN_MUL: *out = l * r; return 1;
        case WASMICC_CBIN_DIV: *out = r != 0 ? l / r : 0; return 1;
        case WASMICC_CBIN_MOD: *out = r != 0 ? l % r : 0; return 1;
        case WASMICC_CBIN_SHL: *out = l << r; return 1;
        case WASMICC_CBIN_SHR: *out = l >> r; return 1;
        case WASMICC_CBIN_LT:  *out = l < r; return 1;
        case WASMICC_CBIN_LE:  *out = l <= r; return 1;
        case WASMICC_CBIN_GT:  *out = l > r; return 1;
        case WASMICC_CBIN_GE:  *out = l >= r; return 1;
        case WASMICC_CBIN_EQ:  *out = l == r; return 1;
        case WASMICC_CBIN_NE:  *out = l != r; return 1;
        case WASMICC_CBIN_BITAND: *out = l & r; return 1;
        case WASMICC_CBIN_BITXOR: *out = l ^ r; return 1;
        case WASMICC_CBIN_BITOR:  *out = l | r; return 1;
        case WASMICC_CBIN_LOGAND: *out = (l != 0 && r != 0); return 1;
        case WASMICC_CBIN_LOGOR:  *out = (l != 0 || r != 0); return 1;
        default: return 0;
        }
    default:
        return 0;
    }
}

static int eval_global_flt(const wasmicc_c_expr *e, double *out)
{
    double l = 0.0, r = 0.0;
    if (e == NULL || out == NULL) return 0;
    switch (e->kind) {
    case WASMICC_CEXPR_FLOAT_LIT:
        *out = e->as.float_lit.val;
        return 1;
    case WASMICC_CEXPR_INT_LIT:
        *out = (double)e->as.int_lit.val;
        return 1;
    case WASMICC_CEXPR_CAST:
        return eval_global_flt(e->as.cast.expr, out);
    case WASMICC_CEXPR_UNARY:
        if (!eval_global_flt(e->as.unary.operand, &l)) return 0;
        if (e->as.unary.op == WASMICC_CUNOP_POS) { *out = l; return 1; }
        if (e->as.unary.op == WASMICC_CUNOP_NEG) { *out = -l; return 1; }
        return 0;
    case WASMICC_CEXPR_BINARY:
        if (!eval_global_flt(e->as.binary.lhs, &l) || !eval_global_flt(e->as.binary.rhs, &r)) return 0;
        if (e->as.binary.op == WASMICC_CBIN_ADD) { *out = l + r; return 1; }
        if (e->as.binary.op == WASMICC_CBIN_SUB) { *out = l - r; return 1; }
        if (e->as.binary.op == WASMICC_CBIN_MUL) { *out = l * r; return 1; }
        if (e->as.binary.op == WASMICC_CBIN_DIV) { *out = r != 0.0 ? l / r : 0.0; return 1; }
        return 0;
    default:
        return 0;
    }
}

static void write_global_scalar(
    wasmicc_c_lower_ctx *ctx,
    uint32_t data_id,
    uint8_t *buf,
    uint32_t buf_sz,
    uint32_t offset,
    const wasmicc_c_field *field,
    const wasmicc_c_type *ty,
    const wasmicc_c_expr *val
);

/** Emit a file-scope compound literal as its own data object and point data_id+offset at it. */
static void write_global_compound_ptr(
    wasmicc_c_lower_ctx *ctx,
    uint32_t data_id,
    uint32_t offset,
    const wasmicc_c_expr *lit
)
{
    const wasmicc_c_type *cty = lit->as.compound_lit.target_type;
    uint32_t csz = (cty != NULL && cty->size > 0u) ? cty->size : 4u;
    uint32_t cal = (cty != NULL && cty->align > 0u) ? cty->align : 4u;
    uint8_t *zbuf = (uint8_t *)wasmicc_arena_calloc(ctx->arena, csz, 1u);
    uint32_t cid = wasmicc_ir_add_data_obj(ctx->mod, NULL, 1, 0, zbuf, csz, cal);
    if (cid < ctx->mod->data_obj_count && ctx->mod->data_objs[cid].bytes != NULL &&
        lit->as.compound_lit.init != NULL) {
        const wasmicc_c_expr *ce = lit->as.compound_lit.init;
        uint8_t *cbuf = ctx->mod->data_objs[cid].bytes;
        if (ce->kind == WASMICC_CEXPR_INIT_LIST) {
            size_t k;
            for (k = 0u; k < ce->as.init_list.item_count; ++k) {
                const wasmicc_c_init_item *it = &ce->as.init_list.items[k];
                write_global_scalar(ctx, cid, cbuf, csz, it->offset, it->field, it->target_type, it->value);
            }
        } else {
            write_global_scalar(ctx, cid, cbuf, csz, 0u, NULL, cty, ce);
        }
    }
    wasmicc_ir_data_add_reloc(ctx->mod, data_id, offset, WASMICC_RELOC_DATA, cid, 0u);
}

static void write_global_scalar(
    wasmicc_c_lower_ctx *ctx,
    uint32_t data_id,
    uint8_t *buf,
    uint32_t buf_sz,
    uint32_t offset,
    const wasmicc_c_field *field,
    const wasmicc_c_type *ty,
    const wasmicc_c_expr *val
)
{
    int64_t iv = 0;
    double fv = 0.0;
    int have_int = 0;
    int have_flt = 0;

    if (val == NULL || buf == NULL) {
        return;
    }
    while (val->kind == WASMICC_CEXPR_CAST && val->as.cast.expr != NULL) {
        val = val->as.cast.expr;
    }

    if (val->kind == WASMICC_CEXPR_STR_LIT) {
        if (ty != NULL && ty->kind == WASMICC_CTYPE_ARRAY) {
            uint32_t csz = (uint32_t)(val->as.str_lit.len + 1u);
            if (offset < buf_sz) {
                if (offset + csz > buf_sz) csz = buf_sz - offset;
                memcpy(buf + offset, val->as.str_lit.bytes, csz);
            }
        } else if (ctx != NULL) {
            uint32_t str_id = wasmicc_ir_add_data(
                ctx->mod, val->as.str_lit.bytes, val->as.str_lit.len + 1u, 1u);
            wasmicc_ir_data_add_reloc(ctx->mod, data_id, offset, WASMICC_RELOC_DATA, str_id, 0u);
        }
        return;
    }

    if (val->kind == WASMICC_CEXPR_COMPOUND_LIT && ctx != NULL && ty != NULL && ty->kind == WASMICC_CTYPE_PTR &&
        val->as.compound_lit.target_type != NULL &&
        val->as.compound_lit.target_type->kind == WASMICC_CTYPE_ARRAY) {
        /* static int *gp = (int[]){...}: the array literal decays to its address. */
        write_global_compound_ptr(ctx, data_id, offset, val);
        return;
    }

    if (val->kind == WASMICC_CEXPR_IDENT && val->as.ident.sym != NULL && ctx != NULL) {
        wasmicc_c_sym_map *m = find_sym_map(ctx, val->as.ident.sym);
        if (m != NULL) {
            if (val->as.ident.sym->kind == WASMICC_CSYM_FUNC) {
                wasmicc_ir_data_add_reloc(ctx->mod, data_id, offset, WASMICC_RELOC_FUNC, m->id, 0u);
                return;
            }
            if (val->as.ident.sym->kind == WASMICC_CSYM_GLOBAL &&
                val->as.ident.sym->type != NULL &&
                val->as.ident.sym->type->kind == WASMICC_CTYPE_ARRAY) {
                wasmicc_ir_data_add_reloc(ctx->mod, data_id, offset, WASMICC_RELOC_DATA, m->id, 0u);
                return;
            }
        }
    }

    if (val->kind == WASMICC_CEXPR_UNARY && val->as.unary.op == WASMICC_CUNOP_ADDR &&
        val->as.unary.operand != NULL && ctx != NULL) {
        const wasmicc_c_expr *opnd = val->as.unary.operand;
        uint32_t addend = 0u;
        if (opnd->kind == WASMICC_CEXPR_COMPOUND_LIT) {
            write_global_compound_ptr(ctx, data_id, offset, opnd);
            return;
        }
        for (;;) {
            if (opnd->kind == WASMICC_CEXPR_MEMBER && !opnd->as.member.is_arrow &&
                opnd->as.member.field != NULL) {
                addend += opnd->as.member.field->offset;
                opnd = opnd->as.member.base;
            } else if (opnd->kind == WASMICC_CEXPR_INDEX && opnd->as.index_op.base != NULL) {
                int64_t idx = 0;
                uint32_t esz = (opnd->type != NULL && opnd->type->size > 0u) ? opnd->type->size : 1u;
                if (eval_global_int(opnd->as.index_op.index, &idx)) {
                    addend += (uint32_t)((int32_t)idx * (int32_t)esz);
                }
                opnd = opnd->as.index_op.base;
            } else {
                break;
            }
        }
        if (opnd->kind == WASMICC_CEXPR_IDENT && opnd->as.ident.sym != NULL) {
            wasmicc_c_sym_map *m = find_sym_map(ctx, opnd->as.ident.sym);
            if (m != NULL) {
                if (opnd->as.ident.sym->kind == WASMICC_CSYM_FUNC) {
                    wasmicc_ir_data_add_reloc(ctx->mod, data_id, offset, WASMICC_RELOC_FUNC, m->id, 0u);
                    return;
                }
                if (opnd->as.ident.sym->kind == WASMICC_CSYM_GLOBAL) {
                    wasmicc_ir_data_add_reloc(ctx->mod, data_id, offset, WASMICC_RELOC_DATA, m->id, addend);
                    return;
                }
            }
        }
    }

    if (eval_global_int(val, &iv)) {
        have_int = 1;
    } else if (eval_global_flt(val, &fv)) {
        have_flt = 1;
    }

    if (field != NULL && field->is_bitfield && have_int) {
        uint32_t usz = (ty != NULL && ty->size > 0u) ? ty->size : 4u;
        uint64_t cur = 0u;
        uint64_t vmask = (field->bit_width >= 64u) ? ~0ULL : ((1ULL << field->bit_width) - 1ULL);
        uint64_t fmask = vmask << field->bit_offset;
        if (offset + usz <= buf_sz) {
            memcpy(&cur, buf + offset, usz <= 8u ? usz : 8u);
            cur = (cur & ~fmask) | (((uint64_t)iv & vmask) << field->bit_offset);
            memcpy(buf + offset, &cur, usz <= 8u ? usz : 8u);
        }
        return;
    }

    if (ty != NULL && ty->kind == WASMICC_CTYPE_FLOAT) {
        float f32 = have_flt ? (float)fv : (have_int ? (float)iv : 0.0f);
        if (offset + 4u <= buf_sz) memcpy(buf + offset, &f32, 4u);
    } else if (ty != NULL && ty->kind == WASMICC_CTYPE_DOUBLE) {
        double f64 = have_flt ? fv : (have_int ? (double)iv : 0.0);
        if (offset + 8u <= buf_sz) memcpy(buf + offset, &f64, 8u);
    } else if (have_int) {
        uint32_t tsz = (ty != NULL && ty->size > 0u) ? ty->size : 4u;
        if (offset + tsz <= buf_sz) {
            memcpy(buf + offset, &iv, tsz <= 8u ? tsz : 8u);
        }
    }
}

int wasmicc_c_lower(
    wasmicc_arena *arena,
    wasmicc_diag_list *diags,
    const wasmicc_c_tu *tu,
    int debug_info,
    int trap_signed_overflow,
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
    ctx.debug_info = debug_info;
    ctx.trap_signed_overflow = trap_signed_overflow;
    wasmicc_ir_module_init(out_mod, arena);
    out_mod->debug_info = debug_info;

    /* Pass 1A: register globals and functions/imports. */
    for (i = 0u; i < tu->decl_count; ++i) {
        const wasmicc_c_decl *d = tu->decls[i];
        if (d->kind == WASMICC_CDECL_GLOBAL_VAR && d->sym != NULL) {
            uint32_t sz = (d->sym->type != NULL && d->sym->type->size > 0u) ? d->sym->type->size : 4u;
            uint32_t al = (d->sym->type != NULL && d->sym->type->align > 0u) ? d->sym->type->align : 4u;
            if (d->sym->explicit_align > al) al = d->sym->explicit_align;
            uint8_t *buf;
            uint32_t addr;
            int is_ext;
            if (d->sym->is_extern && d->sym->name != NULL &&
                (strcmp(d->sym->name, "__heap_base") == 0 || strcmp(d->sym->name, "__data_end") == 0)) {
                continue;
            }
            is_ext = d->sym->is_extern && d->init == NULL;
            {
                uint32_t existing = UINT32_MAX;
                size_t j;
                if (d->sym->name != NULL) {
                    for (j = 0u; j < out_mod->data_obj_count; ++j) {
                        if (out_mod->data_objs[j].name != NULL &&
                            strcmp(out_mod->data_objs[j].name, d->sym->name) == 0 &&
                            !out_mod->data_objs[j].is_static && !d->sym->is_static) {
                            existing = (uint32_t)j;
                            break;
                        }
                    }
                }
                if (existing != UINT32_MAX) {
                    wasmicc_ir_data_obj *eobj = &out_mod->data_objs[existing];
                    if (d->init != NULL || (!is_ext && eobj->is_extern)) {
                        eobj->is_extern = 0;
                        if (sz > eobj->size || eobj->bytes == NULL) {
                            eobj->size = sz;
                            eobj->bytes = (uint8_t *)wasmicc_arena_calloc(arena, sz, 1u);
                        }
                        if (al > eobj->align) eobj->align = al;
                    }
                    add_sym_map(&ctx, d->sym, existing, 0);
                    continue;
                }
            }
            buf = is_ext ? NULL : (uint8_t *)wasmicc_arena_calloc(arena, sz, 1u);
            addr = wasmicc_ir_add_data_obj(
                out_mod, d->sym->name, d->sym->is_static, is_ext, buf, sz, al);
            if (debug_info && addr < out_mod->data_obj_count) {
                out_mod->data_objs[addr].type_name = c_type_name(d->sym->type);
            }
            add_sym_map(&ctx, d->sym, addr, 0);
        } else if (d->kind == WASMICC_CDECL_FUNC && d->sym != NULL) {
            const wasmicc_c_type *fty = d->sym->type;
            int has_sret = (fty != NULL && is_aggregate_type(fty->ret));
            wasmicc_ir_vtype *ptypes = NULL;
            size_t pcount = fty != NULL ? fty->param_count : 0u;
            size_t ir_pcount = (has_sret ? 1u : 0u) + pcount + ((fty != NULL && fty->is_variadic) ? 1u : 0u);
            wasmicc_ir_vtype rtype = has_sret ? WASMICC_IR_VOID : (fty != NULL ? type_to_ir(fty->ret) : WASMICC_IR_VOID);
            size_t p;
            wasmicc_ir_func *fn;

            if (d->body == NULL && d->import_module == NULL) {
                int has_def = 0;
                size_t j;
                for (j = 0u; j < tu->decl_count; ++j) {
                    const wasmicc_c_decl *d2 = tu->decls[j];
                    if (d2 != d && d2->kind == WASMICC_CDECL_FUNC && d2->sym != NULL &&
                        d2->sym->name != NULL && d->sym->name != NULL &&
                        strcmp(d2->sym->name, d->sym->name) == 0 &&
                        (d2->body != NULL || d2->import_module != NULL)) {
                        has_def = 1;
                        break;
                    }
                }
                if (has_def) {
                    continue;
                }
            }

            if (ir_pcount > 0u) {
                size_t idx = 0u;
                ptypes = (wasmicc_ir_vtype *)wasmicc_arena_alloc(
                    arena, ir_pcount * sizeof(wasmicc_ir_vtype));
                if (has_sret) {
                    ptypes[idx++] = WASMICC_IR_I32;
                }
                for (p = 0u; p < pcount; ++p) {
                    ptypes[idx++] = type_to_ir(fty->params[p]);
                }
                if (fty != NULL && fty->is_variadic) {
                    ptypes[idx++] = WASMICC_IR_I32;
                }
            }

            if (d->body == NULL && d->import_module != NULL && d->import_name != NULL) {
                fn = wasmicc_ir_add_import(
                    out_mod, d->sym->name, d->import_module, d->import_name, ptypes, ir_pcount, rtype);
            } else if (d->body == NULL) {
                fn = wasmicc_ir_add_extern_func(
                    out_mod, d->sym->name, ptypes, ir_pcount, rtype);
            } else {
                const char *exp = d->export_name;
                if (exp == NULL && !d->sym->is_static && strcmp(d->sym->name, "main") == 0) {
                    exp = "main";
                }
                fn = wasmicc_ir_add_func(out_mod, d->sym->name, exp, ptypes, ir_pcount, rtype);
                if (fn != NULL) {
                    fn->is_static = d->sym->is_static;
                }
            }
            if (fn != NULL) {
                add_sym_map(&ctx, d->sym, fn->index, 0);
            }
        }
    }

    /* Pass 1B: populate global initializers and relocations (after all syms are registered). */
    for (i = 0u; i < tu->decl_count; ++i) {
        const wasmicc_c_decl *d = tu->decls[i];
        if (d->kind == WASMICC_CDECL_GLOBAL_VAR && d->sym != NULL && d->init != NULL) {
            wasmicc_c_sym_map *gmap = find_sym_map(&ctx, d->sym);
            wasmicc_ir_data_obj *obj;
            if (gmap == NULL || gmap->id >= out_mod->data_obj_count) continue;
            obj = &out_mod->data_objs[gmap->id];
            if (obj->is_extern || obj->bytes == NULL) continue;
            if (d->init->kind == WASMICC_CEXPR_INIT_LIST) {
                size_t k;
                for (k = 0u; k < d->init->as.init_list.item_count; ++k) {
                    const wasmicc_c_init_item *it = &d->init->as.init_list.items[k];
                    write_global_scalar(
                        &ctx, obj->id, obj->bytes, obj->size,
                        it->offset, it->field, it->target_type, it->value);
                }
            } else {
                write_global_scalar(
                    &ctx, obj->id, obj->bytes, obj->size,
                    0u, NULL, d->sym->type, d->init);
            }
        }
    }

    /* Pass 2: lower function bodies. */
    for (i = 0u; i < tu->decl_count; ++i) {
        const wasmicc_c_decl *d = tu->decls[i];
        if (d->kind == WASMICC_CDECL_FUNC && d->body != NULL && d->sym != NULL) {
            wasmicc_c_sym_map *fmap = find_sym_map(&ctx, d->sym);
            const wasmicc_c_type *fty = d->sym->type;
            uint32_t p_off;
            size_t p;
            if (fmap == NULL) continue;
            ctx.cur_fn = out_mod->funcs[fmap->id];
            ctx.block_depth = 0u;
            ctx.loop_depth = 0u;
            ctx.break_depth = 0u;
            ctx.cur_ret_type = fty != NULL ? fty->ret : NULL;
            ctx.cur_sret_active = is_aggregate_type(ctx.cur_ret_type);
            p_off = ctx.cur_sret_active ? 1u : 0u;
            ctx.cur_va_param = (uint32_t)d->param_count + p_off;

            for (p = 0u; p < d->param_count; ++p) {
                const wasmicc_c_sym *psym = d->params[p];
                uint32_t param_ir_idx = (uint32_t)p + p_off;
                if (psym == NULL) continue;
                if (is_aggregate_type(psym->type)) {
                    uint32_t sz = psym->type->size > 0u ? psym->type->size : 4u;
                    uint32_t al = psym->type->align > 0u ? psym->type->align : 4u;
                    uint32_t off = wasmicc_ir_func_alloc_frame(ctx.cur_fn, sz, al);
                    add_sym_map(&ctx, psym, off, 1);
                    wasmicc_ir_emit_u32(out_mod, ctx.cur_fn, WASMICC_OP_FRAME_ADDR, off);
                    wasmicc_ir_emit_u32(out_mod, ctx.cur_fn, WASMICC_OP_LOCAL_GET, param_ir_idx);
                    wasmicc_ir_emit_i32(out_mod, ctx.cur_fn, WASMICC_OP_CONST_I32, (int32_t)sz);
                    wasmicc_ir_emit(out_mod, ctx.cur_fn, WASMICC_OP_MEMORY_COPY);
                } else if (psym->addr_taken) {
                    uint32_t sz = (psym->type != NULL && psym->type->size > 0u) ? psym->type->size : 4u;
                    uint32_t al = (psym->type != NULL && psym->type->align > 0u) ? psym->type->align : 4u;
                    uint32_t off = wasmicc_ir_func_alloc_frame(ctx.cur_fn, sz, al);
                    add_sym_map(&ctx, psym, off, 1);
                    wasmicc_ir_emit_u32(out_mod, ctx.cur_fn, WASMICC_OP_FRAME_ADDR, off);
                    wasmicc_ir_emit_u32(out_mod, ctx.cur_fn, WASMICC_OP_LOCAL_GET, param_ir_idx);
                    emit_store_for_type(&ctx, psym->type);
                } else {
                    add_sym_map(&ctx, psym, param_ir_idx, 0);
                }
            }

            if (func_needs_cfg(d->body)) {
                lower_func_cfg(&ctx, d->body);
            } else {
                lower_stmt(&ctx, d->body);
            }
        }
    }

    return diags == NULL || wasmicc_diag_error_count(diags) == 0u;
}
