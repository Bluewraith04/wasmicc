#ifndef WASMICC_SIMD_H
#define WASMICC_SIMD_H

#if defined(__clang__) && !defined(__WASMICC__)
#include_next <wasm_simd128.h>
#else

#ifndef __wasm_simd128__
#error "wasm_simd.h requires -msimd128"
#endif

#include <stdint.h>
#include <stdbool.h>

typedef __v128_t v128_t;

#define __WS_U(op, a) __wasmicc_simd_u(op, a)
#define __WS_U32(op, a) __wasmicc_simd_u_i32(op, a)
#define __WS_B(op, a, b) __wasmicc_simd_b(op, a, b)
#define __WS_T(op, a, b, c) __wasmicc_simd_t(op, a, b, c)

#define wasm_v128_load(m) __wasmicc_simd_load(0x00, 4, m)
#define wasm_v128_store(m, a) __wasmicc_simd_store(0x0b, 4, m, a)
#define wasm_i16x8_load8x8(m) __wasmicc_simd_load(0x01, 3, m)
#define wasm_u16x8_load8x8(m) __wasmicc_simd_load(0x02, 3, m)
#define wasm_i32x4_load16x4(m) __wasmicc_simd_load(0x03, 3, m)
#define wasm_u32x4_load16x4(m) __wasmicc_simd_load(0x04, 3, m)
#define wasm_i64x2_load32x2(m) __wasmicc_simd_load(0x05, 3, m)
#define wasm_u64x2_load32x2(m) __wasmicc_simd_load(0x06, 3, m)
#define wasm_v128_load8x8_s(m) __wasmicc_simd_load(0x01, 3, m)
#define wasm_v128_load8x8_u(m) __wasmicc_simd_load(0x02, 3, m)
#define wasm_v128_load16x4_s(m) __wasmicc_simd_load(0x03, 3, m)
#define wasm_v128_load16x4_u(m) __wasmicc_simd_load(0x04, 3, m)
#define wasm_v128_load32x2_s(m) __wasmicc_simd_load(0x05, 3, m)
#define wasm_v128_load32x2_u(m) __wasmicc_simd_load(0x06, 3, m)
#define wasm_v128_load8_splat(m) __wasmicc_simd_load(0x07, 0, m)
#define wasm_v128_load16_splat(m) __wasmicc_simd_load(0x08, 1, m)
#define wasm_v128_load32_splat(m) __wasmicc_simd_load(0x09, 2, m)
#define wasm_v128_load64_splat(m) __wasmicc_simd_load(0x0a, 3, m)
#define wasm_v128_load32_zero(m) __wasmicc_simd_load(0x5c, 2, m)
#define wasm_v128_load64_zero(m) __wasmicc_simd_load(0x5d, 3, m)

#define wasm_v128_load8_lane(m, v, lane) __wasmicc_simd_load_lane(0x54, 0, m, v, lane)
#define wasm_v128_load16_lane(m, v, lane) __wasmicc_simd_load_lane(0x55, 1, m, v, lane)
#define wasm_v128_load32_lane(m, v, lane) __wasmicc_simd_load_lane(0x56, 2, m, v, lane)
#define wasm_v128_load64_lane(m, v, lane) __wasmicc_simd_load_lane(0x57, 3, m, v, lane)
#define wasm_v128_store8_lane(m, v, lane) __wasmicc_simd_store_lane(0x58, 0, m, v, lane)
#define wasm_v128_store16_lane(m, v, lane) __wasmicc_simd_store_lane(0x59, 1, m, v, lane)
#define wasm_v128_store32_lane(m, v, lane) __wasmicc_simd_store_lane(0x5a, 2, m, v, lane)
#define wasm_v128_store64_lane(m, v, lane) __wasmicc_simd_store_lane(0x5b, 3, m, v, lane)

#define wasm_i8x16_const(a0,a1,a2,a3,a4,a5,a6,a7,a8,a9,a10,a11,a12,a13,a14,a15) \
    __wasmicc_simd_const((a0)&255,(a1)&255,(a2)&255,(a3)&255,(a4)&255,(a5)&255,(a6)&255,(a7)&255, \
                         (a8)&255,(a9)&255,(a10)&255,(a11)&255,(a12)&255,(a13)&255,(a14)&255,(a15)&255)
