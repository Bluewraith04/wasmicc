import fs from "node:fs";
import path from "node:path";

const ROOT = process.cwd();
const HEADERS_DIR = path.join(ROOT, "subprojects", "cpp", "headers");
const OUT_H = path.join(ROOT, "subprojects", "cpp", "cpp_headers.h");
const OUT_C = path.join(ROOT, "subprojects", "cpp", "cpp_headers.c");

const files = fs.readdirSync(HEADERS_DIR).sort();

const hSrc = `#ifndef WASMICC_CPP_HEADERS_H
#define WASMICC_CPP_HEADERS_H

#include <stddef.h>

const char *wasmicc_cpp_header_lookup(const char *name, size_t *out_len);
size_t wasmicc_cpp_header_count(void);

#endif /* WASMICC_CPP_HEADERS_H */
`;

let cSrc = `#include "cpp_headers.h"
#include <string.h>

typedef struct wasmicc_cpp_header_entry {
    const char *name;
    const char *data;
    size_t len;
} wasmicc_cpp_header_entry;

`;

const entries = [];
for (let i = 0; i < files.length; i++) {
    const fname = files[i];
    const data = fs.readFileSync(path.join(HEADERS_DIR, fname), "utf8").replace(/\r\n/g, "\n");
    const sym = `cpp_hdr_${i}`;
    const bytes = Buffer.from(data, "utf8");
    const hexLines = [];
    for (let j = 0; j < bytes.length; j += 16) {
        const slice = bytes.subarray(j, j + 16);
        hexLines.push("    " + Array.from(slice).map((b) => `0x${b.toString(16).padStart(2, "0")}`).join(", "));
    }
    cSrc += `static const char ${sym}[] = {\n${hexLines.join(",\n")},\n    0x00\n};\n\n`;
    entries.push({ name: fname, sym, len: bytes.length });
}

cSrc += `static const wasmicc_cpp_header_entry g_cpp_headers[] = {\n`;
for (const e of entries) {
    cSrc += `    { "${e.name}", ${e.sym}, ${e.len}u },\n`;
}
cSrc += `};\n\n`;
cSrc += `const char *wasmicc_cpp_header_lookup(const char *name, size_t *out_len)\n{\n    size_t i;\n    if (name == NULL) return NULL;\n    for (i = 0u; i < sizeof(g_cpp_headers) / sizeof(g_cpp_headers[0]); ++i) {\n        if (strcmp(g_cpp_headers[i].name, name) == 0) {\n            if (out_len != NULL) *out_len = g_cpp_headers[i].len;\n            return g_cpp_headers[i].data;\n        }\n    }\n    return NULL;\n}\n\nsize_t wasmicc_cpp_header_count(void)\n{\n    return sizeof(g_cpp_headers) / sizeof(g_cpp_headers[0]);\n}\n`;

fs.writeFileSync(OUT_H, hSrc, "utf8");
fs.writeFileSync(OUT_C, cSrc, "utf8");
console.log(`Generated ${entries.length} C++ headers into subprojects/cpp/cpp_headers.[ch]`);
