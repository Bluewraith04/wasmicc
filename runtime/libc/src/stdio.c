#include <stdio.h>
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef __WASMICC__
#include <wasmicc.h>
WASMICC_IMPORT("env", "wasmicc_write_fd")
#else
__attribute__((import_module("env"), import_name("wasmicc_write_fd")))
#endif
int32_t wasmicc_write_fd(int32_t fd, const uint8_t *buf, uint32_t len);

/* Reads up to len bytes of stdin from the host; returns the count, 0 at end of input. */
#ifdef __WASMICC__
WASMICC_IMPORT("env", "wasmicc_read_fd")
#else
__attribute__((import_module("env"), import_name("wasmicc_read_fd")))
#endif
int32_t wasmicc_read_fd(int32_t fd, uint8_t *buf, uint32_t len);

#define MAX_VFILES 16

typedef struct wasmicc_vfile {
    char name[64];
    uint8_t *data;
    size_t size;
    size_t cap;
    int used;
} wasmicc_vfile;

struct _WASMICC_FILE {
    int fd;        /* 0=stdin, 1=stdout, 2=stderr, >=3=vfile */
    int vfile_idx; /* -1 for std streams */
    int is_open;
    int can_read;
    int can_write;
    int append;
    int eof;
    int err;
    int unget_ch;
    size_t pos;
    uint8_t buf[256];
    size_t buf_len;
    int line_buffered;
    int unbuffered;
};

static wasmicc_vfile g_vfiles[MAX_VFILES];

static FILE g_stdin_file  = { 0, -1, 1, 1, 0, 0, 0, 0, -1, 0u, {0}, 0u, 0, 1 };
static FILE g_stdout_file = { 1, -1, 1, 0, 1, 0, 0, 0, -1, 0u, {0}, 0u, 1, 0 };
static FILE g_stderr_file = { 2, -1, 1, 0, 1, 0, 0, 0, -1, 0u, {0}, 0u, 0, 1 };
static FILE g_file_pool[FOPEN_MAX];

FILE *__wasmicc_stdin(void) { return &g_stdin_file; }
FILE *__wasmicc_stdout(void) { return &g_stdout_file; }
FILE *__wasmicc_stderr(void) { return &g_stderr_file; }

