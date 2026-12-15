#include <stdlib.h>
#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdint.h>
#include <string.h>

extern void fflush_all_streams(void);

typedef void (*wasmicc_atexit_fn)(void);

static uint64_t g_rand_state = 1ULL;
static wasmicc_atexit_fn g_atexit_funcs[32];
static size_t g_atexit_count = 0u;

int abs(int j) { return j < 0 ? -j : j; }
long labs(long j) { return j < 0L ? -j : j; }
long long llabs(long long j) { return j < 0LL ? -j : j; }

div_t div(int numer, int denom)
{
    div_t r;
    r.quot = numer / denom;
    r.rem = numer % denom;
    return r;
}

ldiv_t ldiv(long numer, long denom)
{
    ldiv_t r;
    r.quot = numer / denom;
    r.rem = numer % denom;
    return r;
}

lldiv_t lldiv(long long numer, long long denom)
{
    lldiv_t r;
    r.quot = numer / denom;
    r.rem = numer % denom;
    return r;
}

static int digit_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'z') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'Z') return 10 + (c - 'A');
    return 127;
}

unsigned long long strtoull(const char *nptr, char **endptr, int base)
{
    const char *s = nptr;
    int neg = 0;
    int any = 0;
    int overflow = 0;
    unsigned long long acc = 0ULL;
    unsigned long long cutoff;
    unsigned long long cutlim;

    while (isspace((unsigned char)*s)) s++;
    if (*s == '-') {
        neg = 1;
        s++;
    } else if (*s == '+') {
        s++;
    }

    if ((base == 0 || base == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        if (digit_val(s[2]) < 16) {
            s += 2;
            base = 16;
        }
    }
    if (base == 0) {
        base = (*s == '0') ? 8 : 10;
    }
    if (base < 2 || base > 36) {
        if (endptr != NULL) *endptr = (char *)nptr;
        errno = EINVAL;
        return 0ULL;
    }

    cutoff = UINT64_MAX / (unsigned long long)base;
    cutlim = UINT64_MAX % (unsigned long long)base;

    for (;;) {
        int d = digit_val(*s);
        if (d >= base) break;
        any = 1;
        if (acc > cutoff || (acc == cutoff && (unsigned long long)d > cutlim)) {
            overflow = 1;
        } else {
            acc = acc * (unsigned long long)base + (unsigned long long)d;
        }
        s++;
    }

    if (endptr != NULL) {
        *endptr = (char *)(any ? s : nptr);
    }
    if (overflow) {
        errno = ERANGE;
        return UINT64_MAX;
    }
    return neg ? (0ULL - acc) : acc;
}

long long strtoll(const char *nptr, char **endptr, int base)
{
    const char *s = nptr;
    int neg = 0;
    int any = 0;
    int overflow = 0;
    unsigned long long acc = 0ULL;
    unsigned long long limit;
    unsigned long long cutoff;
    unsigned long long cutlim;

    while (isspace((unsigned char)*s)) s++;
    if (*s == '-') {
        neg = 1;
        s++;
    } else if (*s == '+') {
        s++;
    }

    if ((base == 0 || base == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        if (digit_val(s[2]) < 16) {
            s += 2;
            base = 16;
        }
    }
    if (base == 0) {
        base = (*s == '0') ? 8 : 10;
    }
    if (base < 2 || base > 36) {
        if (endptr != NULL) *endptr = (char *)nptr;
        errno = EINVAL;
        return 0LL;
    }

    limit = neg ? ((unsigned long long)INT64_MAX + 1ULL) : (unsigned long long)INT64_MAX;
    cutoff = limit / (unsigned long long)base;
    cutlim = limit % (unsigned long long)base;

    for (;;) {
        int d = digit_val(*s);
        if (d >= base) break;
        any = 1;
        if (acc > cutoff || (acc == cutoff && (unsigned long long)d > cutlim)) {
            overflow = 1;
        } else {
            acc = acc * (unsigned long long)base + (unsigned long long)d;
        }
        s++;
    }

    if (endptr != NULL) {
        *endptr = (char *)(any ? s : nptr);
    }
    if (overflow) {
        errno = ERANGE;
        return neg ? INT64_MIN : INT64_MAX;
    }
    return neg ? (long long)(0ULL - acc) : (long long)acc;
}

long strtol(const char *nptr, char **endptr, int base)
{
    long long v = strtoll(nptr, endptr, base);
    if (v > (long long)INT32_MAX) {
        errno = ERANGE;
        return INT32_MAX;
    }
    if (v < (long long)INT32_MIN) {
        errno = ERANGE;
        return INT32_MIN;
    }
    return (long)v;
}

unsigned long strtoul(const char *nptr, char **endptr, int base)
{
    unsigned long long v = strtoull(nptr, endptr, base);
    if (v > (unsigned long long)UINT32_MAX) {
        errno = ERANGE;
        return UINT32_MAX;
    }
    return (unsigned long)v;
}

intmax_t imaxabs(intmax_t j) { return j < 0 ? -j : j; }

imaxdiv_t imaxdiv(intmax_t numer, intmax_t denom)
{
    imaxdiv_t r;
    r.quot = numer / denom;
    r.rem = numer % denom;
    return r;
}

intmax_t strtoimax(const char *nptr, char **endptr, int base)
{
    return (intmax_t)strtoll(nptr, endptr, base);
}

uintmax_t strtoumax(const char *nptr, char **endptr, int base)
{
    return (uintmax_t)strtoull(nptr, endptr, base);
}

int atoi(const char *nptr) { return (int)strtol(nptr, NULL, 10); }
long atol(const char *nptr) { return strtol(nptr, NULL, 10); }
long long atoll(const char *nptr) { return strtoll(nptr, NULL, 10); }

/* ---------- strtod: exact big-integer conversion, round half to even ---------- */

#define SD_LIMBS 110     /* 32-bit limbs: enough for 5^1130 shifted by 66 bits */
#define SD_MAX_DIGITS 780

typedef struct sd_big {
    uint32_t l[SD_LIMBS];
    int n;
} sd_big;

static void sd_mul_add(sd_big *b, uint32_t mul, uint32_t add)
{
    uint64_t carry = add;
    int i;
    for (i = 0; i < b->n; ++i) {
        uint64_t t = (uint64_t)b->l[i] * mul + carry;
        b->l[i] = (uint32_t)t;
        carry = t >> 32;
    }
    if (carry != 0u && b->n < SD_LIMBS) b->l[b->n++] = (uint32_t)carry;
}

static int sd_bitlen(const sd_big *b)
{
    int n = b->n, bits;
    uint32_t top;
    while (n > 0 && b->l[n - 1] == 0u) n--;
    if (n == 0) return 0;
    top = b->l[n - 1];
    bits = (n - 1) * 32;
    while (top != 0u) { bits++; top >>= 1; }
    return bits;
}

static int sd_bit(const sd_big *b, int i)
{
    if (i < 0 || i / 32 >= b->n) return 0;
    return (int)((b->l[i / 32] >> (i % 32)) & 1u);
}

static void sd_shl(sd_big *b, int k)
{
    int w = k / 32, r = k % 32, i;
    int nn = b->n + w + 1;
    if (nn > SD_LIMBS) nn = SD_LIMBS;
    for (i = nn - 1; i >= 0; --i) {
        uint64_t v = 0u;
        int src = i - w;
        if (src >= 0 && src < b->n) v = (uint64_t)b->l[src] << r;
        if (r != 0 && src - 1 >= 0 && src - 1 < b->n) v |= (uint64_t)b->l[src - 1] >> (32 - r);
        b->l[i] = (uint32_t)v;
    }
    b->n = nn;
}

/** Compare a against (d << 0); returns <0, 0, >0. */
static int sd_cmp(const sd_big *a, const sd_big *d)
{
    int n = a->n > d->n ? a->n : d->n, i;
    for (i = n - 1; i >= 0; --i) {
        uint32_t x = i < a->n ? a->l[i] : 0u, y = i < d->n ? d->l[i] : 0u;
        if (x != y) return x < y ? -1 : 1;
    }
    return 0;
}

static void sd_sub(sd_big *a, const sd_big *d)
{
    int64_t borrow = 0;
    int i;
    for (i = 0; i < a->n; ++i) {
        int64_t t = (int64_t)a->l[i] - (i < d->n ? (int64_t)d->l[i] : 0) - borrow;
        borrow = t < 0 ? 1 : 0;
        a->l[i] = (uint32_t)(t + (borrow << 32));
    }
}

/** Round q * 2^be (+ sticky) to the nearest double. */
static double sd_to_double(const sd_big *q, int be, int sticky, int *range_err)
{
    int L = sd_bitlen(q), p, lsb, shift, i;
    uint64_t mant = 0u, bits;
    double d;
    *range_err = 0;
    if (L == 0) return 0.0;
    p = L - 1 + be;
    if (p > 1023) { *range_err = 1; return 1.0 / 0.0; }
    lsb = p - 52 > -1074 ? p - 52 : -1074;
    shift = lsb - be;
    if (shift <= 0) {
        for (i = L - 1; i >= 0; --i) mant = (mant << 1) | (uint64_t)sd_bit(q, i);
        mant <<= -shift;
    } else {
        int rbit = sd_bit(q, shift - 1);
        for (i = L - 1; i >= shift; --i) mant = (mant << 1) | (uint64_t)sd_bit(q, i);
        for (i = 0; i < shift - 1 && !sticky; ++i) sticky = sd_bit(q, i);
        if (rbit && (sticky || (mant & 1u))) mant++;
        if (mant == (1ULL << 53)) { mant >>= 1; lsb++; }
    }
    if (mant == 0u) { *range_err = 1; return 0.0; }
    if (mant >= (1ULL << 52)) {
        if (lsb + 1075 >= 2047) { *range_err = 1; return 1.0 / 0.0; }
        bits = ((uint64_t)(lsb + 1075) << 52) | (mant & 0xfffffffffffffULL);
    } else {
        bits = mant;
        if (mant < (1ULL << 52)) *range_err = 1; /* subnormal result */
    }
    memcpy(&d, &bits, 8u);
    return d;
}

static int sd_match_ci(const char *s, const char *word)
{
    while (*word != '\0') {
        if (tolower((unsigned char)*s) != *word) return 0;
        s++;
        word++;
    }
    return 1;
}

double strtod(const char *nptr, char **endptr)
{
    static sd_big q, d;
    const char *s = nptr;
    int neg = 0, any = 0, nd = 0, dexp = 0, sticky = 0, range_err = 0;
    double val;

    while (isspace((unsigned char)*s)) s++;
    if (*s == '-') { neg = 1; s++; }
    else if (*s == '+') s++;

    if (sd_match_ci(s, "inf")) {
        s += sd_match_ci(s, "infinity") ? 8 : 3;
        if (endptr != NULL) *endptr = (char *)s;
        return neg ? -1.0 / 0.0 : 1.0 / 0.0;
    }
    if (sd_match_ci(s, "nan")) {
        uint64_t nb = 0x7ff8000000000000ULL;
        s += 3;
        if (*s == '(') {
            const char *t = s + 1;
            while (isalnum((unsigned char)*t) || *t == '_') t++;
            if (*t == ')') s = t + 1;
        }
        if (endptr != NULL) *endptr = (char *)s;
        if (neg) nb |= 0x8000000000000000ULL;
        memcpy(&val, &nb, 8u);
        return val;
    }

    q.n = 1;
    q.l[0] = 0u;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X') &&
        (isxdigit((unsigned char)s[2]) || (s[2] == '.' && isxdigit((unsigned char)s[3])))) {
        /* Hex float: mantissa digits then optional p exponent. */
        int bexp = 0, seen_dot = 0;
        s += 2;
        for (;; s++) {
            int v;
            if (*s == '.' && !seen_dot) { seen_dot = 1; continue; }
            if (!isxdigit((unsigned char)*s)) break;
            v = isdigit((unsigned char)*s) ? *s - '0' : (tolower((unsigned char)*s) - 'a' + 10);
            any = 1;
            if (sd_bitlen(&q) < 64 * 2) {
                sd_mul_add(&q, 16u, (uint32_t)v);
                if (seen_dot) bexp -= 4;
            } else {
                if (v != 0) sticky = 1;
                if (!seen_dot) bexp += 4;
            }
        }
        if ((*s == 'p' || *s == 'P')) {
            const char *es = s + 1;
            int eneg = 0, e = 0, eany = 0;
            if (*es == '-') { eneg = 1; es++; }
            else if (*es == '+') es++;
            while (isdigit((unsigned char)*es)) { if (e < 100000) e = e * 10 + (*es - '0'); eany = 1; es++; }
            if (eany) { bexp += eneg ? -e : e; s = es; }
        }
        val = sd_to_double(&q, bexp, sticky, &range_err);
    } else {
        int seen_dot = 0;
        for (;; s++) {
            if (*s == '.' && !seen_dot) { seen_dot = 1; continue; }
            if (!isdigit((unsigned char)*s)) break;
            any = 1;
            if (nd == 0 && *s == '0') { if (seen_dot) dexp--; continue; }
            if (nd < SD_MAX_DIGITS) {
                sd_mul_add(&q, 10u, (uint32_t)(*s - '0'));
                nd++;
                if (seen_dot) dexp--;
            } else {
                if (*s != '0') sticky = 1;
                if (!seen_dot) dexp++;
            }
        }
        if (!any) {
            if (endptr != NULL) *endptr = (char *)nptr;
            return 0.0;
        }
        if (*s == 'e' || *s == 'E') {
            const char *es = s + 1;
            int eneg = 0, e = 0, eany = 0;
            if (*es == '-') { eneg = 1; es++; }
            else if (*es == '+') es++;
            while (isdigit((unsigned char)*es)) { if (e < 100000) e = e * 10 + (*es - '0'); eany = 1; es++; }
            if (eany) { dexp += eneg ? -e : e; s = es; }
        }
        if (sticky) {
            /* Digits past the limit only matter as a tie-breaker: append a nonzero digit. */
            sd_mul_add(&q, 10u, 1u);
            dexp--;
        }
        if (nd == 0) val = 0.0;
        else if (dexp + nd > 310) { val = 1.0 / 0.0; range_err = 1; }
        else if (dexp + nd < -330) { val = 0.0; range_err = 1; }
        else if (dexp >= 0) {
            int i;
            for (i = 0; i < dexp; ++i) sd_mul_add(&q, 5u, 0u);
            val = sd_to_double(&q, dexp, 0, &range_err);
        } else {
            /* q * 10^dexp = (q << k) / 5^-dexp * 2^(dexp - k) */
            static sd_big r;
            int i, k, nb;
            d.n = 1;
            d.l[0] = 1u;
            for (i = 0; i < -dexp; ++i) sd_mul_add(&d, 5u, 0u);
            k = sd_bitlen(&d) + 66 - sd_bitlen(&q);
            if (k < 0) k = 0;
            sd_shl(&q, k);
            nb = sd_bitlen(&q);
            r.n = d.n + 1;
            memset(r.l, 0, sizeof(r.l));
            {
                static sd_big quo;
                quo.n = (nb + 31) / 32 + 1;
                if (quo.n > SD_LIMBS) quo.n = SD_LIMBS;
                memset(quo.l, 0, sizeof(quo.l));
                for (i = nb - 1; i >= 0; --i) {
                    sd_shl(&r, 1);
                    r.l[0] |= (uint32_t)sd_bit(&q, i);
                    if (r.n > d.n + 1) r.n = d.n + 1;
                    if (sd_cmp(&r, &d) >= 0) {
                        sd_sub(&r, &d);
                        quo.l[i / 32] |= 1u << (i % 32);
                    }
                }
                for (i = 0; i < r.n; ++i) if (r.l[i] != 0u) { sticky = 1; break; }
                val = sd_to_double(&quo, dexp - k, sticky, &range_err);
            }
        }
    }
    if (range_err && (val == 0.0 || val > 1.7976931348623157e308)) errno = ERANGE;
    if (endptr != NULL) *endptr = (char *)(any ? s : nptr);
    return neg ? -val : val;
}

float strtof(const char *nptr, char **endptr) { return (float)strtod(nptr, endptr); }
long double strtold(const char *nptr, char **endptr) { return (long double)strtod(nptr, endptr); }
double atof(const char *nptr) { return strtod(nptr, NULL); }

int rand(void)
{
    g_rand_state = g_rand_state * 6364136223846793005ULL + 1442695040888963407ULL;
    return (int)((g_rand_state >> 33) & 0x7fffffffULL);
}

void srand(unsigned int seed)
{
    g_rand_state = (uint64_t)seed;
}

static void swap_bytes(uint8_t *a, uint8_t *b, size_t sz)
{
    size_t i;
    for (i = 0u; i < sz; ++i) {
        uint8_t t = a[i];
        a[i] = b[i];
        b[i] = t;
    }
}

static void sift_down(
    uint8_t *arr,
    size_t start,
    size_t end,
    size_t size,
    int (*compar)(const void *, const void *)
)
{
    size_t root = start;
    while (root * 2u + 1u <= end) {
        size_t child = root * 2u + 1u;
        size_t swap_idx = root;
        if (compar(arr + swap_idx * size, arr + child * size) < 0) {
            swap_idx = child;
        }
        if (child + 1u <= end && compar(arr + swap_idx * size, arr + (child + 1u) * size) < 0) {
            swap_idx = child + 1u;
        }
        if (swap_idx == root) return;
        swap_bytes(arr + root * size, arr + swap_idx * size, size);
        root = swap_idx;
    }
}

void qsort(void *base, size_t nmemb, size_t size, int (*compar)(const void *, const void *))
{
    uint8_t *arr = (uint8_t *)base;
    size_t start;
    size_t end;
    if (nmemb < 2u || size == 0u || compar == NULL) return;
    start = nmemb / 2u;
    while (start > 0u) {
        start--;
        sift_down(arr, start, nmemb - 1u, size, compar);
    }
    end = nmemb - 1u;
    while (end > 0u) {
        swap_bytes(arr, arr + end * size, size);
        end--;
        sift_down(arr, 0u, end, size, compar);
    }
}

void *bsearch(
    const void *key,
    const void *base,
    size_t nmemb,
    size_t size,
    int (*compar)(const void *, const void *)
)
{
    const uint8_t *arr = (const uint8_t *)base;
    size_t lo = 0u;
    size_t hi = nmemb;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2u;
        const void *elem = arr + mid * size;
        int cmp = compar(key, elem);
        if (cmp == 0) return (void *)elem;
        if (cmp < 0) hi = mid;
        else lo = mid + 1u;
    }
    return NULL;
}

