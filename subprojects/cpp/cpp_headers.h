#ifndef WASMICC_CPP_HEADERS_H
#define WASMICC_CPP_HEADERS_H

#include <stddef.h>

const char *wasmicc_cpp_header_lookup(const char *name, size_t *out_len);
size_t wasmicc_cpp_header_count(void);

#endif /* WASMICC_CPP_HEADERS_H */