static int find_vfile(const char *name)
{
    int i;
    for (i = 0; i < MAX_VFILES; ++i) {
        if (g_vfiles[i].used && strcmp(g_vfiles[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static int alloc_vfile(const char *name)
{
    int i;
    for (i = 0; i < MAX_VFILES; ++i) {
        if (!g_vfiles[i].used) {
            size_t len = strlen(name);
            if (len >= sizeof(g_vfiles[i].name)) len = sizeof(g_vfiles[i].name) - 1u;
            memcpy(g_vfiles[i].name, name, len);
            g_vfiles[i].name[len] = '\0';
            g_vfiles[i].data = NULL;
            g_vfiles[i].size = 0u;
            g_vfiles[i].cap = 0u;
            g_vfiles[i].used = 1;
            return i;
        }
    }
    return -1;
}

int fflush(FILE *stream)
{
    if (stream == NULL) {
        fflush(stdout);
        fflush(stderr);
        return 0;
    }
    if (stream->vfile_idx < 0 && stream->can_write && stream->buf_len > 0u) {
        wasmicc_write_fd(stream->fd, stream->buf, (uint32_t)stream->buf_len);
        stream->buf_len = 0u;
    }
    return 0;
}

void fflush_all_streams(void)
{
    fflush(NULL);
}

FILE *fopen(const char *filename, const char *mode)
{
    int r = 0, w = 0, a = 0, plus = 0, trunc_file = 0;
    int vf;
    int i;
    FILE *fp = NULL;

    if (filename == NULL || mode == NULL) {
        errno = EINVAL;
        return NULL;
    }
    if (strchr(mode, '+') != NULL) plus = 1;
    if (mode[0] == 'r') {
        r = 1;
        if (plus) w = 1;
    } else if (mode[0] == 'w') {
        w = 1;
        trunc_file = 1;
        if (plus) r = 1;
    } else if (mode[0] == 'a') {
        w = 1;
        a = 1;
        if (plus) r = 1;
    } else {
        errno = EINVAL;
        return NULL;
    }

    vf = find_vfile(filename);
    if (vf < 0) {
        if (!w) {
            errno = ENOENT;
            return NULL;
        }
        vf = alloc_vfile(filename);
        if (vf < 0) {
            errno = ENOMEM;
            return NULL;
        }
    } else if (trunc_file) {
        g_vfiles[vf].size = 0u;
    }

    for (i = 0; i < FOPEN_MAX; ++i) {
        if (!g_file_pool[i].is_open) {
            fp = &g_file_pool[i];
            break;
        }
    }
    if (fp == NULL) {
        errno = ENOMEM;
        return NULL;
    }
    memset(fp, 0, sizeof(*fp));
    fp->fd = 3 + i;
    fp->vfile_idx = vf;
    fp->is_open = 1;
    fp->can_read = r;
    fp->can_write = w;
    fp->append = a;
    fp->unget_ch = -1;
    fp->pos = a ? g_vfiles[vf].size : 0u;
    return fp;
}

FILE *freopen(const char *filename, const char *mode, FILE *stream)
{
    if (stream != NULL && stream->vfile_idx >= 0) {
        fclose(stream);
    }
    return fopen(filename, mode);
}

int fclose(FILE *stream)
{
    if (stream == NULL) return EOF;
    fflush(stream);
    if (stream->vfile_idx >= 0) {
        stream->is_open = 0;
    }
    return 0;
}

void setbuf(FILE *stream, char *buf)
{
    (void)buf;
    if (stream != NULL && buf == NULL) {
        stream->unbuffered = 1;
    }
}

int setvbuf(FILE *stream, char *buf, int mode, size_t size)
{
    (void)buf;
    (void)size;
    if (stream == NULL) return -1;
    (void)mode;
    return 0;
}

size_t fread(void *ptr, size_t size, size_t nmemb, FILE *stream)
{
    size_t total;
    size_t avail;
    size_t got = 0u;
    uint8_t *dst = (uint8_t *)ptr;
    wasmicc_vfile *vf;

    if (stream == NULL || !stream->can_read || size == 0u || nmemb == 0u) return 0u;
    total = size * nmemb;
    if (stream->vfile_idx < 0) {
        /* stdin: buf holds bytes from the host, pos is the read offset into it. */
        if (stream->eof) return 0u;
        if (stream->unget_ch >= 0) {
            dst[got++] = (uint8_t)stream->unget_ch;
            stream->unget_ch = -1;
        }
        while (got < total) {
            int32_t n;
            if (stream->pos < stream->buf_len) {
                avail = stream->buf_len - stream->pos;
                if (avail > total - got) avail = total - got;
                memcpy(dst + got, stream->buf + stream->pos, avail);
                stream->pos += avail;
                got += avail;
                continue;
            }
            fflush(stdout); /* show any prompt before waiting for input */
            n = wasmicc_read_fd(stream->fd, stream->buf, (uint32_t)sizeof(stream->buf));
            if (n <= 0) {
                stream->eof = 1;
                break;
            }
            stream->buf_len = (size_t)n;
            stream->pos = 0u;
        }
        return got / size;
    }
    vf = &g_vfiles[stream->vfile_idx];
    if (stream->unget_ch >= 0 && total > 0u) {
        dst[got++] = (uint8_t)stream->unget_ch;
        stream->unget_ch = -1;
    }
    if (stream->pos < vf->size) {
        avail = vf->size - stream->pos;
        if (avail > total - got) avail = total - got;
        memcpy(dst + got, vf->data + stream->pos, avail);
        stream->pos += avail;
        got += avail;
    }
    if (got < total) stream->eof = 1;
    return got / size;
}

size_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *stream)
{
    size_t total;
    const uint8_t *src = (const uint8_t *)ptr;
    size_t i;

    if (stream == NULL || !stream->can_write || size == 0u || nmemb == 0u) return 0u;
    total = size * nmemb;

    if (stream->vfile_idx < 0) {
        if (stream->unbuffered) {
            wasmicc_write_fd(stream->fd, src, (uint32_t)total);
            return nmemb;
        }
        for (i = 0u; i < total; ++i) {
            stream->buf[stream->buf_len++] = src[i];
            if (stream->buf_len == sizeof(stream->buf) ||
                (stream->line_buffered && src[i] == '\n')) {
                fflush(stream);
            }
        }
        return nmemb;
    }

    {
        wasmicc_vfile *vf = &g_vfiles[stream->vfile_idx];
        size_t end_pos;
        if (stream->append) stream->pos = vf->size;
        end_pos = stream->pos + total;
        if (end_pos > vf->cap) {
            size_t nc = vf->cap == 0u ? 256u : vf->cap * 2u;
            uint8_t *nd;
            while (nc < end_pos) nc *= 2u;
            nd = (uint8_t *)realloc(vf->data, nc);
            if (nd == NULL) {
                stream->err = 1;
                return 0u;
            }
            vf->data = nd;
            vf->cap = nc;
        }
        memcpy(vf->data + stream->pos, src, total);
        stream->pos = end_pos;
        if (end_pos > vf->size) vf->size = end_pos;
        return nmemb;
    }
}

int fseek(FILE *stream, long offset, int whence)
{
    long target;
    wasmicc_vfile *vf;
    if (stream == NULL || stream->vfile_idx < 0) return -1;
    vf = &g_vfiles[stream->vfile_idx];
    if (whence == SEEK_SET) target = offset;
    else if (whence == SEEK_CUR) target = (long)stream->pos + offset;
    else if (whence == SEEK_END) target = (long)vf->size + offset;
    else return -1;
    if (target < 0L) return -1;
    stream->pos = (size_t)target;
    stream->eof = 0;
    stream->unget_ch = -1;
    return 0;
}

long ftell(FILE *stream)
{
    if (stream == NULL || stream->vfile_idx < 0) return -1L;
    return (long)stream->pos;
}

void rewind(FILE *stream)
{
    if (stream != NULL) {
        fseek(stream, 0L, SEEK_SET);
        stream->err = 0;
    }
}

int fgetpos(FILE *stream, fpos_t *pos)
{
    long p = ftell(stream);
    if (p < 0L || pos == NULL) return -1;
    *pos = (fpos_t)p;
    return 0;
}

int fsetpos(FILE *stream, const fpos_t *pos)
{
    if (pos == NULL) return -1;
    return fseek(stream, (long)*pos, SEEK_SET);
}

int feof(FILE *stream) { return stream != NULL ? stream->eof : 0; }
int ferror(FILE *stream) { return stream != NULL ? stream->err : 0; }
void clearerr(FILE *stream) { if (stream != NULL) { stream->eof = 0; stream->err = 0; } }

int fgetc(FILE *stream)
{
    uint8_t c = 0u;
    if (fread(&c, 1u, 1u, stream) != 1u) return EOF;
    return (int)c;
}
int getc(FILE *stream) { return fgetc(stream); }
int getchar(void) { return fgetc(stdin); }

int ungetc(int c, FILE *stream)
{
    if (c == EOF || stream == NULL || stream->unget_ch >= 0) return EOF;
    stream->unget_ch = (unsigned char)c;
    stream->eof = 0;
    return (unsigned char)c;
}

char *fgets(char *s, int n, FILE *stream)
{
    int i = 0;
    if (s == NULL || n <= 0 || stream == NULL) return NULL;
    while (i < n - 1) {
        int c = fgetc(stream);
        if (c == EOF) {
            if (i == 0) return NULL;
            break;
        }
        s[i++] = (char)c;
        if (c == '\n') break;
    }
    s[i] = '\0';
    return s;
}

int fputc(int c, FILE *stream)
{
    uint8_t uc = (uint8_t)c;
    if (fwrite(&uc, 1u, 1u, stream) != 1u) return EOF;
    return (unsigned char)c;
}
int putc(int c, FILE *stream) { return fputc(c, stream); }
int putchar(int c) { return fputc(c, stdout); }

int fputs(const char *s, FILE *stream)
{
    size_t len = strlen(s);
    if (fwrite(s, 1u, len, stream) != len) return EOF;
    return 0;
}

int puts(const char *s)
{
    if (fputs(s, stdout) == EOF) return EOF;
    if (fputc('\n', stdout) == EOF) return EOF;
    return 0;
}

int remove(const char *filename)
{
    int vf = find_vfile(filename);
    if (vf < 0) return -1;
    free(g_vfiles[vf].data);
    g_vfiles[vf].data = NULL;
    g_vfiles[vf].size = 0u;
    g_vfiles[vf].cap = 0u;
    g_vfiles[vf].used = 0;
    return 0;
}

int rename(const char *oldname, const char *newname)
{
    int vf = find_vfile(oldname);
    size_t len;
    if (vf < 0 || newname == NULL) return -1;
    len = strlen(newname);
    if (len >= sizeof(g_vfiles[vf].name)) len = sizeof(g_vfiles[vf].name) - 1u;
    memcpy(g_vfiles[vf].name, newname, len);
    g_vfiles[vf].name[len] = '\0';
    return 0;
}

void perror(const char *s)
{
    if (s != NULL && *s != '\0') {
        fputs(s, stderr);
        fputs(": ", stderr);
    }
    fputs(strerror(errno), stderr);
    fputc('\n', stderr);
}

/* ---------- Formatting (vsnprintf) ---------- */

typedef struct fmt_out {
    char *buf;
    size_t cap;
    size_t pos;
} fmt_out;

static void fmt_ch(fmt_out *o, char c)
{
    if (o->buf != NULL && o->pos + 1u < o->cap) {
        o->buf[o->pos] = c;
    }
    o->pos++;
}

static void fmt_rep(fmt_out *o, char c, int n)
{
    int i;
    for (i = 0; i < n; ++i) fmt_ch(o, c);
}

static void fmt_str_n(fmt_out *o, const char *s, int len)
{
    int i;
    for (i = 0; i < len; ++i) fmt_ch(o, s[i]);
}

static int fmt_uint(char *tmp, unsigned long long v, unsigned int base, int upper)
{
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    int n = 0;
    if (v == 0ULL) {
        tmp[n++] = '0';
        return n;
    }
    while (v > 0ULL) {
        tmp[n++] = digits[v % base];
        v /= base;
    }
    return n;
}

/* ---------- Exact floating-point formatting ---------- */

#define FP_LIMBS 100     /* base-1e9 limbs: 5^1074 * 2^53 has < 800 digits */
#define FP_DIGITS 900
#define FP_MAX_PREC 1000
#define FP_BODY (FP_DIGITS + FP_MAX_PREC + 32)

typedef struct fp_spec {
    char spec;
    int prec, width, left, plus, space, alt, zero;
} fp_spec;

/** Multiply a base-1e9 bignum by f (f < 2^32). */
static void fp_mul_small(uint32_t *l, int *cnt, uint32_t f)
{
    uint64_t carry = 0u;
    int i;
    for (i = 0; i < *cnt; ++i) {
        uint64_t t = (uint64_t)l[i] * f + carry;
        l[i] = (uint32_t)(t % 1000000000u);
        carry = t / 1000000000u;
    }
    while (carry != 0u && *cnt < FP_LIMBS) {
        l[(*cnt)++] = (uint32_t)(carry % 1000000000u);
        carry /= 1000000000u;
    }
}

/** Exact decimal digits of |v| (finite, nonzero): value = 0.DIGITS x 10^dexp. Returns digit count. */
static int fp_exact_digits(double v, char *dig, int *dexp)
{
    uint64_t bits, m;
    int e, cnt = 0, n = 0, i, scale;
    uint32_t l[FP_LIMBS];
    memcpy(&bits, &v, 8u);
    m = bits & 0xfffffffffffffULL;
    e = (int)((bits >> 52) & 0x7ffu);
    if (e == 0) e = -1074;
    else { m |= 1ULL << 52; e -= 1075; }
    while ((m & 1u) == 0u) { m >>= 1; e++; }
    l[cnt++] = (uint32_t)(m % 1000000000u);
    m /= 1000000000u;
    while (m != 0u) { l[cnt++] = (uint32_t)(m % 1000000000u); m /= 1000000000u; }
    scale = 0;
    if (e >= 0) {
        while (e >= 29) { fp_mul_small(l, &cnt, 1u << 29); e -= 29; }
        if (e > 0) fp_mul_small(l, &cnt, 1u << e);
    } else {
        scale = -e; /* m * 2^e = m * 5^-e / 10^-e */
        while (e <= -13) { fp_mul_small(l, &cnt, 1220703125u); e += 13; }
        while (e < 0) { fp_mul_small(l, &cnt, 5u); e++; }
    }
    for (i = cnt - 1; i >= 0; --i) {
        char tmp[9];
        int k, w = 0;
        uint32_t x = l[i];
        for (k = 8; k >= 0; --k) { tmp[k] = (char)('0' + x % 10u); x /= 10u; }
        if (i == cnt - 1) while (w < 8 && tmp[w] == '0') w++;
        for (k = w; k < 9; ++k) dig[n++] = tmp[k];
    }
    *dexp = n - scale;
    while (n > 1 && dig[n - 1] == '0') n--;
    return n;
}

/** Round digits to keep significant digits (half to even); may bump dexp. Returns new count. */
static int fp_round(char *dig, int n, int keep, int *dexp)
{
    int up, i;
    if (keep >= n) return n;
    if (keep < 0) return 0;
    if (dig[keep] > '5') up = 1;
    else if (dig[keep] < '5') up = 0;
    else {
        up = 0;
        for (i = keep + 1; i < n; ++i) if (dig[i] != '0') { up = 1; break; }
        if (!up) up = keep > 0 ? ((dig[keep - 1] - '0') & 1) : 0;
    }
    if (!up) {
        while (keep > 0 && dig[keep - 1] == '0') keep--;
        return keep;
    }
    for (i = keep - 1; i >= 0; --i) {
        if (dig[i] < '9') { dig[i]++; return i + 1; }
    }
    dig[0] = '1';
    (*dexp)++;
    return 1;
}

static char fp_digit_at(const char *dig, int n, int pos)
{
    return (pos >= 0 && pos < n) ? dig[pos] : '0';
}

/** Write %f body: digits are 0.DIG x 10^dexp. */
static int fp_put_fixed(char *out, const char *dig, int n, int dexp, int prec, int alt)
{
    int len = 0, i;
    if (dexp <= 0) out[len++] = '0';
    for (i = 0; i < dexp; ++i) out[len++] = fp_digit_at(dig, n, i);
    if (prec > 0 || alt) out[len++] = '.';
    for (i = 0; i < prec; ++i) out[len++] = fp_digit_at(dig, n, dexp + i);
    return len;
}

/** Write %e body for digits with exponent x. */
static int fp_put_exp(char *out, const char *dig, int n, int x, int prec, int alt, int upper)
{
    int len = 0, i, ax = x < 0 ? -x : x;
    char et[8];
    int el = 0;
    out[len++] = fp_digit_at(dig, n, 0);
    if (prec > 0 || alt) out[len++] = '.';
    for (i = 1; i <= prec; ++i) out[len++] = fp_digit_at(dig, n, i);
    out[len++] = upper ? 'E' : 'e';
    out[len++] = x < 0 ? '-' : '+';
    do { et[el++] = (char)('0' + ax % 10); ax /= 10; } while (ax != 0);
    if (el < 2) et[el++] = '0';
    while (el > 0) out[len++] = et[--el];
    return len;
}

/** Write %a body for |v|. */
static int fp_put_hex(char *out, double v, int prec, int alt, int upper)
{
    const char *hx = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    uint64_t bits, m;
    int e, len = 0, nd = 13, i;
    char et[8];
    int el = 0, ax;
    memcpy(&bits, &v, 8u);
    m = bits & 0xfffffffffffffULL;
    e = (int)((bits >> 52) & 0x7ffu);
    out[len++] = '0';
    out[len++] = upper ? 'X' : 'x';
    if (e == 0 && m == 0u) { e = 0; out[len++] = '0'; }
    else {
        int lead = e == 0 ? 0 : 1;
        e = e == 0 ? -1022 : e - 1023;
        if (prec >= 0 && prec < 13) {
            int drop = (13 - prec) * 4;
            uint64_t full = ((uint64_t)lead << 52) | m;
            uint64_t rem = full & ((1ULL << drop) - 1u);
            uint64_t half = 1ULL << (drop - 1);
            full >>= drop;
            if (rem > half || (rem == half && (full & 1u))) full++;
            full <<= drop;
            lead = (int)(full >> 52);
            m = full & 0xfffffffffffffULL;
            nd = prec;
        }
        out[len++] = hx[lead];
        if (prec < 0) while (nd > 0 && ((m >> ((13 - nd) * 4)) & 0xfu) == 0u) nd--;
        if (nd > 0 || alt) out[len++] = '.';
        for (i = 0; i < nd; ++i) out[len++] = hx[(m >> ((12 - i) * 4)) & 0xfu];
        for (; prec > 13 && i < prec; ++i) out[len++] = '0';
    }
    out[len++] = upper ? 'P' : 'p';
    out[len++] = e < 0 ? '-' : '+';
    ax = e < 0 ? -e : e;
    do { et[el++] = (char)('0' + ax % 10); ax /= 10; } while (ax != 0);
    while (el > 0) out[len++] = et[--el];
    return len;
}

/** Format one double for %f %e %g %a (and upper-case forms). */
static void fmt_double(fmt_out *o, double v, const fp_spec *fs)
{
    static char body[FP_BODY];
    static char dig[FP_DIGITS];
    uint64_t bits;
    int neg, len = 0, upper = (fs->spec >= 'A' && fs->spec <= 'Z');
    char lower = (char)(upper ? fs->spec + 32 : fs->spec);
    int prec = fs->prec > FP_MAX_PREC ? FP_MAX_PREC : fs->prec;
    int is_num = 1, spad, total;
    char sign_ch;
    memcpy(&bits, &v, 8u);
    neg = (int)(bits >> 63);
    sign_ch = neg ? '-' : (fs->plus ? '+' : (fs->space ? ' ' : 0));
    if (((bits >> 52) & 0x7ffu) == 0x7ffu) {
        const char *t = (bits & 0xfffffffffffffULL) ? (upper ? "NAN" : "nan") : (upper ? "INF" : "inf");
        memcpy(body, t, 3u);
        len = 3;
        is_num = 0;
    } else {
        double av = neg ? -v : v;
        int n = 0, dexp = 0;
        if (av != 0.0) n = fp_exact_digits(av, dig, &dexp);
        if (lower == 'a') {
            len = fp_put_hex(body, av, prec, fs->alt, upper);
        } else if (lower == 'f') {
            if (prec < 0) prec = 6;
            n = fp_round(dig, n, dexp + prec, &dexp);
            len = fp_put_fixed(body, dig, n, dexp, prec, fs->alt);
        } else if (lower == 'e') {
            if (prec < 0) prec = 6;
            if (n == 0) dexp = 1;
            n = fp_round(dig, n, prec + 1, &dexp);
            len = fp_put_exp(body, dig, n, dexp - 1, prec, fs->alt, upper);
        } else {
            int p = prec < 0 ? 6 : (prec == 0 ? 1 : prec);
            int x;
            if (n == 0) dexp = 1;
            n = fp_round(dig, n, p, &dexp);
            x = dexp - 1;
            if (x < p && x >= -4) len = fp_put_fixed(body, dig, n, dexp, p - 1 - x, fs->alt);
            else len = fp_put_exp(body, dig, n, x, p - 1, fs->alt, upper);
            if (!fs->alt) {
                int epos = len, k;
                for (k = 0; k < len; ++k) if (body[k] == 'e' || body[k] == 'E') { epos = k; break; }
                for (k = 0; k < epos; ++k) if (body[k] == '.') break;
                if (k < epos) {
                    int cut = epos;
                    while (cut > k + 1 && body[cut - 1] == '0') cut--;
                    if (cut == k + 1) cut = k;
                    memmove(body + cut, body + epos, (size_t)(len - epos));
                    len -= epos - cut;
                }
            }
        }
    }
    total = len + (sign_ch != 0 ? 1 : 0);
    spad = fs->width > total ? fs->width - total : 0;
    if (!fs->left && !(fs->zero && is_num)) fmt_rep(o, ' ', spad);
    if (sign_ch != 0) fmt_ch(o, sign_ch);
    if (lower == 'a' && is_num && !fs->left && fs->zero) {
        fmt_str_n(o, body, 2);
        fmt_rep(o, '0', spad);
        fmt_str_n(o, body + 2, len - 2);
    } else {
        if (!fs->left && fs->zero && is_num) fmt_rep(o, '0', spad);
        fmt_str_n(o, body, len);
    }
    if (fs->left) fmt_rep(o, ' ', spad);
}

static int vsnprintf_core(char *s, size_t n, const char *format, va_list ap, int allow_fp)
{
    fmt_out o;
    const char *p = format;

    o.buf = s;
    o.cap = n;
    o.pos = 0u;

    while (*p != '\0') {
        int left = 0, plus = 0, space = 0, alt = 0, zero = 0;
        int width = 0, prec = -1;
        int len_mod = 0; /* 0=none, -1=h, -2=hh, 1=l, 2=ll/j, 3=z */
        char spec;

        if (*p != '%') {
            fmt_ch(&o, *p++);
            continue;
        }
        p++;
        if (*p == '%') {
            fmt_ch(&o, *p++);
            continue;
        }
        for (;;) {
            if (*p == '-') left = 1;
            else if (*p == '+') plus = 1;
            else if (*p == ' ') space = 1;
            else if (*p == '#') alt = 1;
            else if (*p == '0') zero = 1;
            else break;
            p++;
        }
        if (*p == '*') {
            width = va_arg(ap, int);
            if (width < 0) { left = 1; width = -width; }
            p++;
        } else {
            while (*p >= '0' && *p <= '9') {
                width = width * 10 + (*p - '0');
                p++;
            }
        }
        if (*p == '.') {
            p++;
            prec = 0;
            if (*p == '*') {
                prec = va_arg(ap, int);
                if (prec < 0) prec = -1;
                p++;
            } else {
                while (*p >= '0' && *p <= '9') {
                    prec = prec * 10 + (*p - '0');
                    p++;
                }
            }
        }
        if (*p == 'h') {
            p++;
            len_mod = (*p == 'h') ? (p++, -2) : -1;
        } else if (*p == 'l') {
            p++;
            len_mod = (*p == 'l') ? (p++, 2) : 1;
        } else if (*p == 'z' || *p == 't') {
            p++;
            len_mod = 3;
        } else if (*p == 'j') {
            p++;
            len_mod = 2;
        } else if (*p == 'L') {
            p++;
        }

        spec = *p++;
        if (spec == '\0') break;

        if (spec == 'c') {
            char ch = (char)va_arg(ap, int);
            int pad = width > 1 ? width - 1 : 0;
            if (!left) fmt_rep(&o, ' ', pad);
            fmt_ch(&o, ch);
            if (left) fmt_rep(&o, ' ', pad);
        } else if (spec == 's') {
            const char *str = va_arg(ap, const char *);
            int slen;
            int pad;
            if (str == NULL) str = "(null)";
            slen = (int)strlen(str);
            if (prec >= 0 && prec < slen) slen = prec;
            pad = width > slen ? width - slen : 0;
            if (!left) fmt_rep(&o, ' ', pad);
            fmt_str_n(&o, str, slen);
            if (left) fmt_rep(&o, ' ', pad);
        } else if (spec == 'd' || spec == 'i') {
            long long sv;
            unsigned long long uv;
            int neg = 0;
            char tmp[32];
            int dlen;
            char sign_ch = 0;
            int total_len, zpad, spad;

            if (len_mod == 2) sv = va_arg(ap, long long);
            else if (len_mod == 1) sv = va_arg(ap, long);
            else if (len_mod == 3) sv = (long long)(long)va_arg(ap, size_t); /* %zd, %td: signed */
            else sv = (long long)va_arg(ap, int);

            if (len_mod == -1) sv = (short)sv;
            else if (len_mod == -2) sv = (signed char)sv;

            if (sv < 0) {
                neg = 1;
                uv = 0ULL - (unsigned long long)sv;
            } else {
                uv = (unsigned long long)sv;
            }
            if (neg) sign_ch = '-';
            else if (plus) sign_ch = '+';
            else if (space) sign_ch = ' ';

            dlen = (uv == 0ULL && prec == 0) ? 0 : fmt_uint(tmp, uv, 10u, 0);
            zpad = (prec > dlen) ? (prec - dlen) : 0;
            total_len = (sign_ch != 0 ? 1 : 0) + zpad + dlen;
            spad = (width > total_len) ? (width - total_len) : 0;

            if (!left && (!zero || prec >= 0)) fmt_rep(&o, ' ', spad);
            if (sign_ch != 0) fmt_ch(&o, sign_ch);
            if (!left && zero && prec < 0) fmt_rep(&o, '0', spad);
            fmt_rep(&o, '0', zpad);
            while (dlen > 0) fmt_ch(&o, tmp[--dlen]);
            if (left) fmt_rep(&o, ' ', spad);
        } else if (spec == 'u' || spec == 'x' || spec == 'X' || spec == 'o' || spec == 'p') {
            unsigned long long uv;
            unsigned int base = (spec == 'x' || spec == 'X' || spec == 'p') ? 16u : (spec == 'o' ? 8u : 10u);
            char tmp[32];
            int dlen;
            const char *pfx = "";
            int pfx_len = 0;
            int zpad, total_len, spad;

            if (spec == 'p') {
                uv = (unsigned long long)(uintptr_t)va_arg(ap, void *);
                pfx = "0x";
                pfx_len = 2;
            } else {
                if (len_mod == 2) uv = va_arg(ap, unsigned long long);
                else if (len_mod == 1) uv = va_arg(ap, unsigned long);
                else if (len_mod == 3) uv = (unsigned long long)va_arg(ap, size_t);
                else uv = (unsigned long long)va_arg(ap, unsigned int);

                if (len_mod == -1) uv = (unsigned short)uv;
                else if (len_mod == -2) uv = (unsigned char)uv;

                if (alt && uv != 0ULL) {
                    if (spec == 'x') { pfx = "0x"; pfx_len = 2; }
                    else if (spec == 'X') { pfx = "0X"; pfx_len = 2; }
                    else if (spec == 'o') { pfx = "0"; pfx_len = 1; }
                }
            }

            dlen = (uv == 0ULL && prec == 0) ? 0 : fmt_uint(tmp, uv, base, spec == 'X');
            zpad = (prec > dlen) ? (prec - dlen) : 0;
            total_len = pfx_len + zpad + dlen;
            spad = (width > total_len) ? (width - total_len) : 0;

            if (!left && (!zero || prec >= 0)) fmt_rep(&o, ' ', spad);
            fmt_str_n(&o, pfx, pfx_len);
            if (!left && zero && prec < 0) fmt_rep(&o, '0', spad);
            fmt_rep(&o, '0', zpad);
            while (dlen > 0) fmt_ch(&o, tmp[--dlen]);
            if (left) fmt_rep(&o, ' ', spad);
        } else if (allow_fp && (spec == 'f' || spec == 'F' || spec == 'e' || spec == 'E' ||
                                spec == 'g' || spec == 'G' || spec == 'a' || spec == 'A')) {
            fp_spec fs;
            fs.spec = spec; fs.prec = prec; fs.width = width; fs.left = left;
            fs.plus = plus; fs.space = space; fs.alt = alt; fs.zero = zero;
            fmt_double(&o, va_arg(ap, double), &fs);
        } else if (spec == 'n') {
            int *np = va_arg(ap, int *);
            if (np != NULL) *np = (int)o.pos;
        } else {
            fmt_ch(&o, spec);
        }
    }

    if (s != NULL && n > 0u) {
        size_t term = o.pos < n ? o.pos : n - 1u;
        s[term] = '\0';
    }
    return (int)o.pos;
}

int vsnprintf(char *s, size_t n, const char *format, va_list ap)
{
    return vsnprintf_core(s, n, format, ap, 1);
}

int __wasmicc_vsnprintf_nofp(char *s, size_t n, const char *format, va_list ap)
{
    return vsnprintf_core(s, n, format, ap, 0);
}

int vsprintf(char *s, const char *format, va_list ap)
{
    return vsnprintf(s, 0x7fffffffu, format, ap);
}

int snprintf(char *s, size_t n, const char *format, ...)
{
    va_list ap;
    int r;
    va_start(ap, format);
    r = vsnprintf(s, n, format, ap);
    va_end(ap);
    return r;
}

int sprintf(char *s, const char *format, ...)
{
    va_list ap;
    int r;
    va_start(ap, format);
    r = vsprintf(s, format, ap);
    va_end(ap);
    return r;
}

int vfprintf(FILE *stream, const char *format, va_list ap)
{
    char buf[1024];
    va_list ap2;
    int len;
    va_copy(ap2, ap);
    len = vsnprintf(buf, sizeof(buf), format, ap);
    if (len >= 0 && (size_t)len < sizeof(buf)) {
        fwrite(buf, 1u, (size_t)len, stream);
    } else if (len > 0) {
        char *big = (char *)malloc((size_t)len + 1u);
        if (big != NULL) {
            vsnprintf(big, (size_t)len + 1u, format, ap2);
            fwrite(big, 1u, (size_t)len, stream);
            free(big);
        } else {
            fwrite(buf, 1u, sizeof(buf) - 1u, stream);
        }
    }
    va_end(ap2);
    return len;
}

int vprintf(const char *format, va_list ap)
{
    return vfprintf(stdout, format, ap);
}

int fprintf(FILE *stream, const char *format, ...)
{
    va_list ap;
    int r;
    va_start(ap, format);
    r = vfprintf(stream, format, ap);
    va_end(ap);
    return r;
}

int printf(const char *format, ...)
{
    va_list ap;
    int r;
    va_start(ap, format);
    r = vfprintf(stdout, format, ap);
    va_end(ap);
    return r;
}

/* ---------- Scanning (vsscanf) ---------- */

/** Copy at most width chars of in into buf (NUL-terminated) so strto* respects the field width. */
static const char *scan_field(const char *in, int width, char *buf, size_t cap)
{
    size_t k = 0u;
    size_t lim = (width > 0 && (size_t)width < cap) ? (size_t)width : cap - 1u;
    while (k < lim && in[k] != '\0') { buf[k] = in[k]; k++; }
    buf[k] = '\0';
    return buf;
}

/** Store an integer through the va_list pointer chosen by the length modifier. */
static void scan_store_int(va_list *ap, int len_mod, unsigned long long v)
{
    if (len_mod == 2) *va_arg(*ap, long long *) = (long long)v;
    else if (len_mod == 1) *va_arg(*ap, long *) = (long)v;
    else if (len_mod == 3) *va_arg(*ap, size_t *) = (size_t)v;
    else if (len_mod == -1) *va_arg(*ap, short *) = (short)v;
    else if (len_mod == -2) *va_arg(*ap, signed char *) = (signed char)v;
    else *va_arg(*ap, int *) = (int)v;
}

static int vsscanf_core(const char *s, const char *format, va_list *ap)
{
    const char *p = format;
    const char *in = s;
    int matched = 0;
    int any_conv = 0;

    while (*p != '\0') {
        int assign = 1, width = 0, len_mod = 0;
        char spec;
        if (isspace((unsigned char)*p)) {
            while (isspace((unsigned char)*p)) p++;
            while (isspace((unsigned char)*in)) in++;
            continue;
        }
        if (*p != '%') {
            if (*in != *p) break;
            in++;
            p++;
            continue;
        }
        p++;
        if (*p == '%') {
            while (isspace((unsigned char)*in)) in++;
            if (*in != '%') break;
            in++;
            p++;
            continue;
        }
        if (*p == '*') { assign = 0; p++; }
        while (*p >= '0' && *p <= '9') width = width * 10 + (*p++ - '0');
        if (*p == 'h') { p++; len_mod = (*p == 'h') ? (p++, -2) : -1; }
        else if (*p == 'l') { p++; len_mod = (*p == 'l') ? (p++, 2) : 1; }
        else if (*p == 'j' || *p == 'L' || *p == 'q') { p++; len_mod = 2; }
        else if (*p == 'z' || *p == 't') { p++; len_mod = 3; }
        spec = *p++;
        if (spec == '\0') break;

        if (spec == 'n') {
            if (assign) *va_arg(*ap, int *) = (int)(in - s);
            continue;
        }
        if (spec != 'c' && spec != '[') {
            while (isspace((unsigned char)*in)) in++;
        }
        if (*in == '\0') {
            if (!any_conv && matched == 0) return EOF;
            break;
        }
        any_conv = 1;

        if (spec == 'c') {
            int cnt = width > 0 ? width : 1, k;
            char *dst = assign ? va_arg(*ap, char *) : NULL;
            for (k = 0; k < cnt; ++k) {
                if (*in == '\0') break;
                if (dst != NULL) dst[k] = *in;
                in++;
            }
            if (k < cnt) break;
            if (assign) matched++;
        } else if (spec == 's' || spec == '[') {
            char set[256];
            int k = 0, lim = width > 0 ? width : 0x7fffffff;
            char *dst = assign ? va_arg(*ap, char *) : NULL;
            if (spec == '[') {
                int negate = 0, c;
                memset(set, 0, sizeof(set));
                if (*p == '^') { negate = 1; p++; }
                if (*p == ']') { set[(unsigned char)']'] = 1; p++; }
                while (*p != '\0' && *p != ']') {
                    if (p[1] == '-' && p[2] != '\0' && p[2] != ']') {
                        for (c = (unsigned char)p[0]; c <= (unsigned char)p[2]; ++c) set[c] = 1;
                        p += 3;
                    } else {
                        set[(unsigned char)*p++] = 1;
                    }
                }
                if (*p == ']') p++;
                if (negate) for (c = 0; c < 256; ++c) set[c] = (char)!set[c];
                set[0] = 0;
            }
            while (k < lim && *in != '\0' &&
                   (spec == 's' ? !isspace((unsigned char)*in) : set[(unsigned char)*in] != 0)) {
                if (dst != NULL) dst[k] = *in;
                k++;
                in++;
            }
            if (k == 0) break;
            if (dst != NULL) dst[k] = '\0';
            if (assign) matched++;
        } else if (spec == 'd' || spec == 'i' || spec == 'u' || spec == 'x' || spec == 'X' ||
                   spec == 'o' || spec == 'p') {
            char buf[64];
            char *endp = NULL;
            int base = (spec == 'x' || spec == 'X' || spec == 'p') ? 16 : (spec == 'o' ? 8 : (spec == 'i' ? 0 : 10));
            unsigned long long v;
            scan_field(in, width, buf, sizeof(buf));
            if (spec == 'd' || spec == 'i') v = (unsigned long long)strtoll(buf, &endp, base);
            else v = strtoull(buf, &endp, base);
            if (endp == buf) break;
            in += endp - buf;
            if (assign) {
                if (spec == 'p') *va_arg(*ap, void **) = (void *)(uintptr_t)v;
                else scan_store_int(ap, len_mod, v);
                matched++;
            }
        } else if (spec == 'f' || spec == 'e' || spec == 'g' || spec == 'a' ||
                   spec == 'F' || spec == 'E' || spec == 'G' || spec == 'A') {
            char buf[512];
            char *endp = NULL;
            double v;
            scan_field(in, width, buf, sizeof(buf));
            v = strtod(buf, &endp);
            if (endp == buf) break;
            in += endp - buf;
            if (assign) {
                if (len_mod >= 1) *va_arg(*ap, double *) = v;
                else *va_arg(*ap, float *) = (float)v;
                matched++;
            }
        } else {
            break;
        }
    }
    return matched;
}

int vsscanf(const char *s, const char *format, va_list ap)
{
    va_list aq;
    int r;
    va_copy(aq, ap);
    r = vsscanf_core(s, format, &aq);
    va_end(aq);
    return r;
}


int sscanf(const char *s, const char *format, ...)
{
    va_list ap;
    int r;
    va_start(ap, format);
    r = vsscanf(s, format, ap);
    va_end(ap);
    return r;
}

int vfscanf(FILE *stream, const char *format, va_list ap)
{
    char line[512];
    if (fgets(line, (int)sizeof(line), stream) == NULL) return EOF;
    return vsscanf(line, format, ap);
}

int vscanf(const char *format, va_list ap) { return vfscanf(stdin, format, ap); }

int fscanf(FILE *stream, const char *format, ...)
{
    va_list ap;
    int r;
    va_start(ap, format);
    r = vfscanf(stream, format, ap);
    va_end(ap);
    return r;
}

int scanf(const char *format, ...)
{
    va_list ap;
    int r;
    va_start(ap, format);
    r = vfscanf(stdin, format, ap);
    va_end(ap);
    return r;
}
