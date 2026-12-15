// Command-line corpus for tests/feature_tests.mjs: common GCC/Clang flags.
// "supported" means wasmicc does what GCC does with the flag (or ignores it where it has no meaning for wasm).
// Placeholders: {SRC} source file, {DIR} test directory, {OUT} output module, {SYSROOT} sysroot.
import fs from "node:fs";
import path from "node:path";

const FLAGS = "Command line";
const MAIN = "int main(void) { return 0; }\n";

const exists = (rel) => ({ dir }) => (fs.existsSync(path.join(dir, rel)) ? null : `${rel} was not written`);
const missing = (rel) => ({ dir }) => (fs.existsSync(path.join(dir, rel)) ? `${rel} was written` : null);
const stdoutHas = (text) => ({ stdout }) => (stdout.includes(text) ? null : `stdout does not contain ${JSON.stringify(text)}`);
const both = (...checks) => (ctx) => { for (const ch of checks) { const m = ch(ctx); if (m) return m; } return null; };

const flag = (id, title, args, extra = {}) => ({ id: `cli_${id}`, area: FLAGS, title, args, status: "supported", code: MAIN, ...extra });

export const CLI_FEATURES = [
    flag("output", "-o names the output", ["{SRC}", "-o", "{DIR}/named.wasm"], { check: exists("named.wasm") }),
    flag("default_output", "No -o writes a.out", ["{SRC}"], { check: exists("a.out") }),
    flag("compile_only", "-c writes an object file", ["-c", "{SRC}", "-o", "{DIR}/main.o"], { check: exists("main.o") }),
    flag("compile_only_default_name", "-c without -o writes main.o", ["-c", "{SRC}"], { check: exists("main.o") }),
    flag("multi_file", "Several source files link into one module", ["{SRC}", "{DIR}/other.c", "-o", "{OUT}"], {
        code: "int other(void);\nint main(void) { return other() - 7; }\n",
        files: { "other.c": "int other(void) { return 7; }\n" },
        check: exists("out.wasm"),
    }),
    flag("include_dir", "-I adds an include directory", ["-I", "{DIR}/inc", "{SRC}", "-o", "{OUT}"], {
        code: "#include \"inc.h\"\nint main(void) { return INC_VALUE - 3; }\n",
        files: { "inc/inc.h": "#define INC_VALUE 3\n" },
    }),
    flag("include_dir_joined", "-Idir (joined form)", ["-I{DIR}/inc", "{SRC}", "-o", "{OUT}"], {
        code: "#include \"inc.h\"\nint main(void) { return INC_VALUE - 3; }\n",
        files: { "inc/inc.h": "#define INC_VALUE 3\n" },
    }),
    flag("isystem", "-isystem adds a system include directory", ["-isystem", "{DIR}/sys", "{SRC}", "-o", "{OUT}"], {
        code: "#include <sysh.h>\nint main(void) { return SYSH; }\n",
        files: { "sys/sysh.h": "#define SYSH 0\n" },
    }),
    flag("iquote", "-iquote adds a quoted include directory", ["-iquote", "{DIR}/q", "{SRC}", "-o", "{OUT}"], {
        code: "#include \"qh.h\"\nint main(void) { return QH; }\n",
        files: { "q/qh.h": "#define QH 0\n" },
    }),
    flag("forced_include", "-include file", ["-include", "{DIR}/pre.h", "{SRC}", "-o", "{OUT}"], {
        code: "int main(void) { return PRE; }\n",
        files: { "pre.h": "#define PRE 0\n" },
    }),
    flag("define", "-D NAME=VALUE and -DNAME", ["-D", "VAL=7", "-DFLAG", "{SRC}", "-o", "{OUT}"], {
        code: "#if VAL != 7 || FLAG != 1\n#error bad defines\n#endif\nint main(void) { return 0; }\n",
    }),
    flag("define_function_macro", "-D with a function-like macro", ["-DSQ(x)=((x)*(x))", "{SRC}", "-o", "{OUT}"], {
        code: "int main(void) { return SQ(3) - 9; }\n",
    }),
    flag("undefine", "-U removes a definition", ["-DFOO", "-UFOO", "{SRC}", "-o", "{OUT}"], {
        code: "#ifdef FOO\n#error FOO still defined\n#endif\nint main(void) { return 0; }\n",
    }),
    flag("preprocess", "-E prints preprocessed source", ["-E", "{SRC}"], {
        code: "#define GREETING hello_from_pp\nint GREETING;\n",
        check: stdoutHas("hello_from_pp"),
    }),
    flag("dump_macros", "-dM -E lists defined macros", ["-dM", "-E", "{SRC}"], { check: stdoutHas("#define __wasm32__") }),
    flag("syntax_only", "-fsyntax-only checks without writing output", ["-fsyntax-only", "{SRC}", "-o", "{OUT}"], { check: missing("out.wasm") }),
    flag("debug", "-g", ["-g", "{SRC}", "-o", "{OUT}"]),
    ...["-O0", "-O1", "-O2", "-O3", "-Os", "-Oz", "-Og", "-O"].map((o) => flag(`opt${o.replace(/^-O/, "_") || "_bare"}`, `${o} (accepted; no effect)`, [o, "{SRC}", "-o", "{OUT}"])),
    ...["-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", "-Wpedantic", "-Wshadow", "-Wconversion", "-Werror=implicit-function-declaration"]
        .map((w) => flag(`warn_${w.replace(/[^a-z0-9]+/gi, "_")}`, `${w}`, [w, "{SRC}", "-o", "{OUT}"])),
    flag("no_warnings", "-w", ["-w", "{SRC}", "-o", "{OUT}"]),
    flag("pedantic", "-pedantic", ["-pedantic", "{SRC}", "-o", "{OUT}"]),
    flag("pedantic_errors", "-pedantic-errors", ["-pedantic-errors", "{SRC}", "-o", "{OUT}"]),
    ...["c99", "gnu99", "c11", "gnu11", "c17", "c18", "gnu17", "c23", "gnu23", "c2x", "gnu2x", "iso9899:1999", "iso9899:2011"]
        .map((s) => flag(`std_${s.replace(/[^a-z0-9]+/gi, "_")}`, `-std=${s}`, [`-std=${s}`, "{SRC}", "-o", "{OUT}"])),
    ...["c89", "c90", "gnu89", "ansi"].map((s) => flag(`std_${s}`, s === "ansi" ? "-ansi (C89)" : `-std=${s} (C89/C90)`, [s === "ansi" ? "-ansi" : `-std=${s}`, "{SRC}", "-o", "{OUT}"],
        { status: "limitation", note: "C89/C90 mode is not offered" })),
    flag("lang_c", "-x c", ["-x", "c", "{DIR}/prog.txt", "-o", "{OUT}"], { files: { "prog.txt": MAIN } }),
    flag("lang_none", "-x none", ["-x", "c", "-x", "none", "{SRC}", "-o", "{OUT}"]),
    flag("sysroot_libc", "--sysroot with -lc", ["--sysroot", "{SYSROOT}", "{SRC}", "-lc", "-o", "{OUT}"], {
        code: "#include <stdio.h>\nint main(void) { printf(\"hi\\n\"); return 0; }\n",
    }),
    flag("sysroot_eq", "--sysroot=dir", ["--sysroot={SYSROOT}", "{SRC}", "-lc", "-o", "{OUT}"], {
        code: "#include <stdio.h>\nint main(void) { printf(\"hi\\n\"); return 0; }\n",
    }),
    flag("libc_default", "C library linked without -lc (GCC default)", ["--sysroot", "{SYSROOT}", "{SRC}", "-o", "{OUT}"], {
        code: "#include <stdio.h>\nint main(void) { printf(\"hi\\n\"); return 0; }\n",
    }),
    flag("libm", "-lm (math library flag from Makefiles)", ["--sysroot", "{SYSROOT}", "{SRC}", "-lm", "-lc", "-o", "{OUT}"], {
        code: "#include <math.h>\nint main(void) { return (int)sqrt(0.0); }\n",
    }),
    flag("lib_dir", "-L dir with -lname", ["{SRC}", "-L", "{DIR}/libs", "-lhelper", "-o", "{OUT}"], {
        code: "int helper(void);\nint main(void) { return helper(); }\n",
        files: { "helper.c": "int helper(void) { return 0; }\n" },
        prebuild: ["-c", "{DIR}/helper.c", "-o", "{DIR}/libs/libhelper.o"],
    }),
    flag("nostdlib", "-nostdlib", ["-nostdlib", "{SRC}", "-o", "{OUT}"]),
    flag("ffreestanding", "-ffreestanding", ["-ffreestanding", "{SRC}", "-o", "{OUT}"]),
    flag("fno_builtin", "-fno-builtin", ["-fno-builtin", "{SRC}", "-o", "{OUT}"]),
    flag("fpic", "-fPIC", ["-fPIC", "{SRC}", "-o", "{OUT}"]),
    flag("fno_common", "-fno-common", ["-fno-common", "{SRC}", "-o", "{OUT}"]),
    flag("fno_strict_aliasing", "-fno-strict-aliasing", ["-fno-strict-aliasing", "{SRC}", "-o", "{OUT}"]),
    flag("fwrapv", "-fwrapv", ["-fwrapv", "{SRC}", "-o", "{OUT}"]),
    flag("trapv", "-ftrapv", ["-ftrapv", "{SRC}", "-o", "{OUT}"]),
    flag("sanitize_overflow", "-fsanitize=signed-integer-overflow", ["-fsanitize=signed-integer-overflow", "{SRC}", "-o", "{OUT}"]),
    flag("deps_md", "-MD writes a .d dependency file", ["-MD", "-c", "{SRC}", "-o", "{DIR}/main.o"], { check: exists("main.d") }),
    flag("deps_mmd_mf", "-MMD -MF file", ["-MMD", "-MF", "{DIR}/deps.d", "-c", "{SRC}", "-o", "{DIR}/main.o"], { check: exists("deps.d") }),
    flag("deps_mp", "-MMD -MP", ["-MMD", "-MP", "-c", "{SRC}", "-o", "{DIR}/main.o"], { check: exists("main.d") }),
    flag("target", "--target=wasm32", ["--target=wasm32", "{SRC}", "-o", "{OUT}"]),
    flag("target_unknown", "--target=wasm32-unknown-unknown", ["--target=wasm32-unknown-unknown", "{SRC}", "-o", "{OUT}"]),
    flag("march", "-mcpu=mvp", ["-mcpu=mvp", "{SRC}", "-o", "{OUT}"]),
    flag("simd", "-msimd128", ["-msimd128", "{SRC}", "-o", "{OUT}"]),
    flag("no_simd", "-mno-simd128", ["-mno-simd128", "{SRC}", "-o", "{OUT}"]),
    flag("linker_export", "-Wl,--export=name", ["{SRC}", "-Wl,--export=main", "-o", "{OUT}"]),
    flag("linker_no_entry", "-Wl,--no-entry", ["{SRC}", "-Wl,--no-entry", "-o", "{OUT}"]),
    flag("error_limit", "-ferror-limit=N", ["-ferror-limit=5", "{SRC}", "-o", "{OUT}"]),
    flag("fmax_errors", "-fmax-errors=N (GCC spelling)", ["-fmax-errors=5", "{SRC}", "-o", "{OUT}"]),
    flag("pipe", "-pipe", ["-pipe", "{SRC}", "-o", "{OUT}"]),
    flag("verbose_compiles", "-v prints version and still compiles", ["-v", "{SRC}", "-o", "{OUT}"], { check: exists("out.wasm") }),
    flag("version", "--version", ["--version"], { check: stdoutHas("wasmicc") }),
    flag("help", "--help", ["--help"]),
    flag("asm_output", "-S", ["-S", "{SRC}", "-o", "{DIR}/out.s"], { status: "limitation", note: "there is no assembly output; use wasm-tools print on the module" }),
    flag("fno_exceptions_c", "-fno-exceptions on a C file", ["-fno-exceptions", "{SRC}", "-o", "{OUT}"]),
    flag("unknown_flag", "Unknown flags are errors that name the flag", ["-fthis-flag-does-not-exist", "{SRC}", "-o", "{OUT}"], { status: "reject" }),
    flag("cpp_std_17", "wasmicc++ -std=c++17", ["-std=c++17", "{SRC}", "-o", "{OUT}"], { lang: "cpp", code: "int main() { return 0; }\n" }),
    flag("cpp_std_14", "wasmicc++ -std=c++14", ["-std=c++14", "{SRC}", "-o", "{OUT}"], { lang: "cpp", code: "int main() { return 0; }\n" }),
    flag("cpp_std_11", "wasmicc++ -std=c++11", ["-std=c++11", "{SRC}", "-o", "{OUT}"], { lang: "cpp", code: "int main() { return 0; }\n" }),
    flag("cpp_std_gnu17", "wasmicc++ -std=gnu++17", ["-std=gnu++17", "{SRC}", "-o", "{OUT}"], { lang: "cpp", code: "int main() { return 0; }\n" }),
    flag("cpp_no_exceptions", "wasmicc++ -fno-exceptions", ["-fno-exceptions", "{SRC}", "-o", "{OUT}"], { lang: "cpp", code: "int main() { return 0; }\n" }),
    flag("cpp_no_rtti", "wasmicc++ -fno-rtti", ["-fno-rtti", "{SRC}", "-o", "{OUT}"], { lang: "cpp", code: "int main() { return 0; }\n" }),
    flag("cpp_exceptions_on", "wasmicc++ -fexceptions is refused", ["-fexceptions", "{SRC}", "-o", "{OUT}"], { lang: "cpp", code: "int main() { return 0; }\n", status: "reject" }),
    flag("cpp_lang", "wasmicc++ -x c++ on a .c file", ["-x", "c++", "{DIR}/prog.c", "-o", "{OUT}"], { lang: "cpp", files: { "prog.c": "namespace n { int z = 0; }\nint main() { return n::z; }\n" } }),
    flag("cpp_ext_cc", "wasmicc++ picks C++ for .cc", ["{DIR}/prog.cc", "-o", "{OUT}"], { lang: "cpp", files: { "prog.cc": "namespace n { int z = 0; }\nint main() { return n::z; }\n" } }),
    flag("cpp_ext_cxx", "wasmicc++ picks C++ for .cxx", ["{DIR}/prog.cxx", "-o", "{OUT}"], { lang: "cpp", files: { "prog.cxx": "namespace n { int z = 0; }\nint main() { return n::z; }\n" } }),
    flag("cpp_stl_no_flags", "wasmicc++ finds every std header with no -I", ["{SRC}", "-o", "{OUT}"], {
        lang: "cpp",
        code: "#include <map>\n#include <vector>\n#include <string>\n#include <optional>\n#include <iostream>\nint main() { std::map<int, int> m; m[1] = 2; return m[1] - 2; }\n",
    }),
    flag("c_only_cpp_refusal", "wasmicc refuses C++ and names wasmicc++", ["{DIR}/prog.cpp", "-o", "{OUT}"], {
        files: { "prog.cpp": "int main() { return 0; }\n" },
        status: "reject",
    }),
];
