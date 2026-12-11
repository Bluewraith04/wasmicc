#include <math.h>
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

int __wasmicc_isnan(double x)
{
    uint64_t u = f64_to_bits(x) & 0x7fffffffffffffffULL;
    return u > 0x7ff0000000000000ULL;
}

int __wasmicc_isinf(double x)
{
    uint64_t u = f64_to_bits(x) & 0x7fffffffffffffffULL;
    return u == 0x7ff0000000000000ULL;
}

int __wasmicc_isfinite(double x)
{
    uint64_t u = f64_to_bits(x) & 0x7fffffffffffffffULL;
    return u < 0x7ff0000000000000ULL;
}

int __wasmicc_signbit(double x)
{
    return (f64_to_bits(x) >> 63) != 0ULL;
}

double fabs(double x) { return bits_to_f64(f64_to_bits(x) & 0x7fffffffffffffffULL); }
float fabsf(float x) { return (float)fabs((double)x); }
long double fabsl(long double x) { return (long double)fabs((double)x); }

double copysign(double x, double y)
{
    uint64_t ux = f64_to_bits(x) & 0x7fffffffffffffffULL;
    uint64_t uy = f64_to_bits(y) & 0x8000000000000000ULL;
    return bits_to_f64(ux | uy);
}
float copysignf(float x, float y) { return (float)copysign((double)x, (double)y); }
long double copysignl(long double x, long double y) { return (long double)copysign((double)x, (double)y); }

double trunc(double x)
{
    uint64_t u = f64_to_bits(x);
    int exp = (int)((u >> 52) & 0x7ffULL) - 1023;
    if (exp < 0) {
        return bits_to_f64(u & 0x8000000000000000ULL);
    }
    if (exp >= 52) {
        return x;
    }
    {
        uint64_t mask = (1ULL << (52 - exp)) - 1ULL;
        return bits_to_f64(u & ~mask);
    }
}
float truncf(float x) { return (float)trunc((double)x); }
long double truncl(long double x) { return (long double)trunc((double)x); }

double floor(double x)
{
    double t = trunc(x);
    if (t != x && x < 0.0) {
        return t - 1.0;
    }
    return t;
}
float floorf(float x) { return (float)floor((double)x); }
long double floorl(long double x) { return (long double)floor((double)x); }

double ceil(double x)
{
    double t = trunc(x);
    if (t != x && x > 0.0) {
        return t + 1.0;
    }
    return t;
}
float ceilf(float x) { return (float)ceil((double)x); }
long double ceill(long double x) { return (long double)ceil((double)x); }

double round(double x)
{
    if (x >= 0.0) return floor(x + 0.5);
    return ceil(x - 0.5);
}
float roundf(float x) { return (float)round((double)x); }
long double roundl(long double x) { return (long double)round((double)x); }

double rint(double x)
{
    double f = floor(x);
    double d = x - f;
    if (d > 0.5) return f + 1.0;
    if (d < 0.5) return f;
    if (fmod(f, 2.0) != 0.0) return f + 1.0;
    return f;
}
float rintf(float x) { return (float)rint((double)x); }
long double rintl(long double x) { return (long double)rint((double)x); }

double fmod(double x, double y)
{
    if (!__wasmicc_isfinite(x) || y == 0.0 || __wasmicc_isnan(y)) {
        return 0.0 / 0.0;
    }
    if (__wasmicc_isinf(y)) return x;
    return x - trunc(x / y) * y;
}
float fmodf(float x, float y) { return (float)fmod((double)x, (double)y); }
long double fmodl(long double x, long double y) { return (long double)fmod((double)x, (double)y); }

double fmin(double x, double y)
{
    if (__wasmicc_isnan(x)) return y;
    if (__wasmicc_isnan(y)) return x;
    return x < y ? x : y;
}
float fminf(float x, float y) { return (float)fmin((double)x, (double)y); }
long double fminl(long double x, long double y) { return (long double)fmin((double)x, (double)y); }

double fmax(double x, double y)
{
    if (__wasmicc_isnan(x)) return y;
    if (__wasmicc_isnan(y)) return x;
    return x > y ? x : y;
}
float fmaxf(float x, float y) { return (float)fmax((double)x, (double)y); }
long double fmaxl(long double x, long double y) { return (long double)fmax((double)x, (double)y); }

