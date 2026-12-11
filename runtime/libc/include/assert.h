#ifndef _WASMICC_ASSERT_H
#define _WASMICC_ASSERT_H

void __wasmicc_assert_fail(const char *expr, const char *file, int line, const char *func);

#ifdef NDEBUG
#define assert(expr) ((void)0)
#else
#define assert(expr) \
    ((expr) ? (void)0 : __wasmicc_assert_fail(#expr, __FILE__, __LINE__, __func__))
#endif

#if !defined(__cplusplus)
#if defined(__WASMICC__)
#define static_assert(cond, msg) typedef char __wasmicc_static_assert_##__LINE__[(cond) ? 1 : -1]
#else
#define static_assert _Static_assert
#endif
#endif

#endif /* _WASMICC_ASSERT_H */
