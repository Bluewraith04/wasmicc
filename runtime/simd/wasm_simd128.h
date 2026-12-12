#if defined(__clang__) && !defined(__WASMICC__)
#include_next <wasm_simd128.h>
#else
#include "wasm_simd.h"
#endif
