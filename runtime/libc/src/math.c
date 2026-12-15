#include <math.h>
#include <limits.h>
#include <stdint.h>
#include <string.h>

static uint64_t f64_to_bits(double x)
{
    uint64_t u;
    memcpy(&u, &x, sizeof(u));
    return u;
}

static double bits_to_f64(uint64_t u)
{
    double x;
    memcpy(&x, &u, sizeof(x));
    return x;
}

/* Long-double and float forms forward to double (long double is double on wasm32 here). */
#define WASMICC_F_L_1(name) \
    float name##f(float x) { return (float)name((double)x); } \
    long double name##l(long double x) { return (long double)name((double)x); }
#define WASMICC_F_L_2(name) \
    float name##f(float x, float y) { return (float)name((double)x, (double)y); } \
    long double name##l(long double x, long double y) { return (long double)name((double)x, (double)y); }

/* ---------- Classification ---------- */

int __wasmicc_isnan(double x) { return (f64_to_bits(x) & 0x7fffffffffffffffULL) > 0x7ff0000000000000ULL; }
int __wasmicc_isinf(double x) { return (f64_to_bits(x) & 0x7fffffffffffffffULL) == 0x7ff0000000000000ULL; }
int __wasmicc_isfinite(double x) { return (f64_to_bits(x) & 0x7fffffffffffffffULL) < 0x7ff0000000000000ULL; }
int __wasmicc_signbit(double x) { return (f64_to_bits(x) >> 63) != 0ULL; }

int __wasmicc_fpclassify(double x)
{
    uint64_t u = f64_to_bits(x);
    int e = (int)((u >> 52) & 0x7ffu);
    uint64_t m = u & 0xfffffffffffffULL;
    if (e == 0x7ff) return m != 0u ? FP_NAN : FP_INFINITE;
    if (e == 0) return m != 0u ? FP_SUBNORMAL : FP_ZERO;
    return FP_NORMAL;
}

/* ---------- Exact operations (single wasm instructions) ---------- */

double fabs(double x) { return __builtin_fabs(x); }
float fabsf(float x) { return __builtin_fabsf(x); }
long double fabsl(long double x) { return __builtin_fabs((double)x); }
double copysign(double x, double y) { return __builtin_copysign(x, y); }
float copysignf(float x, float y) { return __builtin_copysignf(x, y); }
long double copysignl(long double x, long double y) { return __builtin_copysign((double)x, (double)y); }
double trunc(double x) { return __builtin_trunc(x); }
float truncf(float x) { return __builtin_truncf(x); }
long double truncl(long double x) { return __builtin_trunc((double)x); }
double floor(double x) { return __builtin_floor(x); }
float floorf(float x) { return __builtin_floorf(x); }
long double floorl(long double x) { return __builtin_floor((double)x); }
double ceil(double x) { return __builtin_ceil(x); }
float ceilf(float x) { return __builtin_ceilf(x); }
long double ceill(long double x) { return __builtin_ceil((double)x); }
double rint(double x) { return __builtin_rint(x); }
float rintf(float x) { return __builtin_rintf(x); }
long double rintl(long double x) { return __builtin_rint((double)x); }
double nearbyint(double x) { return __builtin_rint(x); }
float nearbyintf(float x) { return __builtin_rintf(x); }
long double nearbyintl(long double x) { return __builtin_rint((double)x); }
double sqrt(double x) { return __builtin_sqrt(x); }
float sqrtf(float x) { return __builtin_sqrtf(x); }
long double sqrtl(long double x) { return __builtin_sqrt((double)x); }

double round(double x)
{
    double t = __builtin_trunc(x);
    if (__builtin_fabs(x - t) >= 0.5) t += __builtin_copysign(1.0, x);
    return t;
}
WASMICC_F_L_1(round)

