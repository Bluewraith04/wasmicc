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
            buf_sleb128_i32(&code, (int32_t)op->imm.u32);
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
        case WASMICC_OP_UNREACHABLE:
            buf_u8(&code, 0x00u);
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
    uint32_t *func_idx_map;
    size_t num_imports = 0u;
    size_t num_defined = 0u;
    size_t num_exports = 0u;
    size_t i;

    if (arena == NULL || mod == NULL || out_bytes == NULL || out_len == NULL) {
        return 0;
    }

    buf_init(&out, arena, 1024u);
    /* Magic + Version 1 */
    buf_u8(&out, 0x00u); buf_u8(&out, 0x61u); buf_u8(&out, 0x73u); buf_u8(&out, 0x6du);
    buf_u8(&out, 0x01u); buf_u8(&out, 0x00u); buf_u8(&out, 0x00u); buf_u8(&out, 0x00u);

    sigs = (wasmicc_sig_entry *)wasmicc_arena_alloc(
        arena, (mod->func_count + 1u) * sizeof(wasmicc_sig_entry));
    func_type_idx = (uint32_t *)wasmicc_arena_alloc(
        arena, (mod->func_count + 1u) * sizeof(uint32_t));
    func_idx_map = (uint32_t *)wasmicc_arena_alloc(
        arena, (mod->func_count + 1u) * sizeof(uint32_t));
    if (sigs == NULL || func_type_idx == NULL || func_idx_map == NULL) {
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

    /* 5. Memory section (1 memory, min 2 pages = 128 KiB) */
    {
        wasmicc_byte_buf sec;
        buf_init(&sec, arena, 16u);
        buf_uleb128(&sec, 1u);
        buf_u8(&sec, 0x00u);
        buf_uleb128(&sec, 2u);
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
        buf_uleb128(&sec, (uint32_t)(2u + num_exports));
        buf_str(&sec, "memory");
        buf_u8(&sec, 0x02u);
        buf_uleb128(&sec, 0u);
        buf_str(&sec, "__stack_pointer");
        buf_u8(&sec, 0x03u);
        buf_uleb128(&sec, 0u);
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

    /* 10. Code section */
    if (num_defined > 0u) {
        wasmicc_byte_buf sec;
        buf_init(&sec, arena, 512u);
        buf_uleb128(&sec, (uint32_t)num_defined);
        for (i = 0u; i < mod->func_count; ++i) {
            if (!mod->funcs[i]->is_import) {
                emit_func_body(arena, mod->funcs[i], func_idx_map, &sec);
            }
        }
        buf_section(&out, 10u, &sec);
    }

    /* 11. Data section */
    if (mod->data_len > 0u) {
        wasmicc_byte_buf sec;
        buf_init(&sec, arena, mod->data_len + 32u);
        buf_uleb128(&sec, 1u);
        buf_u8(&sec, 0x00u);
        buf_u8(&sec, 0x41u);
        buf_sleb128_i32(&sec, (int32_t)mod->data_base);
        buf_u8(&sec, 0x0bu);
        buf_uleb128(&sec, (uint32_t)mod->data_len);
        buf_bytes(&sec, mod->data_bytes, mod->data_len);
        buf_section(&out, 11u, &sec);
    }

    *out_bytes = out.data;
    *out_len = out.len;
    return 1;
}
