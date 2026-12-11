#ifndef WASMICC_H
#define WASMICC_H

#if defined(__clang__) || defined(WASMICC)
#define WASMICC_IMPORT(module, name) \
    __attribute__((import_module(module), import_name(name)))
#define WASMICC_EXPORT(name) \
    __attribute__((export_name(name)))
#else
#define WASMICC_IMPORT(module, name)
#define WASMICC_EXPORT(name)
#endif

#endif /* WASMICC_H */
