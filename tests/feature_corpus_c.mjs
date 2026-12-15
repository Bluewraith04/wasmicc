// C feature corpus for tests/feature_tests.mjs. Each program prints its results and returns 0.
// Programs avoid unspecified behavior so wasmicc and Clang must print the same text.
const c = String.raw;

const C99 = "C99 language";
const C11 = "C11/C17 language";
const C23 = "C23 features";
const PP = "Preprocessor";
const LIBC = "C library";
const NONGOAL = "C non-goals";

export const C_FEATURES = [
    // ---------------------------------------------------------------- C99
    {
        id: "c99_int_sizes", area: C99, title: "Integer type sizes and limits (wasm32 ABI)", status: "supported",
        code: c`#include <stdio.h>
#include <limits.h>
#include <stdint.h>
#include <stddef.h>
int main(void) {
    printf("%zu %zu %zu %zu %zu %zu %zu\n", sizeof(char), sizeof(short), sizeof(int), sizeof(long), sizeof(long long), sizeof(void *), sizeof(size_t));
    printf("%d %d %d %d\n", CHAR_MIN, CHAR_MAX, SCHAR_MIN, UCHAR_MAX);
    printf("%d %d %ld %lld\n", SHRT_MIN, INT_MAX, LONG_MAX, LLONG_MIN);
    printf("%u %lu %llu\n", UINT_MAX, ULONG_MAX, ULLONG_MAX);
    printf("%d %d %zu %zu\n", (int)INT8_MIN, (int)UINT16_MAX, sizeof(intptr_t), sizeof(ptrdiff_t));
    printf("%lld %llu %d\n", (long long)INT64_MIN, (unsigned long long)UINT64_MAX, CHAR_BIT);
    return 0;
}
`,
    },
    {
        id: "c99_integer_arith", area: C99, title: "Integer promotions, conversions, division and shifts", status: "supported",
        code: c`#include <stdio.h>
int main(void) {
    volatile int a = -7, b = 2;
    volatile unsigned u = 0u;
    volatile unsigned char uc = 250;
    volatile signed char sc = -100;
    printf("%d %d %d %d\n", a / b, a % b, -a / b, a % -b);
    printf("%u %u\n", u - 1u, (unsigned)(uc + uc));
    printf("%d %d\n", uc + 10, sc - 100);
    printf("%d %d\n", (-1 < 1u), (-1 < (long long)1u));
    printf("%d %d %d\n", a >> 1, (int)((unsigned)a >> 28), 1 << 30);
    printf("%d %d %d\n", (signed char)200, (unsigned char)300, (short)70000);
    printf("%d %u\n", (int)3000000000u, (unsigned)-1);
    printf("%d\n", (int)sizeof(uc + uc));
    return 0;
}
`,
    },
    {
        id: "c99_long_long", area: C99, title: "64-bit integer arithmetic", status: "supported",
        code: c`#include <stdio.h>
int main(void) {
    volatile long long a = 123456789012345LL, b = -98765;
    volatile unsigned long long u = 0xFFFFFFFFFFFFFFFFULL;
    printf("%lld %lld %lld %lld\n", a * b, a / b, a % b, a >> 7);
    printf("%llu %llu %llx\n", u / 3u, u % 1000u, u << 4);
    printf("%lld %d\n", (long long)(double)a, (int)(a & 0xFFFF));
    printf("%.1f %llu\n", (double)u, (unsigned long long)1e19);
    return 0;
}
`,
    },
    {
        id: "c99_float_double", area: C99, title: "float and double arithmetic and conversions", status: "supported",
        code: c`#include <stdio.h>
#include <float.h>
int main(void) {
    volatile float f = 1.1f;
    volatile double d = 0.1, z = 0.0;
    printf("%.6f %.17f %.17f\n", f * 3.0f, d * 3.0, 1.0 / 3.0);
    printf("%d %d %d\n", (int)-1.9, (int)2.9, (int)(float)16777217);
    printf("%d %d %d %d\n", 1.0 / z > 1e308, -1.0 / z < -1e308, (z / z) == (z / z), (z / z) != (z / z));
    printf("%.20f %.10f %d %d\n", DBL_EPSILON, FLT_EPSILON, DBL_MAX_EXP, DBL_DIG);
    printf("%f %f %d\n", 0x1.8p3, 0x1p-2, FLT_MANT_DIG);
    printf("%d %d\n", -0.0 == 0.0, 1.0 / -0.0 < 0);
    printf("%u %d\n", (unsigned)3.99e9, (int)(long long)-3.5e12);
    return 0;
}
`,
    },
    {
        id: "c99_no_fp_contraction", area: C99, title: "No fused multiply-add contraction", status: "supported",
        code: c`#include <stdio.h>
int main(void) {
    volatile double x = 1.0 + 0x1p-27;
    double y = x * x - (1.0 + 0x1p-26);
    printf("%d\n", y == 0.0);
    return 0;
}
`,
    },
    {
        id: "c99_long_double", area: C99, title: "long double is 64-bit", status: "difference",
        note: "Clang uses 128-bit long double on wasm32",
        expect: "8 53\n",
        code: c`#include <stdio.h>
#include <float.h>
int main(void) {
    printf("%zu %d\n", sizeof(long double), LDBL_MANT_DIG);
    return 0;
}
`,
    },
    {
        id: "c99_bitfields", area: C99, title: "Bitfield layout and values", status: "supported",
        code: c`#include <stdio.h>
#include <string.h>
#include <stdint.h>
struct A { unsigned a : 3; unsigned b : 5; unsigned c : 24; };
struct B { int s : 4; unsigned u : 4; _Bool f : 1; };
struct C { char x; int : 0; char y; };
struct D { unsigned char lo : 4, hi : 4; unsigned short w : 9; };
int main(void) {
    struct A a = { 5, 19, 100 };
    struct B b = { -3, 15, 1 };
    uint32_t raw;
    a.a += 4;
    b.s = 9;
    memcpy(&raw, &a, 4);
    printf("%zu %zu %zu %zu\n", sizeof(struct A), sizeof(struct B), sizeof(struct C), sizeof(struct D));
    printf("%u %u %u %08x\n", a.a, a.b, a.c, raw);
    printf("%d %u %d\n", b.s, b.u, b.f);
    struct D d = { 0xA, 0x5, 300 };
    unsigned char bytes[sizeof d];
    memcpy(bytes, &d, sizeof d);
    printf("%02x %u\n", bytes[0], d.w);
    return 0;
}
`,
    },
    {
        id: "c99_struct_layout", area: C99, title: "Struct padding, alignment and offsetof", status: "supported",
        code: c`#include <stdio.h>
#include <stddef.h>
struct S1 { char c; double d; short s; };
struct S2 { char a; long long b; char c[3]; };
struct S3 { short s; struct S1 inner; char tail; };
union U { char c[5]; int i; double d; };
int main(void) {
    printf("%zu %zu %zu %zu\n", sizeof(struct S1), offsetof(struct S1, d), offsetof(struct S1, s), _Alignof(struct S1));
    printf("%zu %zu %zu\n", sizeof(struct S2), offsetof(struct S2, b), offsetof(struct S2, c));
    printf("%zu %zu %zu\n", sizeof(struct S3), offsetof(struct S3, inner), offsetof(struct S3, tail));
    printf("%zu %zu\n", sizeof(union U), _Alignof(union U));
    printf("%zu %zu\n", sizeof(struct S1[3]), _Alignof(long long));
    return 0;
}
`,
    },
    {
        id: "c99_designated_init", area: C99, title: "Designated initializers", status: "supported",
        code: c`#include <stdio.h>
struct P { int x, y; };
struct Q { struct P p; int arr[4]; const char *name; };
int main(void) {
    int a[6] = { [4] = 40, [1] = 10, 11, [0] = 1 };
    struct Q q = { .arr = { [2] = 7 }, .p.y = 3, .name = "q", .p.x = 2 };
    struct P ps[3] = { [2] = { .y = 9 }, [0].x = 5 };
    struct Q r = { .p = { 1, 2 }, .p.x = 100 };
    printf("%d %d %d %d %d %d\n", a[0], a[1], a[2], a[3], a[4], a[5]);
    printf("%d %d %d %d %s\n", q.p.x, q.p.y, q.arr[2], q.arr[3], q.name);
    printf("%d %d %d %d\n", ps[0].x, ps[0].y, ps[2].y, ps[1].x);
    printf("%d %d\n", r.p.x, r.p.y);
    return 0;
}
`,
    },
    {
        id: "c99_compound_literals", area: C99, title: "Compound literals (file and block scope)", status: "supported",
        code: c`#include <stdio.h>
struct P { int x, y; };
static int *gp = (int[]){ 10, 20, 30 };
static int sum(struct P p) { return p.x + p.y; }
int main(void) {
    int *p = (int[]){ 1, 2, 3 };
    struct P *pp = &(struct P){ 4, 5 };
    p[1] = 50;
    pp->y = 60;
    printf("%d %d %d\n", p[1], pp->y, gp[2]);
    printf("%d %d\n", sum((struct P){ .y = 7, .x = 8 }), ((int[]){ 9, 8, 7 })[2]);
    for (int i = 0; i < 2; i++) {
        int *q = (int[]){ i, i * 2 };
        printf("%d ", q[1]);
    }
    printf("\n");
    return 0;
}
`,
    },
    {
        id: "c99_flexible_array", area: C99, title: "Flexible array members", status: "supported",
        code: c`#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>
struct Buf { int len; double scale; int data[]; };
int main(void) {
    struct Buf *b = malloc(sizeof(struct Buf) + 5 * sizeof(int));
    b->len = 5;
    for (int i = 0; i < b->len; i++) b->data[i] = i * i;
    printf("%zu %zu %d %d\n", sizeof(struct Buf), offsetof(struct Buf, data), b->data[4], b->len);
    free(b);
    return 0;
}
`,
    },
    {
        id: "c99_struct_by_value", area: C99, title: "Structs passed and returned by value", status: "supported",
        code: c`#include <stdio.h>
struct Big { int v[10]; double d; char c; };
struct Small { char a; short b; };
struct Pair { struct Small s; double d; };
static struct Big make_big(int base) {
    struct Big b;
    for (int i = 0; i < 10; i++) b.v[i] = base + i;
    b.d = base * 0.5;
    b.c = 'A' + base;
    return b;
}
static int big_sum(struct Big b) { int s = 0; b.v[0] = 1000; for (int i = 0; i < 10; i++) s += b.v[i]; return s; }
static struct Small small(char a, short b) { struct Small s = { a, b }; return s; }
static struct Pair pair(struct Small s, double d) { struct Pair p; p.s = s; p.d = d; return p; }
static struct Small (*fp)(char, short) = small;
int main(void) {
    struct Big b = make_big(3);
    struct Big c = b;
    c.v[9] = -1;
    printf("%d %d %d %f %c\n", big_sum(b), b.v[0], b.v[9], b.d, b.c);
    printf("%d %d\n", c.v[9], make_big(5).v[2]);
    struct Pair p = pair(fp('x', 300), 2.5);
    printf("%c %d %f\n", p.s.a, p.s.b, p.d);
    return 0;
}
`,
    },
    {
        id: "c99_unions", area: C99, title: "Unions, union initialization and type punning", status: "supported",
        code: c`#include <stdio.h>
#include <stdint.h>
union F { float f; uint32_t u; unsigned char b[4]; };
union D { double d; uint64_t u; };
int main(void) {
    union F a = { 1.0f };
    union F b = { .u = 0x40490fdbu };
    union D d = { .d = -2.0 };
    printf("%08x %.6f %02x\n", a.u, b.f, a.b[3]);
    printf("%016llx\n", (unsigned long long)d.u);
    return 0;
}
`,
    },
    {
        id: "c99_vla", area: C99, title: "Variable length arrays (one dimension) and int a[n] parameters", status: "supported",
        code: c`#include <stdio.h>
static int sum(int n, const int a[n]) { int t = 0; for (int i = 0; i < n; i++) t += a[i]; return t; }
int main(void) {
    for (int n = 1; n <= 5; n++) {
        int a[n];
        double d[n + 1];
        for (int i = 0; i < n; i++) a[i] = i * 10;
        d[n] = 0.5;
        printf("%zu %zu %d %d %.1f\n", sizeof a, sizeof d, a[n - 1], sum(n, a), d[n]);
    }
    return 0;
}
`,
    },
    {
        id: "c99_vla_multidim", area: C99, title: "Multi-dimensional variable length arrays and VLA typedefs", status: "limitation",
        note: "only the first array dimension may be a runtime value; inner dimensions must be constants",
        code: c`#include <stdio.h>
static int trace(int n, int m[n][n]) { int t = 0; for (int i = 0; i < n; i++) t += m[i][i]; return t; }
int main(void) {
    for (int n = 2; n <= 4; n++) {
        int a[n];
        int m[n][n];
        for (int i = 0; i < n; i++) { a[i] = i * 10; for (int j = 0; j < n; j++) m[i][j] = i * n + j; }
        typedef int Row[n];
        Row *rows = m;
        printf("%zu %zu %d %d %d\n", sizeof a, sizeof m, a[n - 1], trace(n, m), rows[1][0]);
    }
    return 0;
}
`,
    },
    {
        id: "c99_knr_functions", area: C99, title: "K&R function definitions and default promotions", status: "supported",
        code: c`#include <stdio.h>
int add(a, b) int a; int b; { return a + b; }
double halve(x) float x; { return x / 2; }
int count(s) char *s; { int n = 0; while (*s++) n++; return n; }
int main(void) {
    printf("%d %f %d\n", add(2, 40), halve(5.0f), count("hello"));
    return 0;
}
`,
    },
    {
        id: "c99_inline_restrict", area: C99, title: "inline functions and restrict", status: "supported",
        code: c`#include <stdio.h>
static inline int sq(int x) { return x * x; }
inline int cube(int x) { return x * x * x; }
extern inline int cube(int x);
static void addv(int n, int *restrict dst, const int *restrict a, const int *restrict b) {
    for (int i = 0; i < n; i++) dst[i] = a[i] + b[i];
}
int main(void) {
    int a[3] = { 1, 2, 3 }, b[3] = { 10, 20, 30 }, d[3];
    addv(3, d, a, b);
    printf("%d %d %d %d\n", sq(7), cube(3), d[0], d[2]);
    return 0;
}
`,
    },
    {
        id: "c99_mixed_decls", area: C99, title: "Mixed declarations and statements, for-loop scope", status: "supported",
        code: c`#include <stdio.h>
int main(void) {
    int i = 100;
    printf("%d\n", i);
    int total = 0;
    for (int i = 0; i < 5; i++) { int i2 = i * 2; total += i2; }
    int after = total + i;
    printf("%d %d\n", total, after);
    return 0;
}
`,
    },
    {
        id: "c99_ucn", area: C99, title: "Universal character names", status: "supported",
        code: c`#include <stdio.h>
#include <string.h>
int main(void) {
    int café = 3;
    const char *s = "é中";
    printf("%d %zu", café, strlen(s));
    for (const char *p = s; *p; p++) printf(" %02x", (unsigned char)*p);
    printf("\n");
    return 0;
}
`,
    },
    {
        id: "c99_bool", area: C99, title: "_Bool conversions and stdbool.h", status: "supported",
        code: c`#include <stdio.h>
#include <stdbool.h>
int main(void) {
    volatile int big = 256;
    volatile double half = 0.5;
    _Bool a = big, b = half, c = 0.0;
    bool d = true;
    d += 5;
    printf("%d %d %d %d %zu\n", a, b, c, d, sizeof(bool));
    return 0;
}
`,
    },
    {
        id: "c99_pointers_arrays", area: C99, title: "Pointer arithmetic, arrays of arrays, pointer to array", status: "supported",
        code: c`#include <stdio.h>
#include <stddef.h>
int main(void) {
    int a[3][4];
    for (int i = 0; i < 3; i++) for (int j = 0; j < 4; j++) a[i][j] = i * 4 + j;
    int (*row)[4] = a + 1;
    int *flat = &a[0][0];
    int **pp;
    int *p = &a[2][3];
    pp = &p;
    ptrdiff_t d = &a[2][1] - &a[0][3];
    printf("%d %d %d %td\n", (*row)[2], flat[11], **pp, d);
    printf("%zu %zu %zu\n", sizeof a, sizeof a[0], sizeof *row);
    printf("%d %d\n", p > flat, *(*(a + 2) + 1));
    void *v = flat;
    printf("%d\n", ((int *)v)[5]);
    return 0;
}
`,
    },
    {
        id: "c99_strings_chars", area: C99, title: "String literals, escapes and character constants", status: "supported",
        code: c`#include <stdio.h>
#include <wchar.h>
int main(void) {
    char exact[3] = "abc";
    const char *cat = "con" "cat" "enated";
    const char esc[] = "\a\b\f\v\x41\101\?\\\"\'";
    printf("%c%c%c %s %zu\n", exact[0], exact[1], exact[2], cat, sizeof esc);
    for (size_t i = 0; i < sizeof esc; i++) printf("%d ", esc[i]);
    printf("\n%zu %zu %zu\n", sizeof('a'), sizeof(L"ab"), sizeof(wchar_t));
    printf("%d %d\n", '\377', (int)L'\x1234');
    return 0;
}
`,
    },
    {
        id: "c99_static_globals", area: C99, title: "Static locals, global initializers with addresses", status: "supported",
        code: c`#include <stdio.h>
static int counter(void) { static int n = 10; return n++; }
int g = 5;
int *gp = &g;
const char *names[] = { "zero", "one", "two" };
struct Ent { const char *name; int (*fn)(void); int *ref; };
struct Ent table[] = { { "ctr", counter, &g } };
int tentative;
int tentative;
char buf[4] = { 'x' };
int main(void) {
    counter();
    *gp += 1;
    printf("%d %d %s %s %d %d\n", counter(), g, names[2], table[0].name, table[0].fn(), *table[0].ref);
    printf("%d %d %d\n", tentative, buf[0], buf[3]);
    return 0;
}
`,
    },
    {
        id: "c99_function_pointers", area: C99, title: "Function pointers (arrays, returning pointers, casts)", status: "supported",
        code: c`#include <stdio.h>
#include <stdint.h>
typedef int (*binop)(int, int);
static int add(int a, int b) { return a + b; }
static int sub(int a, int b) { return a - b; }
static int mul(int a, int b) { return a * b; }
static binop pick(int i) { static binop ops[] = { add, sub, mul }; return ops[i]; }
static int apply(int (*f)(int, int), int a, int b) { return (*f)(a, b); }
int main(void) {
    binop ops[3] = { add, sub, mul };
    int r = 0;
    for (int i = 0; i < 3; i++) r = r * 100 + ops[i](7, 3);
    uintptr_t bits = (uintptr_t)mul;
    binop back = (binop)bits;
    printf("%d %d %d %d\n", r, pick(1)(10, 4), apply(mul, 6, 7), back(2, 3));
    printf("%d %d\n", ops[0] == add, pick(2) != add);
    return 0;
}
`,
    },
    {
        id: "c99_varargs", area: C99, title: "User variadic functions (stdarg.h)", status: "supported",
        code: c`#include <stdio.h>
#include <stdarg.h>
struct V { int a; double b; };
static double mix(const char *fmt, ...) {
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    double t = 0;
    for (const char *p = fmt; *p; p++) {
        switch (*p) {
        case 'i': t += va_arg(ap, int); break;
        case 'l': t += (double)va_arg(ap, long long); break;
        case 'd': t += va_arg(ap, double); break;
        case 's': t += (double)(*va_arg(ap, const char *)); break;
        case 'v': { struct V v = va_arg(ap, struct V); t += v.a + v.b; break; }
        }
    }
    int first = va_arg(ap2, int);
    va_end(ap2);
    va_end(ap);
    return t + first * 1000;
}
int main(void) {
    char ch = 'A';
    short sh = -2;
    float fl = 1.5f;
    struct V v = { 3, 0.25 };
    printf("%f\n", mix("iidl", (int)ch, (int)sh, fl, 5000000000LL));
    printf("%f\n", mix("isv", 2, "a", v));
    return 0;
}
`,
    },
    {
        id: "c99_control_flow", area: C99, title: "goto (incl. into loops), switch forms, Duff's device", status: "supported",
        code: c`#include <stdio.h>
static int duff(int n) { int s = 0, r = (n + 3) / 4; switch (n % 4) { case 0: do { s++; case 3: s++; case 2: s++; case 1: s++; } while (--r > 0); } return s; }
static int sparse(int x) { switch (x) { case -1000000: return 1; case 7: return 2; case 1 << 20: return 3; default: return 4; } }
static int nested(int x) { int r = 0; switch (x) { case 1: r = 10; if (0) { case 2: r = 20; } r += 5; break; default: r = 99; } return r; }
static int irreducible(int a) { int s = 0; if (a) goto L2; L1: s += 10; L2: s += 1; if (s < 30) goto L1; return s; }
int main(void) {
    int x = 0, i = 2;
    goto mid;
    while (i < 5) { x += 100; mid: x += i; i++; }
    int brk = 0;
    for (int a = 0; a < 5; a++) { for (int b = 0; b < 5; b++) { if (b == 3) break; if (a == b) continue; brk += a * b; } }
    int dw = 0;
    do { dw++; } while (dw < 3);
    int comma = 0;
    for (int p = 0, q = 10; p < q; p++, q--) comma += q - p;
    printf("%d %d %d %d %d\n", x, duff(7), duff(8), brk, dw);
    printf("%d %d %d %d\n", sparse(7), sparse(1 << 20), sparse(-1000000), sparse(3));
    printf("%d %d %d %d %d\n", nested(1), nested(2), nested(3), irreducible(1), irreducible(0));
    printf("%d\n", comma);
    return 0;
}
`,
    },
    {
        id: "c99_recursion", area: C99, title: "Recursion (mutual, deep, Ackermann)", status: "supported",
        code: c`#include <stdio.h>
static int is_odd(int n);
static int is_even(int n) { return n == 0 ? 1 : is_odd(n - 1); }
static int is_odd(int n) { return n == 0 ? 0 : is_even(n - 1); }
static int ack(int m, int n) { return m == 0 ? n + 1 : n == 0 ? ack(m - 1, 1) : ack(m - 1, ack(m, n - 1)); }
static long deep(int n) { volatile int pad[4] = { n, 0, 0, 0 }; return n == 0 ? 0 : pad[0] + deep(n - 1); }
int main(void) {
    printf("%d %d %d %ld\n", is_even(1000), is_odd(7), ack(2, 3), deep(2000));
    return 0;
}
`,
    },
    {
        id: "c99_enum_typedef_scope", area: C99, title: "Enums, typedef scoping, tag namespaces", status: "supported",
        code: c`#include <stdio.h>
enum Color { RED, GREEN = 5, BLUE, MAX = 0x7fffffff };
typedef int T;
struct T { T T; };
int main(void) {
    enum Color c = BLUE;
    struct T t = { 4 };
    {
        typedef double T;
        T inner = 2.5;
        printf("%f ", inner);
    }
    T outer = 7;
    printf("%d %d %d %zu %d %d\n", c, RED, MAX, sizeof(enum Color), t.T, outer);
    return 0;
}
`,
    },
    {
        id: "c99_operators_misc", area: C99, title: "sizeof, ternary typing, comma, compound assignment", status: "supported",
        code: c`#include <stdio.h>
int main(void) {
    int x = 5;
    short s = 1;
    double d = 2;
    size_t a = sizeof(x++);
    size_t b = sizeof(s + s);
    size_t t = sizeof(1 ? s : d);
    int cm = (x += 2, x * 3);
    x <<= 2; x |= 3; x ^= 1; x %= 7; x -= -4;
    unsigned u = 10; u >>= 1; u *= 3;
    printf("%zu %zu %zu %d %d %u %d\n", a, b, t, cm, x, u, !!x);
    printf("%d %d\n", (3 > 2) > 1, (1 == 1) != 0);
    return 0;
}
`,
    },
    {
        id: "c99_qualifiers", area: C99, title: "const and volatile", status: "supported",
        code: c`#include <stdio.h>
struct Cfg { const int id; volatile int hits; };
static const int table[] = { 1, 2, 3 };
int main(void) {
    struct Cfg c = { 42, 0 };
    c.hits++;
    c.hits++;
    const int *p = table;
    int *const q = (int *)&c.hits;
    *q += 10;
    printf("%d %d %d %zu\n", c.id, c.hits, p[2], sizeof table);
    return 0;
}
`,
    },
    {
        id: "c99_large_locals", area: C99, title: "Large local arrays on the shadow stack", status: "supported",
        code: c`#include <stdio.h>
#include <string.h>
static unsigned checksum(void) {
    unsigned char big[40000];
    memset(big, 0, sizeof big);
    for (unsigned i = 0; i < sizeof big; i += 7) big[i] = (unsigned char)i;
    unsigned s = 0;
    for (unsigned i = 0; i < sizeof big; i++) s = s * 31u + big[i];
    return s;
}
int main(void) {
    printf("%u %u\n", checksum(), checksum());
    return 0;
}
`,
    },
    {
        id: "c99_literals", area: C99, title: "Integer literal types and suffixes", status: "supported",
        code: c`#include <stdio.h>
int main(void) {
    printf("%zu %zu %zu %zu\n", sizeof(2147483647), sizeof(2147483648), sizeof(0x80000000), sizeof(0xFFFFFFFFF));
    printf("%zu %zu %zu %zu\n", sizeof(10u), sizeof(10L), sizeof(10ULL), sizeof(4294967295));
    printf("%d %d %d\n", 017, 0x1F, 'A');
    printf("%d\n", -2147483647 - 1 < 0);
    return 0;
}
`,
    },

    // ---------------------------------------------------------------- Preprocessor
    {
        id: "pp_macros", area: PP, title: "Object, function-like and variadic macros", status: "supported",
        code: c`#include <stdio.h>
#define N 10
#define SQ(x) ((x) * (x))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define CALL(f, ...) f(__VA_ARGS__)
#define COUNT(...) count_args(0, __VA_ARGS__, -1)
#define STR(x) #x
#define XSTR(x) STR(x)
#define CAT(a, b) a##b
#define same same
#define EMPTY
#define PAREN(x) [x]
static int count_args(int z, ...) { (void)z; return 3; }
static int add3(int a, int b, int c) { return a + b + c; }
int main(void) {
    int CAT(var, 1) = 5;
    int same = 2;
    printf("%d %d %d %d\n", SQ(N + 1), MAX(3, 9), CALL(add3, 1, 2, 3), var1);
    printf("%s %s %s\n", STR(a  +   "q\n"), XSTR(N), STR(PAREN((1, 2))));
    printf("%d %d %s\n", same, COUNT(1, 2), STR(EMPTY));
    return 0;
}
`,
    },
    {
        id: "pp_standard_examples", area: PP, title: "Macro examples from the C standard (6.10.3.5)", status: "supported",
        code: c`#include <stdio.h>
#include <string.h>
#define S2(...) #__VA_ARGS__
#define S(...) S2(__VA_ARGS__)
static void show(const char *s) { for (; *s; s++) if (*s != ' ') putchar(*s); putchar('\n'); }
#define x 3
#define f(a) f(x * (a))
#undef x
#define x 2
#define g f
#define z z[0]
#define h g(~
#define m(a) a(w)
#define w 0,1
#define t(a) a
#define p() int
#define q(x) x
#define r(x,y) x ## y
#define str(x) # x
#define xstr(s) str(s)
#define INCFILE(n) vers ## n
#define glue(a, b) a ## b
#define xglue(a, b) glue(a, b)
#define HIGHLOW "hello"
#define LOW LOW ", world"
#define t3(x,y,z) x ## y ## z
#define hash_hash # ## #
#define mkstr(a) # a
#define in_between(a) mkstr(a)
#define join(c, d) in_between(c hash_hash d)
#define showlist(...) #__VA_ARGS__
int main(void) {
    show(S(f(y+1) + f(f(z)) % t(t(g)(0) + t)(1);));
    show(S(p() i[q()] = { q(1), r(2,3), r(4,), r(,5), r(,) };));
    show(S(char c[2][6] = { str(hello), str() };));
#undef h
    show(xstr(INCFILE(2).h));
    show(glue(HIGH, LOW));
    show(xglue(HIGH, LOW));
    show(S(t3(1,2,3), t3(,4,5), t3(6,,7), t3(8,9,), t3(10,,), t3(,11,), t3(,,12), t3(,,)));
    show(join(x, y));
    show(showlist(The first, second, and third items.));
    show(str(strncmp("abc\0d", "abc", '\4') == 0) str(: @\n));
    return 0;
}
`,
    },
    {
        id: "pp_conditionals", area: PP, title: "#if expressions, defined, #elif, nesting", status: "supported",
        code: c`#include <stdio.h>
#define A 3
#define B
int main(void) {
#if A * 2 == 6 && defined(B) && !defined C
    printf("one ");
#endif
#if -1 > 0u
    printf("unsigned ");
#endif
#if UNDEFINED_NAME == 0
    printf("undef-is-zero ");
#endif
#if 'A' == 65 && (0x10 >> 2) == 4 && (5 ? 7 : 8) == 7
    printf("chars ");
#endif
#ifdef B
#  ifndef A
    printf("wrong ");
#  elif A > 5
    printf("wrong ");
#  elif A == 3
    printf("elif ");
#  else
    printf("wrong ");
#  endif
#endif
#if 0
#error this must be skipped
#garbage directive inside skipped block
#endif
    printf("\n");
    return 0;
}
`,
    },
    {
        id: "pp_include_once", area: PP, title: "#include with quotes, #pragma once, include guards", status: "supported",
        files: {
            "once.h": "#pragma once\nstatic int once_count = 1;\n",
            "guard.h": "#ifndef GUARD_H\n#define GUARD_H\nstatic int guard_value = 7;\n#endif\n",
            "sub/inner.h": "#define INNER 42\n",
        },
        code: c`#include <stdio.h>
#include "once.h"
#include "once.h"
#include "guard.h"
#include "guard.h"
#include "sub/inner.h"
int main(void) {
    printf("%d %d %d\n", once_count, guard_value, INNER);
    return 0;
}
`,
    },
    {
        id: "pp_line_file", area: PP, title: "__LINE__, __FILE__ and #line", status: "supported",
        code: c`#include <stdio.h>
#include <string.h>
int main(void) {
    int a = __LINE__;
#line 100
    int b = __LINE__;
#line 200 "renamed.c"
    const char *f = __FILE__;
    printf("%d %d %s %d\n", a, b, f, __LINE__);
    printf("%d\n", strstr(__func__, "main") != 0);
    return 0;
}
`,
    },
    {
        id: "pp_predefined_macros", area: PP, title: "Predefined target macros match Clang", status: "supported",
        code: c`#include <stdio.h>
#define S2(x) #x
#define S(x) S2(x)
int main(void) {
    printf("%d %ld %d\n", __STDC__, (long)__STDC_VERSION__, __CHAR_BIT__);
#if defined(__wasm__) && defined(__wasm32__) && defined(__wasm)
    printf("wasm ");
#endif
#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    printf("le ");
#endif
#ifdef __ILP32__
    printf("ilp32 ");
#endif
    printf("%d %d %d %d %d\n", __SIZEOF_POINTER__, __SIZEOF_LONG__, __SIZEOF_INT__, __SIZEOF_LONG_LONG__, __SIZEOF_SIZE_T__);
    printf("%d %lld %d\n", __INT_MAX__, (long long)__LONG_LONG_MAX__, __SCHAR_MAX__);
    printf("%s | %s | %s\n", S(__SIZE_TYPE__), S(__PTRDIFF_TYPE__), S(__INTPTR_TYPE__));
    return 0;
}
`,
    },
    {
        id: "pp_pragmas", area: PP, title: "_Pragma operator and unknown pragmas are accepted", status: "supported",
        code: c`#include <stdio.h>
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma some_vendor_thing 1 2 3
_Pragma("GCC diagnostic pop")
#define DO_PRAGMA(x) _Pragma(#x)
DO_PRAGMA(GCC diagnostic ignored "-Wunused")
int main(void) {
    printf("pragmas ok\n");
    return 0;
}
`,
    },
    {
        id: "pp_token_paste_rescan", area: PP, title: "Token pasting followed by rescanning", status: "supported",
        code: c`#include <stdio.h>
#define CAT(a, b) a ## b
#define XCAT(a, b) CAT(a, b)
#define PREFIX my_
#define my_value 77
#define F(x) x + 1
#define G F
#define APPLY(m, a) m(a)
#define ARGS (5)
#define CALL_NOARGS(m) m ARGS
#define ID(x) x
int main(void) {
    int my_x = 3;
    printf("%d %d %d %d\n", XCAT(PREFIX, value), XCAT(my_, x), APPLY(G, 2), ID(CALL_NOARGS(F)));
    return 0;
}
`,
    },

    // ---------------------------------------------------------------- C11 / C17
    {
        id: "c11_static_assert", area: C11, title: "_Static_assert", status: "supported",
        code: c`#include <stdio.h>
#include <assert.h>
_Static_assert(sizeof(int) == 4, "int");
static_assert(sizeof(void *) == 4, "ptr");
struct S { int a; _Static_assert(1, "in struct"); };
int main(void) {
    _Static_assert(sizeof(struct S) == 4, "S");
    printf("ok\n");
    return 0;
}
`,
    },
    {
        id: "c11_generic", area: C11, title: "_Generic selection", status: "supported",
        code: c`#include <stdio.h>
#define K(x) _Generic((x), int: "int", long: "long", long long: "llong", unsigned: "uint", char: "char", \
    signed char: "schar", float: "float", double: "double", const char *: "cstr", char *: "str", default: "other")
int main(void) {
    const int ci = 1;
    long l = 2;
    char ch = 'a';
    char buf[4] = "x";
    short sh = 3;
    printf("%s %s %s %s %s\n", K(1), K(ci), K(l), K(3LL), K(2u));
    printf("%s %s %s %s %s\n", K(ch), K((signed char)1), K(1.0f), K(1.0), K("lit"));
    printf("%s %s %s %s\n", K(buf), K((const char *)buf), K(sh), K(sh + sh));
    return 0;
}
`,
    },
    {
        id: "c11_alignment", area: C11, title: "_Alignas, _Alignof, max_align_t, aligned_alloc", status: "supported",
        code: c`#include <stdio.h>
#include <stdalign.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
struct S { char c; alignas(16) int x; };
_Alignas(32) static char g[3];
int main(void) {
    _Alignas(8) char local[5];
    void *p = aligned_alloc(64, 128);
    printf("%zu %zu %zu %zu\n", alignof(struct S), sizeof(struct S), offsetof(struct S, x), alignof(max_align_t));
    printf("%d %d %d\n", (int)((uintptr_t)g % 32), (int)((uintptr_t)local % 8), (int)((uintptr_t)p % 64));
    free(p);
    return 0;
}
`,
    },
    {
        id: "c11_noreturn", area: C11, title: "_Noreturn and <stdnoreturn.h>", status: "supported",
        code: c`#include <stdio.h>
#include <stdlib.h>
#include <stdnoreturn.h>
noreturn static void die(void) { abort(); }
_Noreturn static void die2(void) { abort(); }
int main(void) {
    volatile int never = 0;
    if (never) die();
    if (never) die2();
    printf("ok\n");
    return 0;
}
`,
    },
    {
        id: "c11_anonymous_members", area: C11, title: "Anonymous structs and unions", status: "supported",
        code: c`#include <stdio.h>
#include <stdint.h>
struct Reg { int tag; union { struct { uint16_t lo, hi; }; uint32_t word; }; };
int main(void) {
    struct Reg r = { .tag = 1, .lo = 0x1234, .hi = 0x0002 };
    printf("%d %08x %zu\n", r.tag, r.word, sizeof r);
    r.word = 0xAABBCCDD;
    printf("%04x %04x\n", r.lo, r.hi);
    return 0;
}
`,
    },
    {
        id: "c11_unicode_literals", area: C11, title: "u8, u and U literals, <uchar.h>", status: "supported",
        code: c`#include <stdio.h>
#include <uchar.h>
int main(void) {
    const char *s8 = u8"é!";
    const char16_t *s16 = u"é\U0001F600";
    const char32_t *s32 = U"\U0001F600z";
    printf("%zu %zu %zu\n", sizeof(u8"ab"), sizeof(u"ab"), sizeof(U"ab"));
    printf("%02x %02x %04x %04x %04x %08x %u\n", (unsigned char)s8[0], (unsigned char)s8[1], s16[0], s16[1], s16[2], (unsigned)s32[0], (unsigned)s32[1]);
    printf("%u %u\n", (unsigned)u'x', (unsigned)U'\U0001F600');
    return 0;
}
`,
    },
    {
        id: "c11_atomics", area: C11, title: "_Atomic and <stdatomic.h> (single-threaded)", status: "supported",
        code: c`#include <stdio.h>
#include <stdatomic.h>
int main(void) {
    _Atomic int a = 5;
    atomic_int b = ATOMIC_VAR_INIT(10);
    a++;
    a += 4;
    int old = atomic_fetch_add(&b, 3);
    int expected = 13;
    _Bool swapped = atomic_compare_exchange_strong(&b, &expected, 20);
    atomic_store(&a, atomic_load(&a) * 2);
    atomic_flag f = ATOMIC_FLAG_INIT;
    _Bool was = atomic_flag_test_and_set(&f);
    printf("%d %d %d %d %d\n", (int)a, old, (int)b, swapped, was);
    return 0;
}
`,
    },
    {
        id: "c11_thread_local", area: C11, title: "_Thread_local (compiled as a normal static)", status: "supported",
        code: c`#include <stdio.h>
static _Thread_local int tl = 3;
static int bump(void) { static _Thread_local int n; return ++n; }
int main(void) {
    tl += 4;
    bump();
    printf("%d %d\n", tl, bump());
    return 0;
}
`,
    },
    {
        id: "c11_threads_header", area: C11, title: "<threads.h> (threads are a non-goal)", status: "limitation",
        note: "threads are a non-goal; the header does not exist",
        code: c`#include <stdio.h>
#include <threads.h>
int main(void) { printf("%d\n", thrd_success == 0); return 0; }
`,
    },

    // ---------------------------------------------------------------- C23
    {
        id: "c23_nullptr", area: C23, title: "nullptr and nullptr_t", status: "supported", std: "c23",
        code: c`#include <stdio.h>
#include <stddef.h>
int main(void) {
    int *p = nullptr;
    nullptr_t n = nullptr;
    void *v = n;
    printf("%d %d %zu\n", p == nullptr, v == NULL, sizeof(nullptr_t));
    return 0;
}
`,
    },
    {
        id: "c23_bool_keywords", area: C23, title: "bool, true and false as keywords", status: "supported", std: "c23",
        code: c`#include <stdio.h>
int main(void) {
    bool a = true, b = false;
    printf("%d %d %d %zu\n", a, b, true + true, sizeof(bool));
    return 0;
}
`,
    },
    {
        id: "c23_typeof", area: C23, title: "typeof and typeof_unqual", status: "supported", std: "c23",
        code: c`#include <stdio.h>
int main(void) {
    const int ci = 3;
    typeof(ci) a = 4;
    typeof_unqual(ci) b = 5;
    b++;
    typeof(int[3]) arr = { 1, 2, 3 };
    typeof(1.5f) f = 2;
    printf("%d %d %zu %zu\n", a, b, sizeof arr, sizeof f);
    return 0;
}
`,
    },
    {
        id: "c23_constexpr", area: C23, title: "constexpr objects", status: "supported", std: "c23",
        code: c`#include <stdio.h>
constexpr int N = 4;
constexpr double HALF = 0.5;
struct P { int x, y; };
constexpr struct P ORIGIN = { 1, 2 };
int main(void) {
    int arr[N * 2] = {};
    static_assert(N == 4);
    printf("%zu %f %d %d\n", sizeof arr, HALF, ORIGIN.x, ORIGIN.y);
    return 0;
}
`,
    },
    {
        id: "c23_literals", area: C23, title: "Binary literals and digit separators", status: "supported", std: "c23",
        code: c`#include <stdio.h>
int main(void) {
    printf("%d %d %ld %u\n", 0b1010, 0B11'00, 1'000'000L, 0xFF'FFu);
    return 0;
}
`,
    },
    {
        id: "c23_attributes", area: C23, title: "Standard [[...]] attributes", status: "supported", std: "c23",
        code: c`#include <stdio.h>
#include <stdlib.h>
[[deprecated("use g")]] static int old_fn(void) { return 1; }
[[nodiscard]] static int must(int v) { return v * 2; }
[[noreturn]] static void stop(void) { abort(); }
static int sw(int v) {
    switch (v) {
    case 1: v += 10; [[fallthrough]];
    case 2: return v + 1;
    default: return 0;
    }
}
int main([[maybe_unused]] int argc, [[maybe_unused]] char **argv) {
    [[maybe_unused]] int unused = 0;
    volatile int no = 0;
    if (no) stop();
    printf("%d %d %d\n", must(4), sw(1), sw(2) + 0 * old_fn());
    return 0;
}
`,
    },
    {
        id: "c23_empty_init", area: C23, title: "Empty initializer braces", status: "supported", std: "c23",
        code: c`#include <stdio.h>
struct S { int a; double b; char c[4]; };
int main(void) {
    int x = {};
    int arr[5] = {};
    struct S s = {};
    printf("%d %d %d %f %d\n", x, arr[0], arr[4], s.b, s.c[3]);
    return 0;
}
`,
    },
    {
        id: "c23_static_assert_nomsg", area: C23, title: "static_assert without a message", status: "supported", std: "c23",
        code: c`#include <stdio.h>
static_assert(sizeof(long) == 4);
int main(void) { static_assert(1 + 1 == 2); printf("ok\n"); return 0; }
`,
    },
    {
        id: "c23_embed", area: C23, title: "#embed with limit, prefix, suffix and if_empty", status: "supported", std: "c23",
        files: { "data.bin": "HELLO", "empty.bin": "" },
        code: c`#include <stdio.h>
static const unsigned char all[] = {
#embed "data.bin"
};
static const unsigned char part[] = {
#embed "data.bin" limit(2) prefix(1,) suffix(,9)
};
static const unsigned char none[] = {
#embed "empty.bin" if_empty(77)
};
int main(void) {
    printf("%zu %c%c %zu %d %d %d %d\n", sizeof all, all[0], all[4], sizeof part, part[0], part[1], part[3], none[0]);
#if __has_embed("data.bin") == 1 && __has_embed("empty.bin") == 2 && __has_embed("missing.bin") == 0
    printf("has_embed ok\n");
#endif
    return 0;
}
`,
    },
    {
        id: "c23_has_include_attr", area: C23, title: "__has_include and __has_c_attribute", status: "supported", std: "c23",
        code: c`#include <stdio.h>
int main(void) {
#if __has_include(<stdio.h>) && !__has_include(<no_such_header.h>) && __has_include("stdio.h")
    printf("has_include ");
#endif
#if __has_c_attribute(nodiscard) >= 202003L && __has_c_attribute(fallthrough) && !__has_c_attribute(not_an_attribute)
    printf("has_c_attribute");
#endif
    printf("\n");
    return 0;
}
`,
    },
    {
        id: "c23_auto", area: C23, title: "auto type inference (C23, not claimed)", status: "supported", std: "c23",
        code: c`#include <stdio.h>
int main(void) {
    auto x = 5;
    auto d = 2.5;
    printf("%zu %zu\n", sizeof x, sizeof d);
    return 0;
}
`,
    },
    {
        id: "c23_va_opt", area: C23, title: "__VA_OPT__ (C23, not claimed)", status: "supported", std: "c23",
        code: c`#include <stdio.h>
#define LOG(fmt, ...) printf(fmt __VA_OPT__(,) __VA_ARGS__)
int main(void) {
    LOG("plain\n");
    LOG("%d %d\n", 1, 2);
    return 0;
}
`,
    },
    {
        id: "c23_elifdef_warning", area: C23, title: "#elifdef, #elifndef and #warning (C23, not claimed)", status: "supported", std: "c23",
        code: c`#include <stdio.h>
#define B
int main(void) {
#ifdef A
    printf("A\n");
#elifdef B
    printf("B\n");
#endif
#ifdef A
#elifndef C
    printf("not C\n");
#endif
    return 0;
}
`,
    },

    // ---------------------------------------------------------------- C library
    {
        id: "libc_printf_ints", area: LIBC, title: "printf integer conversions, flags, width, precision", status: "supported",
        code: c`#include <stdio.h>
#include <stdint.h>
#include <stddef.h>
int main(void) {
    printf("[%d] [%i] [%u] [%x] [%X] [%o] [%c] [%%]\n", -42, 42, 3000000000u, 255, 255, 8, 'z');
    printf("[%5d] [%-5d] [%05d] [%+d] [% d] [%+.3d] [%.0d]\n", 42, 42, 42, 42, 42, 7, 0);
    printf("[%#x] [%#o] [%#X] [%#.3x]\n", 255, 8, 0xab, 1);
    printf("[%ld] [%lld] [%hd] [%hhd] [%hhu] [%lu]\n", -1L, -1LL, (short)70000, (signed char)200, (unsigned char)300, 4000000000UL);
    printf("[%zu] [%td] [%jd] [%llx]\n", (size_t)-1, (ptrdiff_t)-5, (intmax_t)-9, 0x123456789abcdefULL);
    printf("[%*d] [%-*d] [%.*d]\n", 6, 1, 4, 2, 3, 5);
    int n = printf("%s", "count");
    printf(" %d\n", n);
    return 0;
}
`,
    },
    {
        id: "libc_printf_strings", area: LIBC, title: "printf %s and %c with width and precision", status: "supported",
        code: c`#include <stdio.h>
int main(void) {
    printf("[%s] [%10s] [%-10s] [%.3s] [%10.2s] [%-*.*s]\n", "hi", "hi", "hi", "abcdef", "abcdef", 6, 2, "xyz");
    printf("[%3c] [%-3c] [%s]\n", 'a', 'b', "");
    return 0;
}
`,
    },
    {
        id: "libc_printf_floats", area: LIBC, title: "printf %f %e %g %a (correct rounding)", status: "supported",
        code: c`#include <stdio.h>
#include <math.h>
int main(void) {
    double v[] = { 0.0, -0.0, 1.0, 0.1, 0.125, 2.5, 3.5, 123456.789, 1e-10, 1e21, 6.02214076e23, 1.0 / 3.0, 9.995, 5e-324, 1.7976931348623157e308 };
    for (unsigned i = 0; i < sizeof v / sizeof v[0]; i++) {
        printf("%f | %.2f | %.0f | %e | %.3E | %g | %.10g | %#g | %G\n", v[i], v[i], v[i], v[i], v[i], v[i], v[i], v[i], v[i]);
    }
    printf("[%10.3f] [%-10.1f] [%+.2f] [% .1e] [%010.2f]\n", 3.14159, 2.5, 1.005, 12345.678, -1.5);
    printf("%f %f %e %g %F\n", INFINITY, -INFINITY, NAN, -NAN, INFINITY);
    printf("%.17g %.17g %.9g\n", 0.1 + 0.2, 1e23, 0.1f);
    printf("%a %a %A %.3a\n", 1.0, 0.1, -2.5, 3.14159);
    return 0;
}
`,
    },
    {
        id: "libc_snprintf", area: LIBC, title: "snprintf truncation and return value, sprintf", status: "supported",
        code: c`#include <stdio.h>
#include <string.h>
int main(void) {
    char buf[8];
    int n = snprintf(buf, sizeof buf, "%s-%d", "abcdef", 12345);
    int z = snprintf(NULL, 0, "%05.1f", 3.14159);
    char big[64];
    int s = sprintf(big, "%x/%c/%s", 48879, 'Q', "end");
    printf("%d [%s] %zu %d %d [%s]\n", n, buf, strlen(buf), z, s, big);
    return 0;
}
`,
    },
    {
        id: "libc_sscanf", area: LIBC, title: "sscanf conversions", status: "supported",
        code: c`#include <stdio.h>
int main(void) {
    int a = 0, b = 0, n = 0; unsigned x = 0; double d = 0; float f = 0; char s[16] = "", set[16] = ""; char ch = 0;
    int r1 = sscanf("  12 -34 0x1f 2.5e3 1.25 word abc123!", "%d %i %x %lf %f %15s %15[a-z]%n", &a, &b, &x, &d, &f, s, set, &n);
    int r2 = sscanf("7,q", "%d,%c", &a, &ch);
    long long ll = 0;
    int r3 = sscanf("-9000000000", "%lld", &ll);
    int r4 = sscanf("abc", "%d", &b);
    printf("%d %d %d %u %g %g %s %s %d\n", r1, a, b, x, d, (double)f, s, set, n);
    printf("%d %c %d %lld %d\n", r2, ch, r3, ll, r4);
    return 0;
}
`,
    },
    {
        id: "libc_string_h", area: LIBC, title: "string.h functions", status: "supported",
        code: c`#include <stdio.h>
#include <string.h>
int main(void) {
    char a[32] = "hello";
    char b[32];
    char pad[8];
    strcpy(b, a);
    strcat(b, ", world");
    strncat(a, "XYZ", 2);
    strncpy(pad, "ab", sizeof pad);
    printf("%s %s %zu %d %d\n", a, b, strlen(b), pad[2] == 0 && pad[7] == 0, (int)sizeof pad);
    printf("%d %d %d %d\n", strcmp("abc", "abd") < 0, strncmp("abcx", "abcy", 3), strcmp("b", "a") > 0, memcmp("ab\0c", "ab\0d", 4) < 0);
    printf("%s %s %s %s\n", strchr(b, 'o'), strrchr(b, 'o'), strstr(b, "wor"), strpbrk(b, ",w"));
    printf("%zu %zu %d\n", strspn("aabbc", "ab"), strcspn("hello", "lo"), strstr(b, "zz") == NULL);
    char m[] = "0123456789";
    memmove(m + 2, m, 5);
    memcpy(m, "AB", 2);
    memset(m + 8, '#', 2);
    printf("%s %s\n", m, (char *)memchr(m, '4', sizeof m));
    char t[] = "a,b,,c";
    for (char *tok = strtok(t, ","); tok; tok = strtok(NULL, ",")) printf("<%s>", tok);
    printf("\n");
    return 0;
}
`,
    },
    {
        id: "libc_ctype_h", area: LIBC, title: "ctype.h classification and case mapping (C locale)", status: "supported",
        code: c`#include <stdio.h>
#include <ctype.h>
int main(void) {
    unsigned long sums[12] = { 0 };
    for (int ch = -1; ch < 256; ch++) {
        int r[12] = { isalnum(ch), isalpha(ch), isblank(ch), iscntrl(ch), isdigit(ch), isgraph(ch), islower(ch), isprint(ch), ispunct(ch), isspace(ch), isupper(ch), isxdigit(ch) };
        for (int k = 0; k < 12; k++) if (r[k]) sums[k] += (unsigned long)(ch + 2);
    }
    for (int k = 0; k < 12; k++) printf("%lu ", sums[k]);
    printf("\n%c%c%c%c %d\n", toupper('a'), tolower('Q'), toupper('5'), tolower('z'), toupper(255));
    return 0;
}
`,
    },
    {
        id: "libc_strtol_strtod", area: LIBC, title: "strtol/strtoul/strtoll/strtod/atoi/atof and errno", status: "supported",
        code: c`#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <limits.h>
int main(void) {
    char *end;
    printf("%ld %ld %ld %ld\n", strtol("  -0x1A", &end, 0), strtol("0777", NULL, 0), strtol("z", NULL, 36), strtol("1011", NULL, 2));
    long v = strtol("123abc", &end, 10);
    printf("%ld [%s]\n", v, end);
    errno = 0;
    long big = strtol("99999999999999", NULL, 10);
    printf("%d %d\n", big == LONG_MAX, errno == ERANGE);
    printf("%lu %llu %lld\n", strtoul("-1", NULL, 10), strtoull("18446744073709551615", NULL, 10), strtoll("-9223372036854775808", NULL, 10));
    printf("%f %f %f %f\n", strtod("1e10", NULL), strtod("  -3.5abc", &end), strtod("0x1p4", NULL), strtod(".5", NULL));
    printf("[%s] %d %d\n", end, strtod("inf", NULL) > 1e308, strtod("-INFINITY", NULL) < -1e308);
    printf("%d %d %f %.20f\n", atoi(" 42xyz"), atoi("-7"), atof("2.5e-3"), strtod("0.1", NULL));
    printf("%d %d\n", strtof("3.4028235e38", NULL) == 3.4028235e38f, strtod("2.2250738585072014e-308", NULL) == 2.2250738585072014e-308);
    return 0;
}
`,
    },
    {
        id: "libc_stdlib_misc", area: LIBC, title: "qsort, bsearch, abs/div families, malloc family", status: "supported",
        code: c`#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int cmp(const void *a, const void *b) { int x = *(const int *)a, y = *(const int *)b; return (x > y) - (x < y); }
static int cmps(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }
int main(void) {
    int v[] = { 5, -2, 9, 0, 3, 3, -8 };
    qsort(v, 7, sizeof v[0], cmp);
    for (int i = 0; i < 7; i++) printf("%d ", v[i]);
    int key = 3;
    int *hit = bsearch(&key, v, 7, sizeof v[0], cmp);
    const char *w[] = { "pear", "apple", "fig" };
    qsort(w, 3, sizeof w[0], cmps);
    printf("| %d %s %s %s\n", hit ? *hit : -1, w[0], w[1], w[2]);
    div_t d = div(-17, 5);
    ldiv_t ld = ldiv(17L, -5L);
    lldiv_t lld = lldiv(-17LL, -5LL);
    printf("%d %ld %lld | %d %d %ld %ld %lld %lld\n", abs(-3), labs(-4L), llabs(-5LL), d.quot, d.rem, ld.quot, ld.rem, lld.quot, lld.rem);
    int *z = calloc(4, sizeof(int));
    int *g = malloc(2 * sizeof(int));
    g[0] = 1; g[1] = 2;
    g = realloc(g, 100 * sizeof(int));
    g[99] = 3;
    printf("%d %d %d %d\n", z[0] + z[3], g[0], g[1], g[99]);
    free(z);
    free(g);
    free(NULL);
    return 0;
}
`,
    },
    {
        id: "libc_malloc_stress", area: LIBC, title: "Many allocations and frees", status: "supported",
        code: c`#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
int main(void) {
    void *slots[256] = { 0 };
    unsigned seed = 1, bad = 0;
    for (int round = 0; round < 20000; round++) {
        seed = seed * 1103515245u + 12345u;
        unsigned i = (seed >> 8) & 255u;
        if (slots[i]) { free(slots[i]); slots[i] = 0; }
        else {
            size_t n = 1 + ((seed >> 16) % 3000u);
            unsigned char *p = malloc(n);
            if (!p || ((uintptr_t)p % 8) != 0) bad++;
            else { p[0] = 1; p[n - 1] = 2; slots[i] = p; }
        }
    }
    for (int i = 0; i < 256; i++) free(slots[i]);
    printf("bad=%u\n", bad);
    return 0;
}
`,
    },
    {
        id: "libc_math_exact", area: LIBC, title: "math.h functions with exact results", status: "supported",
        code: c`#include <stdio.h>
#include <math.h>
int main(void) {
    double v[] = { -2.5, -1.5, -0.5, 0.5, 1.5, 2.5, 7.0 };
    for (int i = 0; i < 7; i++) {
        double x = v[i];
        printf("%.1f %.1f %.1f %.1f %.1f %.1f %.1f\n", floor(x), ceil(x), round(x), trunc(x), rint(x), nearbyint(x), fabs(x));
    }
    int e;
    double ip;
    double m = frexp(48.0, &e);
    printf("%.17f %d %f %d %f\n", sqrt(2.0), sqrt(1e-300) == 1e-150, m, e, ldexp(0.75, 10));
    printf("%f %f %f %f %f\n", fmod(10.5, 3.0), fmod(-10.5, 3.0), remainder(10.5, 3.0), modf(-3.25, &ip), ip);
    printf("%f %f %f %f %ld %lld\n", copysign(3.0, -0.0), fmin(2.0, NAN), fmax(-1.0, 4.0), fdim(5.0, 3.0), lround(2.5), llround(-2.5));
    printf("%d %.7f %.1f\n", nextafter(1.0, 2.0) == 1.0 + 0x1p-52, sqrtf(2.0f), floorf(-1.5f));
    return 0;
}
`,
    },
    {
        id: "libc_math_transcendental", area: LIBC, title: "math.h transcendental functions (double, 12 significant digits)", status: "supported",
        code: c`#include <stdio.h>
#include <math.h>
int main(void) {
    double x[] = { 0.0, 0.5, 1.0, 2.0, 10.0, -3.0 };
    for (int i = 0; i < 6; i++) {
        double v = x[i];
        printf("%.12g %.12g %.12g %.12g %.12g\n", sin(v), cos(v), tan(v), exp(v), atan(v));
        printf("%.12g %.12g %.12g %.12g\n", sinh(v), cosh(v), tanh(v), cbrt(v));
        if (v > 0) printf("%.12g %.12g %.12g %.12g %.12g\n", log(v), log10(v), log2(v), log1p(v), expm1(v));
    }
    printf("%.12g %.12g %.12g %.12g\n", asin(0.5), acos(-0.5), atan2(1.0, -1.0), atan2(-0.0, -1.0));
    printf("%.12g %.12g %.12g %.12g %.12g\n", pow(2.0, 0.5), pow(-8.0, 3.0), pow(10.0, -3.0), hypot(3.0, 4.0), exp2(10.5));
    printf("%.12g %.12g %.12g\n", erf(0.5), tgamma(5.5), lgamma(10.0));
    return 0;
}
`,
    },
    {
        id: "libc_math_float", area: LIBC, title: "math.h float variants", status: "supported",
        code: c`#include <stdio.h>
#include <math.h>
int main(void) {
    float x[] = { 0.25f, 1.0f, 3.5f };
    for (int i = 0; i < 3; i++) {
        float v = x[i];
        printf("%.5f %.5f %.5f %.5f %.5f %.5f\n", sinf(v), cosf(v), expf(v), logf(v), powf(v, 1.5f), atan2f(v, 2.0f));
    }
    return 0;
}
`,
    },
    {
        id: "libc_math_classify", area: LIBC, title: "isnan, isinf, fpclassify, signbit, NAN, HUGE_VAL", status: "supported",
        code: c`#include <stdio.h>
#include <math.h>
#include <float.h>
int main(void) {
    double v[] = { 0.0, -0.0, 1.0, INFINITY, -HUGE_VAL, NAN, DBL_MIN / 4 };
    for (int i = 0; i < 7; i++) {
        double x = v[i];
        printf("%d%d%d%d%d %d\n", isnan(x) != 0, isinf(x) != 0, isfinite(x) != 0, isnormal(x) != 0, signbit(x) != 0,
               fpclassify(x) == FP_NAN ? 0 : fpclassify(x) == FP_INFINITE ? 1 : fpclassify(x) == FP_ZERO ? 2 : fpclassify(x) == FP_SUBNORMAL ? 3 : 4);
    }
    printf("%d %d\n", isunordered(NAN, 1.0) != 0, isless(1.0, 2.0) != 0);
    return 0;
}
`,
    },
    {
        id: "libc_inttypes", area: LIBC, title: "<inttypes.h> format macros and functions", status: "supported",
        code: c`#include <stdio.h>
#include <inttypes.h>
int main(void) {
    int64_t a = -1234567890123LL;
    uint32_t b = 0xDEADBEEF;
    printf("%" PRId64 " %" PRIx32 " %" PRIu8 " %" PRIXPTR "\n", a, b, (uint8_t)200, (uintptr_t)0x1000);
    printf("%jd %jd\n", imaxabs(-5), strtoimax("-77", NULL, 10));
    return 0;
}
`,
    },
    {
        id: "libc_stdio_stdout", area: LIBC, title: "puts, putchar, fputs, fwrite, fprintf(stdout)", status: "supported",
        code: c`#include <stdio.h>
int main(void) {
    puts("puts line");
    putchar('c');
    putchar('\n');
    fputs("fputs\n", stdout);
    fwrite("fwrite\n", 1, 7, stdout);
    fprintf(stdout, "%s %d\n", "fprintf", 5);
    fputc('!', stdout);
    fputs("\n", stdout);
    fflush(stdout);
    return 0;
}
`,
    },
    {
        id: "libc_unflushed_output", area: LIBC, title: "Output without a trailing newline is flushed when main returns", status: "supported",
        code: c`#include <stdio.h>
int main(void) { printf("no newline at end"); return 0; }
`,
    },
    {
        id: "libc_main_return_code", area: LIBC, title: "Return value of main is the exit status", status: "supported",
        code: c`#include <stdio.h>
int main(void) { printf("x\n"); return 3; }
`,
    },
    {
        id: "libc_exit_atexit", area: LIBC, title: "exit() status and atexit handlers", status: "supported",
        code: c`#include <stdio.h>
#include <stdlib.h>
static void a(void) { printf("handler a\n"); }
static void b(void) { printf("handler b\n"); }
int main(void) {
    atexit(a);
    atexit(b);
    printf("before exit\n");
    exit(5);
}
`,
    },
    {
        id: "libc_atexit_on_return", area: LIBC, title: "atexit handlers run when main returns", status: "supported",
        code: c`#include <stdio.h>
#include <stdlib.h>
static void done(void) { printf("handler\n"); }
int main(void) { atexit(done); printf("main\n"); return 0; }
`,
    },
    {
        id: "libc_main_argc_argv", area: LIBC, title: "int main(int argc, char **argv)", status: "supported",
        code: c`#include <stdio.h>
int main(int argc, char **argv) { (void)argv; printf("%d\n", argc >= 0); return 0; }
`,
    },
    {
        id: "libc_wchar", area: LIBC, title: "Wide string functions", status: "supported",
        code: c`#include <stdio.h>
#include <wchar.h>
int main(void) {
    wchar_t a[16] = L"wide";
    wchar_t b[16];
    wcscpy(b, a);
    wcscat(b, L"!!");
    printf("%zu %zu %d %d\n", wcslen(a), wcslen(b), wcscmp(a, b) < 0, wcschr(b, L'!') - b);
    return 0;
}
`,
    },
    {
        id: "libc_time", area: LIBC, title: "time(), clock() and difftime", status: "supported",
        code: c`#include <stdio.h>
#include <time.h>
int main(void) {
    time_t t = time(NULL);
    clock_t c = clock();
    printf("%d %d %f\n", t > 1600000000, c >= 0, difftime((time_t)10, (time_t)4));
    return 0;
}
`,
    },
    {
        id: "libc_rand", area: LIBC, title: "rand and srand (values are implementation-defined)", status: "supported",
        code: c`#include <stdio.h>
#include <stdlib.h>
int main(void) {
    srand(7);
    int a = rand(), b = rand();
    srand(7);
    printf("%d %d %d\n", a == rand(), b == rand(), RAND_MAX >= 32767);
    return 0;
}
`,
    },
    {
        id: "libc_assert", area: LIBC, title: "assert (passing) and NDEBUG", status: "supported",
        code: c`#include <stdio.h>
#define NDEBUG
#include <assert.h>
int main(void) {
    assert(0);
    printf("ndebug ok\n");
    return 0;
}
`,
    },
    {
        id: "libc_setjmp", area: LIBC, title: "setjmp/longjmp (refused at link time; Clang on wasm needs exception handling for it too)", status: "reject",
        expectError: "setjmp",
        code: c`#include <stdio.h>
#include <setjmp.h>
static jmp_buf env;
static void jump(void) { longjmp(env, 4); }
int main(void) {
    int r = setjmp(env);
    if (r == 0) jump();
    printf("%d\n", r);
    return 0;
}
`,
    },

    // ---------------------------------------------------------------- Non-goals
    {
        id: "c_complex", area: NONGOAL, title: "_Complex types", status: "reject",
        expectError: "_Complex types are not supported",
        code: c`int main(void) { _Complex double z = 0; (void)z; return 0; }
`,
    },
    {
        id: "c_inline_asm", area: NONGOAL, title: "Inline assembly", status: "reject",
        expectError: "inline assembly is not supported",
        code: c`int main(void) { __asm__("nop"); return 0; }
`,
    },
];
