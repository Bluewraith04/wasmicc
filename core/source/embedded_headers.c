#include "source/embedded_headers.h"

#include <string.h>

typedef struct wasmicc_embedded_header {
    const char *name;
    const char *content;
} wasmicc_embedded_header;

static const char wasmicc_hdr_stdint[] =
    "#ifndef _WASMICC_STDINT_H\n"
    "#define _WASMICC_STDINT_H\n"
    "typedef signed char int8_t;\n"
    "typedef unsigned char uint8_t;\n"
    "typedef short int16_t;\n"
    "typedef unsigned short uint16_t;\n"
    "typedef int int32_t;\n"
    "typedef unsigned int uint32_t;\n"
    "typedef long long int64_t;\n"
    "typedef unsigned long long uint64_t;\n"
    "typedef int8_t int_least8_t;\n"
    "typedef uint8_t uint_least8_t;\n"
    "typedef int16_t int_least16_t;\n"
    "typedef uint16_t uint_least16_t;\n"
    "typedef int32_t int_least32_t;\n"
    "typedef uint32_t uint_least32_t;\n"
    "typedef int64_t int_least64_t;\n"
    "typedef uint64_t uint_least64_t;\n"
    "typedef int8_t int_fast8_t;\n"
    "typedef uint8_t uint_fast8_t;\n"
    "typedef int32_t int_fast16_t;\n"
    "typedef uint32_t uint_fast16_t;\n"
    "typedef int32_t int_fast32_t;\n"
    "typedef uint32_t uint_fast32_t;\n"
    "typedef int64_t int_fast64_t;\n"
    "typedef uint64_t uint_fast64_t;\n"
    "typedef long intptr_t;\n"
    "typedef unsigned long uintptr_t;\n"
    "typedef long long intmax_t;\n"
    "typedef unsigned long long uintmax_t;\n"
    "#define INT8_MIN (-128)\n"
    "#define INT8_MAX 127\n"
    "#define UINT8_MAX 255\n"
    "#define INT16_MIN (-32768)\n"
    "#define INT16_MAX 32767\n"
    "#define UINT16_MAX 65535\n"
    "#define INT32_MIN (-2147483647 - 1)\n"
    "#define INT32_MAX 2147483647\n"
    "#define UINT32_MAX 4294967295U\n"
    "#define INT64_MIN (-9223372036854775807LL - 1)\n"
    "#define INT64_MAX 9223372036854775807LL\n"
    "#define UINT64_MAX 18446744073709551615ULL\n"
    "#define INTPTR_MIN INT32_MIN\n"
    "#define INTPTR_MAX INT32_MAX\n"
    "#define UINTPTR_MAX UINT32_MAX\n"
    "#define PTRDIFF_MIN INT32_MIN\n"
    "#define PTRDIFF_MAX INT32_MAX\n"
    "#define SIZE_MAX UINT32_MAX\n"
    "#define INTMAX_MIN INT64_MIN\n"
    "#define INTMAX_MAX INT64_MAX\n"
    "#define UINTMAX_MAX UINT64_MAX\n"
    "#define INT8_C(c) c\n"
    "#define UINT8_C(c) c\n"
    "#define INT16_C(c) c\n"
    "#define UINT16_C(c) c\n"
    "#define INT32_C(c) c\n"
    "#define UINT32_C(c) c##U\n"
    "#define INT64_C(c) c##LL\n"
    "#define UINT64_C(c) c##ULL\n"
    "#define INTMAX_C(c) c##LL\n"
    "#define UINTMAX_C(c) c##ULL\n"
    "#endif\n";

static const char wasmicc_hdr_stddef[] =
    "#ifndef _WASMICC_STDDEF_H\n"
    "#define _WASMICC_STDDEF_H\n"
    "typedef unsigned long size_t;\n"
    "typedef long ptrdiff_t;\n"
    "typedef int wchar_t;\n"
    "typedef struct { _Alignas(16) long long __ll; double __d; } max_align_t;\n"
    "#ifdef __cplusplus\n"
    "#define NULL 0L\n"
    "#else\n"
    "#define NULL ((void *)0)\n"
    "#endif\n"
    "#define offsetof(type, member) __builtin_offsetof(type, member)\n"
    "#if !defined(__cplusplus) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 202311L\n"
    "typedef typeof(nullptr) nullptr_t;\n"
    "#endif\n"
    "#endif\n";

