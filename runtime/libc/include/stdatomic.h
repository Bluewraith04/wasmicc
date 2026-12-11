#ifndef _WASMICC_STDATOMIC_H
#define _WASMICC_STDATOMIC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum memory_order {
    memory_order_relaxed = 0,
    memory_order_consume = 1,
    memory_order_acquire = 2,
    memory_order_release = 3,
    memory_order_acq_rel = 4,
    memory_order_seq_cst = 5
} memory_order;

typedef bool atomic_bool;
typedef char atomic_char;
typedef signed char atomic_schar;
typedef unsigned char atomic_uchar;
typedef short atomic_short;
typedef unsigned short atomic_ushort;
typedef int atomic_int;
typedef unsigned int atomic_uint;
typedef long atomic_long;
typedef unsigned long atomic_ulong;
typedef long long atomic_llong;
typedef unsigned long long atomic_ullong;
typedef size_t atomic_size_t;
typedef ptrdiff_t atomic_ptrdiff_t;
typedef intptr_t atomic_intptr_t;
typedef uintptr_t atomic_uintptr_t;
typedef intmax_t atomic_intmax_t;
typedef uintmax_t atomic_uintmax_t;

typedef struct atomic_flag {
    volatile unsigned char __val;
} atomic_flag;

#define ATOMIC_FLAG_INIT { 0 }
#define ATOMIC_VAR_INIT(value) (value)

#define atomic_init(obj, val) (*(obj) = (val))
#define atomic_thread_fence(order) ((void)(order))
#define atomic_signal_fence(order) ((void)(order))
#define atomic_is_lock_free(obj) ((void)(obj), 1)

#define atomic_load(obj) (*(obj))
#define atomic_load_explicit(obj, order) ((void)(order), *(obj))
#define atomic_store(obj, val) (*(obj) = (val))
#define atomic_store_explicit(obj, val, order) ((void)(order), (*(obj) = (val)))

#define atomic_fetch_add(obj, val) __wasmicc_atomic_add((obj), (val))
#define atomic_fetch_add_explicit(obj, val, order) ((void)(order), __wasmicc_atomic_add((obj), (val)))
#define atomic_fetch_sub(obj, val) __wasmicc_atomic_sub((obj), (val))
#define atomic_fetch_sub_explicit(obj, val, order) ((void)(order), __wasmicc_atomic_sub((obj), (val)))

static inline int __wasmicc_atomic_add(volatile int *obj, int val) {
    int old = *obj;
    *obj = old + val;
    return old;
}

static inline int __wasmicc_atomic_sub(volatile int *obj, int val) {
    int old = *obj;
    *obj = old - val;
    return old;
}

static inline int atomic_exchange(volatile int *obj, int val) {
    int old = *obj;
    *obj = val;
    return old;
}

static inline bool atomic_compare_exchange_strong(volatile int *obj, int *expected, int desired) {
    if (*obj == *expected) {
        *obj = desired;
        return true;
    }
    *expected = *obj;
    return false;
}

static inline bool atomic_flag_test_and_set(volatile atomic_flag *obj) {
    bool old = obj->__val != 0;
    obj->__val = 1;
    return old;
}

static inline void atomic_flag_clear(volatile atomic_flag *obj) {
    obj->__val = 0;
}

#endif /* _WASMICC_STDATOMIC_H */
