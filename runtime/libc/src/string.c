#include <string.h>
#include <stdint.h>

#define BULK_THRESHOLD 32u

void *memcpy(void *dest, const void *src, size_t n)
{
#ifdef __WASMICC__
    if (n >= BULK_THRESHOLD) {
        __builtin_wasm_memory_copy(dest, src, n);
        return dest;
    }
#endif
    {
        uint8_t *d = (uint8_t *)dest;
        const uint8_t *s = (const uint8_t *)src;
        size_t i;
        for (i = 0u; i < n; ++i) {
            d[i] = s[i];
        }
    }
    return dest;
}

void *memmove(void *dest, const void *src, size_t n)
{
#ifdef __WASMICC__
    if (n >= BULK_THRESHOLD) {
        __builtin_wasm_memory_copy(dest, src, n);
        return dest;
    }
#endif
    {
        uint8_t *d = (uint8_t *)dest;
        const uint8_t *s = (const uint8_t *)src;
        size_t i;
        if (d < s) {
            for (i = 0u; i < n; ++i) d[i] = s[i];
        } else if (d > s) {
            for (i = n; i > 0u; --i) d[i - 1u] = s[i - 1u];
        }
    }
    return dest;
}

void *memset(void *s, int c, size_t n)
{
#ifdef __WASMICC__
    if (n >= BULK_THRESHOLD) {
        __builtin_wasm_memory_fill(s, (uint8_t)c, n);
        return s;
    }
#endif
    {
        uint8_t *d = (uint8_t *)s;
        uint8_t v = (uint8_t)c;
        size_t i;
        for (i = 0u; i < n; ++i) {
            d[i] = v;
        }
    }
    return s;
}

int memcmp(const void *s1, const void *s2, size_t n)
{
    const uint8_t *a = (const uint8_t *)s1;
    const uint8_t *b = (const uint8_t *)s2;
    size_t i;
    for (i = 0u; i < n; ++i) {
        if (a[i] != b[i]) {
            return (int)a[i] - (int)b[i];
        }
    }
    return 0;
}

void *memchr(const void *s, int c, size_t n)
{
    const uint8_t *p = (const uint8_t *)s;
    uint8_t uc = (uint8_t)c;
    size_t i;
    for (i = 0u; i < n; ++i) {
        if (p[i] == uc) {
            return (void *)(p + i);
        }
    }
    return NULL;
}

size_t strlen(const char *s)
{
    size_t n = 0u;
    while (s[n] != '\0') n++;
    return n;
}

size_t strnlen(const char *s, size_t maxlen)
{
    size_t n = 0u;
    while (n < maxlen && s[n] != '\0') n++;
    return n;
}

char *strcpy(char *dest, const char *src)
{
    char *d = dest;
    while ((*d++ = *src++) != '\0') {
    }
    return dest;
}

char *strncpy(char *dest, const char *src, size_t n)
{
    size_t i = 0u;
    while (i < n && src[i] != '\0') {
        dest[i] = src[i];
        i++;
    }
    while (i < n) {
        dest[i++] = '\0';
    }
    return dest;
}

char *strcat(char *dest, const char *src)
{
    char *d = dest + strlen(dest);
    while ((*d++ = *src++) != '\0') {
    }
    return dest;
}

char *strncat(char *dest, const char *src, size_t n)
{
    char *d = dest + strlen(dest);
    size_t i = 0u;
    while (i < n && src[i] != '\0') {
        d[i] = src[i];
        i++;
    }
    d[i] = '\0';
    return dest;
}

int strcmp(const char *s1, const char *s2)
{
    while (*s1 != '\0' && *s1 == *s2) {
        s1++;
        s2++;
    }
    return (int)(unsigned char)*s1 - (int)(unsigned char)*s2;
}

int strncmp(const char *s1, const char *s2, size_t n)
{
    size_t i;
    for (i = 0u; i < n; ++i) {
        if (s1[i] != s2[i] || s1[i] == '\0') {
            return (int)(unsigned char)s1[i] - (int)(unsigned char)s2[i];
        }
    }
    return 0;
}

char *strchr(const char *s, int c)
{
    char ch = (char)c;
    while (*s != '\0') {
        if (*s == ch) return (char *)s;
        s++;
    }
    return ch == '\0' ? (char *)s : NULL;
}

char *strrchr(const char *s, int c)
{
    char ch = (char)c;
    const char *last = NULL;
    for (;;) {
        if (*s == ch) last = s;
        if (*s == '\0') break;
        s++;
    }
    return (char *)last;
}

char *strstr(const char *haystack, const char *needle)
{
    size_t nlen;
    if (*needle == '\0') return (char *)haystack;
    nlen = strlen(needle);
    while (*haystack != '\0') {
        if (*haystack == *needle && strncmp(haystack, needle, nlen) == 0) {
            return (char *)haystack;
        }
        haystack++;
    }
    return NULL;
}

size_t strspn(const char *s, const char *accept)
{
    size_t n = 0u;
    while (s[n] != '\0' && strchr(accept, s[n]) != NULL) {
        n++;
    }
    return n;
}

size_t strcspn(const char *s, const char *reject)
{
    size_t n = 0u;
    while (s[n] != '\0' && strchr(reject, s[n]) == NULL) {
        n++;
    }
    return n;
}

char *strpbrk(const char *s, const char *accept)
{
    while (*s != '\0') {
        if (strchr(accept, *s) != NULL) return (char *)s;
        s++;
    }
    return NULL;
}

static char *g_strtok_saved = NULL;

char *strtok(char *str, const char *delim)
{
    char *tok;
    if (str == NULL) str = g_strtok_saved;
    if (str == NULL) return NULL;
    str += strspn(str, delim);
    if (*str == '\0') {
        g_strtok_saved = NULL;
        return NULL;
    }
    tok = str;
    str += strcspn(str, delim);
    if (*str != '\0') {
        *str++ = '\0';
        g_strtok_saved = str;
    } else {
        g_strtok_saved = NULL;
    }
    return tok;
}

char *strerror(int errnum)
{
    switch (errnum) {
    case 0:  return "Success";
    case 2:  return "No such file or directory";
    case 5:  return "I/O error";
    case 9:  return "Bad file descriptor";
    case 12: return "Out of memory";
    case 13: return "Permission denied";
    case 17: return "File exists";
    case 22: return "Invalid argument";
    case 33: return "Math argument out of domain";
    case 34: return "Math result not representable";
    case 38: return "Function not implemented";
    case 84: return "Illegal byte sequence";
    default: return "Unknown error";
    }
}