int atexit(void (*func)(void))
{
    if (func == NULL || g_atexit_count >= 32u) return -1;
    g_atexit_funcs[g_atexit_count++] = func;
    return 0;
}

void abort(void)
{
    __builtin_trap();
}

/* WASMICC_LIBC_EMBEDDED: libc linked into the compiler module itself, which must have no imports. */
#ifdef WASMICC_LIBC_EMBEDDED
void _Exit(int status)
{
    (void)status;
    __builtin_trap();
}
#else
#ifdef __WASMICC__
#include <wasmicc.h>
WASMICC_IMPORT("env", "wasmicc_exit")
#else
__attribute__((import_module("env"), import_name("wasmicc_exit")))
#endif
void wasmicc_exit(int32_t status);

void _Exit(int status)
{
    wasmicc_exit(status); /* the host ends the program; it does not return */
    __builtin_trap();
}
#endif

/** Runs atexit handlers and flushes stdio; the host calls it when main returns. */
#if defined(WASMICC_LIBC_EMBEDDED)
#elif defined(__WASMICC__)
WASMICC_EXPORT("__wasmicc_finish")
#else
__attribute__((export_name("__wasmicc_finish")))
#endif
void __wasmicc_finish(void)
{
    while (g_atexit_count > 0u) {
        g_atexit_count--;
        g_atexit_funcs[g_atexit_count]();
    }
    fflush_all_streams();
}

void exit(int status)
{
    __wasmicc_finish();
    _Exit(status);
}

char *getenv(const char *name)
{
    (void)name;
    return NULL;
}

int system(const char *string)
{
    (void)string;
    return -1;
}