#define wasm_u8x16_const(a0,a1,a2,a3,a4,a5,a6,a7,a8,a9,a10,a11,a12,a13,a14,a15) wasm_i8x16_const(a0,a1,a2,a3,a4,a5,a6,a7,a8,a9,a10,a11,a12,a13,a14,a15)
#define wasm_i16x8_const(a0,a1,a2,a3,a4,a5,a6,a7) \
    __wasmicc_simd_const((a0)&255,((a0)>>8)&255,(a1)&255,((a1)>>8)&255,(a2)&255,((a2)>>8)&255,(a3)&255,((a3)>>8)&255, \
                         (a4)&255,((a4)>>8)&255,(a5)&255,((a5)>>8)&255,(a6)&255,((a6)>>8)&255,(a7)&255,((a7)>>8)&255)
#define wasm_u16x8_const(a0,a1,a2,a3,a4,a5,a6,a7) wasm_i16x8_const(a0,a1,a2,a3,a4,a5,a6,a7)
#define wasm_i32x4_const(a0,a1,a2,a3) \
    __wasmicc_simd_const((a0)&255,((a0)>>8)&255,((a0)>>16)&255,((a0)>>24)&255, \
                         (a1)&255,((a1)>>8)&255,((a1)>>16)&255,((a1)>>24)&255, \
                         (a2)&255,((a2)>>8)&255,((a2)>>16)&255,((a2)>>24)&255, \
                         (a3)&255,((a3)>>8)&255,((a3)>>16)&255,((a3)>>24)&255)
#define wasm_u32x4_const(a0,a1,a2,a3) wasm_i32x4_const(a0,a1,a2,a3)
#define wasm_i64x2_const(a0,a1) \
    __wasmicc_simd_const((a0)&255,((a0)>>8)&255,((a0)>>16)&255,((a0)>>24)&255, \
                         (((uint64_t)(a0))>>32)&255,(((uint64_t)(a0))>>40)&255,(((uint64_t)(a0))>>48)&255,(((uint64_t)(a0))>>56)&255, \
                         (a1)&255,((a1)>>8)&255,((a1)>>16)&255,((a1)>>24)&255, \
                         (((uint64_t)(a1))>>32)&255,(((uint64_t)(a1))>>40)&255,(((uint64_t)(a1))>>48)&255,(((uint64_t)(a1))>>56)&255)
#define wasm_u64x2_const(a0,a1) wasm_i64x2_const(a0,a1)
#define wasm_i8x16_const_splat(v) wasm_i8x16_const(v,v,v,v,v,v,v,v,v,v,v,v,v,v,v,v)
#define wasm_u8x16_const_splat(v) wasm_i8x16_const_splat(v)
#define wasm_i16x8_const_splat(v) wasm_i16x8_const(v,v,v,v,v,v,v,v)
#define wasm_u16x8_const_splat(v) wasm_i16x8_const_splat(v)
#define wasm_i32x4_const_splat(v) wasm_i32x4_const(v,v,v,v)
#define wasm_u32x4_const_splat(v) wasm_i32x4_const_splat(v)
#define wasm_i64x2_const_splat(v) wasm_i64x2_const(v,v)
#define wasm_u64x2_const_splat(v) wasm_i64x2_const_splat(v)

static inline v128_t wasm_i8x16_splat(int8_t __a) { return __wasmicc_simd_splat_i32(0x0f, (int32_t)__a); }
static inline v128_t wasm_u8x16_splat(uint8_t __a) { return __wasmicc_simd_splat_i32(0x0f, (int32_t)__a); }
static inline v128_t wasm_i16x8_splat(int16_t __a) { return __wasmicc_simd_splat_i32(0x10, (int32_t)__a); }
static inline v128_t wasm_u16x8_splat(uint16_t __a) { return __wasmicc_simd_splat_i32(0x10, (int32_t)__a); }
static inline v128_t wasm_i32x4_splat(int32_t __a) { return __wasmicc_simd_splat_i32(0x11, __a); }
static inline v128_t wasm_u32x4_splat(uint32_t __a) { return __wasmicc_simd_splat_i32(0x11, (int32_t)__a); }
static inline v128_t wasm_i64x2_splat(int64_t __a) { return __wasmicc_simd_splat_i64(0x12, __a); }
static inline v128_t wasm_u64x2_splat(uint64_t __a) { return __wasmicc_simd_splat_i64(0x12, (int64_t)__a); }
static inline v128_t wasm_f32x4_splat(float __a) { return __wasmicc_simd_splat_f32(0x13, __a); }
static inline v128_t wasm_f64x2_splat(double __a) { return __wasmicc_simd_splat_f64(0x14, __a); }

