#include "wasm_emit/wasm_emit.h"

#include <string.h>

typedef struct wasmicc_byte_buf {
    wasmicc_arena *arena;
    uint8_t *data;
    size_t len;
    size_t cap;
} wasmicc_byte_buf;

static void buf_init(wasmicc_byte_buf *b, wasmicc_arena *arena, size_t init_cap)
{
    b->arena = arena;
    b->len = 0u;
    b->cap = init_cap > 0u ? init_cap : 256u;
    b->data = (uint8_t *)wasmicc_arena_alloc(arena, b->cap);
    if (b->data == NULL) {
        b->cap = 0u;
    }
}

static void buf_ensure(wasmicc_byte_buf *b, size_t extra)
{
    size_t needed = b->len + extra;
    if (needed <= b->cap) {
        return;
    }
    {
        size_t nc = b->cap == 0u ? 256u : b->cap * 2u;
        uint8_t *nd;
        while (nc < needed) {
            nc *= 2u;
        }
        nd = (uint8_t *)wasmicc_arena_alloc(b->arena, nc);
        if (nd == NULL) {
            return;
        }
        if (b->len > 0u && b->data != NULL) {
            memcpy(nd, b->data, b->len);
        }
        b->data = nd;
        b->cap = nc;
    }
}

static void buf_u8(wasmicc_byte_buf *b, uint8_t v)
{
    buf_ensure(b, 1u);
    if (b->len < b->cap) {
        b->data[b->len++] = v;
    }
}

static void buf_bytes(wasmicc_byte_buf *b, const void *src, size_t len)
{
    if (len == 0u || src == NULL) {
        return;
    }
    buf_ensure(b, len);
    if (b->len + len <= b->cap) {
        memcpy(b->data + b->len, src, len);
        b->len += len;
    }
}

static void buf_uleb128(wasmicc_byte_buf *b, uint32_t v)
{
    do {
        uint8_t byte = (uint8_t)(v & 0x7fu);
        v >>= 7u;
        if (v != 0u) {
            byte |= 0x80u;
        }
        buf_u8(b, byte);
    } while (v != 0u);
}

static void buf_sleb128_i32(wasmicc_byte_buf *b, int32_t v)
{
    int more = 1;
    while (more) {
        uint8_t byte = (uint8_t)(v & 0x7f);
        v >>= 7;
        if ((v == 0 && (byte & 0x40u) == 0u) || (v == -1 && (byte & 0x40u) != 0u)) {
            more = 0;
        } else {
            byte |= 0x80u;
        }
        buf_u8(b, byte);
    }
}

static void buf_sleb128_i64(wasmicc_byte_buf *b, int64_t v)
{
    int more = 1;
    while (more) {
        uint8_t byte = (uint8_t)(v & 0x7f);
        v >>= 7;
        if ((v == 0 && (byte & 0x40u) == 0u) || (v == -1 && (byte & 0x40u) != 0u)) {
            more = 0;
        } else {
            byte |= 0x80u;
        }
        buf_u8(b, byte);
    }
}

static void buf_str(wasmicc_byte_buf *b, const char *s)
{
    uint32_t len = s != NULL ? (uint32_t)strlen(s) : 0u;
    buf_uleb128(b, len);
    if (len > 0u) {
        buf_bytes(b, s, len);
    }
}

static void buf_section(wasmicc_byte_buf *out, uint8_t id, const wasmicc_byte_buf *sec)
{
    buf_u8(out, id);
    buf_uleb128(out, (uint32_t)sec->len);
    buf_bytes(out, sec->data, sec->len);
}

static uint8_t encode_valtype(wasmicc_ir_vtype ty)
{
    switch (ty) {
    case WASMICC_IR_I32: return 0x7fu;
    case WASMICC_IR_I64: return 0x7eu;
    case WASMICC_IR_F32: return 0x7du;
    case WASMICC_IR_F64: return 0x7cu;
    case WASMICC_IR_V128: return 0x7bu;
    default:             return 0x40u;
    }
}

typedef struct wasmicc_sig_entry {
    const wasmicc_ir_vtype *params;
    size_t param_count;
    wasmicc_ir_vtype ret_type;
} wasmicc_sig_entry;

static uint32_t intern_sig(
    wasmicc_sig_entry *sigs,
    size_t *sig_count,
    const wasmicc_ir_vtype *params,
    size_t param_count,
    wasmicc_ir_vtype ret_type
)
{
    size_t i;
    for (i = 0u; i < *sig_count; ++i) {
        if (sigs[i].param_count == param_count && sigs[i].ret_type == ret_type) {
            if (param_count == 0u ||
                memcmp(sigs[i].params, params, param_count * sizeof(wasmicc_ir_vtype)) == 0) {
                return (uint32_t)i;
            }
        }
    }
    sigs[*sig_count].params = params;
    sigs[*sig_count].param_count = param_count;
    sigs[*sig_count].ret_type = ret_type;
    return (uint32_t)(*sig_count)++;
}

static void emit_restore_sp(wasmicc_byte_buf *code, uint32_t fp_local, uint32_t aligned_frame)
{
    buf_u8(code, 0x20u); /* local.get */
    buf_uleb128(code, fp_local);
    buf_u8(code, 0x41u); /* i32.const */
    buf_sleb128_i32(code, (int32_t)aligned_frame);
    buf_u8(code, 0x6au); /* i32.add */
    buf_u8(code, 0x24u); /* global.set */
    buf_uleb128(code, 0u);
}

