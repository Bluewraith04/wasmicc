#include <assert.h>
#include <errno.h>
#include <fenv.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <uchar.h>
#include <wchar.h>
#include <wctype.h>
#ifdef __WASMICC__
#include <wasmicc.h>
#endif

/* ---------- errno & assert ---------- */

static int g_errno_val = 0;

int *__wasmicc_errno_loc(void)
{
    return &g_errno_val;
}

void __wasmicc_assert_fail(const char *expr, const char *file, int line, const char *func)
{
    fprintf(stderr, "Assertion failed: %s (%s:%d in %s)\n", expr, file, line, func);
    abort();
}

/* ---------- locale.h ("C" locale) ---------- */

static struct lconv g_c_lconv = {
    ".", "", "", "", "", "", "", "", "", "",
    127, 127, 127, 127, 127, 127, 127, 127
};

char *setlocale(int category, const char *locale)
{
    (void)category;
    if (locale == NULL || strcmp(locale, "") == 0 || strcmp(locale, "C") == 0 ||
        strcmp(locale, "POSIX") == 0) {
        return "C";
    }
    return NULL;
}

struct lconv *localeconv(void)
{
    return &g_c_lconv;
}

/* ---------- fenv.h ---------- */

static unsigned int g_fenv_excepts = 0u;
static int g_fenv_round = FE_TONEAREST;

int feclearexcept(int excepts)
{
    g_fenv_excepts &= ~(unsigned int)excepts;
    return 0;
}

int fegetexceptflag(fexcept_t *flagp, int excepts)
{
    if (flagp != NULL) *flagp = (fexcept_t)(g_fenv_excepts & (unsigned int)excepts);
    return 0;
}

int feraiseexcept(int excepts)
{
    g_fenv_excepts |= (unsigned int)(excepts & FE_ALL_EXCEPT);
    return 0;
}

int fesetexceptflag(const fexcept_t *flagp, int excepts)
{
    if (flagp != NULL) {
        g_fenv_excepts = (g_fenv_excepts & ~(unsigned int)excepts) |
                         ((unsigned int)(*flagp) & (unsigned int)excepts);
    }
    return 0;
}

int fetestexcept(int excepts)
{
    return (int)(g_fenv_excepts & (unsigned int)excepts);
}

int fegetround(void) { return g_fenv_round; }

int fesetround(int round)
{
    if (round == FE_TONEAREST) {
        g_fenv_round = round;
        return 0;
    }
    return -1;
}

int fegetenv(fenv_t *envp)
{
    if (envp != NULL) *envp = (fenv_t)(g_fenv_excepts | ((unsigned int)g_fenv_round << 8));
    return 0;
}

int feholdexcept(fenv_t *envp)
{
    fegetenv(envp);
    g_fenv_excepts = 0u;
    return 0;
}

int fesetenv(const fenv_t *envp)
{
    if (envp == FE_DFL_ENV) {
        g_fenv_excepts = 0u;
        g_fenv_round = FE_TONEAREST;
        return 0;
    }
    if (envp != NULL) {
        g_fenv_excepts = (*envp) & FE_ALL_EXCEPT;
        g_fenv_round = (int)((*envp >> 8) & 3u);
    }
    return 0;
}

int feupdateenv(const fenv_t *envp)
{
    unsigned int saved = g_fenv_excepts;
    fesetenv(envp);
    g_fenv_excepts |= saved;
    return 0;
}

/* ---------- time.h ---------- */

static struct tm g_tm_buf;

