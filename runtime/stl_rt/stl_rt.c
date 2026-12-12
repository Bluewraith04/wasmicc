#include <stddef.h>
#include <stdlib.h>

#ifdef __wasm__
#define WASMICC_TRAP() __builtin_trap()
#else
#define WASMICC_TRAP() abort()
#endif

__attribute__((weak)) void *_Znwm(size_t size)
{
    void *p = malloc(size == 0u ? 1u : size);
    if (p == NULL) WASMICC_TRAP();
    return p;
}

__attribute__((weak)) void *_Znam(size_t size)
{
    return _Znwm(size);
}

__attribute__((weak)) void _ZdlPv(void *ptr)
{
    if (ptr != NULL) free(ptr);
}

__attribute__((weak)) void _ZdlPvm(void *ptr, size_t size)
{
    (void)size;
    if (ptr != NULL) free(ptr);
}

__attribute__((weak)) void _ZdaPv(void *ptr)
{
    if (ptr != NULL) free(ptr);
}