double fdim(double x, double y)
{
    if (__wasmicc_isnan(x) || __wasmicc_isnan(y)) return 0.0 / 0.0;
    return x > y ? (x - y) : 0.0;
}
float fdimf(float x, float y) { return (float)fdim((double)x, (double)y); }
long double fdiml(long double x, long double y) { return (long double)fdim((double)x, (double)y); }

double fma(double x, double y, double z) { return x * y + z; }
float fmaf(float x, float y, float z) { return x * y + z; }
long double fmal(long double x, long double y, long double z) { return x * y + z; }

double ldexp(double x, int exp)
{
    if (x == 0.0 || !__wasmicc_isfinite(x)) return x;
    while (exp > 500) { x *= bits_to_f64(0x5f30000000000000ULL); exp -= 500; }
    while (exp < -500) { x *= bits_to_f64(0x20b0000000000000ULL); exp += 500; }
    {
        uint64_t scale_bits = (uint64_t)(1023 + exp) << 52;
        if (1023 + exp <= 0) {
            return x * bits_to_f64(0x0010000000000000ULL) *
                   bits_to_f64((uint64_t)(1023 + exp + 1022) << 52);
        }
        if (1023 + exp >= 2047) {
            return x * bits_to_f64(0x7ff0000000000000ULL);
        }
        return x * bits_to_f64(scale_bits);
    }
}
float ldexpf(float x, int exp) { return (float)ldexp((double)x, exp); }
long double ldexpl(long double x, int exp) { return (long double)ldexp((double)x, exp); }

double scalbn(double x, int n) { return ldexp(x, n); }
float scalbnf(float x, int n) { return (float)ldexp((double)x, n); }
long double scalbnl(long double x, int n) { return (long double)ldexp((double)x, n); }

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