#define wasm_i8x16_extract_lane(v, lane) ((int8_t)__wasmicc_simd_extract_i32(0x15, v, lane))
#define wasm_u8x16_extract_lane(v, lane) ((uint8_t)__wasmicc_simd_extract_i32(0x16, v, lane))
#define wasm_i16x8_extract_lane(v, lane) ((int16_t)__wasmicc_simd_extract_i32(0x18, v, lane))
#define wasm_u16x8_extract_lane(v, lane) ((uint16_t)__wasmicc_simd_extract_i32(0x19, v, lane))
#define wasm_i32x4_extract_lane(v, lane) ((int32_t)__wasmicc_simd_extract_i32(0x1b, v, lane))
#define wasm_u32x4_extract_lane(v, lane) ((uint32_t)__wasmicc_simd_extract_i32(0x1b, v, lane))
#define wasm_i64x2_extract_lane(v, lane) ((int64_t)__wasmicc_simd_extract_i64(0x1d, v, lane))
#define wasm_u64x2_extract_lane(v, lane) ((uint64_t)__wasmicc_simd_extract_i64(0x1d, v, lane))
#define wasm_f32x4_extract_lane(v, lane) __wasmicc_simd_extract_f32(0x1f, v, lane)
#define wasm_f64x2_extract_lane(v, lane) __wasmicc_simd_extract_f64(0x21, v, lane)

#define wasm_i8x16_replace_lane(v, lane, x) __wasmicc_simd_replace_i32(0x17, v, lane, (int32_t)(x))
#define wasm_u8x16_replace_lane(v, lane, x) __wasmicc_simd_replace_i32(0x17, v, lane, (int32_t)(x))
#define wasm_i16x8_replace_lane(v, lane, x) __wasmicc_simd_replace_i32(0x1a, v, lane, (int32_t)(x))
#define wasm_u16x8_replace_lane(v, lane, x) __wasmicc_simd_replace_i32(0x1a, v, lane, (int32_t)(x))
#define wasm_i32x4_replace_lane(v, lane, x) __wasmicc_simd_replace_i32(0x1c, v, lane, (int32_t)(x))
#define wasm_u32x4_replace_lane(v, lane, x) __wasmicc_simd_replace_i32(0x1c, v, lane, (int32_t)(x))
#define wasm_i64x2_replace_lane(v, lane, x) __wasmicc_simd_replace_i64(0x1e, v, lane, (int64_t)(x))
#define wasm_u64x2_replace_lane(v, lane, x) __wasmicc_simd_replace_i64(0x1e, v, lane, (int64_t)(x))
#define wasm_f32x4_replace_lane(v, lane, x) __wasmicc_simd_replace_f32(0x20, v, lane, (float)(x))
#define wasm_f64x2_replace_lane(v, lane, x) __wasmicc_simd_replace_f64(0x22, v, lane, (double)(x))

static inline v128_t wasm_f32x4_make(float __a, float __b, float __c, float __d) {
    v128_t __v = wasm_f32x4_splat(__a);
    __v = wasm_f32x4_replace_lane(__v, 1, __b);
    __v = wasm_f32x4_replace_lane(__v, 2, __c);
    return wasm_f32x4_replace_lane(__v, 3, __d);
}
static inline v128_t wasm_f64x2_make(double __a, double __b) {
    return wasm_f64x2_replace_lane(wasm_f64x2_splat(__a), 1, __b);
}
#define wasm_f32x4_const(a,b,c,d) wasm_f32x4_make(a,b,c,d)
#define wasm_f64x2_const(a,b) wasm_f64x2_make(a,b)
#define wasm_f32x4_const_splat(v) wasm_f32x4_splat(v)
#define wasm_f64x2_const_splat(v) wasm_f64x2_splat(v)
static inline v128_t wasm_i32x4_make(int32_t __a, int32_t __b, int32_t __c, int32_t __d) {
    v128_t __v = wasm_i32x4_splat(__a);
    __v = wasm_i32x4_replace_lane(__v, 1, __b);
    __v = wasm_i32x4_replace_lane(__v, 2, __c);
    return wasm_i32x4_replace_lane(__v, 3, __d);
}
#define wasm_u32x4_make(a,b,c,d) wasm_i32x4_make((int32_t)(a),(int32_t)(b),(int32_t)(c),(int32_t)(d))
static inline v128_t wasm_i64x2_make(int64_t __a, int64_t __b) {
    return wasm_i64x2_replace_lane(wasm_i64x2_splat(__a), 1, __b);
}
#define wasm_u64x2_make(a,b) wasm_i64x2_make((int64_t)(a),(int64_t)(b))