long lround(double x) { return (long)round(x); }
long lroundf(float x) { return (long)round((double)x); }
long lroundl(long double x) { return (long)round((double)x); }
long long llround(double x) { return (long long)round(x); }
long long llroundf(float x) { return (long long)round((double)x); }
long long llroundl(long double x) { return (long long)round((double)x); }
long lrint(double x) { return (long)__builtin_rint(x); }
long lrintf(float x) { return (long)__builtin_rint((double)x); }
long lrintl(long double x) { return (long)__builtin_rint((double)x); }
long long llrint(double x) { return (long long)__builtin_rint(x); }
long long llrintf(float x) { return (long long)__builtin_rint((double)x); }
long long llrintl(long double x) { return (long long)__builtin_rint((double)x); }

double fmin(double x, double y)
{
    if (__wasmicc_isnan(x)) return y;
    if (__wasmicc_isnan(y)) return x;
    if (x == y) return __wasmicc_signbit(x) ? x : y;
    return x < y ? x : y;
}
WASMICC_F_L_2(fmin)

double fmax(double x, double y)
{
    if (__wasmicc_isnan(x)) return y;
    if (__wasmicc_isnan(y)) return x;
    if (x == y) return __wasmicc_signbit(x) ? y : x;
    return x > y ? x : y;
}
WASMICC_F_L_2(fmax)

double fdim(double x, double y)
{
    if (__wasmicc_isnan(x) || __wasmicc_isnan(y)) return x + y;
    return x > y ? (x - y) : 0.0;
}
WASMICC_F_L_2(fdim)

double nan(const char *tag) { (void)tag; return __builtin_nan(""); }
float nanf(const char *tag) { (void)tag; return __builtin_nanf(""); }
long double nanl(const char *tag) { (void)tag; return __builtin_nan(""); }

/* ---------- Exponent manipulation ---------- */

double ldexp(double x, int exp)
{
    if (x == 0.0 || !__wasmicc_isfinite(x)) return x;
    if (exp > 3000) exp = 3000;
    if (exp < -3000) exp = -3000;
    while (exp > 1023) { x *= bits_to_f64(0x7fe0000000000000ULL); exp -= 1023; }
    while (exp < -1022) { x *= bits_to_f64(0x0010000000000000ULL) * bits_to_f64(0x4340000000000000ULL); exp += 1022 - 53; }
    return x * bits_to_f64((uint64_t)(1023 + exp) << 52);
}
float ldexpf(float x, int exp) { return (float)ldexp((double)x, exp); }
long double ldexpl(long double x, int exp) { return (long double)ldexp((double)x, exp); }
double scalbn(double x, int n) { return ldexp(x, n); }
float scalbnf(float x, int n) { return (float)ldexp((double)x, n); }
long double scalbnl(long double x, int n) { return (long double)ldexp((double)x, n); }
double scalbln(double x, long n) { return ldexp(x, n > INT_MAX ? INT_MAX : (n < INT_MIN ? INT_MIN : (int)n)); }
float scalblnf(float x, long n) { return (float)scalbln((double)x, n); }
long double scalblnl(long double x, long n) { return (long double)scalbln((double)x, n); }

double frexp(double x, int *exp)
{
    uint64_t u;
    int e;
    if (x == 0.0 || !__wasmicc_isfinite(x)) {
        if (exp != NULL) *exp = 0;
        return x;
    }
    u = f64_to_bits(x);
    e = (int)((u >> 52) & 0x7ffULL);
    if (e == 0) {
        x *= bits_to_f64(0x4350000000000000ULL); /* 2^54 */
        u = f64_to_bits(x);
        e = (int)((u >> 52) & 0x7ffULL) - 54;
    }
    if (exp != NULL) *exp = e - 1022;
    u = (u & 0x800fffffffffffffULL) | 0x3fe0000000000000ULL;
    return bits_to_f64(u);
}
float frexpf(float x, int *exp) { return (float)frexp((double)x, exp); }
long double frexpl(long double x, int *exp) { return (long double)frexp((double)x, exp); }

