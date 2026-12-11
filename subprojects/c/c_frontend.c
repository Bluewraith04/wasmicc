#include "c_frontend.h"

static const char *const wasmicc_c_extensions[] = {
    ".c"
};

static const wasmicc_frontend wasmicc_c_frontend_desc = {
    "c",
    wasmicc_c_extensions,
    sizeof(wasmicc_c_extensions) / sizeof(wasmicc_c_extensions[0])
};

const wasmicc_frontend *wasmicc_c_frontend(void)
{
    return &wasmicc_c_frontend_desc;
}