#define wasm_i8x16_shuffle(a,b,l0,l1,l2,l3,l4,l5,l6,l7,l8,l9,l10,l11,l12,l13,l14,l15) \
    __wasmicc_simd_shuffle(a,b,l0,l1,l2,l3,l4,l5,l6,l7,l8,l9,l10,l11,l12,l13,l14,l15)
#define wasm_u8x16_shuffle wasm_i8x16_shuffle
#define wasm_i16x8_shuffle(a,b,l0,l1,l2,l3,l4,l5,l6,l7) \
    __wasmicc_simd_shuffle(a,b,(l0)*2,(l0)*2+1,(l1)*2,(l1)*2+1,(l2)*2,(l2)*2+1,(l3)*2,(l3)*2+1, \
                           (l4)*2,(l4)*2+1,(l5)*2,(l5)*2+1,(l6)*2,(l6)*2+1,(l7)*2,(l7)*2+1)
#define wasm_u16x8_shuffle wasm_i16x8_shuffle
#define wasm_i32x4_shuffle(a,b,l0,l1,l2,l3) \
    __wasmicc_simd_shuffle(a,b,(l0)*4,(l0)*4+1,(l0)*4+2,(l0)*4+3,(l1)*4,(l1)*4+1,(l1)*4+2,(l1)*4+3, \
                           (l2)*4,(l2)*4+1,(l2)*4+2,(l2)*4+3,(l3)*4,(l3)*4+1,(l3)*4+2,(l3)*4+3)
#define wasm_u32x4_shuffle wasm_i32x4_shuffle
#define wasm_f32x4_shuffle wasm_i32x4_shuffle
#define wasm_i64x2_shuffle(a,b,l0,l1) \
    __wasmicc_simd_shuffle(a,b,(l0)*8,(l0)*8+1,(l0)*8+2,(l0)*8+3,(l0)*8+4,(l0)*8+5,(l0)*8+6,(l0)*8+7, \
                           (l1)*8,(l1)*8+1,(l1)*8+2,(l1)*8+3,(l1)*8+4,(l1)*8+5,(l1)*8+6,(l1)*8+7)
#define wasm_u64x2_shuffle wasm_i64x2_shuffle
#define wasm_f64x2_shuffle wasm_i64x2_shuffle

static inline v128_t wasm_i8x16_swizzle(v128_t __a, v128_t __b) { return __WS_B(0x0e, __a, __b); }
static inline v128_t wasm_u8x16_swizzle(v128_t __a, v128_t __b) { return __WS_B(0x0e, __a, __b); }

static inline v128_t wasm_v128_not(v128_t __a) { return __WS_U(0x4d, __a); }
static inline v128_t wasm_v128_and(v128_t __a, v128_t __b) { return __WS_B(0x4e, __a, __b); }
static inline v128_t wasm_v128_andnot(v128_t __a, v128_t __b) { return __WS_B(0x4f, __a, __b); }
static inline v128_t wasm_v128_or(v128_t __a, v128_t __b) { return __WS_B(0x50, __a, __b); }
static inline v128_t wasm_v128_xor(v128_t __a, v128_t __b) { return __WS_B(0x51, __a, __b); }
static inline v128_t wasm_v128_bitselect(v128_t __a, v128_t __b, v128_t __m) { return __WS_T(0x52, __a, __b, __m); }
static inline bool wasm_v128_any_true(v128_t __a) { return __WS_U32(0x53, __a) != 0; }

#define __WS_DEF_U(name, op) static inline v128_t name(v128_t __a) { return __WS_U(op, __a); }
#define __WS_DEF_B(name, op) static inline v128_t name(v128_t __a, v128_t __b) { return __WS_B(op, __a, __b); }
#define __WS_DEF_SH(name, op) static inline v128_t name(v128_t __a, uint32_t __s) { return __wasmicc_simd_shift(op, __a, __s); }
#define __WS_DEF_PRED(name, op) static inline bool name(v128_t __a) { return __WS_U32(op, __a) != 0; }
#define __WS_DEF_MASK(name, op) static inline int32_t name(v128_t __a) { return __WS_U32(op, __a); }