int ilogb(double x)
{
    int e = 0;
    if (x == 0.0) return FP_ILOGB0;
    if (__wasmicc_isnan(x)) return FP_ILOGBNAN;
    if (__wasmicc_isinf(x)) return INT_MAX;
    (void)frexp(x, &e);
    return e - 1;
}
int ilogbf(float x) { return ilogb((double)x); }
int ilogbl(long double x) { return ilogb((double)x); }

double logb(double x)
{
    if (x == 0.0) return -1.0 / __builtin_fabs(x);
    if (!__wasmicc_isfinite(x)) return x * x;
    return (double)ilogb(x);
}
WASMICC_F_L_1(logb)

double modf(double x, double *iptr)
{
    double t = __builtin_trunc(x);
    if (iptr != NULL) *iptr = t;
    if (__wasmicc_isinf(x)) return __builtin_copysign(0.0, x);
    return __builtin_copysign(x - t, x);
}
float modff(float x, float *iptr)
{
    double di = 0.0;
    double r = modf((double)x, &di);
    if (iptr != NULL) *iptr = (float)di;
    return (float)r;
}
long double modfl(long double x, long double *iptr)
{
    double di = 0.0;
    double r = modf((double)x, &di);
    if (iptr != NULL) *iptr = (long double)di;
    return (long double)r;
}

double nextafter(double x, double y)
{
    uint64_t u;
    if (__wasmicc_isnan(x) || __wasmicc_isnan(y)) return x + y;
    if (x == y) return y;
    if (x == 0.0) return __builtin_copysign(bits_to_f64(1u), y);
    u = f64_to_bits(x);
    if ((x < y) == (x > 0.0)) u++;
    else u--;
    return bits_to_f64(u);
}
WASMICC_F_L_2(nextafter)
double nexttoward(double x, long double y) { return nextafter(x, (double)y); }
float nexttowardf(float x, long double y)
{
    uint32_t u;
    float r;
    if (__wasmicc_isnan(x) || __wasmicc_isnan((double)y)) return (float)(x + y);
    if ((double)x == (double)y) return (float)y;
    if (x == 0.0f) { u = 1u; memcpy(&r, &u, 4u); return __builtin_copysignf(r, (float)y); }
    memcpy(&u, &x, 4u);
    if (((double)x < (double)y) == (x > 0.0f)) u++;
    else u--;
    memcpy(&r, &u, 4u);
    return r;
}
long double nexttowardl(long double x, long double y) { return nextafter((double)x, (double)y); }

/* ---------- Exact remainders ---------- */

double fmod(double x, double y)
{
    uint64_t ux = f64_to_bits(x), uy = f64_to_bits(y);
    int ex = (int)((ux >> 52) & 0x7ffu), ey = (int)((uy >> 52) & 0x7ffu);
    uint64_t sx = ux & 0x8000000000000000ULL;
    uint64_t i;
    if ((uy << 1) == 0u || __wasmicc_isnan(y) || ex == 0x7ff) return (x * y) / (x * y);
    if ((ux << 1) <= (uy << 1)) {
        if ((ux << 1) == (uy << 1)) return 0.0 * x;
        return x;
    }
    /* Normalize mantissas (shift-subtract long division, as in musl). */
    if (ex == 0) { for (i = ux << 12; (i >> 63) == 0u; ex--, i <<= 1) {} ux <<= -ex + 1; }
    else { ux &= 0xfffffffffffffULL; ux |= 1ULL << 52; }
    if (ey == 0) { for (i = uy << 12; (i >> 63) == 0u; ey--, i <<= 1) {} uy <<= -ey + 1; }
    else { uy &= 0xfffffffffffffULL; uy |= 1ULL << 52; }
    for (; ex > ey; ex--) {
        i = ux - uy;
        if ((i >> 63) == 0u) {
            if (i == 0u) return 0.0 * x;
            ux = i;
        }
        ux <<= 1;
    }
    i = ux - uy;
    if ((i >> 63) == 0u) {
        if (i == 0u) return 0.0 * x;
        ux = i;
    }
    for (; (ux >> 52) == 0u; ux <<= 1, ex--) {}
    if (ex > 0) { ux -= 1ULL << 52; ux |= (uint64_t)ex << 52; }
    else { ux >>= -ex + 1; }
    return bits_to_f64(ux | sx);
}
WASMICC_F_L_2(fmod)

