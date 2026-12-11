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

double strtod(const char *nptr, char **endptr)
{
    const char *s = nptr;
    int neg = 0;
    int any = 0;
    double val = 0.0;
    double scale = 1.0;

    while (isspace((unsigned char)*s)) s++;
    if (*s == '-') {
        neg = 1;
        s++;
    } else if (*s == '+') {
        s++;
    }

    if ((s[0] == 'i' || s[0] == 'I') &&
        (s[1] == 'n' || s[1] == 'N') &&
        (s[2] == 'f' || s[2] == 'F')) {
        s += 3;
        if (endptr != NULL) *endptr = (char *)s;
        return neg ? (-1.0 / 0.0) : (1.0 / 0.0);
    }
    if ((s[0] == 'n' || s[0] == 'N') &&
        (s[1] == 'a' || s[1] == 'A') &&
        (s[2] == 'n' || s[2] == 'N')) {
        s += 3;
        if (endptr != NULL) *endptr = (char *)s;
        return 0.0 / 0.0;
    }

    while (isdigit((unsigned char)*s)) {
        val = val * 10.0 + (double)(*s - '0');
        any = 1;
        s++;
    }
    if (*s == '.') {
        s++;
        while (isdigit((unsigned char)*s)) {
            val = val * 10.0 + (double)(*s - '0');
            scale *= 10.0;
            any = 1;
            s++;
        }
    }
    val /= scale;

    if (any && (*s == 'e' || *s == 'E')) {
        const char *es = s + 1;
        int eneg = 0;
        int exp = 0;
        int eany = 0;
        if (*es == '-') {
            eneg = 1;
            es++;
        } else if (*es == '+') {
            es++;
        }
        while (isdigit((unsigned char)*es)) {
            if (exp < 1000) exp = exp * 10 + (*es - '0');
            eany = 1;
            es++;
        }
        if (eany) {
            double p10 = 1.0;
            double base10 = 10.0;
            int e = exp;
            while (e > 0) {
                if (e & 1) p10 *= base10;
                base10 *= base10;
                e >>= 1;
            }
            if (eneg) val /= p10;
            else val *= p10;
            s = es;
        }
    }

    if (endptr != NULL) {
        *endptr = (char *)(any ? s : nptr);
    }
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

void _Exit(int status)
{
    (void)status;
    __builtin_trap();
}

void exit(int status)
{
    while (g_atexit_count > 0u) {
        g_atexit_count--;
        g_atexit_funcs[g_atexit_count]();
    }
    fflush_all_streams();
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