static int is_leap(int year)
{
    return (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
}

#ifdef WASMICC_LIBC_EMBEDDED
/* Embedded compiler build: no host clock imports. */
static double wasmicc_clock_ms(void) { return 0.0; }
static long long wasmicc_wall_sec(void) { return 0; }
#else
#ifdef __WASMICC__
WASMICC_IMPORT("wasmicc_sys", "sys_monotonic_ms")
#else
__attribute__((import_module("wasmicc_sys"), import_name("sys_monotonic_ms")))
#endif
double __wasmicc_sys_monotonic_ms(void);
#ifdef __WASMICC__
WASMICC_IMPORT("wasmicc_sys", "sys_wall_time_sec")
#else
__attribute__((import_module("wasmicc_sys"), import_name("sys_wall_time_sec")))
#endif
long long __wasmicc_sys_wall_time_sec(void);
static double wasmicc_clock_ms(void) { return __wasmicc_sys_monotonic_ms(); }
static long long wasmicc_wall_sec(void) { return __wasmicc_sys_wall_time_sec(); }
#endif

clock_t clock(void) { return (clock_t)(wasmicc_clock_ms() * (CLOCKS_PER_SEC / 1000)); }

time_t time(time_t *tloc)
{
    time_t t = (time_t)wasmicc_wall_sec();
    if (tloc != NULL) *tloc = t;
    return t;
}

double difftime(time_t time1, time_t time0)
{
    return (double)(time1 - time0);
}

struct tm *gmtime(const time_t *timer)
{
    static const int mdays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    time_t t = timer != NULL ? *timer : 0;
    long long days = t / 86400LL;
    long long rem = t % 86400LL;
    int year = 1970;
    int mon = 0;

    if (rem < 0) {
        rem += 86400LL;
        days--;
    }
    g_tm_buf.tm_hour = (int)(rem / 3600LL);
    g_tm_buf.tm_min = (int)((rem % 3600LL) / 60LL);
    g_tm_buf.tm_sec = (int)(rem % 60LL);
    g_tm_buf.tm_wday = (int)((days + 4LL) % 7LL);
    if (g_tm_buf.tm_wday < 0) g_tm_buf.tm_wday += 7;

    while (days >= (is_leap(year) ? 366 : 365)) {
        days -= is_leap(year) ? 366 : 365;
        year++;
    }
    while (days < 0) {
        year--;
        days += is_leap(year) ? 366 : 365;
    }
    g_tm_buf.tm_year = year - 1900;
    g_tm_buf.tm_yday = (int)days;
    for (mon = 0; mon < 12; ++mon) {
        int d = mdays[mon] + (mon == 1 && is_leap(year) ? 1 : 0);
        if (days < d) break;
        days -= d;
    }
    g_tm_buf.tm_mon = mon;
    g_tm_buf.tm_mday = (int)days + 1;
    g_tm_buf.tm_isdst = 0;
    return &g_tm_buf;
}

struct tm *localtime(const time_t *timer)
{
    return gmtime(timer);
}

time_t mktime(struct tm *tm)
{
    static const int mdays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int year;
    long long days = 0;
    int y, m;
    if (tm == NULL) return (time_t)-1;
    year = tm->tm_year + 1900;
    for (y = 1970; y < year; ++y) days += is_leap(y) ? 366 : 365;
    for (y = year; y < 1970; ++y) days -= is_leap(y) ? 366 : 365;
    for (m = 0; m < tm->tm_mon; ++m) {
        days += mdays[m] + (m == 1 && is_leap(year) ? 1 : 0);
    }
    days += (tm->tm_mday - 1);
    return days * 86400LL + (long long)tm->tm_hour * 3600LL +
           (long long)tm->tm_min * 60LL + (long long)tm->tm_sec;
}

size_t strftime(char *s, size_t maxsize, const char *format, const struct tm *tm)
{
    size_t pos = 0u;
    const char *p = format;
    if (s == NULL || maxsize == 0u || format == NULL || tm == NULL) return 0u;
    while (*p != '\0' && pos + 1u < maxsize) {
        if (*p != '%') {
            s[pos++] = *p++;
            continue;
        }
        p++;
        if (*p == '\0') break;
        {
            char tmp[32];
            int len = 0;
            if (*p == 'Y') len = snprintf(tmp, sizeof(tmp), "%04d", tm->tm_year + 1900);
            else if (*p == 'm') len = snprintf(tmp, sizeof(tmp), "%02d", tm->tm_mon + 1);
            else if (*p == 'd') len = snprintf(tmp, sizeof(tmp), "%02d", tm->tm_mday);
            else if (*p == 'H') len = snprintf(tmp, sizeof(tmp), "%02d", tm->tm_hour);
            else if (*p == 'M') len = snprintf(tmp, sizeof(tmp), "%02d", tm->tm_min);
            else if (*p == 'S') len = snprintf(tmp, sizeof(tmp), "%02d", tm->tm_sec);
            else if (*p == '%') { tmp[0] = '%'; len = 1; }
            else { tmp[0] = *p; len = 1; }
            p++;
            if (len > 0 && pos + (size_t)len < maxsize) {
                memcpy(s + pos, tmp, (size_t)len);
                pos += (size_t)len;
            }
        }
    }
    s[pos] = '\0';
    return pos;
}

/* ---------- wchar.h / wctype.h / uchar.h (UTF-8) ---------- */

static mbstate_t g_default_mbstate;

size_t mbrtowc(wchar_t *pwc, const char *s, size_t n, mbstate_t *ps)
{
    const uint8_t *u = (const uint8_t *)s;
    uint32_t cp;
    size_t need;
    size_t i;
    (void)ps;
    if (s == NULL) {
        if (ps != NULL) { ps->__state = 0u; ps->__partial = 0u; }
        return 0u;
    }
    if (n == 0u) return (size_t)-2;
    if (u[0] < 0x80u) {
        if (pwc != NULL) *pwc = (wchar_t)u[0];
        return u[0] == 0u ? 0u : 1u;
    }
    if ((u[0] & 0xe0u) == 0xc0u) { need = 2u; cp = u[0] & 0x1fu; }
    else if ((u[0] & 0xf0u) == 0xe0u) { need = 3u; cp = u[0] & 0x0fu; }
    else if ((u[0] & 0xf8u) == 0xf0u) { need = 4u; cp = u[0] & 0x07u; }
    else { errno = EILSEQ; return (size_t)-1; }

    if (n < need) return (size_t)-2;
    for (i = 1u; i < need; ++i) {
        if ((u[i] & 0xc0u) != 0x80u) {
            errno = EILSEQ;
            return (size_t)-1;
        }
        cp = (cp << 6) | (u[i] & 0x3fu);
    }
    if (pwc != NULL) *pwc = (wchar_t)cp;
    return need;
}

size_t wcrtomb(char *s, wchar_t wc, mbstate_t *ps)
{
    uint32_t cp = (uint32_t)wc;
    uint8_t *u = (uint8_t *)s;
    (void)ps;
    if (s == NULL) return 1u;
    if (cp < 0x80u) {
        u[0] = (uint8_t)cp;
        return 1u;
    }
    if (cp < 0x800u) {
        u[0] = (uint8_t)(0xc0u | (cp >> 6));
        u[1] = (uint8_t)(0x80u | (cp & 0x3fu));
        return 2u;
    }
    if (cp < 0x10000u) {
        u[0] = (uint8_t)(0xe0u | (cp >> 12));
        u[1] = (uint8_t)(0x80u | ((cp >> 6) & 0x3fu));
        u[2] = (uint8_t)(0x80u | (cp & 0x3fu));
        return 3u;
    }
    if (cp <= 0x10ffffu) {
        u[0] = (uint8_t)(0xf0u | (cp >> 18));
        u[1] = (uint8_t)(0x80u | ((cp >> 12) & 0x3fu));
        u[2] = (uint8_t)(0x80u | ((cp >> 6) & 0x3fu));
        u[3] = (uint8_t)(0x80u | (cp & 0x3fu));
        return 4u;
    }
    errno = EILSEQ;
    return (size_t)-1;
}

int mbtowc(wchar_t *pwc, const char *s, size_t n)
{
    size_t r;
    if (s == NULL) return 0;
    r = mbrtowc(pwc, s, n, &g_default_mbstate);
    if (r == (size_t)-1 || r == (size_t)-2) return -1;
    return (int)r;
}

int wctomb(char *s, wchar_t wc)
{
    size_t r;
    if (s == NULL) return 0;
    r = wcrtomb(s, wc, &g_default_mbstate);
    return r == (size_t)-1 ? -1 : (int)r;
}

size_t mbstowcs(wchar_t *pwcs, const char *s, size_t n)
{
    size_t count = 0u;
    const char *p = s;
    while (*p != '\0') {
        wchar_t wc = 0;
        size_t r = mbrtowc(&wc, p, 4u, &g_default_mbstate);
        if (r == (size_t)-1 || r == (size_t)-2) return (size_t)-1;
        if (pwcs != NULL) {
            if (count >= n) break;
            pwcs[count] = wc;
        }
        count++;
        p += r;
    }
    if (pwcs != NULL && count < n) pwcs[count] = 0;
    return count;
}

size_t wcstombs(char *s, const wchar_t *pwcs, size_t n)
{
    size_t pos = 0u;
    size_t i = 0u;
    while (pwcs[i] != 0) {
        char tmp[4];
        size_t r = wcrtomb(tmp, pwcs[i], &g_default_mbstate);
        if (r == (size_t)-1) return (size_t)-1;
        if (s != NULL) {
            if (pos + r > n) break;
            memcpy(s + pos, tmp, r);
        }
        pos += r;
        i++;
    }
    if (s != NULL && pos < n) s[pos] = '\0';
    return pos;
}

size_t mbrtoc16(char16_t *pc16, const char *s, size_t n, mbstate_t *ps)
{
    wchar_t wc = 0;
    size_t r = mbrtowc(&wc, s, n, ps);
    if (r <= 4u && pc16 != NULL) *pc16 = (char16_t)wc;
    return r;
}

size_t c16rtomb(char *s, char16_t c16, mbstate_t *ps)
{
    return wcrtomb(s, (wchar_t)c16, ps);
}

size_t mbrtoc32(char32_t *pc32, const char *s, size_t n, mbstate_t *ps)
{
    wchar_t wc = 0;
    size_t r = mbrtowc(&wc, s, n, ps);
    if (r <= 4u && pc32 != NULL) *pc32 = (char32_t)wc;
    return r;
}

size_t c32rtomb(char *s, char32_t c32, mbstate_t *ps)
{
    return wcrtomb(s, (wchar_t)c32, ps);
}

size_t wcslen(const wchar_t *s)
{
    size_t n = 0u;
    while (s[n] != 0) n++;
    return n;
}

int wcscmp(const wchar_t *s1, const wchar_t *s2)
{
    while (*s1 != 0 && *s1 == *s2) { s1++; s2++; }
    return *s1 - *s2;
}

int wcsncmp(const wchar_t *s1, const wchar_t *s2, size_t n)
{
    size_t i;
    for (i = 0u; i < n; ++i) {
        if (s1[i] != s2[i] || s1[i] == 0) return s1[i] - s2[i];
    }
    return 0;
}

wchar_t *wcscpy(wchar_t *dest, const wchar_t *src)
{
    wchar_t *d = dest;
    while ((*d++ = *src++) != 0) {}
    return dest;
}

wchar_t *wmemcpy(wchar_t *dest, const wchar_t *src, size_t n)
{
    size_t i;
    for (i = 0u; i < n; ++i) dest[i] = src[i];
    return dest;
}

wchar_t *wmemset(wchar_t *s, wchar_t c, size_t n)
{
    size_t i;
    for (i = 0u; i < n; ++i) s[i] = c;
    return s;
}

wchar_t *wmemmove(wchar_t *dest, const wchar_t *src, size_t n)
{
    size_t i;
    if (dest < src) for (i = 0u; i < n; ++i) dest[i] = src[i];
    else for (i = n; i > 0u; --i) dest[i - 1u] = src[i - 1u];
    return dest;
}

int wmemcmp(const wchar_t *s1, const wchar_t *s2, size_t n)
{
    size_t i;
    for (i = 0u; i < n; ++i) if (s1[i] != s2[i]) return s1[i] < s2[i] ? -1 : 1;
    return 0;
}

wchar_t *wmemchr(const wchar_t *s, wchar_t c, size_t n)
{
    size_t i;
    for (i = 0u; i < n; ++i) if (s[i] == c) return (wchar_t *)&s[i];
    return NULL;
}

wchar_t *wcsncpy(wchar_t *dest, const wchar_t *src, size_t n)
{
    size_t i = 0u;
    for (; i < n && src[i] != 0; ++i) dest[i] = src[i];
    for (; i < n; ++i) dest[i] = 0;
    return dest;
}

wchar_t *wcscat(wchar_t *dest, const wchar_t *src)
{
    wcscpy(dest + wcslen(dest), src);
    return dest;
}

wchar_t *wcsncat(wchar_t *dest, const wchar_t *src, size_t n)
{
    wchar_t *d = dest + wcslen(dest);
    size_t i;
    for (i = 0u; i < n && src[i] != 0; ++i) d[i] = src[i];
    d[i] = 0;
    return dest;
}

wchar_t *wcschr(const wchar_t *s, wchar_t c)
{
    for (;; ++s) {
        if (*s == c) return (wchar_t *)s;
        if (*s == 0) return NULL;
    }
}

wchar_t *wcsrchr(const wchar_t *s, wchar_t c)
{
    const wchar_t *last = NULL;
    for (;; ++s) {
        if (*s == c) last = s;
        if (*s == 0) return (wchar_t *)last;
    }
}

size_t wcsspn(const wchar_t *s, const wchar_t *accept)
{
    size_t n = 0u;
    while (s[n] != 0 && wcschr(accept, s[n]) != NULL) n++;
    return n;
}

size_t wcscspn(const wchar_t *s, const wchar_t *reject)
{
    size_t n = 0u;
    while (s[n] != 0 && wcschr(reject, s[n]) == NULL) n++;
    return n;
}

wchar_t *wcspbrk(const wchar_t *s, const wchar_t *accept)
{
    s += wcscspn(s, accept);
    return *s != 0 ? (wchar_t *)s : NULL;
}

wchar_t *wcsstr(const wchar_t *hay, const wchar_t *needle)
{
    size_t nl = wcslen(needle);
    if (nl == 0u) return (wchar_t *)hay;
    for (; *hay != 0; ++hay) {
        if (wcsncmp(hay, needle, nl) == 0) return (wchar_t *)hay;
    }
    return NULL;
}

long wcstol(const wchar_t *s, wchar_t **end, int base)
{
    char buf[64];
    char *e = NULL;
    size_t i = 0u;
    long v;
    while (i < sizeof(buf) - 1u && s[i] != 0 && s[i] < 0x80) { buf[i] = (char)s[i]; i++; }
    buf[i] = '\0';
    v = strtol(buf, &e, base);
    if (end != NULL) *end = (wchar_t *)(s + (e - buf));
    return v;
}

double wcstod(const wchar_t *s, wchar_t **end)
{
    char buf[512];
    char *e = NULL;
    size_t i = 0u;
    double v;
    while (i < sizeof(buf) - 1u && s[i] != 0 && s[i] < 0x80) { buf[i] = (char)s[i]; i++; }
    buf[i] = '\0';
    v = strtod(buf, &e);
    if (end != NULL) *end = (wchar_t *)(s + (e - buf));
    return v;
}

wint_t btowc(int c) { return (c >= 0 && c < 0x80) ? (wint_t)c : WEOF; }
int wctob(wint_t c) { return (c >= 0 && c < 0x80) ? (int)c : -1; }
int mbsinit(const mbstate_t *ps) { return ps == NULL || ps->__state == 0u; }

int iswdigit(wint_t wc) { return wc >= '0' && wc <= '9'; }
int iswlower(wint_t wc) { return wc >= 'a' && wc <= 'z'; }
int iswupper(wint_t wc) { return wc >= 'A' && wc <= 'Z'; }
int iswalpha(wint_t wc) { return iswlower(wc) || iswupper(wc); }
int iswalnum(wint_t wc) { return iswalpha(wc) || iswdigit(wc); }
int iswblank(wint_t wc) { return wc == ' ' || wc == '\t'; }
int iswcntrl(wint_t wc) { return (wc >= 0 && wc < 0x20) || wc == 0x7f; }
int iswprint(wint_t wc) { return wc >= 0x20 && wc != 0x7f; }
int iswgraph(wint_t wc) { return wc > 0x20 && wc != 0x7f; }
int iswpunct(wint_t wc) { return iswgraph(wc) && !iswalnum(wc); }
int iswspace(wint_t wc) { return wc == ' ' || wc == '\t' || wc == '\n' || wc == '\r' || wc == '\f' || wc == '\v'; }
int iswxdigit(wint_t wc) { return iswdigit(wc) || (wc >= 'a' && wc <= 'f') || (wc >= 'A' && wc <= 'F'); }
wint_t towlower(wint_t wc) { return iswupper(wc) ? (wc - 'A' + 'a') : wc; }
wint_t towupper(wint_t wc) { return iswlower(wc) ? (wc - 'a' + 'A') : wc; }

wctype_t wctype(const char *property)
{
    if (strcmp(property, "alnum") == 0) return 1u;
    if (strcmp(property, "alpha") == 0) return 2u;
    if (strcmp(property, "digit") == 0) return 3u;
    if (strcmp(property, "space") == 0) return 4u;
    return 0u;
}

int iswctype(wint_t wc, wctype_t desc)
{
    if (desc == 1u) return iswalnum(wc);
    if (desc == 2u) return iswalpha(wc);
    if (desc == 3u) return iswdigit(wc);
    if (desc == 4u) return iswspace(wc);
    return 0;
}

wctrans_t wctrans(const char *property)
{
    if (strcmp(property, "tolower") == 0) return 1u;
    if (strcmp(property, "toupper") == 0) return 2u;
    return 0u;
}

wint_t towctrans(wint_t wc, wctrans_t desc)
{
    if (desc == 1u) return towlower(wc);
    if (desc == 2u) return towupper(wc);
    return wc;
}