double remquo(double x, double y, int *quo)
{
    double ax = __builtin_fabs(x), ay = __builtin_fabs(y), r;
    int q = 0, k;
    int neg_q = __wasmicc_signbit(x) != __wasmicc_signbit(y);
    if (__wasmicc_isnan(x) || __wasmicc_isnan(y) || __wasmicc_isinf(x) || y == 0.0) {
        if (quo != NULL) *quo = 0;
        return (x * y) / (x * y);
    }
    r = (ay <= bits_to_f64(0x7fc0000000000000ULL)) ? fmod(ax, 8.0 * ay) : ax;
    for (k = 2; k >= 0; --k) {
        double s = ldexp(ay, k);
        if (r >= s) { r -= s; q |= 1 << k; }
    }
    if (r > 0.5 * ay || (r == 0.5 * ay && (q & 1))) { r -= ay; q++; }
    if (quo != NULL) *quo = neg_q ? -(q & 7) : (q & 7);
    return __wasmicc_signbit(x) ? -r : r;
}
float remquof(float x, float y, int *quo) { return (float)remquo((double)x, (double)y, quo); }
long double remquol(long double x, long double y, int *quo) { return (long double)remquo((double)x, (double)y, quo); }

double remainder(double x, double y) { return remquo(x, y, NULL); }
WASMICC_F_L_2(remainder)

double fma(double x, double y, double z) { return x * y + z; }
float fmaf(float x, float y, float z) { return (float)((double)x * (double)y + (double)z); }
long double fmal(long double x, long double y, long double z) { return x * y + z; }

/* ---------- Roots ---------- */

double cbrt(double x)
{
    double ax = __builtin_fabs(x), y;
    int e = 0, i;
    if (ax == 0.0 || !__wasmicc_isfinite(ax)) return x;
    y = frexp(ax, &e);
    while (e % 3 != 0) { y *= 2.0; e--; }
    y = ldexp(0.6 + 0.4 * y, e / 3);
    for (i = 0; i < 8; ++i) y = y - (y * y * y - ax) / (3.0 * y * y);
    return __builtin_copysign(y, x);
}
WASMICC_F_L_1(cbrt)

double hypot(double x, double y)
{
    double ax = __builtin_fabs(x), ay = __builtin_fabs(y), hi, lo, r;
    if (__wasmicc_isinf(ax) || __wasmicc_isinf(ay)) return 1.0 / 0.0;
    if (__wasmicc_isnan(ax) || __wasmicc_isnan(ay)) return ax + ay;
    hi = ax > ay ? ax : ay;
    lo = ax > ay ? ay : ax;
    if (hi == 0.0) return 0.0;
    r = lo / hi;
    return hi * __builtin_sqrt(1.0 + r * r);
}
WASMICC_F_L_2(hypot)

/* ---------- Exponentials and logarithms ---------- */

#define LN2_HI 6.93147180369123816490e-01
#define LN2_LO 1.90821492927058770002e-10

/** exp(r) - 1 for |r| <= ln2/2 via a 2-term argument halving + Taylor series. */
static double expm1_small(double r)
{
    double sum = 0.0, term = 1.0;
    int i;
    for (i = 1; i <= 20; ++i) {
        term *= r / (double)i;
        sum += term;
    }
    return sum;
}