double modf(double x, double *iptr)
{
    double t = trunc(x);
    if (iptr != NULL) *iptr = t;
    if (__wasmicc_isinf(x)) return copysign(0.0, x);
    return x - t;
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

double sqrt(double x)
{
    int e = 0;
    double m;
    double y;
    int i;
    if (x < 0.0 || __wasmicc_isnan(x)) return 0.0 / 0.0;
    if (x == 0.0 || __wasmicc_isinf(x)) return x;
    m = frexp(x, &e);
    if (e & 1) {
        m *= 2.0;
        e -= 1;
    }
    y = 0.41731 + 0.59016 * m;
    for (i = 0; i < 5; ++i) {
        y = 0.5 * (y + m / y);
    }
    return ldexp(y, e / 2);
}
float sqrtf(float x) { return (float)sqrt((double)x); }
long double sqrtl(long double x) { return (long double)sqrt((double)x); }

double cbrt(double x)
{
    int neg = x < 0.0;
    int e = 0;
    double ax = fabs(x);
    double m;
    double y;
    int i;
    if (ax == 0.0 || !__wasmicc_isfinite(ax)) return x;
    m = frexp(ax, &e);
    while (e % 3 != 0) {
        m *= 2.0;
        e -= 1;
    }
    y = 0.5 + 0.5 * m;
    for (i = 0; i < 6; ++i) {
        y = (2.0 * y + m / (y * y)) / 3.0;
    }
    y = ldexp(y, e / 3);
    return neg ? -y : y;
}
float cbrtf(float x) { return (float)cbrt((double)x); }
long double cbrtl(long double x) { return (long double)cbrt((double)x); }

double hypot(double x, double y)
{
    double ax = fabs(x);
    double ay = fabs(y);
    double hi = ax > ay ? ax : ay;
    double lo = ax > ay ? ay : ax;
    if (hi == 0.0) return 0.0;
    if (__wasmicc_isinf(hi)) return hi;
    {
        double r = lo / hi;
        return hi * sqrt(1.0 + r * r);
    }
}
float hypotf(float x, float y) { return (float)hypot((double)x, (double)y); }
long double hypotl(long double x, long double y) { return (long double)hypot((double)x, (double)y); }

static double poly_sin(double x)
{
    double x2 = x * x;
    return x * (1.0 + x2 * (-1.0 / 6.0 + x2 * (1.0 / 120.0 + x2 * (-1.0 / 5040.0 +
           x2 * (1.0 / 362880.0 + x2 * (-1.0 / 39916800.0 + x2 * (1.0 / 6227020800.0)))))));
}

static double poly_cos(double x)
{
    double x2 = x * x;
    return 1.0 + x2 * (-0.5 + x2 * (1.0 / 24.0 + x2 * (-1.0 / 720.0 +
           x2 * (1.0 / 40320.0 + x2 * (-1.0 / 3628800.0 + x2 * (1.0 / 479001600.0))))));
}

static void reduce_trig(double x, int *quad, double *r)
{
    double k = round(x * (2.0 / M_PI));
    long long ki = (long long)k;
    *quad = (int)(ki & 3LL);
    *r = x - k * M_PI_2;
}

double sin(double x)
{
    int q = 0;
    double r = 0.0;
    if (!__wasmicc_isfinite(x)) return 0.0 / 0.0;
    reduce_trig(x, &q, &r);
    switch (q) {
    case 0: return poly_sin(r);
    case 1: return poly_cos(r);
    case 2: return -poly_sin(r);
    default: return -poly_cos(r);
    }
}
float sinf(float x) { return (float)sin((double)x); }
long double sinl(long double x) { return (long double)sin((double)x); }

double cos(double x)
{
    int q = 0;
    double r = 0.0;
    if (!__wasmicc_isfinite(x)) return 0.0 / 0.0;
    reduce_trig(x, &q, &r);
    switch (q) {
    case 0: return poly_cos(r);
    case 1: return -poly_sin(r);
    case 2: return -poly_cos(r);
    default: return poly_sin(r);
    }
}
float cosf(float x) { return (float)cos((double)x); }
long double cosl(long double x) { return (long double)cos((double)x); }

double tan(double x) { return sin(x) / cos(x); }
float tanf(float x) { return (float)tan((double)x); }
long double tanl(long double x) { return (long double)tan((double)x); }

double exp(double x)
{
    int k;
    double r;
    double term;
    double sum;
    int i;
    if (__wasmicc_isnan(x)) return x;
    if (x > 709.782712893384) return 1.0 / 0.0;
    if (x < -745.1332191019412) return 0.0;
    k = (int)round(x * M_LOG2E);
    r = x - (double)k * M_LN2;
    sum = 1.0;
    term = 1.0;
    for (i = 1; i <= 16; ++i) {
        term *= r / (double)i;
        sum += term;
    }
    return ldexp(sum, k);
}
float expf(float x) { return (float)exp((double)x); }
long double expl(long double x) { return (long double)exp((double)x); }

double exp2(double x) { return exp(x * M_LN2); }
float exp2f(float x) { return (float)exp2((double)x); }
long double exp2l(long double x) { return (long double)exp2((double)x); }

double expm1(double x)
{
    if (fabs(x) < 1e-5) {
        return x * (1.0 + x * (0.5 + x * (1.0 / 6.0 + x / 24.0)));
    }
    return exp(x) - 1.0;
}
float expm1f(float x) { return (float)expm1((double)x); }
long double expm1l(long double x) { return (long double)expm1((double)x); }

double log(double x)
{
    int k = 0;
    double m;
    double y;
    double y2;
    double sum;
    double term;
    int i;
    if (x < 0.0 || __wasmicc_isnan(x)) return 0.0 / 0.0;
    if (x == 0.0) return -1.0 / 0.0;
    if (__wasmicc_isinf(x)) return x;
    m = frexp(x, &k);
    if (m < M_SQRT1_2) {
        m *= 2.0;
        k -= 1;
    }
    y = (m - 1.0) / (m + 1.0);
    y2 = y * y;
    sum = 0.0;
    term = y;
    for (i = 1; i <= 21; i += 2) {
        sum += term / (double)i;
        term *= y2;
    }
    return 2.0 * sum + (double)k * M_LN2;
}
float logf(float x) { return (float)log((double)x); }
long double logl(long double x) { return (long double)log((double)x); }

double log2(double x) { return log(x) * M_LOG2E; }
float log2f(float x) { return (float)log2((double)x); }
long double log2l(long double x) { return (long double)log2((double)x); }

double log10(double x) { return log(x) * M_LOG10E; }
float log10f(float x) { return (float)log10((double)x); }
long double log10l(long double x) { return (long double)log10((double)x); }

double log1p(double x)
{
    if (fabs(x) < 1e-5) {
        return x * (1.0 - x * (0.5 - x * (1.0 / 3.0 - x * 0.25)));
    }
    return log(1.0 + x);
}
float log1pf(float x) { return (float)log1p((double)x); }
long double log1pl(long double x) { return (long double)log1p((double)x); }

double pow(double x, double y)
{
    if (y == 0.0) return 1.0;
    if (x == 1.0) return 1.0;
    if (__wasmicc_isnan(x) || __wasmicc_isnan(y)) return 0.0 / 0.0;
    if (x == 0.0) {
        if (y < 0.0) return 1.0 / 0.0;
        return 0.0;
    }
    if (x < 0.0) {
        double iy = trunc(y);
        if (iy != y) return 0.0 / 0.0;
        {
            double r = exp(y * log(-x));
            return (fmod(iy, 2.0) != 0.0) ? -r : r;
        }
    }
    return exp(y * log(x));
}
float powf(float x, float y) { return (float)pow((double)x, (double)y); }
long double powl(long double x, long double y) { return (long double)pow((double)x, (double)y); }

static double atan_unit(double x)
{
    double x2 = x * x;
    double sum = 0.0;
    double term = x;
    int i;
    for (i = 1; i <= 25; i += 2) {
        sum += ((i & 2) ? -term : term) / (double)i;
        term *= x2;
    }
    return sum;
}

double atan(double x)
{
    int neg = 0;
    double ax;
    double r;
    if (__wasmicc_isnan(x)) return x;
    neg = x < 0.0;
    ax = fabs(x);
    if (ax > 2.414213562373095) {
        r = M_PI_2 - atan_unit(1.0 / ax);
    } else if (ax > 0.414213562373095) {
        r = M_PI_4 + atan_unit((ax - 1.0) / (ax + 1.0));
    } else {
        r = atan_unit(ax);
    }
    return neg ? -r : r;
}
float atanf(float x) { return (float)atan((double)x); }
long double atanl(long double x) { return (long double)atan((double)x); }

double atan2(double y, double x)
{
    if (__wasmicc_isnan(x) || __wasmicc_isnan(y)) return 0.0 / 0.0;
    if (x > 0.0) return atan(y / x);
    if (x < 0.0) {
        if (y >= 0.0) return atan(y / x) + M_PI;
        return atan(y / x) - M_PI;
    }
    if (y > 0.0) return M_PI_2;
    if (y < 0.0) return -M_PI_2;
    return 0.0;
}
float atan2f(float y, float x) { return (float)atan2((double)y, (double)x); }
long double atan2l(long double y, long double x) { return (long double)atan2((double)y, (double)x); }

double asin(double x)
{
    if (fabs(x) > 1.0 || __wasmicc_isnan(x)) return 0.0 / 0.0;
    if (fabs(x) == 1.0) return copysign(M_PI_2, x);
    return atan2(x, sqrt(1.0 - x * x));
}
float asinf(float x) { return (float)asin((double)x); }
long double asinl(long double x) { return (long double)asin((double)x); }

double acos(double x)
{
    if (fabs(x) > 1.0 || __wasmicc_isnan(x)) return 0.0 / 0.0;
    return M_PI_2 - asin(x);
}
float acosf(float x) { return (float)acos((double)x); }
long double acosl(long double x) { return (long double)acos((double)x); }

double sinh(double x)
{
    if (fabs(x) < 1e-5) return x + (x * x * x) / 6.0;
    return 0.5 * (exp(x) - exp(-x));
}
float sinhf(float x) { return (float)sinh((double)x); }
long double sinhl(long double x) { return (long double)sinh((double)x); }

double cosh(double x) { return 0.5 * (exp(x) + exp(-x)); }
float coshf(float x) { return (float)cosh((double)x); }
long double coshl(long double x) { return (long double)cosh((double)x); }

double tanh(double x)
{
    if (x > 20.0) return 1.0;
    if (x < -20.0) return -1.0;
    {
        double e2 = exp(2.0 * x);
        return (e2 - 1.0) / (e2 + 1.0);
    }
}
float tanhf(float x) { return (float)tanh((double)x); }
long double tanhl(long double x) { return (long double)tanh((double)x); }
