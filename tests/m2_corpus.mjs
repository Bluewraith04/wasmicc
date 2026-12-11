const HDR = "#include <stdint.h>\n#include <stddef.h>\n#include <stdbool.h>\n#include <stdarg.h>\n#include <wasmicc.h>\n";
const EXP = "WASMICC_EXPORT(\"entry\") int32_t entry(void)";

function wrap(body, top = "") {
    return `${HDR}${top}\n${EXP} {\n${body}\n}\n`;
}

export const M2_CORPUS = [
    // Floats & Doubles
    { name: "m2_f32_arith", code: wrap("float a = 3.5f; float b = 2.0f; float c = (a + b) * 4.0f - 2.0f / b; return (int32_t)c;") },
    { name: "m2_f64_arith", code: wrap("double a = 12.5; double b = 2.5; double c = (a * b) + (a / b) - 1.25; return (int32_t)(c * 10.0);") },
    { name: "m2_ldbl_64", code: wrap("long double a = 3.25; long double b = 4.0; return (int32_t)(a * b + (a / 0.5));") },
    { name: "m2_f32_neg_cmp", code: wrap("float a = 1.5f; float b = -a; return (b < 0.0f) * 10 + (a > b) * 20 + (a == 1.5f);") },
    { name: "m2_f64_neg_cmp", code: wrap("double a = 2.25; double b = -a; return (b < -2.0) * 10 + (a >= 2.25) * 20 + (!0.0);") },
    { name: "m2_f32_f64_promo", code: wrap("float a = 1.5f; double b = 2.25; return (int32_t)((a + b) * 4.0);") },
    { name: "m2_int_float_conv", code: wrap("int32_t i = -7; uint32_t u = 10u; double d = (double)i + (double)u; return (int32_t)(d * 3.0);") },
    { name: "m2_float_struct_arr", code: wrap("struct V { float x; double y; }; struct V v[2]; v[0].x = 1.5f; v[0].y = 2.5; v[1].x = 3.5f; v[1].y = 4.5; return (int32_t)(v[0].x + v[0].y + v[1].x + v[1].y);") },
    { name: "m2_float_fn", code: wrap("return (int32_t)(dot(1.5, 2.0, 3.0f, 4.0f) * 2.0);", "static double dot(double ax, double ay, float bx, float by) { return ax * bx + ay * by; }") },
    { name: "m2_float_cond", code: wrap("double d = 0.0; float f = 0.5f; int32_t r = 0; if (f) r += 10; if (!d) r += 20; return r;") },

    // Enums
    { name: "m2_enum_basic", code: wrap("enum Color { RED, GREEN = 5, BLUE, ALPHA = 10 }; return RED + GREEN + BLUE + ALPHA;") },
    { name: "m2_enum_neg", code: wrap("enum Dir { LEFT = -2, CENTER, RIGHT }; return LEFT + CENTER * 10 + RIGHT * 100;") },
    { name: "m2_enum_typedef", code: wrap("typedef enum { OK = 0, ERR = 42 } Status; Status s = ERR; return s;") },

    // Switch
    { name: "m2_switch_basic", code: wrap("int32_t x = 2; int32_t r = 0; switch (x) { case 1: r = 10; break; case 2: r = 20; break; case 3: r = 30; break; default: r = 99; break; } return r;") },
    { name: "m2_switch_default", code: wrap("int32_t x = 99; int32_t r = 0; switch (x) { case 1: r = 10; break; default: r = 77; break; } return r;") },
    { name: "m2_switch_no_default", code: wrap("int32_t x = 5; int32_t r = 123; switch (x) { case 1: r = 10; break; case 2: r = 20; break; } return r;") },
    { name: "m2_switch_fallthrough", code: wrap("int32_t x = 1; int32_t r = 0; switch (x) { case 1: r += 10; case 2: r += 20; break; case 3: r += 30; } return r;") },
    { name: "m2_switch_stacked", code: wrap("int32_t x = 3; int32_t r = 0; switch (x) { case 1: case 2: case 3: r = 55; break; default: r = 1; } return r;") },
    { name: "m2_switch_sparse_neg", code: wrap("int32_t x = -1000; int32_t r = 0; switch (x) { case -1000: r = 7; break; case 1000000: r = 8; break; default: r = 9; } return r;") },
    { name: "m2_switch_enum", code: wrap("enum Op { OP_A = 10, OP_B = 20 }; int32_t r = 0; switch (OP_B) { case OP_A: r = 1; break; case OP_B: r = 2; break; } return r;") },
    { name: "m2_switch_in_for", code: wrap("int32_t s = 0; for (int32_t i = 0; i < 5; i++) { switch (i) { case 1: s += 10; break; case 2: continue; case 3: s += 30; break; default: s += 1; break; } s += 100; } return s;") },

    // Goto & Irreducible Control Flow & Nested Switch Cases
    { name: "m2_goto_forward", code: wrap("int32_t x = 1; goto skip; x = 99; skip: return x + 10;") },
    { name: "m2_goto_loop", code: wrap("int32_t i = 0; int32_t s = 0; top: if (i >= 5) goto done; s += i; i++; goto top; done: return s;") },
    { name: "m2_goto_into_loop", code: wrap("int32_t x = 0; int32_t i = 2; goto mid; while (i < 5) { x += 100; mid: x += i; i++; } return x;") },
    { name: "m2_goto_irred_two", code: wrap("int32_t a = 1; int32_t s = 0; if (a) goto L2; L1: s += 10; L2: s += 1; if (s < 20) goto L1; return s;") },
    { name: "m2_switch_nested_if", code: wrap("int32_t x = 2; int32_t r = 0; switch (x) { case 1: r = 10; if (0) { case 2: r = 20; } r += 5; break; default: r = 99; } return r;") },
    { name: "m2_switch_duff", code: wrap("int32_t n = 7; int32_t s = 0; int32_t rounds = (n + 3) / 4; switch (n % 4) { case 0: do { s += 1; case 3: s += 1; case 2: s += 1; case 1: s += 1; } while (--rounds > 0); } return s;") },

    // Function Pointers
    { name: "m2_fptr_basic", code: wrap("int32_t (*fp)(int32_t, int32_t) = add; return fp(15, 27);", "static int32_t add(int32_t a, int32_t b) { return a + b; }") },
    { name: "m2_fptr_deref", code: wrap("int32_t (*fp)(int32_t, int32_t) = &mul; return (*fp)(6, 7);", "static int32_t mul(int32_t a, int32_t b) { return a * b; }") },
    { name: "m2_fptr_typedef_arg", code: wrap("return apply(sub, 50, 8);", "typedef int32_t (*bin_op)(int32_t, int32_t); static int32_t sub(int32_t a, int32_t b) { return a - b; } static int32_t apply(bin_op f, int32_t x, int32_t y) { return f(x, y); }") },
    { name: "m2_fptr_struct", code: wrap("struct Ops { int32_t (*fn)(int32_t); }; struct Ops o; o.fn = sq; return o.fn(9);", "static int32_t sq(int32_t x) { return x * x; }") },
    { name: "m2_fptr_cmp", code: wrap("int32_t (*f1)(int32_t) = id; int32_t (*f2)(int32_t) = NULL; return (f1 == id) * 10 + (f2 == NULL) * 20 + ((uintptr_t)f1 != 0);", "static int32_t id(int32_t x) { return x; }") },

    // Varargs (stdarg.h)
    { name: "m2_va_sum_i32", code: wrap("return sum_n(4, 10, 20, 30, 40);", "static int32_t sum_n(int32_t n, ...) { va_list ap; va_start(ap, n); int32_t s = 0; for (int32_t i = 0; i < n; i++) s += va_arg(ap, int32_t); va_end(ap); return s; }") },
    { name: "m2_va_mixed", code: wrap("return mix(3, 1.5f, 100LL, 2.25);", "static int32_t mix(int32_t tag, ...) { va_list ap; va_start(ap, tag); double a = va_arg(ap, double); int64_t b = va_arg(ap, int64_t); double c = va_arg(ap, double); va_end(ap); return tag + (int32_t)(a + c) * 10 + (int32_t)b; }") },
    { name: "m2_va_copy", code: wrap("return dup_sum(3, 5, 6, 7);", "static int32_t dup_sum(int32_t n, ...) { va_list ap1, ap2; va_start(ap1, n); va_copy(ap2, ap1); int32_t s = 0; for (int32_t i = 0; i < n; i++) s += va_arg(ap1, int32_t) + va_arg(ap2, int32_t); va_end(ap2); va_end(ap1); return s; }") },
    { name: "m2_va_vhelper", code: wrap("return call_v(3, 7, 8, 9);", "static int32_t vsum(int32_t n, va_list ap) { int32_t s = 0; for (int32_t i = 0; i < n; i++) s += va_arg(ap, int32_t); return s; } static int32_t call_v(int32_t n, ...) { va_list ap; va_start(ap, n); int32_t r = vsum(n, ap); va_end(ap); return r; }") },

    // Bitfields & Flexible Array Members
    { name: "m2_bf_unsigned", code: wrap("struct B { uint32_t a : 3; uint32_t b : 5; uint32_t c : 24; }; struct B x = { .a = 5, .b = 19, .c = 100 }; x.a += 2; return (int32_t)(sizeof(struct B) * 1000 + x.a * 100 + x.b + x.c);") },
    { name: "m2_bf_signed", code: wrap("struct S { int32_t a : 4; int32_t b : 4; }; struct S s = { -3, 5 }; s.b = -2; return s.a * 10 + s.b;") },
    { name: "m2_fam_layout", code: wrap("struct H { int32_t len; int32_t data[]; }; uint8_t buf[32]; struct H *h = (struct H *)buf; h->len = 3; h->data[0] = 10; h->data[1] = 20; h->data[2] = 30; return (int32_t)sizeof(struct H) * 100 + h->len + h->data[0] + h->data[2];") },

    // Aggregate & Designated Initializers & Compound Literals
    { name: "m2_init_array_infer", code: wrap("int32_t a[] = { 10, 20, 30 }; int32_t b[5] = { 1, 2 }; return (int32_t)(sizeof(a) + sizeof(b)) + a[2] + b[1] + b[4];") },
    { name: "m2_init_designated_arr", code: wrap("int32_t a[] = { [1] = 7, [4] = 9, 11 }; return (int32_t)sizeof(a) * 10 + a[0] + a[1] + a[4] + a[5];") },
    { name: "m2_init_designated_struct", code: wrap("struct In { int32_t x; int32_t y; }; struct Out { struct In in; int32_t arr[3]; }; struct Out o = { .arr[1] = 40, .in.y = 20, .in.x = 10 }; return o.in.x + o.in.y + o.arr[0] + o.arr[1] + o.arr[2];") },
    { name: "m2_init_global_agg", code: wrap("return g_pt.x + g_pt.y + g_arr[2] + g_str[1];", "struct G { int32_t x; int32_t y; }; static struct G g_pt = { .y = 15, .x = 5 }; static int32_t g_arr[4] = { 1, 2, 3 }; static char g_str[] = \"hi\";") },
    { name: "m2_compound_lit_struct", code: wrap("struct P { int32_t x; int32_t y; }; int32_t v = (struct P){ .y = 9, .x = 4 }.y; struct P p = (struct P){ 10, 20 }; return v + p.x + p.y;") },
    { name: "m2_compound_lit_arr", code: wrap("int32_t *p = (int32_t[]){ 5, 6, 7 }; return p[0] + p[2] + ((int32_t[]){ 100, 200 })[1];") },

    // Struct Copy & Pass/Return by Value
    { name: "m2_struct_copy_assign", code: wrap("struct P { int32_t x; int64_t y; }; struct P a = { 7, 100LL }; struct P b = { 0, 0LL }; b = a; a.x = 99; return b.x + (int32_t)b.y;") },
    { name: "m2_struct_pass_val", code: wrap("struct P p = { 3, 4 }; int32_t r = sum_p(p); return r + p.x;", "struct P { int32_t x; int32_t y; }; static int32_t sum_p(struct P q) { q.x += 100; return q.x + q.y; }") },
    { name: "m2_struct_ret_val", code: wrap("struct P p = make_p(12, 34); return p.x + p.y + make_p(5, 6).y;", "struct P { int32_t x; int32_t y; }; static struct P make_p(int32_t a, int32_t b) { struct P r = { a, b }; return r; }") },

    // VLAs & K&R Functions
    { name: "m2_vla_basic", code: wrap("return vla_sum(5) + vla_sum(6);", "static int32_t vla_sum(int32_t n) { int32_t a[n]; for (int32_t i = 0; i < n; i++) a[i] = i + 1; int32_t s = 0; for (int32_t i = 0; i < n; i++) s += a[i]; return s + (int32_t)sizeof(a); }") },
    { name: "m2_knr_func", code: wrap("return kr_add(17, 25);", "static int32_t kr_add(a, b) int32_t a; int32_t b; { return a + b; }") },

    // Builtins & Linker Symbols
    { name: "m2_builtin_mem", code: wrap("uint32_t p0 = __builtin_wasm_memory_size(0); int32_t prev = __builtin_wasm_memory_grow(0, 1); uint32_t p1 = __builtin_wasm_memory_size(0); return (int32_t)((prev == (int32_t)p0) * 10 + (p1 == p0 + 1u) * 20);") },
    { name: "m2_builtin_unreach", code: wrap("int32_t x = 77; if (x == 0) __builtin_unreachable(); return x;") },
    { name: "m2_linker_syms", code: wrap("uintptr_t de = (uintptr_t)__data_end; uintptr_t hb = (uintptr_t)__heap_base; return (hb >= de) * 10 + ((hb & 15u) == 0u) * 20 + (de > 0u);", "extern uint8_t __data_end[]; extern uint8_t __heap_base[]; static const char g_msg[] = \"hello\";") },
];