double exp(double x)
{
    double k, r;
    if (__wasmicc_isnan(x)) return x;
    if (x > 709.782712893384) return 1.0 / 0.0;
    if (x < -745.1332191019412) return 0.0;
    k = __builtin_rint(x * M_LOG2E);
    r = (x - k * LN2_HI) - k * LN2_LO;
    return ldexp(1.0 + expm1_small(r), (int)k);
}
WASMICC_F_L_1(exp)

double expm1(double x)
{
    if (__builtin_fabs(x) < 0.34657359) return expm1_small(x);
    return exp(x) - 1.0;
}
WASMICC_F_L_1(expm1)

double exp2(double x)
{
    double k = __builtin_rint(x);
    if (__wasmicc_isnan(x)) return x;
    if (x > 1024.0) return 1.0 / 0.0;
    if (x < -1080.0) return 0.0;
    return ldexp(exp((x - k) * M_LN2), (int)k);
}
WASMICC_F_L_1(exp2)

/** log(1 + f) for f in [sqrt(1/2)-1, sqrt(2)-1] via atanh series. */
static double log1p_core(double f)
{
    double s = f / (2.0 + f), s2 = s * s, sum = 0.0, term = s;
    int i;
    for (i = 1; i <= 41; i += 2) {
        sum += term / (double)i;
        term *= s2;
    }
    return 2.0 * sum;
}

double log(double x)
{
    int k = 0;
    double m;
    if (x < 0.0 || __wasmicc_isnan(x)) return (x - x) / (x - x);
    if (x == 0.0) return -1.0 / 0.0;
    if (__wasmicc_isinf(x)) return x;
    m = frexp(x, &k);
    if (m < M_SQRT1_2) { m *= 2.0; k--; }
    return log1p_core(m - 1.0) + (double)k * LN2_LO + (double)k * LN2_HI;
}
WASMICC_F_L_1(log)

double log1p(double x)
{
    if (x == -1.0) return -1.0 / 0.0;
    if (x < -1.0 || __wasmicc_isnan(x)) return (x - x) / (x - x);
    if (x > -0.29289 && x < 0.41421) return log1p_core(x);
    {
        double u = 1.0 + x;
        /* Correct for the rounding of 1 + x. */
        return log(u) - ((u - 1.0) - x) / u;
    }
}
WASMICC_F_L_1(log1p)

double log2(double x)
{
    int k = 0;
    double m;
    if (x <= 0.0 || !__wasmicc_isfinite(x)) return log(x);
    m = frexp(x, &k);
    if (m == 0.5) return (double)(k - 1);
    if (m < M_SQRT1_2) { m *= 2.0; k--; }
    return log1p_core(m - 1.0) * M_LOG2E + (double)k;
}
WASMICC_F_L_1(log2)

double log10(double x)
{
    double r = log(x) * M_LOG10E, n = __builtin_rint(r);
    /* Exact powers of ten give exact results. */
    if (__builtin_fabs(r - n) < 1e-12 && n >= 0.0 && n <= 22.0) {
        double p = 1.0;
        int i;
        for (i = 0; i < (int)n; ++i) p *= 10.0;
        if (p == x) return n;
    }
    return r;
}
WASMICC_F_L_1(log10)