static const char wasmicc_hdr_stdbool[] =
    "#ifndef _WASMICC_STDBOOL_H\n"
    "#define _WASMICC_STDBOOL_H\n"
    "#if !defined(__cplusplus) && (!defined(__STDC_VERSION__) || __STDC_VERSION__ < 202311L)\n"
    "#define bool _Bool\n"
    "#define true 1\n"
    "#define false 0\n"
    "#endif\n"
    "#define __bool_true_false_are_defined 1\n"
    "#endif\n";

static const char wasmicc_hdr_stdarg[] =
    "#ifndef _WASMICC_STDARG_H\n"
    "#define _WASMICC_STDARG_H\n"
    "typedef __builtin_va_list va_list;\n"
    "#define va_start(ap, last) __builtin_va_start(ap, last)\n"
    "#define va_end(ap) __builtin_va_end(ap)\n"
    "#define va_arg(ap, type) __builtin_va_arg(ap, type)\n"
    "#define va_copy(dst, src) __builtin_va_copy(dst, src)\n"
    "#endif\n";

static const char wasmicc_hdr_stdalign[] =
    "#ifndef _WASMICC_STDALIGN_H\n"
    "#define _WASMICC_STDALIGN_H\n"
    "#if !defined(__cplusplus) && (!defined(__STDC_VERSION__) || __STDC_VERSION__ < 202311L)\n"
    "#define alignas _Alignas\n"
    "#define alignof _Alignof\n"
    "#endif\n"
    "#define __alignas_is_defined 1\n"
    "#define __alignof_is_defined 1\n"
    "#endif\n";

static const char wasmicc_hdr_stdnoreturn[] =
    "#ifndef _WASMICC_STDNORETURN_H\n"
    "#define _WASMICC_STDNORETURN_H\n"
    "#if !defined(__cplusplus)\n"
    "#define noreturn _Noreturn\n"
    "#endif\n"
    "#endif\n";

static const char wasmicc_hdr_float[] =
    "#ifndef _WASMICC_FLOAT_H\n"
    "#define _WASMICC_FLOAT_H\n"
    "#define FLT_RADIX 2\n"
    "#define FLT_ROUNDS 1\n"
    "#define FLT_EVAL_METHOD 0\n"
    "#define FLT_MANT_DIG 24\n"
    "#define FLT_DIG 6\n"
    "#define FLT_MIN_EXP (-125)\n"
    "#define FLT_MAX_EXP 128\n"
    "#define FLT_MIN 1.17549435e-38F\n"
    "#define FLT_MAX 3.40282347e+38F\n"
    "#define FLT_EPSILON 1.19209290e-07F\n"
    "#define DBL_MANT_DIG 53\n"
    "#define DBL_DIG 15\n"
    "#define DBL_MIN_EXP (-1021)\n"
    "#define DBL_MAX_EXP 1024\n"
    "#define DBL_MIN 2.2250738585072014e-308\n"
    "#define DBL_MAX 1.7976931348623157e+308\n"
    "#define DBL_EPSILON 2.2204460492503131e-16\n"
    "#define LDBL_MANT_DIG DBL_MANT_DIG\n"
    "#define LDBL_DIG DBL_DIG\n"
    "#define LDBL_MIN_EXP DBL_MIN_EXP\n"
    "#define LDBL_MAX_EXP DBL_MAX_EXP\n"
    "#define LDBL_MIN 2.2250738585072014e-308L\n"
    "#define LDBL_MAX 1.7976931348623157e+308L\n"
    "#define LDBL_EPSILON 2.2204460492503131e-16L\n"
    "#endif\n";