__WS_DEF_B(wasm_i8x16_eq, 0x23) __WS_DEF_B(wasm_u8x16_eq, 0x23)
__WS_DEF_B(wasm_i8x16_ne, 0x24) __WS_DEF_B(wasm_u8x16_ne, 0x24)
__WS_DEF_B(wasm_i8x16_lt, 0x25) __WS_DEF_B(wasm_u8x16_lt, 0x26)
__WS_DEF_B(wasm_i8x16_gt, 0x27) __WS_DEF_B(wasm_u8x16_gt, 0x28)
__WS_DEF_B(wasm_i8x16_le, 0x29) __WS_DEF_B(wasm_u8x16_le, 0x2a)
__WS_DEF_B(wasm_i8x16_ge, 0x2b) __WS_DEF_B(wasm_u8x16_ge, 0x2c)

__WS_DEF_B(wasm_i16x8_eq, 0x2d) __WS_DEF_B(wasm_u16x8_eq, 0x2d)
__WS_DEF_B(wasm_i16x8_ne, 0x2e) __WS_DEF_B(wasm_u16x8_ne, 0x2e)
__WS_DEF_B(wasm_i16x8_lt, 0x2f) __WS_DEF_B(wasm_u16x8_lt, 0x30)
__WS_DEF_B(wasm_i16x8_gt, 0x31) __WS_DEF_B(wasm_u16x8_gt, 0x32)
__WS_DEF_B(wasm_i16x8_le, 0x33) __WS_DEF_B(wasm_u16x8_le, 0x34)
__WS_DEF_B(wasm_i16x8_ge, 0x35) __WS_DEF_B(wasm_u16x8_ge, 0x36)

__WS_DEF_B(wasm_i32x4_eq, 0x37) __WS_DEF_B(wasm_u32x4_eq, 0x37)
__WS_DEF_B(wasm_i32x4_ne, 0x38) __WS_DEF_B(wasm_u32x4_ne, 0x38)
__WS_DEF_B(wasm_i32x4_lt, 0x39) __WS_DEF_B(wasm_u32x4_lt, 0x3a)
__WS_DEF_B(wasm_i32x4_gt, 0x3b) __WS_DEF_B(wasm_u32x4_gt, 0x3c)
__WS_DEF_B(wasm_i32x4_le, 0x3d) __WS_DEF_B(wasm_u32x4_le, 0x3e)
__WS_DEF_B(wasm_i32x4_ge, 0x3f) __WS_DEF_B(wasm_u32x4_ge, 0x40)

__WS_DEF_B(wasm_f32x4_eq, 0x41) __WS_DEF_B(wasm_f32x4_ne, 0x42)
__WS_DEF_B(wasm_f32x4_lt, 0x43) __WS_DEF_B(wasm_f32x4_gt, 0x44)
__WS_DEF_B(wasm_f32x4_le, 0x45) __WS_DEF_B(wasm_f32x4_ge, 0x46)

__WS_DEF_B(wasm_f64x2_eq, 0x47) __WS_DEF_B(wasm_f64x2_ne, 0x48)
__WS_DEF_B(wasm_f64x2_lt, 0x49) __WS_DEF_B(wasm_f64x2_gt, 0x4a)
__WS_DEF_B(wasm_f64x2_le, 0x4b) __WS_DEF_B(wasm_f64x2_ge, 0x4c)