static void emit_func_body(
    wasmicc_arena *arena,
    const wasmicc_ir_func *fn,
    const uint32_t *func_idx_map,
    const uint32_t *indirect_type_idx,
    const uint32_t *data_obj_addr,
    const uint32_t *func_table_slot,
    uint32_t data_end,
    uint32_t heap_base,
    int debug_info,
    wasmicc_byte_buf *out_body
)
{
    wasmicc_byte_buf code;
    int has_frame = fn->frame_size > 0u;
    uint32_t aligned_frame = has_frame ? ((fn->frame_size + 15u) & ~15u) : 0u;
    uint32_t fp_local = (uint32_t)(fn->param_count + fn->local_count);
    int need_ret_local = has_frame && (fn->ret_type != WASMICC_IR_VOID);
    uint32_t ret_local = fp_local + 1u;
    size_t total_locals = fn->local_count + (has_frame ? 1u : 0u) + (need_ret_local ? 1u : 0u);
    size_t i;

    buf_init(&code, arena, 256u);

    /* Locals vector */
    buf_uleb128(&code, (uint32_t)total_locals);
    for (i = 0u; i < fn->local_count; ++i) {
        buf_uleb128(&code, 1u);
        buf_u8(&code, encode_valtype(fn->local_types[i]));
    }
    if (has_frame) {
        buf_uleb128(&code, 1u);
        buf_u8(&code, 0x7fu); /* i32 fp_local */
    }
    if (need_ret_local) {
        buf_uleb128(&code, 1u);
        buf_u8(&code, encode_valtype(fn->ret_type));
    }

    /* Shadow stack prologue */
    if (has_frame) {
        if (debug_info) {
            buf_u8(&code, 0x23u); /* global.get 0 */
            buf_uleb128(&code, 0u);
            buf_u8(&code, 0x41u); /* i32.const (aligned_frame + 16) */
            buf_sleb128_i32(&code, (int32_t)(aligned_frame + 16u));
            buf_u8(&code, 0x49u); /* i32.lt_u */
            buf_u8(&code, 0x04u); /* if void */
            buf_u8(&code, 0x40u);
            buf_u8(&code, 0x00u); /* unreachable */
            buf_u8(&code, 0x0bu); /* end */
        }
        buf_u8(&code, 0x23u); /* global.get 0 */
        buf_uleb128(&code, 0u);
        buf_u8(&code, 0x41u); /* i32.const */
        buf_sleb128_i32(&code, (int32_t)aligned_frame);
        buf_u8(&code, 0x6bu); /* i32.sub */
        buf_u8(&code, 0x22u); /* local.tee */
        buf_uleb128(&code, fp_local);
        buf_u8(&code, 0x24u); /* global.set 0 */
        buf_uleb128(&code, 0u);
    }

    /* Instructions */
    for (i = 0u; i < fn->op_count; ++i) {
        const wasmicc_ir_op *op = &fn->ops[i];
        switch (op->kind) {
        case WASMICC_OP_CONST_I32:
            buf_u8(&code, 0x41u);
            buf_sleb128_i32(&code, op->imm.i32);
            break;
        case WASMICC_OP_CONST_I64:
            buf_u8(&code, 0x42u);
            buf_sleb128_i64(&code, op->imm.i64);
            break;
        case WASMICC_OP_LOCAL_GET:
            buf_u8(&code, 0x20u);
            buf_uleb128(&code, op->imm.u32);
            break;
        case WASMICC_OP_LOCAL_SET:
            buf_u8(&code, 0x21u);
            buf_uleb128(&code, op->imm.u32);
            break;
        case WASMICC_OP_LOCAL_TEE:
            buf_u8(&code, 0x22u);
            buf_uleb128(&code, op->imm.u32);
            break;
        case WASMICC_OP_FRAME_ADDR:
            buf_u8(&code, 0x20u);
            buf_uleb128(&code, fp_local);
            if (op->imm.u32 != 0u) {
                buf_u8(&code, 0x41u);
                buf_sleb128_i32(&code, (int32_t)op->imm.u32);
                buf_u8(&code, 0x6au);
            }
            break;
        case WASMICC_OP_DATA_ADDR:
            buf_u8(&code, 0x41u);
            buf_sleb128_i32(&code, (int32_t)(data_obj_addr != NULL ? data_obj_addr[op->imm.u32] : op->imm.u32));
            break;
        case WASMICC_OP_FUNC_ADDR:
            buf_u8(&code, 0x41u);
            buf_sleb128_i32(&code, (int32_t)(func_table_slot != NULL ? func_table_slot[op->imm.u32] : 0u));
            break;
        case WASMICC_OP_MEMORY_SIZE:
            buf_u8(&code, 0x3fu);
            buf_u8(&code, 0x00u);
            break;
        case WASMICC_OP_MEMORY_GROW:
            buf_u8(&code, 0x40u);
            buf_u8(&code, 0x00u);
            break;
        case WASMICC_OP_DATA_END:
            buf_u8(&code, 0x41u);
            buf_sleb128_i32(&code, (int32_t)data_end);
            break;
        case WASMICC_OP_HEAP_BASE:
            buf_u8(&code, 0x41u);
            buf_sleb128_i32(&code, (int32_t)heap_base);
            break;

        case WASMICC_OP_LOAD_I8_S:  buf_u8(&code, 0x2cu); buf_u8(&code, 0u); buf_u8(&code, 0u); break;
        case WASMICC_OP_LOAD_I8_U:  buf_u8(&code, 0x2du); buf_u8(&code, 0u); buf_u8(&code, 0u); break;
        case WASMICC_OP_LOAD_I16_S: buf_u8(&code, 0x2eu); buf_u8(&code, 1u); buf_u8(&code, 0u); break;
        case WASMICC_OP_LOAD_I16_U: buf_u8(&code, 0x2fu); buf_u8(&code, 1u); buf_u8(&code, 0u); break;
        case WASMICC_OP_LOAD_I32:   buf_u8(&code, 0x28u); buf_u8(&code, 2u); buf_u8(&code, 0u); break;
        case WASMICC_OP_LOAD_I64:   buf_u8(&code, 0x29u); buf_u8(&code, 3u); buf_u8(&code, 0u); break;

        case WASMICC_OP_STORE_I8:   buf_u8(&code, 0x3au); buf_u8(&code, 0u); buf_u8(&code, 0u); break;
        case WASMICC_OP_STORE_I16:  buf_u8(&code, 0x3bu); buf_u8(&code, 1u); buf_u8(&code, 0u); break;
        case WASMICC_OP_STORE_I32:  buf_u8(&code, 0x36u); buf_u8(&code, 2u); buf_u8(&code, 0u); break;
        case WASMICC_OP_STORE_I64:  buf_u8(&code, 0x37u); buf_u8(&code, 3u); buf_u8(&code, 0u); break;

        case WASMICC_OP_I32_EQZ:   buf_u8(&code, 0x45u); break;
        case WASMICC_OP_I32_EQ:    buf_u8(&code, 0x46u); break;
        case WASMICC_OP_I32_NE:    buf_u8(&code, 0x47u); break;
        case WASMICC_OP_I32_LT_S:  buf_u8(&code, 0x48u); break;
        case WASMICC_OP_I32_LT_U:  buf_u8(&code, 0x49u); break;
        case WASMICC_OP_I32_GT_S:  buf_u8(&code, 0x4au); break;
        case WASMICC_OP_I32_GT_U:  buf_u8(&code, 0x4bu); break;
        case WASMICC_OP_I32_LE_S:  buf_u8(&code, 0x4cu); break;
        case WASMICC_OP_I32_LE_U:  buf_u8(&code, 0x4du); break;
        case WASMICC_OP_I32_GE_S:  buf_u8(&code, 0x4eu); break;
        case WASMICC_OP_I32_GE_U:  buf_u8(&code, 0x4fu); break;

        case WASMICC_OP_I64_EQZ:   buf_u8(&code, 0x50u); break;
        case WASMICC_OP_I64_EQ:    buf_u8(&code, 0x51u); break;
        case WASMICC_OP_I64_NE:    buf_u8(&code, 0x52u); break;
        case WASMICC_OP_I64_LT_S:  buf_u8(&code, 0x53u); break;
        case WASMICC_OP_I64_LT_U:  buf_u8(&code, 0x54u); break;
        case WASMICC_OP_I64_GT_S:  buf_u8(&code, 0x55u); break;
        case WASMICC_OP_I64_GT_U:  buf_u8(&code, 0x56u); break;
        case WASMICC_OP_I64_LE_S:  buf_u8(&code, 0x57u); break;
        case WASMICC_OP_I64_LE_U:  buf_u8(&code, 0x58u); break;
        case WASMICC_OP_I64_GE_S:  buf_u8(&code, 0x59u); break;
        case WASMICC_OP_I64_GE_U:  buf_u8(&code, 0x5au); break;

        case WASMICC_OP_I32_ADD:   buf_u8(&code, 0x6au); break;
        case WASMICC_OP_I32_SUB:   buf_u8(&code, 0x6bu); break;
        case WASMICC_OP_I32_MUL:   buf_u8(&code, 0x6cu); break;
        case WASMICC_OP_I32_DIV_S: buf_u8(&code, 0x6du); break;
        case WASMICC_OP_I32_DIV_U: buf_u8(&code, 0x6eu); break;
        case WASMICC_OP_I32_REM_S: buf_u8(&code, 0x6fu); break;
        case WASMICC_OP_I32_REM_U: buf_u8(&code, 0x70u); break;
        case WASMICC_OP_I32_AND:   buf_u8(&code, 0x71u); break;
        case WASMICC_OP_I32_OR:    buf_u8(&code, 0x72u); break;
        case WASMICC_OP_I32_XOR:   buf_u8(&code, 0x73u); break;
        case WASMICC_OP_I32_SHL:   buf_u8(&code, 0x74u); break;
        case WASMICC_OP_I32_SHR_S: buf_u8(&code, 0x75u); break;
        case WASMICC_OP_I32_SHR_U: buf_u8(&code, 0x76u); break;

        case WASMICC_OP_I64_ADD:   buf_u8(&code, 0x7cu); break;
        case WASMICC_OP_I64_SUB:   buf_u8(&code, 0x7du); break;
        case WASMICC_OP_I64_MUL:   buf_u8(&code, 0x7eu); break;
        case WASMICC_OP_I64_DIV_S: buf_u8(&code, 0x7fu); break;
        case WASMICC_OP_I64_DIV_U: buf_u8(&code, 0x80u); break;
        case WASMICC_OP_I64_REM_S: buf_u8(&code, 0x81u); break;
        case WASMICC_OP_I64_REM_U: buf_u8(&code, 0x82u); break;
        case WASMICC_OP_I64_AND:   buf_u8(&code, 0x83u); break;
        case WASMICC_OP_I64_OR:    buf_u8(&code, 0x84u); break;
        case WASMICC_OP_I64_XOR:   buf_u8(&code, 0x85u); break;
        case WASMICC_OP_I64_SHL:   buf_u8(&code, 0x86u); break;
        case WASMICC_OP_I64_SHR_S: buf_u8(&code, 0x87u); break;
        case WASMICC_OP_I64_SHR_U: buf_u8(&code, 0x88u); break;

        case WASMICC_OP_I32_WRAP_I64:     buf_u8(&code, 0xa7u); break;
        case WASMICC_OP_I64_EXTEND_I32_S: buf_u8(&code, 0xacu); break;
        case WASMICC_OP_I64_EXTEND_I32_U: buf_u8(&code, 0xadu); break;
        case WASMICC_OP_I32_EXTEND8_S:    buf_u8(&code, 0xc0u); break;
        case WASMICC_OP_I32_EXTEND16_S:   buf_u8(&code, 0xc1u); break;

        case WASMICC_OP_CONST_F32: {
            uint8_t fbytes[4];
            memcpy(fbytes, &op->imm.f32, 4u);
            buf_u8(&code, 0x43u);
            buf_bytes(&code, fbytes, 4u);
            break;
        }
        case WASMICC_OP_CONST_F64: {
            uint8_t dbytes[8];
            memcpy(dbytes, &op->imm.f64, 8u);
            buf_u8(&code, 0x44u);
            buf_bytes(&code, dbytes, 8u);
            break;
        }
        case WASMICC_OP_LOAD_F32:  buf_u8(&code, 0x2au); buf_u8(&code, 2u); buf_u8(&code, 0u); break;
        case WASMICC_OP_LOAD_F64:  buf_u8(&code, 0x2bu); buf_u8(&code, 3u); buf_u8(&code, 0u); break;
        case WASMICC_OP_STORE_F32: buf_u8(&code, 0x38u); buf_u8(&code, 2u); buf_u8(&code, 0u); break;
        case WASMICC_OP_STORE_F64: buf_u8(&code, 0x39u); buf_u8(&code, 3u); buf_u8(&code, 0u); break;

        case WASMICC_OP_F32_EQ:  buf_u8(&code, 0x5bu); break;
        case WASMICC_OP_F32_NE:  buf_u8(&code, 0x5cu); break;
        case WASMICC_OP_F32_LT:  buf_u8(&code, 0x5du); break;
        case WASMICC_OP_F32_GT:  buf_u8(&code, 0x5eu); break;
        case WASMICC_OP_F32_LE:  buf_u8(&code, 0x5fu); break;
        case WASMICC_OP_F32_GE:  buf_u8(&code, 0x60u); break;

        case WASMICC_OP_F64_EQ:  buf_u8(&code, 0x61u); break;
        case WASMICC_OP_F64_NE:  buf_u8(&code, 0x62u); break;
        case WASMICC_OP_F64_LT:  buf_u8(&code, 0x63u); break;
        case WASMICC_OP_F64_GT:  buf_u8(&code, 0x64u); break;
        case WASMICC_OP_F64_LE:  buf_u8(&code, 0x65u); break;
        case WASMICC_OP_F64_GE:  buf_u8(&code, 0x66u); break;

        case WASMICC_OP_F32_NEG: buf_u8(&code, 0x8cu); break;
        case WASMICC_OP_F32_ADD: buf_u8(&code, 0x92u); break;
        case WASMICC_OP_F32_SUB: buf_u8(&code, 0x93u); break;
        case WASMICC_OP_F32_MUL: buf_u8(&code, 0x94u); break;
        case WASMICC_OP_F32_DIV: buf_u8(&code, 0x95u); break;

        case WASMICC_OP_F64_NEG: buf_u8(&code, 0x9au); break;
        case WASMICC_OP_F64_ADD: buf_u8(&code, 0xa0u); break;
        case WASMICC_OP_F64_SUB: buf_u8(&code, 0xa1u); break;
        case WASMICC_OP_F64_MUL: buf_u8(&code, 0xa2u); break;
        case WASMICC_OP_F64_DIV: buf_u8(&code, 0xa3u); break;
        case WASMICC_OP_F32_ABS:      buf_u8(&code, 0x8bu); break;
        case WASMICC_OP_F32_CEIL:     buf_u8(&code, 0x8du); break;
        case WASMICC_OP_F32_FLOOR:    buf_u8(&code, 0x8eu); break;
        case WASMICC_OP_F32_TRUNC:    buf_u8(&code, 0x8fu); break;
        case WASMICC_OP_F32_NEAREST:  buf_u8(&code, 0x90u); break;
        case WASMICC_OP_F32_SQRT:     buf_u8(&code, 0x91u); break;
        case WASMICC_OP_F32_COPYSIGN: buf_u8(&code, 0x98u); break;
        case WASMICC_OP_F64_ABS:      buf_u8(&code, 0x99u); break;
        case WASMICC_OP_F64_CEIL:     buf_u8(&code, 0x9bu); break;
        case WASMICC_OP_F64_FLOOR:    buf_u8(&code, 0x9cu); break;
        case WASMICC_OP_F64_TRUNC:    buf_u8(&code, 0x9du); break;
        case WASMICC_OP_F64_NEAREST:  buf_u8(&code, 0x9eu); break;
        case WASMICC_OP_F64_SQRT:     buf_u8(&code, 0x9fu); break;
        case WASMICC_OP_F64_COPYSIGN: buf_u8(&code, 0xa6u); break;

        case WASMICC_OP_F32_CONVERT_I32_S: buf_u8(&code, 0xb2u); break;
        case WASMICC_OP_F32_CONVERT_I32_U: buf_u8(&code, 0xb3u); break;
        case WASMICC_OP_F32_CONVERT_I64_S: buf_u8(&code, 0xb4u); break;
        case WASMICC_OP_F32_CONVERT_I64_U: buf_u8(&code, 0xb5u); break;
        case WASMICC_OP_F32_DEMOTE_F64:    buf_u8(&code, 0xb6u); break;
        case WASMICC_OP_F64_CONVERT_I32_S: buf_u8(&code, 0xb7u); break;
        case WASMICC_OP_F64_CONVERT_I32_U: buf_u8(&code, 0xb8u); break;
        case WASMICC_OP_F64_CONVERT_I64_S: buf_u8(&code, 0xb9u); break;
        case WASMICC_OP_F64_CONVERT_I64_U: buf_u8(&code, 0xbau); break;
        case WASMICC_OP_F64_PROMOTE_F32:   buf_u8(&code, 0xbbu); break;

        case WASMICC_OP_I32_TRUNC_SAT_F32_S: buf_u8(&code, 0xfcu); buf_uleb128(&code, 0u); break;
        case WASMICC_OP_I32_TRUNC_SAT_F32_U: buf_u8(&code, 0xfcu); buf_uleb128(&code, 1u); break;
        case WASMICC_OP_I32_TRUNC_SAT_F64_S: buf_u8(&code, 0xfcu); buf_uleb128(&code, 2u); break;
        case WASMICC_OP_I32_TRUNC_SAT_F64_U: buf_u8(&code, 0xfcu); buf_uleb128(&code, 3u); break;
        case WASMICC_OP_I64_TRUNC_SAT_F32_S: buf_u8(&code, 0xfcu); buf_uleb128(&code, 4u); break;
        case WASMICC_OP_I64_TRUNC_SAT_F32_U: buf_u8(&code, 0xfcu); buf_uleb128(&code, 5u); break;
        case WASMICC_OP_I64_TRUNC_SAT_F64_S: buf_u8(&code, 0xfcu); buf_uleb128(&code, 6u); break;
        case WASMICC_OP_I64_TRUNC_SAT_F64_U: buf_u8(&code, 0xfcu); buf_uleb128(&code, 7u); break;

        case WASMICC_OP_BLOCK:
            buf_u8(&code, 0x02u);
            buf_u8(&code, encode_valtype(op->imm.block_type));
            break;
        case WASMICC_OP_LOOP:
            buf_u8(&code, 0x03u);
            buf_u8(&code, encode_valtype(op->imm.block_type));
            break;
        case WASMICC_OP_IF:
            buf_u8(&code, 0x04u);
            buf_u8(&code, encode_valtype(op->imm.block_type));
            break;
        case WASMICC_OP_ELSE:
            buf_u8(&code, 0x05u);
            break;
        case WASMICC_OP_END:
            buf_u8(&code, 0x0bu);
            break;
        case WASMICC_OP_BR:
            buf_u8(&code, 0x0cu);
            buf_uleb128(&code, op->imm.u32);
            break;
        case WASMICC_OP_BR_IF:
            buf_u8(&code, 0x0du);
            buf_uleb128(&code, op->imm.u32);
            break;
        case WASMICC_OP_BR_TABLE: {
            uint32_t j;
            buf_u8(&code, 0x0eu);
            buf_uleb128(&code, op->imm.br_table.target_count);
            for (j = 0u; j < op->imm.br_table.target_count; ++j) {
                buf_uleb128(&code, op->imm.br_table.targets[j]);
            }
            buf_uleb128(&code, op->imm.br_table.default_target);
            break;
        }
        case WASMICC_OP_RETURN:
            if (has_frame) {
                if (need_ret_local) {
                    buf_u8(&code, 0x21u); /* local.set ret_local */
                    buf_uleb128(&code, ret_local);
                    emit_restore_sp(&code, fp_local, aligned_frame);
                    buf_u8(&code, 0x20u); /* local.get ret_local */
                    buf_uleb128(&code, ret_local);
                } else {
                    emit_restore_sp(&code, fp_local, aligned_frame);
                }
            }
            buf_u8(&code, 0x0fu);
            break;
        case WASMICC_OP_DROP:
            buf_u8(&code, 0x1au);
            break;
        case WASMICC_OP_CALL:
            buf_u8(&code, 0x10u);
            buf_uleb128(&code, func_idx_map[op->imm.u32]);
            break;
        case WASMICC_OP_CALL_INDIRECT:
            buf_u8(&code, 0x11u);
            buf_uleb128(&code, indirect_type_idx[op->imm.u32]);
            buf_u8(&code, 0x00u);
            break;
        case WASMICC_OP_MEMORY_COPY:
            buf_u8(&code, 0xfcu);
            buf_uleb128(&code, 10u);
            buf_u8(&code, 0x00u);
            buf_u8(&code, 0x00u);
            break;
        case WASMICC_OP_MEMORY_FILL:
            buf_u8(&code, 0xfcu);
            buf_uleb128(&code, 11u);
            buf_u8(&code, 0x00u);
            break;
        case WASMICC_OP_SP_GET:
            buf_u8(&code, 0x23u);
            buf_u8(&code, 0x00u);
            break;
        case WASMICC_OP_SP_SET:
            buf_u8(&code, 0x24u);
            buf_u8(&code, 0x00u);
            break;
        case WASMICC_OP_UNREACHABLE:
            buf_u8(&code, 0x00u);
            break;
        case WASMICC_OP_SIMD_OP:
            buf_u8(&code, 0xfdu);
            buf_uleb128(&code, op->imm.u32);
            break;
        case WASMICC_OP_SIMD_MEM:
            buf_u8(&code, 0xfdu);
            buf_uleb128(&code, op->imm.u32 & 0xffffu);
            buf_u8(&code, (uint8_t)((op->imm.u32 >> 16u) & 0xffu));
            buf_u8(&code, 0u);
            break;
        case WASMICC_OP_SIMD_LANE:
            buf_u8(&code, 0xfdu);
            buf_uleb128(&code, op->imm.u32 & 0xffffu);
            buf_u8(&code, (uint8_t)((op->imm.u32 >> 16u) & 0xffu));
            break;
        case WASMICC_OP_SIMD_MEM_LANE:
            buf_u8(&code, 0xfdu);
            buf_uleb128(&code, op->imm.u32 & 0xffffu);
            buf_u8(&code, (uint8_t)((op->imm.u32 >> 16u) & 0xfu));
            buf_u8(&code, 0u);
            buf_u8(&code, (uint8_t)((op->imm.u32 >> 20u) & 0xffu));
            break;
        case WASMICC_OP_SIMD_CONST16:
            if (op->imm.simd16 != NULL) {
                uint32_t sub = (uint32_t)op->imm.simd16[0] | ((uint32_t)op->imm.simd16[1] << 8u);
                buf_u8(&code, 0xfdu);
                buf_uleb128(&code, sub);
                buf_bytes(&code, op->imm.simd16 + 2, 16u);
            }
            break;
        default:
            break;
        }
    }

    if (has_frame && fn->ret_type == WASMICC_IR_VOID) {
        emit_restore_sp(&code, fp_local, aligned_frame);
    } else if (fn->ret_type != WASMICC_IR_VOID &&
               (fn->op_count == 0u || fn->ops[fn->op_count - 1u].kind != WASMICC_OP_RETURN)) {
        buf_u8(&code, 0x00u); /* unreachable on fallthrough after if/else returns */
    }
    buf_u8(&code, 0x0bu); /* end of function */

    buf_uleb128(out_body, (uint32_t)code.len);
    buf_bytes(out_body, code.data, code.len);
}

