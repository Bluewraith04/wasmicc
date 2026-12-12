#ifndef WASMICC_WASM_JS_H
#define WASMICC_WASM_JS_H

#include <stddef.h>
#include <stdint.h>
#include <wasmicc.h>

#define WASM_JS_IMPORT(ret_type, name, params) \
    WASMICC_IMPORT("wasmicc_js", #name) extern ret_type name params

#define WASM_JS_EXPORT(name) WASMICC_EXPORT(#name)

static inline size_t wasm_js_str_len(const char *s)
{
    size_t n = 0u;
    if (s == NULL) {
        return 0u;
    }
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

#endif /* WASMICC_WASM_JS_H */