double pow(double x, double y)
{
    double iy = __builtin_trunc(y);
    if (y == 0.0 || x == 1.0) return 1.0;
    if (__wasmicc_isnan(x) || __wasmicc_isnan(y)) return x + y;
    if (iy == y && __builtin_fabs(y) <= 1024.0) {
        /* Integer exponent: binary powering (exact when the result is representable). */
        double base = x, r = 1.0;
        long long n = (long long)__builtin_fabs(y);
        while (n > 0) { if (n & 1) r *= base; base *= base; n >>= 1; }
        return y < 0.0 ? 1.0 / r : r;
    }
    if (x == 0.0) return y < 0.0 ? 1.0 / 0.0 : 0.0;
    if (__wasmicc_isinf(y)) {
        double ax = __builtin_fabs(x);
        if (ax == 1.0) return 1.0;
        return ((ax > 1.0) == (y > 0.0)) ? 1.0 / 0.0 : 0.0;
    }
    if (x < 0.0) {
        if (iy != y) return (x - x) / (x - x);
        return (__builtin_fabs(__builtin_trunc(iy * 0.5) * 2.0 - iy) == 1.0) ? -pow(-x, y) : pow(-x, y);
    }
    if (y == 0.5) return __builtin_sqrt(x);
    {
        /* exp(y * log x) with log x split into hi + lo for extra precision. */
        int k = 0;
        double m = frexp(x, &k), l, yh, yl, lh, t;
        if (m < M_SQRT1_2) { m *= 2.0; k--; }
        l = log1p_core(m - 1.0);
        lh = (double)k * LN2_HI + l;
        t = ((double)k * LN2_HI - lh) + l + (double)k * LN2_LO;
        yh = y * lh;
        yl = y * t;
        return exp(yh) * (1.0 + yl);
    }
}
WASMICC_F_L_2(pow)

/* ---------- Trigonometry ---------- */

#define PIO2_1  1.57079632673412561417e+00
#define PIO2_1T 6.07710050650619224932e-11
#define PIO2_2T 2.02226624879595063154e-21

static double poly_sin(double x)
{
    double x2 = x * x, sum = 0.0, term = x;
    int i;
    for (i = 1; i <= 25; i += 2) {
        sum += term;
        term *= -x2 / (double)((i + 1) * (i + 2));
    }
    return sum;
}

static double poly_cos(double x)
{
    double x2 = x * x, sum = 0.0, term = 1.0;
    int i;
    for (i = 0; i <= 24; i += 2) {
        sum += term;
        term *= -x2 / (double)((i + 1) * (i + 2));
    }
    return sum;
}

static void reduce_trig(double x, int *quad, double *r)
{
    double k = __builtin_rint(x * M_2_PI);
    *quad = (int)((long long)k & 3LL);
    *r = ((x - k * PIO2_1) - k * PIO2_1T) - k * PIO2_2T;
}

double sin(double x)
{
    int q = 0;
    double r = 0.0;
    if (!__wasmicc_isfinite(x)) return (x - x) / (x - x);
    if (__builtin_fabs(x) < 0.785) return poly_sin(x);
    reduce_trig(x, &q, &r);
    switch (q) {
    case 0: return poly_sin(r);
    case 1: return poly_cos(r);
    case 2: return -poly_sin(r);
    default: return -poly_cos(r);
    }
}
WASMICC_F_L_1(sin)

double cos(double x)
{
    int q = 0;
    double r = 0.0;
    if (!__wasmicc_isfinite(x)) return (x - x) / (x - x);
    if (__builtin_fabs(x) < 0.785) return poly_cos(x);
    reduce_trig(x, &q, &r);
    switch (q) {
    case 0: return poly_cos(r);
    case 1: return -poly_sin(r);
    case 2: return -poly_cos(r);
    default: return poly_sin(r);
    }
}
WASMICC_F_L_1(cos)

double tan(double x)
{
    int q = 0;
    double r = 0.0;
    if (!__wasmicc_isfinite(x)) return (x - x) / (x - x);
    if (__builtin_fabs(x) < 0.785) return poly_sin(x) / poly_cos(x);
    reduce_trig(x, &q, &r);
    return (q & 1) ? -poly_cos(r) / poly_sin(r) : poly_sin(r) / poly_cos(r);
}
WASMICC_F_L_1(tan)

static double atan_unit(double x)
{
    double x2 = x * x, sum = 0.0, term = x;
    int i;
    for (i = 1; i <= 61; i += 2) {
        sum += ((i & 2) ? -term : term) / (double)i;
        term *= x2;
    }
    return sum;
}