int wasmicc_wasm_emit(
    wasmicc_arena *arena,
    const wasmicc_ir_module *mod,
    uint8_t **out_bytes,
    size_t *out_len
)
{
    wasmicc_byte_buf out;
    wasmicc_sig_entry *sigs;
    size_t sig_count = 0u;
    uint32_t *func_type_idx;
    uint32_t *indirect_type_idx;
    uint32_t *func_idx_map;
    uint32_t *data_obj_addr = NULL;
    uint8_t *flat_data = NULL;
    size_t flat_data_len = 0u;
    uint32_t data_end;
    uint32_t heap_base;
    uint32_t min_pages;
    uint32_t *table_funcs = NULL;
    size_t table_func_count = 0u;
    size_t table_func_cap = 0u;
    uint32_t *func_table_slot = NULL;
    size_t num_imports = 0u;
    size_t num_defined = 0u;
    size_t num_exports = 0u;
    size_t i;

    if (arena == NULL || mod == NULL || out_bytes == NULL || out_len == NULL) {
        return 0;
    }

    /* Lay out linear data objects starting at mod->data_base. */
    if (mod->data_obj_count > 0u) {
        size_t total_est = 0u;
        data_obj_addr = (uint32_t *)wasmicc_arena_calloc(
            arena, mod->data_obj_count, sizeof(uint32_t));
        for (i = 0u; i < mod->data_obj_count; ++i) {
            const wasmicc_ir_data_obj *obj = &mod->data_objs[i];
            uint32_t al = obj->align > 1u ? obj->align : 1u;
            if (obj->is_extern) continue;
            total_est = (total_est + al - 1u) & ~(size_t)(al - 1u);
            if (data_obj_addr != NULL) {
                data_obj_addr[i] = mod->data_base + (uint32_t)total_est;
            }
            total_est += obj->size;
        }
        if (total_est > 0u) {
            flat_data = (uint8_t *)wasmicc_arena_calloc(arena, total_est, 1u);
            if (flat_data != NULL) {
                for (i = 0u; i < mod->data_obj_count; ++i) {
                    const wasmicc_ir_data_obj *obj = &mod->data_objs[i];
                    if (obj->is_extern || obj->bytes == NULL || obj->size == 0u) continue;
                    memcpy(flat_data + (data_obj_addr[i] - mod->data_base), obj->bytes, obj->size);
                }
                flat_data_len = total_est;
            }
        }
    } else if (mod->data_len > 0u && mod->data_bytes != NULL) {
        flat_data = mod->data_bytes;
        flat_data_len = mod->data_len;
    }
    data_end = mod->data_base + (uint32_t)flat_data_len;
    heap_base = (data_end + 15u) & ~15u;
    min_pages = (heap_base + 65535u) / 65536u + 1u;
    if (min_pages < 2u) {
        min_pages = 2u;
    }

    /* Collect funcref table entries from mod->table_funcs and WASMICC_OP_FUNC_ADDR. */
    func_table_slot = (uint32_t *)wasmicc_arena_calloc(
        arena, mod->func_count + 1u, sizeof(uint32_t));
    table_func_cap = mod->table_func_count + 16u;
    table_funcs = (uint32_t *)wasmicc_arena_alloc(arena, table_func_cap * sizeof(uint32_t));
    for (i = 0u; i < mod->table_func_count; ++i) {
        uint32_t fid = mod->table_funcs[i];
        if (fid < mod->func_count && func_table_slot[fid] == 0u) {
            table_funcs[table_func_count] = fid;
            func_table_slot[fid] = (uint32_t)(table_func_count + 1u);
            table_func_count++;
        }
    }
    for (i = 0u; i < mod->func_count; ++i) {
        const wasmicc_ir_func *fn = mod->funcs[i];
        size_t opi;
        if (fn->is_import || fn->is_extern) continue;
        for (opi = 0u; opi < fn->op_count; ++opi) {
            if (fn->ops[opi].kind == WASMICC_OP_FUNC_ADDR) {
                uint32_t fid = fn->ops[opi].imm.u32;
                if (fid < mod->func_count && func_table_slot[fid] == 0u) {
                    if (table_func_count == table_func_cap) {
                        size_t nc = table_func_cap * 2u;
                        uint32_t *nt = (uint32_t *)wasmicc_arena_alloc(arena, nc * sizeof(uint32_t));
                        if (nt != NULL) {
                            memcpy(nt, table_funcs, table_func_count * sizeof(uint32_t));
                            table_funcs = nt;
                            table_func_cap = nc;
                        }
                    }
                    if (table_func_count < table_func_cap) {
                        table_funcs[table_func_count] = fid;
                        func_table_slot[fid] = (uint32_t)(table_func_count + 1u);
                        table_func_count++;
                    }
                }
            }
        }
    }
    for (i = 0u; i < mod->data_obj_count; ++i) {
        const wasmicc_ir_data_obj *obj = &mod->data_objs[i];
        size_t rk;
        if (obj->is_extern) continue;
        for (rk = 0u; rk < obj->reloc_count; ++rk) {
            if (obj->relocs[rk].kind == WASMICC_RELOC_FUNC) {
                uint32_t fid = obj->relocs[rk].target_id;
                if (fid < mod->func_count && func_table_slot[fid] == 0u) {
                    if (table_func_count == table_func_cap) {
                        size_t nc = table_func_cap * 2u;
                        uint32_t *nt = (uint32_t *)wasmicc_arena_alloc(arena, nc * sizeof(uint32_t));
                        if (nt != NULL) {
                            memcpy(nt, table_funcs, table_func_count * sizeof(uint32_t));
                            table_funcs = nt;
                            table_func_cap = nc;
                        }
                    }
                    if (table_func_count < table_func_cap) {
                        table_funcs[table_func_count] = fid;
                        func_table_slot[fid] = (uint32_t)(table_func_count + 1u);
                        table_func_count++;
                    }
                }
            }
        }
    }

    /* Apply linear data relocations now that both data_obj_addr and func_table_slot are known. */
    if (flat_data != NULL && mod->data_obj_count > 0u) {
        for (i = 0u; i < mod->data_obj_count; ++i) {
            const wasmicc_ir_data_obj *obj = &mod->data_objs[i];
            size_t rk;
            if (obj->is_extern) continue;
            for (rk = 0u; rk < obj->reloc_count; ++rk) {
                const wasmicc_ir_reloc *rel = &obj->relocs[rk];
                uint32_t val = 0u;
                uint32_t pos;
                if (rel->kind == WASMICC_RELOC_FUNC) {
                    val = func_table_slot[rel->target_id];
                } else if (data_obj_addr != NULL && rel->target_id < mod->data_obj_count) {
                    val = data_obj_addr[rel->target_id] + rel->addend;
                }
                pos = (data_obj_addr[i] - mod->data_base) + rel->offset;
                if (pos + 4u <= flat_data_len) {
                    memcpy(flat_data + pos, &val, 4u);
                }
            }
        }
    }

    buf_init(&out, arena, 1024u);
    /* Magic + Version 1 */
    buf_u8(&out, 0x00u); buf_u8(&out, 0x61u); buf_u8(&out, 0x73u); buf_u8(&out, 0x6du);
    buf_u8(&out, 0x01u); buf_u8(&out, 0x00u); buf_u8(&out, 0x00u); buf_u8(&out, 0x00u);

    sigs = (wasmicc_sig_entry *)wasmicc_arena_alloc(
        arena, (mod->func_count + mod->indirect_sig_count + 1u) * sizeof(wasmicc_sig_entry));
    func_type_idx = (uint32_t *)wasmicc_arena_alloc(
        arena, (mod->func_count + 1u) * sizeof(uint32_t));
    indirect_type_idx = (uint32_t *)wasmicc_arena_alloc(
        arena, (mod->indirect_sig_count + 1u) * sizeof(uint32_t));
    func_idx_map = (uint32_t *)wasmicc_arena_alloc(
        arena, (mod->func_count + 1u) * sizeof(uint32_t));
    if (sigs == NULL || func_type_idx == NULL || indirect_type_idx == NULL || func_idx_map == NULL) {
        return 0;
    }

    for (i = 0u; i < mod->func_count; ++i) {
        const wasmicc_ir_func *fn = mod->funcs[i];
        func_type_idx[i] = intern_sig(
            sigs, &sig_count, fn->param_types, fn->param_count, fn->ret_type);
        if (fn->is_import) {
            func_idx_map[i] = (uint32_t)num_imports++;
        } else {
            num_defined++;
            if (fn->export_name != NULL) {
                num_exports++;
            }
        }
    }
    for (i = 0u; i < mod->indirect_sig_count; ++i) {
        const wasmicc_ir_sig *isig = &mod->indirect_sigs[i];
        indirect_type_idx[i] = intern_sig(
            sigs, &sig_count, isig->params, isig->param_count, isig->ret_type);
    }
    {
        uint32_t def_idx = (uint32_t)num_imports;
        for (i = 0u; i < mod->func_count; ++i) {
            if (!mod->funcs[i]->is_import) {
                func_idx_map[i] = def_idx++;
            }
        }
    }

    /* 1. Type section */
    if (sig_count > 0u) {
        wasmicc_byte_buf sec;
        buf_init(&sec, arena, 128u);
        buf_uleb128(&sec, (uint32_t)sig_count);
        for (i = 0u; i < sig_count; ++i) {
            size_t p;
            buf_u8(&sec, 0x60u);
            buf_uleb128(&sec, (uint32_t)sigs[i].param_count);
            for (p = 0u; p < sigs[i].param_count; ++p) {
                buf_u8(&sec, encode_valtype(sigs[i].params[p]));
            }
            if (sigs[i].ret_type == WASMICC_IR_VOID) {
                buf_uleb128(&sec, 0u);
            } else {
                buf_uleb128(&sec, 1u);
                buf_u8(&sec, encode_valtype(sigs[i].ret_type));
            }
        }
        buf_section(&out, 1u, &sec);
    }

    /* 2. Import section */
    if (num_imports > 0u) {
        wasmicc_byte_buf sec;
        buf_init(&sec, arena, 128u);
        buf_uleb128(&sec, (uint32_t)num_imports);
        for (i = 0u; i < mod->func_count; ++i) {
            const wasmicc_ir_func *fn = mod->funcs[i];
            if (!fn->is_import) continue;
            buf_str(&sec, fn->import_module);
            buf_str(&sec, fn->import_name);
            buf_u8(&sec, 0x00u);
            buf_uleb128(&sec, func_type_idx[i]);
        }
        buf_section(&out, 2u, &sec);
    }

    /* 3. Function section */
    if (num_defined > 0u) {
        wasmicc_byte_buf sec;
        buf_init(&sec, arena, 64u);
        buf_uleb128(&sec, (uint32_t)num_defined);
        for (i = 0u; i < mod->func_count; ++i) {
            if (!mod->funcs[i]->is_import) {
                buf_uleb128(&sec, func_type_idx[i]);
            }
        }
        buf_section(&out, 3u, &sec);
    }

    /* 4. Table section (funcref, slot 0 reserved for NULL); exported so hosts can call function pointers */
    int need_table = (table_func_count > 0u);
    {
        for (i = 0u; i < mod->func_count && !need_table; ++i) {
            const wasmicc_ir_func *fn = mod->funcs[i];
            size_t opi;
            if (fn->is_import || fn->is_extern) continue;
            for (opi = 0u; opi < fn->op_count; ++opi) {
                if (fn->ops[opi].kind == WASMICC_OP_CALL_INDIRECT) {
                    need_table = 1;
                    break;
                }
            }
        }
        if (need_table) {
            wasmicc_byte_buf sec;
            buf_init(&sec, arena, 16u);
            buf_uleb128(&sec, 1u);
            buf_u8(&sec, 0x70u); /* funcref */
            buf_u8(&sec, 0x00u); /* min only */
            buf_uleb128(&sec, (uint32_t)(1u + table_func_count));
            buf_section(&out, 4u, &sec);
        }
    }

    /* 5. Memory section */
    {
        wasmicc_byte_buf sec;
        buf_init(&sec, arena, 16u);
        buf_uleb128(&sec, 1u);
        buf_u8(&sec, 0x00u);
        buf_uleb128(&sec, min_pages);
        buf_section(&out, 5u, &sec);
    }

    /* 6. Global section ($__stack_pointer = 65536, mutable i32) */
    {
        wasmicc_byte_buf sec;
        buf_init(&sec, arena, 16u);
        buf_uleb128(&sec, 1u);
        buf_u8(&sec, 0x7fu);
        buf_u8(&sec, 0x01u);
        buf_u8(&sec, 0x41u);
        buf_sleb128_i32(&sec, 65536);
        buf_u8(&sec, 0x0bu);
        buf_section(&out, 6u, &sec);
    }

    /* 7. Export section */
    {
        wasmicc_byte_buf sec;
        buf_init(&sec, arena, 128u);
        buf_uleb128(&sec, (uint32_t)(2u + (need_table ? 1u : 0u) + num_exports));
        buf_str(&sec, "memory");
        buf_u8(&sec, 0x02u);
        buf_uleb128(&sec, 0u);
        buf_str(&sec, "__stack_pointer");
        buf_u8(&sec, 0x03u);
        buf_uleb128(&sec, 0u);
        if (need_table) {
            buf_str(&sec, "__indirect_function_table");
            buf_u8(&sec, 0x01u);
            buf_uleb128(&sec, 0u);
        }
        for (i = 0u; i < mod->func_count; ++i) {
            const wasmicc_ir_func *fn = mod->funcs[i];
            if (!fn->is_import && fn->export_name != NULL) {
                buf_str(&sec, fn->export_name);
                buf_u8(&sec, 0x00u);
                buf_uleb128(&sec, func_idx_map[i]);
            }
        }
        buf_section(&out, 7u, &sec);
    }

    /* 9. Element section */
    if (table_func_count > 0u) {
        wasmicc_byte_buf sec;
        buf_init(&sec, arena, 64u);
        buf_uleb128(&sec, 1u);
        buf_u8(&sec, 0x00u); /* table 0 active */
        buf_u8(&sec, 0x41u); /* i32.const 1 */
        buf_sleb128_i32(&sec, 1);
        buf_u8(&sec, 0x0bu); /* end */
        buf_uleb128(&sec, (uint32_t)table_func_count);
        for (i = 0u; i < table_func_count; ++i) {
            buf_uleb128(&sec, func_idx_map[table_funcs[i]]);
        }
        buf_section(&out, 9u, &sec);
    }

    /* 10. Code section */
    if (num_defined > 0u) {
        wasmicc_byte_buf sec;
        buf_init(&sec, arena, 512u);
        buf_uleb128(&sec, (uint32_t)num_defined);
        for (i = 0u; i < mod->func_count; ++i) {
            if (!mod->funcs[i]->is_import) {
                emit_func_body(
                    arena, mod->funcs[i], func_idx_map, indirect_type_idx,
                    data_obj_addr, func_table_slot, data_end, heap_base, mod->debug_info, &sec);
            }
        }
        buf_section(&out, 10u, &sec);
    }

    /* 11. Data section */
    if (flat_data_len > 0u && flat_data != NULL) {
        wasmicc_byte_buf sec;
        buf_init(&sec, arena, flat_data_len + 32u);
        buf_uleb128(&sec, 1u);
        buf_u8(&sec, 0x00u);
        buf_u8(&sec, 0x41u);
        buf_sleb128_i32(&sec, (int32_t)mod->data_base);
        buf_u8(&sec, 0x0bu);
        buf_uleb128(&sec, (uint32_t)flat_data_len);
        buf_bytes(&sec, flat_data, flat_data_len);
        buf_section(&out, 11u, &sec);
    }

    /* 0. Debug custom sections (only when debug_info is enabled) */
    if (mod->debug_info) {
        /* Standard Wasm "name" section (subsection 1: function names) */
        {
            wasmicc_byte_buf sec;
            wasmicc_byte_buf sub;
            size_t named_cnt = 0u;
            buf_init(&sec, arena, 256u);
            buf_init(&sub, arena, 256u);
            for (i = 0u; i < mod->func_count; ++i) {
                if (mod->funcs[i]->name != NULL && mod->funcs[i]->name[0] != '\0') {
                    named_cnt++;
                }
            }
            buf_uleb128(&sub, (uint32_t)named_cnt);
            for (i = 0u; i < mod->func_count; ++i) {
                const wasmicc_ir_func *fn = mod->funcs[i];
                if (fn->is_import && fn->name != NULL && fn->name[0] != '\0') {
                    buf_uleb128(&sub, func_idx_map[i]);
                    buf_str(&sub, fn->name);
                }
            }
            for (i = 0u; i < mod->func_count; ++i) {
                const wasmicc_ir_func *fn = mod->funcs[i];
                if (!fn->is_import && fn->name != NULL && fn->name[0] != '\0') {
                    buf_uleb128(&sub, func_idx_map[i]);
                    buf_str(&sub, fn->name);
                }
            }
            buf_str(&sec, "name");
            buf_u8(&sec, 1u); /* subsection 1: function names */
            buf_uleb128(&sec, (uint32_t)sub.len);
            buf_bytes(&sec, sub.data, sub.len);
            buf_section(&out, 0u, &sec);
        }

        /* Extensible "wasmicc.debug" section (globals + stack frames/vars) */
        {
            wasmicc_byte_buf sec;
            uint32_t gcount = 0u;
            buf_init(&sec, arena, 256u);
            buf_str(&sec, "wasmicc.debug");
            buf_u8(&sec, 'W'); buf_u8(&sec, 'D'); buf_u8(&sec, 'B'); buf_u8(&sec, 'G');
            buf_u8(&sec, 1u); buf_u8(&sec, 0u); buf_u8(&sec, 0u); buf_u8(&sec, 0u); /* version 1 */

            for (i = 0u; i < mod->data_obj_count; ++i) {
                const wasmicc_ir_data_obj *obj = &mod->data_objs[i];
                if (!obj->is_extern && obj->name != NULL && obj->name[0] != '\0') {
                    gcount++;
                }
            }
            buf_uleb128(&sec, gcount);
            for (i = 0u; i < mod->data_obj_count; ++i) {
                const wasmicc_ir_data_obj *obj = &mod->data_objs[i];
                if (!obj->is_extern && obj->name != NULL && obj->name[0] != '\0') {
                    buf_str(&sec, obj->name);
                    buf_uleb128(&sec, data_obj_addr != NULL ? data_obj_addr[i] : 0u);
                    buf_uleb128(&sec, obj->size);
                    buf_str(&sec, obj->type_name != NULL ? obj->type_name : "");
                }
            }

            buf_uleb128(&sec, (uint32_t)num_defined);
            for (i = 0u; i < mod->func_count; ++i) {
                const wasmicc_ir_func *fn = mod->funcs[i];
                size_t fv;
                if (fn->is_import) continue;
                buf_uleb128(&sec, func_idx_map[i]);
                buf_str(&sec, fn->name != NULL ? fn->name : "");
                buf_uleb128(&sec, fn->frame_size);
                buf_uleb128(&sec, (uint32_t)fn->frame_var_count);
                for (fv = 0u; fv < fn->frame_var_count; ++fv) {
                    const wasmicc_ir_frame_var *v = &fn->frame_vars[fv];
                    buf_str(&sec, v->name != NULL ? v->name : "");
                    buf_uleb128(&sec, v->offset);
                    buf_uleb128(&sec, v->size);
                    buf_str(&sec, v->type_name != NULL ? v->type_name : "");
                }
            }
            buf_uleb128(&sec, (uint32_t)mod->debug_ext_count);
            for (i = 0u; i < mod->debug_ext_count; ++i) {
                buf_u8(&sec, mod->debug_ext[i].kind);
                buf_str(&sec, mod->debug_ext[i].name != NULL ? mod->debug_ext[i].name : "");
                buf_str(&sec, mod->debug_ext[i].detail != NULL ? mod->debug_ext[i].detail : "");
            }
            buf_section(&out, 0u, &sec);
        }
    }

    *out_bytes = out.data;
    *out_len = out.len;
    return 1;
}
