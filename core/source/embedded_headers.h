#ifndef WASMICC_EMBEDDED_HEADERS_H
#define WASMICC_EMBEDDED_HEADERS_H

#include <stddef.h>

const char *wasmicc_embedded_header_lookup(const char *name, size_t *out_len);
size_t wasmicc_embedded_header_count(void);

#endif /* WASMICC_EMBEDDED_HEADERS_H */