__WS_DEF_U(wasm_i8x16_abs, 0x60) __WS_DEF_U(wasm_i8x16_neg, 0x61)
__WS_DEF_U(wasm_i8x16_popcnt, 0x62) __WS_DEF_U(wasm_u8x16_popcnt, 0x62)
__WS_DEF_PRED(wasm_i8x16_all_true, 0x63) __WS_DEF_PRED(wasm_u8x16_all_true, 0x63)
__WS_DEF_MASK(wasm_i8x16_bitmask, 0x64) __WS_DEF_MASK(wasm_u8x16_bitmask, 0x64)
__WS_DEF_B(wasm_i8x16_narrow_i16x8, 0x65) __WS_DEF_B(wasm_u8x16_narrow_i16x8, 0x66)
__WS_DEF_SH(wasm_i8x16_shl, 0x6b) __WS_DEF_SH(wasm_u8x16_shl, 0x6b)
__WS_DEF_SH(wasm_i8x16_shr, 0x6c) __WS_DEF_SH(wasm_u8x16_shr, 0x6d)
__WS_DEF_B(wasm_i8x16_add, 0x6e) __WS_DEF_B(wasm_u8x16_add, 0x6e)
__WS_DEF_B(wasm_i8x16_add_sat, 0x6f) __WS_DEF_B(wasm_u8x16_add_sat, 0x70)
__WS_DEF_B(wasm_i8x16_sub, 0x71) __WS_DEF_B(wasm_u8x16_sub, 0x71)
__WS_DEF_B(wasm_i8x16_sub_sat, 0x72) __WS_DEF_B(wasm_u8x16_sub_sat, 0x73)
__WS_DEF_B(wasm_i8x16_min, 0x76) __WS_DEF_B(wasm_u8x16_min, 0x77)
__WS_DEF_B(wasm_i8x16_max, 0x78) __WS_DEF_B(wasm_u8x16_max, 0x79)
__WS_DEF_B(wasm_u8x16_avgr, 0x7b)

__WS_DEF_U(wasm_i16x8_extadd_pairwise_i8x16, 0x7c) __WS_DEF_U(wasm_u16x8_extadd_pairwise_u8x16, 0x7d)
__WS_DEF_U(wasm_i32x4_extadd_pairwise_i16x8, 0x7e) __WS_DEF_U(wasm_u32x4_extadd_pairwise_u16x8, 0x7f)

__WS_DEF_U(wasm_i16x8_abs, 0x80) __WS_DEF_U(wasm_i16x8_neg, 0x81)
__WS_DEF_B(wasm_i16x8_q15mulr_sat, 0x82)
__WS_DEF_PRED(wasm_i16x8_all_true, 0x83) __WS_DEF_PRED(wasm_u16x8_all_true, 0x83)
__WS_DEF_MASK(wasm_i16x8_bitmask, 0x84) __WS_DEF_MASK(wasm_u16x8_bitmask, 0x84)
__WS_DEF_B(wasm_i16x8_narrow_i32x4, 0x85) __WS_DEF_B(wasm_u16x8_narrow_i32x4, 0x86)
__WS_DEF_U(wasm_i16x8_extend_low_i8x16, 0x87) __WS_DEF_U(wasm_i16x8_extend_high_i8x16, 0x88)
__WS_DEF_U(wasm_u16x8_extend_low_u8x16, 0x89) __WS_DEF_U(wasm_u16x8_extend_high_u8x16, 0x8a)
__WS_DEF_U(wasm_i16x8_extend_low_u8x16, 0x89) __WS_DEF_U(wasm_i16x8_extend_high_u8x16, 0x8a)
__WS_DEF_SH(wasm_i16x8_shl, 0x8b) __WS_DEF_SH(wasm_u16x8_shl, 0x8b)
__WS_DEF_SH(wasm_i16x8_shr, 0x8c) __WS_DEF_SH(wasm_u16x8_shr, 0x8d)
__WS_DEF_B(wasm_i16x8_add, 0x8e) __WS_DEF_B(wasm_u16x8_add, 0x8e)
__WS_DEF_B(wasm_i16x8_add_sat, 0x8f) __WS_DEF_B(wasm_u16x8_add_sat, 0x90)
__WS_DEF_B(wasm_i16x8_sub, 0x91) __WS_DEF_B(wasm_u16x8_sub, 0x91)
__WS_DEF_B(wasm_i16x8_sub_sat, 0x92) __WS_DEF_B(wasm_u16x8_sub_sat, 0x93)
__WS_DEF_B(wasm_i16x8_mul, 0x95) __WS_DEF_B(wasm_u16x8_mul, 0x95)
__WS_DEF_B(wasm_i16x8_min, 0x96) __WS_DEF_B(wasm_u16x8_min, 0x97)
__WS_DEF_B(wasm_i16x8_max, 0x98) __WS_DEF_B(wasm_u16x8_max, 0x99)
__WS_DEF_B(wasm_u16x8_avgr, 0x9b)
__WS_DEF_B(wasm_i16x8_extmul_low_i8x16, 0x9c) __WS_DEF_B(wasm_i16x8_extmul_high_i8x16, 0x9d)
__WS_DEF_B(wasm_u16x8_extmul_low_u8x16, 0x9e) __WS_DEF_B(wasm_u16x8_extmul_high_u8x16, 0x9f)