static const char wasmicc_hdr_iso646[] =
    "#ifndef _WASMICC_ISO646_H\n"
    "#define _WASMICC_ISO646_H\n"
    "#ifndef __cplusplus\n"
    "#define and &&\n"
    "#define and_eq &=\n"
    "#define bitand &\n"
    "#define bitor |\n"
    "#define compl ~\n"
    "#define not !\n"
    "#define not_eq !=\n"
    "#define or ||\n"
    "#define or_eq |=\n"
    "#define xor ^\n"
    "#define xor_eq ^=\n"
    "#endif\n"
    "#endif\n";

static const char wasmicc_hdr_limits[] =
    "#ifndef _WASMICC_LIMITS_H\n"
    "#define _WASMICC_LIMITS_H\n"
    "#define CHAR_BIT 8\n"
    "#define SCHAR_MIN (-128)\n"
    "#define SCHAR_MAX 127\n"
    "#define UCHAR_MAX 255\n"
    "#define CHAR_MIN SCHAR_MIN\n"
    "#define CHAR_MAX SCHAR_MAX\n"
    "#define SHRT_MIN (-32768)\n"
    "#define SHRT_MAX 32767\n"
    "#define USHRT_MAX 65535\n"
    "#define INT_MIN (-2147483647 - 1)\n"
    "#define INT_MAX 2147483647\n"
    "#define UINT_MAX 4294967295U\n"
    "#define LONG_MIN (-2147483647L - 1L)\n"
    "#define LONG_MAX 2147483647L\n"
    "#define ULONG_MAX 4294967295UL\n"
    "#define LLONG_MIN (-9223372036854775807LL - 1LL)\n"
    "#define LLONG_MAX 9223372036854775807LL\n"
    "#define ULLONG_MAX 18446744073709551615ULL\n"
    "#define MB_LEN_MAX 4\n"
    "#endif\n";

static const char wasmicc_hdr_wasmicc[] =
    "#ifndef WASMICC_H\n"
    "#define WASMICC_H\n"
    "#if defined(__clang__) || defined(WASMICC)\n"
    "#define WASMICC_IMPORT(module, name) \\\n"
    "    __attribute__((import_module(module), import_name(name)))\n"
    "#define WASMICC_EXPORT(name) \\\n"
    "    __attribute__((export_name(name)))\n"
    "#else\n"
    "#define WASMICC_IMPORT(module, name)\n"
    "#define WASMICC_EXPORT(name)\n"
    "#endif\n"
    "#endif\n";

static const wasmicc_embedded_header wasmicc_embedded_headers[] = {
    {"stdint.h", wasmicc_hdr_stdint},
    {"stddef.h", wasmicc_hdr_stddef},
    {"stdbool.h", wasmicc_hdr_stdbool},
    {"stdarg.h", wasmicc_hdr_stdarg},
    {"stdalign.h", wasmicc_hdr_stdalign},
    {"stdnoreturn.h", wasmicc_hdr_stdnoreturn},
    {"float.h", wasmicc_hdr_float},
    {"iso646.h", wasmicc_hdr_iso646},
    {"limits.h", wasmicc_hdr_limits},
    {"wasmicc.h", wasmicc_hdr_wasmicc}
};

const char *wasmicc_embedded_header_lookup(const char *name, size_t *out_len)
{
    size_t i;
    size_t count = sizeof(wasmicc_embedded_headers) / sizeof(wasmicc_embedded_headers[0]);

    if (name == NULL) {
        return NULL;
    }
    for (i = 0u; i < count; ++i) {
        if (strcmp(wasmicc_embedded_headers[i].name, name) == 0) {
            if (out_len != NULL) {
                *out_len = strlen(wasmicc_embedded_headers[i].content);
            }
            return wasmicc_embedded_headers[i].content;
        }
    }
    return NULL;
}

size_t wasmicc_embedded_header_count(void)
{
    return sizeof(wasmicc_embedded_headers) / sizeof(wasmicc_embedded_headers[0]);
}