double atan(double x)
{
    double ax = __builtin_fabs(x), r;
    if (__wasmicc_isnan(x)) return x;
    if (ax > 2.414213562373095) r = M_PI_2 - atan_unit(1.0 / ax);
    else if (ax > 0.414213562373095) r = M_PI_4 + atan_unit((ax - 1.0) / (ax + 1.0));
    else r = atan_unit(ax);
    return __builtin_copysign(r, x);
}
WASMICC_F_L_1(atan)

double atan2(double y, double x)
{
    if (__wasmicc_isnan(x) || __wasmicc_isnan(y)) return x + y;
    if (y == 0.0) {
        if (__wasmicc_signbit(x)) return __builtin_copysign(M_PI, y);
        return y;
    }
    if (x == 0.0) return __builtin_copysign(M_PI_2, y);
    if (__wasmicc_isinf(x)) {
        if (__wasmicc_isinf(y)) return __builtin_copysign(x > 0.0 ? M_PI_4 : 3.0 * M_PI_4, y);
        return x > 0.0 ? __builtin_copysign(0.0, y) : __builtin_copysign(M_PI, y);
    }
    if (x > 0.0) return atan(y / x);
    return y >= 0.0 ? atan(y / x) + M_PI : atan(y / x) - M_PI;
}
WASMICC_F_L_2(atan2)

double asin(double x)
{
    double ax = __builtin_fabs(x);
    if (ax > 1.0 || __wasmicc_isnan(x)) return (x - x) / (x - x);
    if (ax == 1.0) return __builtin_copysign(M_PI_2, x);
    return atan(x / __builtin_sqrt((1.0 - x) * (1.0 + x)));
}
WASMICC_F_L_1(asin)

double acos(double x)
{
    double ax = __builtin_fabs(x);
    if (ax > 1.0 || __wasmicc_isnan(x)) return (x - x) / (x - x);
    if (x == 1.0) return 0.0;
    if (x == -1.0) return M_PI;
    return 2.0 * atan(__builtin_sqrt((1.0 - x) / (1.0 + x)));
}
WASMICC_F_L_1(acos)

/* ---------- Hyperbolic ---------- */

double sinh(double x)
{
    double ax = __builtin_fabs(x), e;
    if (ax < 0.5) {
        double x2 = x * x, sum = 0.0, term = x;
        int i;
        for (i = 1; i <= 21; i += 2) { sum += term; term *= x2 / (double)((i + 1) * (i + 2)); }
        return sum;
    }
    e = expm1(ax);
    return __builtin_copysign(0.5 * (e + e / (e + 1.0)), x);
}
WASMICC_F_L_1(sinh)

double cosh(double x)
{
    double e = exp(__builtin_fabs(x));
    return 0.5 * (e + 1.0 / e);
}
WASMICC_F_L_1(cosh)

double tanh(double x)
{
    double ax = __builtin_fabs(x), e;
    if (ax > 22.0) return __builtin_copysign(1.0, x);
    e = expm1(2.0 * ax);
    return __builtin_copysign(e / (e + 2.0), x);
}
WASMICC_F_L_1(tanh)

double asinh(double x)
{
    double ax = __builtin_fabs(x), r;
    if (!__wasmicc_isfinite(x)) return x;
    if (ax > 1e8) r = log(ax) + M_LN2;
    else r = log1p(ax + ax * ax / (1.0 + __builtin_sqrt(1.0 + ax * ax)));
    return __builtin_copysign(r, x);
}
WASMICC_F_L_1(asinh)

double acosh(double x)
{
    if (x < 1.0 || __wasmicc_isnan(x)) return (x - x) / (x - x);
    if (x > 1e8) return log(x) + M_LN2;
    return log1p((x - 1.0) + __builtin_sqrt((x - 1.0) * (x + 1.0)));
}
WASMICC_F_L_1(acosh)