__WS_DEF_U(wasm_i32x4_abs, 0xa0) __WS_DEF_U(wasm_i32x4_neg, 0xa1)
__WS_DEF_PRED(wasm_i32x4_all_true, 0xa3) __WS_DEF_PRED(wasm_u32x4_all_true, 0xa3)
__WS_DEF_MASK(wasm_i32x4_bitmask, 0xa4) __WS_DEF_MASK(wasm_u32x4_bitmask, 0xa4)
__WS_DEF_U(wasm_i32x4_extend_low_i16x8, 0xa7) __WS_DEF_U(wasm_i32x4_extend_high_i16x8, 0xa8)
__WS_DEF_U(wasm_u32x4_extend_low_u16x8, 0xa9) __WS_DEF_U(wasm_u32x4_extend_high_u16x8, 0xaa)
__WS_DEF_U(wasm_i32x4_extend_low_u16x8, 0xa9) __WS_DEF_U(wasm_i32x4_extend_high_u16x8, 0xaa)
__WS_DEF_SH(wasm_i32x4_shl, 0xab) __WS_DEF_SH(wasm_u32x4_shl, 0xab)
__WS_DEF_SH(wasm_i32x4_shr, 0xac) __WS_DEF_SH(wasm_u32x4_shr, 0xad)
__WS_DEF_B(wasm_i32x4_add, 0xae) __WS_DEF_B(wasm_u32x4_add, 0xae)
__WS_DEF_B(wasm_i32x4_sub, 0xb1) __WS_DEF_B(wasm_u32x4_sub, 0xb1)
__WS_DEF_B(wasm_i32x4_mul, 0xb5) __WS_DEF_B(wasm_u32x4_mul, 0xb5)
__WS_DEF_B(wasm_i32x4_min, 0xb6) __WS_DEF_B(wasm_u32x4_min, 0xb7)
__WS_DEF_B(wasm_i32x4_max, 0xb8) __WS_DEF_B(wasm_u32x4_max, 0xb9)
__WS_DEF_B(wasm_i32x4_dot_i16x8, 0xba)
__WS_DEF_B(wasm_i32x4_extmul_low_i16x8, 0xbc) __WS_DEF_B(wasm_i32x4_extmul_high_i16x8, 0xbd)
__WS_DEF_B(wasm_u32x4_extmul_low_u16x8, 0xbe) __WS_DEF_B(wasm_u32x4_extmul_high_u16x8, 0xbf)

__WS_DEF_U(wasm_i64x2_abs, 0xc0) __WS_DEF_U(wasm_i64x2_neg, 0xc1)
__WS_DEF_PRED(wasm_i64x2_all_true, 0xc3) __WS_DEF_PRED(wasm_u64x2_all_true, 0xc3)
__WS_DEF_MASK(wasm_i64x2_bitmask, 0xc4) __WS_DEF_MASK(wasm_u64x2_bitmask, 0xc4)
__WS_DEF_U(wasm_i64x2_extend_low_i32x4, 0xc7) __WS_DEF_U(wasm_i64x2_extend_high_i32x4, 0xc8)
__WS_DEF_U(wasm_u64x2_extend_low_u32x4, 0xc9) __WS_DEF_U(wasm_u64x2_extend_high_u32x4, 0xca)
__WS_DEF_U(wasm_i64x2_extend_low_u32x4, 0xc9) __WS_DEF_U(wasm_i64x2_extend_high_u32x4, 0xca)
__WS_DEF_SH(wasm_i64x2_shl, 0xcb) __WS_DEF_SH(wasm_u64x2_shl, 0xcb)
__WS_DEF_SH(wasm_i64x2_shr, 0xcc) __WS_DEF_SH(wasm_u64x2_shr, 0xcd)
__WS_DEF_B(wasm_i64x2_add, 0xce) __WS_DEF_B(wasm_u64x2_add, 0xce)
__WS_DEF_B(wasm_i64x2_sub, 0xd1) __WS_DEF_B(wasm_u64x2_sub, 0xd1)
__WS_DEF_B(wasm_i64x2_mul, 0xd5) __WS_DEF_B(wasm_u64x2_mul, 0xd5)
__WS_DEF_B(wasm_i64x2_eq, 0xd6) __WS_DEF_B(wasm_u64x2_eq, 0xd6)
__WS_DEF_B(wasm_i64x2_ne, 0xd7) __WS_DEF_B(wasm_u64x2_ne, 0xd7)
__WS_DEF_B(wasm_i64x2_lt, 0xd8) __WS_DEF_B(wasm_i64x2_gt, 0xd9)
__WS_DEF_B(wasm_i64x2_le, 0xda) __WS_DEF_B(wasm_i64x2_ge, 0xdb)
__WS_DEF_B(wasm_i64x2_extmul_low_i32x4, 0xdc) __WS_DEF_B(wasm_i64x2_extmul_high_i32x4, 0xdd)
__WS_DEF_B(wasm_u64x2_extmul_low_u32x4, 0xde) __WS_DEF_B(wasm_u64x2_extmul_high_u32x4, 0xdf)

__WS_DEF_U(wasm_f32x4_ceil, 0x67) __WS_DEF_U(wasm_f32x4_floor, 0x68)
__WS_DEF_U(wasm_f32x4_trunc, 0x69) __WS_DEF_U(wasm_f32x4_nearest, 0x6a)
__WS_DEF_U(wasm_f32x4_abs, 0xe0) __WS_DEF_U(wasm_f32x4_neg, 0xe1)
__WS_DEF_U(wasm_f32x4_sqrt, 0xe3) __WS_DEF_B(wasm_f32x4_add, 0xe4)
__WS_DEF_B(wasm_f32x4_sub, 0xe5) __WS_DEF_B(wasm_f32x4_mul, 0xe6)
__WS_DEF_B(wasm_f32x4_div, 0xe7) __WS_DEF_B(wasm_f32x4_min, 0xe8)
__WS_DEF_B(wasm_f32x4_max, 0xe9) __WS_DEF_B(wasm_f32x4_pmin, 0xea)
__WS_DEF_B(wasm_f32x4_pmax, 0xeb)

__WS_DEF_U(wasm_f64x2_ceil, 0x74) __WS_DEF_U(wasm_f64x2_floor, 0x75)
__WS_DEF_U(wasm_f64x2_trunc, 0x7a) __WS_DEF_U(wasm_f64x2_nearest, 0x94)
__WS_DEF_U(wasm_f64x2_abs, 0xec) __WS_DEF_U(wasm_f64x2_neg, 0xed)
__WS_DEF_U(wasm_f64x2_sqrt, 0xef) __WS_DEF_B(wasm_f64x2_add, 0xf0)
__WS_DEF_B(wasm_f64x2_sub, 0xf1) __WS_DEF_B(wasm_f64x2_mul, 0xf2)
__WS_DEF_B(wasm_f64x2_div, 0xf3) __WS_DEF_B(wasm_f64x2_min, 0xf4)
__WS_DEF_B(wasm_f64x2_max, 0xf5) __WS_DEF_B(wasm_f64x2_pmin, 0xf6)
__WS_DEF_B(wasm_f64x2_pmax, 0xf7)

__WS_DEF_U(wasm_i32x4_trunc_sat_f32x4, 0xf8) __WS_DEF_U(wasm_u32x4_trunc_sat_f32x4, 0xf9)
__WS_DEF_U(wasm_f32x4_convert_i32x4, 0xfa) __WS_DEF_U(wasm_f32x4_convert_u32x4, 0xfb)
__WS_DEF_U(wasm_i32x4_trunc_sat_f64x2_zero, 0xfc) __WS_DEF_U(wasm_u32x4_trunc_sat_f64x2_zero, 0xfd)
__WS_DEF_U(wasm_f64x2_convert_low_i32x4, 0xfe) __WS_DEF_U(wasm_f64x2_convert_low_u32x4, 0xff)
__WS_DEF_U(wasm_f32x4_demote_f64x2_zero, 0x5e) __WS_DEF_U(wasm_f64x2_promote_low_f32x4, 0x5f)

#undef __WS_U
#undef __WS_U32
#undef __WS_B
#undef __WS_T
#undef __WS_DEF_U
#undef __WS_DEF_B
#undef __WS_DEF_SH
#undef __WS_DEF_PRED
#undef __WS_DEF_MASK

#endif
#endif /* WASMICC_SIMD_H */