double atanh(double x)
{
    double ax = __builtin_fabs(x);
    if (ax > 1.0 || __wasmicc_isnan(x)) return (x - x) / (x - x);
    if (ax == 1.0) return __builtin_copysign(1.0 / 0.0, x);
    return __builtin_copysign(0.5 * log1p(2.0 * ax / (1.0 - ax)), x);
}
WASMICC_F_L_1(atanh)

/* ---------- Error and gamma functions ---------- */

double erf(double x)
{
    double ax = __builtin_fabs(x);
    if (__wasmicc_isnan(x)) return x;
    if (ax < 2.5) {
        /* Maclaurin series: erf x = 2/sqrt(pi) * sum (-1)^n x^(2n+1) / (n! (2n+1)) */
        double x2 = x * x, term = x, sum = 0.0;
        int n;
        for (n = 0; n < 60; ++n) {
            double t = term / (double)(2 * n + 1);
            sum += t;
            if (__builtin_fabs(t) < 1e-17 * __builtin_fabs(sum)) break;
            term *= -x2 / (double)(n + 1);
        }
        return M_2_SQRTPI * sum;
    }
    return __builtin_copysign(1.0 - erfc(ax), x);
}
WASMICC_F_L_1(erf)

double erfc(double x)
{
    double ax = __builtin_fabs(x), f;
    int k;
    if (__wasmicc_isnan(x)) return x;
    if (x < 0.5) return 1.0 - erf(x);
    if (ax > 27.0) return 0.0;
    /* Continued fraction: erfc x = exp(-x^2)/sqrt(pi) * 1/(x + (1/2)/(x + 1/(x + (3/2)/(x + ...)))) */
    f = ax;
    for (k = 120; k >= 1; --k) f = ax + (0.5 * (double)k) / f;
    return exp(-ax * ax) / (f * 1.7724538509055160273);
}
WASMICC_F_L_1(erfc)

/* Lanczos approximation (g = 7, n = 9). */
static const double lanczos_c[9] = {
    0.99999999999980993, 676.5203681218851, -1259.1392167224028,
    771.32342877765313, -176.61502916214059, 12.507343278686905,
    -0.13857109526572012, 9.9843695780195716e-6, 1.5056327351493116e-7
};

double tgamma(double x)
{
    double a, t;
    int i;
    if (__wasmicc_isnan(x)) return x;
    if (x == 0.0) return __builtin_copysign(1.0 / 0.0, x);
    if (x < 0.0 && __builtin_trunc(x) == x) return (x - x) / (x - x);
    if (x > 171.7) return 1.0 / 0.0;
    if (x == __builtin_trunc(x) && x <= 23.0) {
        double r = 1.0;
        for (i = 2; i < (int)x; ++i) r *= (double)i;
        return r;
    }
    if (x < 0.5) return M_PI / (sin(M_PI * x) * tgamma(1.0 - x));
    x -= 1.0;
    a = lanczos_c[0];
    t = x + 7.5;
    for (i = 1; i < 9; ++i) a += lanczos_c[i] / (x + (double)i);
    return 2.5066282746310005024 * pow(t, x + 0.5) * exp(-t) * a;
}
WASMICC_F_L_1(tgamma)

double lgamma(double x)
{
    double a, t;
    int i;
    if (__wasmicc_isnan(x)) return x;
    if (x <= 0.0 && __builtin_trunc(x) == x) return 1.0 / 0.0;
    if (x == 1.0 || x == 2.0) return 0.0;
    if (x < 0.5) return log(M_PI / __builtin_fabs(sin(M_PI * x))) - lgamma(1.0 - x);
    if (x < 15.0) return log(__builtin_fabs(tgamma(x)));
    x -= 1.0;
    a = lanczos_c[0];
    t = x + 7.5;
    for (i = 1; i < 9; ++i) a += lanczos_c[i] / (x + (double)i);
    return 0.91893853320467274178 + (x + 0.5) * log(t) - t + log(a);
}
WASMICC_F_L_1(lgamma)
