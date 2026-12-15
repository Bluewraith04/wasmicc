# wasmicc documentation

This file is the project's documentation. The web version of the docs is meant to be this file,
rendered.

- [1. Overview](#1-overview)
- [2. Getting started](#2-getting-started)
- [3. Command line](#3-command-line)
- [4. Language support](#4-language-support)
- [5. C library](#5-c-library)
- [6. Environment headers](#6-environment-headers)
- [7. Power pack: SIMD and GPU](#7-power-pack-simd-and-gpu)
- [8. Using it from a web page](#8-using-it-from-a-web-page)
- [9. Host ABI](#9-host-abi)
- [10. Debugging](#10-debugging)
- [11. Compatibility with GCC and Clang](#11-compatibility-with-gcc-and-clang)
- [12. Sizes and speed](#12-sizes-and-speed)
- [13. Building and testing](#13-building-and-testing)
- [14. Known limitations](#14-known-limitations)

Numbers in this file were measured on 15 Dec 2026.

---

## 1. Overview

A small C compiler that runs in the browser.

### Why

<!-- lead -->
The first hour of learning C is spent on setup, not on C.

To run a C program today you install a compiler, add it to `PATH`, and find an editor that knows
where the compiler is. On Windows that starts with a choice between MinGW, MSYS2, Cygwin and
Visual Studio, each installed differently. Then it breaks in ways a beginner cannot fix:

- an IDE bundle that ships an old compiler;
- a `PATH` that finds a different `gcc` from the one the editor uses;
- antivirus software that quarantines the program you just built;
- a space or non-ASCII letter in the user folder;
- a lab machine where students cannot install anything, with a compiler version that differs from
  the one at home, so code that builds in one place fails in the other.

Compiling in the browser should fix this. The existing ways to do it are too heavy or change what
you are learning:

<!-- rows -->
| Approach | Problem |
| --- | --- |
| Clang and LLVM in WebAssembly | They work, but the download is tens of megabytes and start-up is slow. |
| Emscripten | Good output, but it is a large native toolchain. It does not run inside a web page. |
| Online compile services | They need a server and a network connection, and they send your code to someone else. |
| C interpreters | They do not run real C at real speed. |
| Fantasy consoles | They solve setup by inventing their own language. What you learn there does not carry over. |

wasmicc is a compiler small enough to ship with a web page, fast enough to recompile while you
type, and strict enough that standard C you write with it also builds with GCC and Clang.

### What it is

wasmicc is two compilers built from one source tree:

<!-- cards -->
- `wasmicc` — Compiles C: C99, C11, C17 and the common C23 features.
- `wasmicc++` (experimental) — Compiles C and C++. Only `extern "C"`, plain control flow and a few
  simple member function calls pass the feature checks so far; most of C++ and the C++ standard
  library do not work yet ([details](#c-experimental)). It says so in `--version` and `--help`.

Both turn source code directly into WebAssembly. No LLVM, Clang, Emscripten or server is involved.
Both are written in plain C99 with no third-party code, and the C compiler can compile itself.

The same compiler runs inside a web page or Web Worker as a `.wasm` file, and on the command line
as a normal native program. Given the same files and flags, both produce byte-identical output.

Around the compilers ship:

- a C library: `malloc`, stdio over virtual files, `string.h`, all of C99 `math.h`, correctly
  rounded `printf`, `scanf` and `strtod`, `time.h` with the host clock, and most other C17 headers
  (there is no `threads.h`);
- a small set of headers for graphics, input, audio, time, storage and calling JavaScript
  (`wasm_gfx.h`, `wasm_input.h`, `wasm_audio.h`, `wasm_sys.h`, `wasm_mem.h`, `wasm_js.h`);
- an optional power pack with SIMD and GPU libraries;
- an experimental C++ standard library for `wasmicc++`.

### What makes it different

<!-- features -->
- **No dialect.** wasmicc accepts ISO C and a short, listed set of GCC and Clang extensions.
  Standard C you write here builds unchanged with GCC or Clang.
- **Checked against Clang.** The tests compile each program with wasmicc and with Clang and
  compare the output. What does not work is listed by name, and the tests fail if a listed
  limitation starts working, so the list stays accurate.
- **GCC and Clang flags.** Accepts the flags build scripts commonly pass: `-c`, `-o`, `-I`, `-D`,
  `-std=`, `-O*`, `-W*`, `-g`, `-E`, `-M` and friends, `--sysroot`, `--target=wasm32`. Flags that
  mean nothing for WebAssembly are accepted and do nothing. Any other unknown flag is an error that
  names it.
- **Clang-compatible output.** Struct layout, padding, bitfields and the stack pointer follow the
  wasm32 C ABI Clang uses. The import and export macros in `<wasmicc.h>` expand to Clang's own
  attributes.
- **Small.** The compiler and the C library are small enough to load with a web page, and programs
  contain only the code they use.
- **Fast to compile.** Fast enough to recompile on every change in the browser.
- **Errors written for people.** Diagnostics point at the file, line and column, and suggest a fix
  where there is a likely one. The browser API also returns them as structured data, so editors can
  mark them.
- **Safety checks when you ask.** With `-g`, the program traps with a source location on null
  pointer use, out-of-bounds access to arrays of known size, stack overflow and use of a dead stack
  variable. `-ftrapv` adds signed overflow checks. Without these flags, none of the checks are in
  the output.
- **Runs offline.** Load the playground once and it works with no network after. Nothing you write
  leaves your machine. Tested in Chrome so far.
- **Ships as one file.** A program that uses the C library and `wasm_gfx.h` can be exported as a
  single HTML file that runs when opened from disk.
- **Works with Rust.** The runtime is plain WebAssembly imports, so Rust built with standard
  `rustc` can use the same host through a small bindings crate.

### How it works

<!-- pipeline -->
```
source files -> preprocessor -> C or C++ frontend -> lowering -> WebAssembly writer -> linker -> program.wasm -> host: browser or runner
```

- The compiler never touches the disk or network itself. Every `#include` goes through a file
  loader that the host supplies: memory or the browser's private file system in a page, the real
  disk on the command line.
- There is no large optimizer. wasmicc does cheap work (constant folding, keeping simple locals out
  of memory, removing unused code and data) and leaves the rest to the WebAssembly engine, so
  programs run slower than optimized native code. [Sizes and speed](#12-sizes-and-speed) has the
  measurements.
- Locals whose address is never taken live in WebAssembly locals. Everything else lives on a stack
  in linear memory, which grows down toward address 0, so a stack overflow traps instead of
  corrupting data.
- The linker drops every function and piece of data nothing uses.
- The C compiler contains no C++ code. `wasmicc++` adds the C++ frontend on top of the same core.

### Using it

#### Command line

```sh
wasmicc hello.c -o hello.wasm
wasmicc -std=c11 -Iinclude -DDEBUG=1 -c a.c -o a.o
wasmicc -c b.c -o b.o
wasmicc a.o b.o -lm -o app.wasm
```

Run the result with Node:

```sh
node platform/host_abi/wasmicc_run.mjs app.wasm
```

C++ with `wasmicc++` (experimental):

<!-- experimental -->
```sh
wasmicc++ main.cpp -o main.wasm
```

#### In a web page

```html
<script type="module">
  import { wasmiccCreateCompiler } from "./wasmicc/wasmicc_embed.mjs";
  import { wasmiccCreateHost, runMain } from "./wasmicc/wasmicc_host.mjs";

  // Loads wasmicc.wasm and packs/ from next to wasmicc_embed.mjs.
  const cc = await wasmiccCreateCompiler({ useWorker: true });

  const res = await cc.compile({
    files: { "/main.c": '#include <stdio.h>\nint main(void) { puts("hi"); return 0; }\n' },
    args: ["/main.c", "-o", "/out.wasm"],
  });
  if (!res.ok) throw new Error(res.stderr);

  const host = wasmiccCreateHost({ onStdout: (t) => console.log(t) });
  const { instance } = await WebAssembly.instantiate(res.wasm, host.importObject);
  host.bindMemory(instance.exports.memory);
  const status = runMain(instance); // runs main and atexit handlers, flushes stdout
</script>
```

Here `wasmicc/` is the `dist/` folder of the npm package
([section 8](#8-using-it-from-a-web-page)). Serve it as static files from any host: no special
server headers, no cross-origin isolation, no backend. If a source includes `wasm_simd.h`,
`wasm_gpu.h` or `webgpu.h`, `compile()` fetches the power pack first, once.

#### Exporting and importing functions

```c
#include <wasmicc.h>

WASMICC_IMPORT("env", "log_number") void log_number(int n);

WASMICC_EXPORT("add") int add(int a, int b) { return a + b; }
```

These expand to Clang's `import_module`, `import_name` and `export_name` attributes, so the same
file builds with `clang --target=wasm32`.

### Try it

The playground is a small IDE that runs in the browser. Write C in one file or across folders,
press Ctrl+Enter, and it compiles and runs in the tab. Projects download and import as `.zip`
files, and it works offline after the first visit. Its source is in `platform/playground/`;
`node scripts/serve_site.mjs` serves it with these docs ([section 8](#the-playground)).

<!-- site-html: <a class="btn" href="playground/">Open the playground</a> -->

---

## 2. Getting started

### Requirements

- A C99 compiler. The project uses Zig's `zig cc`; MSVC also builds it through CMake.
- [xmake](https://xmake.io), or CMake 3.15 or newer.
- [Node.js](https://nodejs.org) for the build scripts, the runner and the tests.
- Zig is also needed to build the browser version of the compiler and the library packs.
- Optional: `wasm-tools` (validates output in the tests), `wasm-opt` from Binaryen (shrinks the
  browser build).

### Build the native compiler

With xmake:

```sh
xmake f -m release --toolchain=zigcc
xmake
```

The binaries land in `build/<platform>/<arch>/release/` (`wasmicc` and `wasmicc++`).

With CMake:

```sh
cmake -S . -B build/cmake
cmake --build build/cmake --config Release --target wasmicc wasmicc++
```

`CMakeLists.txt` is generated from `xmake.lua` by `node scripts/gen_cmakelists.mjs`. Regenerate it
after changing `xmake.lua`.

### Build the C library and the browser compiler

```sh
node scripts/build_packs.mjs
```

This compiles the C library with wasmicc and writes:

- `build/dist/sysroot/` — headers and libraries for the command line (and a Clang-compatible sysroot);
- `build/dist/packs/` — the same files packed for the browser, plus `manifest.json`;
- `build/dist/wasmicc.wasm` — the compiler built for the browser.

The native compiler finds the sysroot by itself when it sits under `build/`. Elsewhere, pass
`--sysroot <dir>` or set `WASMICC_SYSROOT`.

### First program

```c
/* hello.c */
#include <stdio.h>

int main(void) {
    printf("hello, %s\n", "world");
    return 0;
}
```

```sh
wasmicc hello.c -o hello.wasm
node platform/host_abi/wasmicc_run.mjs hello.wasm
```

The runner calls `main`, runs `atexit` handlers, flushes output and exits with the program's
status. Options: `--entry=<export>` to call another exported function, `--kv=<file>` for the file
that stores the key-value data of `wasm_sys.h` (default `.wasmicc_kv.json`). A program that reads
stdin gets the runner's standard input: `node platform/host_abi/wasmicc_run.mjs app.wasm < input.txt`.

---

## 3. Command line

The command line follows GCC and Clang. Flags a build script commonly passes are accepted; flags
that mean nothing for WebAssembly are accepted and do nothing; any other unknown flag is an error
that names the flag. Exit status is 0 on success and non-zero on any error.

### Accepted flags

| Flag | Meaning |
| --- | --- |
| `-c` | Compile only; write an object file. |
| `-o FILE`, `-oFILE` | Output file. Default `a.out`. |
| `-I DIR`, `-isystem DIR`, `-iquote DIR`, `-idirafter DIR` | Add an include directory. |
| `-D NAME[=VALUE]`, `-U NAME`, `-include FILE` | Define, undefine, or include before the source. Applied in command-line order. |
| `-x c`, `-x c++` | Language of the following files. Otherwise: `.c` is C; `.cpp`, `.cc`, `.cxx`, `.C` are C++. |
| `-std=STD` | `c99`, `c11`, `c17`, `c23` and GCC spellings (`c2x`, `gnu11`, `iso9899:1999`, ...); `c++98` to `c++23`, `gnu++XX` for C++. A C++ standard on a C file (or the reverse) is ignored, like GCC. Default: C17 plus the supported C23 features. |
| `-E` | Preprocess only. With `-dM`, print the macro definitions. |
| `-fsyntax-only` | Check the source; write nothing. |
| `-g`, `-g0` ... `-g3` | Debug info and safety checks (`-g0` turns them off). See [section 10](#10-debugging). |
| `-ftrapv`, `-fsanitize=signed-integer-overflow` | Trap on signed integer overflow. |
| `-msimd128`, `-mno-simd128` | Allow or forbid SIMD instructions (needed for `wasm_simd.h`). |
| `-l NAME`, `-L DIR` | Link a library, add a library directory. |
| `-nostdlib`, `-nodefaultlibs`, `-nolibc` | Do not link the C library by default. |
| `--sysroot DIR` | Use this directory for system headers and libraries. |
| `--target=wasm32*`, `-target wasm32*` | Accepted; any non-wasm32 target is an error. |
| `-M`, `-MM`, `-MD`, `-MMD`, `-MF FILE`, `-MT T`, `-MQ T`, `-MP` | Write Make dependency files, as GCC does. |
| `-ferror-limit=N`, `-fmax-errors=N` | Stop after N errors (default 20). |
| `-v` | Print the version and continue. |
| `--version`, `--help` | Print and exit. |

The C library is linked by default. `-lm`, `-lpthread`, `-ldl` and `-lrt` are accepted and refer
to it.

### Accepted, no effect

`-O*` (any level), `-W*` (any warning flag), `-w`, `-Werror`, `-pedantic`, `-pedantic-errors`,
`-fPIC`, `-fpic`, `-pipe`, `-ffreestanding`, `-fno-builtin`, `-fwrapv`, `-fno-exceptions`,
`-fno-rtti`, `-march=`, `-mcpu=` and similar code-generation flags.

Note that `-w`, `-Werror` and `-pedantic` do **not** change which diagnostics are shown or whether
warnings fail the build.

### Refused

- `-fexceptions`, `-fcxx-exceptions`: "exceptions are not supported".
- Targets other than wasm32.
- Unknown flags that are not warning, optimization or code-generation flags.

### Separate compilation

```sh
wasmicc -c a.c -o a.o
wasmicc -c b.c -o b.o
wasmicc a.o b.o -lm -o app.wasm
```

Object files use a private format, readable only by the same wasmicc version. The linker reports
every unresolved or duplicate symbol and names the files involved. A definition in your own code
takes precedence over one in a library. The linker removes every function and object nothing uses.

---

## 4. Language support

Status comes from the feature suite, `tests/feature_tests.mjs`. Each check compiles a small program
with wasmicc and with Clang (`zig cc` / `zig c++`) and compares the output. A check is:

- **supported** — the outputs must match;
- **limitation** — known not to work (the note says why); the suite fails if it starts working, so
  this list stays accurate;
- **difference** — a deliberate, documented difference from Clang;
- **reject** — must be refused with an error.

The full list, with notes, is in `tests/feature_corpus_c.mjs`, `tests/feature_corpus_cpp.mjs` and
`tests/feature_corpus_cli.mjs`. Run `node tests/feature_tests.mjs` to see it.

### C

- **C99:** designated initializers, compound literals, flexible array members, bitfields (Clang
  layout), structs passed and returned by value, K&R definitions, `goto` (any control flow),
  `switch`, varargs, hex float literals, universal character names, UTF-8 identifiers, `inline`,
  `restrict`.
- **Variable length arrays:** one-dimensional VLAs and VLA parameters (`int a[n]`). Only the first
  dimension may be a runtime value; `int a[n][m]` is rejected with an error.
- **C11/C17:** `_Static_assert`, `_Generic`, `_Alignas`/`_Alignof`, `_Noreturn`, anonymous structs
  and unions, `u8`/`u`/`U` literals. `_Atomic` and `_Thread_local` compile as ordinary objects
  (programs are single-threaded). There is no `<threads.h>`.
- **C23:** `#embed`, `__has_include`, `__has_embed`, `__has_c_attribute`, `nullptr` and
  `nullptr_t`, `bool`/`true`/`false` as keywords, `typeof`/`typeof_unqual`, `constexpr`, `auto`
  type inference, `0b` literals, `1'000` digit separators, `[[...]]` attributes, `{}`
  initializers, `__VA_OPT__`, `#elifdef`/`#elifndef`, `#warning`.
- **Preprocessor:** the C standard's macro examples (6.10.3.5) give the same result as Clang.
  `#if` uses `intmax_t`/`uintmax_t` arithmetic. `#line` changes `__LINE__` and `__FILE__`.
  `_Pragma` is accepted; pragmas other than `#pragma once` are ignored. Clang's wasm32 predefined
  macros are defined (`__wasm__`, `__wasm32__`, `__ILP32__`, `__SIZE_TYPE__`, `__INT_MAX__`, ...),
  plus `__WASMICC__`.
- **Builtins:** `__builtin_offsetof`, `__builtin_nan`/`inf`/`huge_val`, and
  `__builtin_sqrt`/`floor`/`ceil`/`trunc`/`rint`/`nearbyint`/`fabs`/`copysign` (and `f` forms),
  which become single WebAssembly instructions.
- **Not supported:** `_Complex` (clear error), inline `asm` (clear error), `setjmp`/`longjmp`.
- **Difference from Clang:** `long double` is 64-bit (Clang uses 128-bit on wasm32).
- **Conformance:** the tests also run the public
  [c-testsuite](https://github.com/c-testsuite/c-testsuite). Tests 00124, 00199, 00201, 00205,
  00206, 00209, 00211, 00212 and 00218 are skipped because they fail (function-pointer
  declarators, `goto` into a nested block, a macro rescan case, brace elision, run-time edge
  cases). Tests 00210, 00213, 00214 and 00216 are skipped because they use GNU extensions.

### C++ (experimental)

`wasmicc++` builds and keeps C output identical, but C++ is not usable yet. Only `extern "C"`,
`do`/`while` with `break`/`continue`, and chained calls through `const` member functions work.
Everything else in the C++ checks is listed with a cause:

- not parsed yet: namespaces, references, most class member syntax, templates, lambdas,
  `constexpr`, `static_assert`, `enum class`, casts, raw strings, and some operators such as `%=`;
- invalid WebAssembly for `long long`, `float` and `double` values;
- wrong results for `unsigned`, `char` and `short` arithmetic;
- crashes at run time in the standard containers;
- missing `<cstdio>` and `<charconv>`.

The C++ standard library headers (including `vector`, `string`, `map`, `iostream`) are built
into `wasmicc++`, but none of the library checks pass yet. A generated table of every C++ check is
written to `build/dist/cpp_limitations.md` by `node scripts/gen_cpp_limitations.mjs`.

Not planned for C++: exceptions and RTTI.

---

## 5. C library

The C library is written in C, compiled by wasmicc, and builds with Clang from the same source.
In the browser it is a separate cached file (the `libc` pack).

Headers: `assert.h`, `complex.h` (error: not supported), `ctype.h`, `errno.h`, `fenv.h`,
`inttypes.h`, `locale.h` (`"C"` only), `math.h`, `setjmp.h` (declared, not implemented),
`stdatomic.h`, `stdio.h`, `stdlib.h`, `string.h`, `tgmath.h`, `time.h`, `uchar.h`, `wchar.h`,
`wctype.h`. Built into the compiler: `stdint.h`, `stddef.h`, `stdbool.h`, `stdarg.h`,
`stdalign.h`, `stdnoreturn.h`, `float.h`, `iso646.h`, `limits.h`, `wasmicc.h`.

Missing on purpose: processes, signals, threads, sockets. `getenv` returns `NULL`.

- **Memory:** `malloc`, `calloc`, `realloc`, `free`, `aligned_alloc`; 16-byte alignment; `NULL`
  when memory runs out. With `-g`, invalid and double `free` trap.
- **stdio:** `stdout` is line-buffered and `stderr` unbuffered; both go to the host. `stdin` reads
  from the host (the runner's standard input, or the `stdin` option in a page). `fopen`
  reads and writes the virtual file system. Output is flushed at exit.
- **printf and scanf:** every C99 conversion, including `%a`, `%n`, `%[...]`, field widths and
  length modifiers. `printf` prints the exact decimal value of a double, correctly rounded.
  `strtod`, `strtof` and `scanf` round correctly and accept hex floats, `inf` and `nan`.
- **math.h:** every C99 function, with `f` and `l` variants, and the classification macros.
  `sqrt`, `floor`, `ceil`, `trunc`, `fabs`, `fmod`, `remainder`, `remquo`, `rint`, `round`,
  `nextafter`, `ilogb`, `logb` and `scalbn` are exact. `exp`, `log`, `pow`, the trigonometric
  and hyperbolic functions, `erf` and the gamma functions are accurate to about 12 significant
  digits, not to the last bit.
- **inttypes.h:** all `PRI*` and `SCN*` macros. **wchar.h:** the common `wcs*` and `wmem*`
  functions, `wcstol`, `wcstod`, `btowc`, `wctob`, `mbsinit`.
- **time.h:** `time()` and `clock()` read the host's wall clock and monotonic clock.

---

## 6. Environment headers

Plain C headers for what a program needs from its surroundings. They are part of the base
download, add nothing to a program that does not include them, and declare WebAssembly imports
that the host provides ([section 9](#9-host-abi)).

| Header | Covers |
| --- | --- |
| `wasm_mem.h` | Memory size and growth, heap and stack bounds. |
| `wasm_gfx.h` | A linear framebuffer and 2D canvas drawing. |
| `wasm_input.h` | Keyboard, pointer and gamepad state and events. |
| `wasm_audio.h` | A PCM sample buffer filled at a fixed rate. |
| `wasm_sys.h` | Monotonic and wall clocks, the frame callback (`sys_on_frame`), key-value storage. |
| `wasm_js.h` | Calling page JavaScript and being called from it; passing UTF-8 strings and bytes. Not available in the command-line runner. |

The function lists are in the headers themselves, in `runtime/env/`.

`<wasmicc.h>` provides the import and export macros:

```c
#include <wasmicc.h>

WASMICC_IMPORT("env", "log_number") void log_number(int n);

WASMICC_EXPORT("add") int add(int a, int b) { return a + b; }
```

They expand to Clang's `import_module`, `import_name` and `export_name` attributes, so the same
file builds with `clang --target=wasm32`.

---

## 7. Power pack: SIMD and GPU

One optional pack (17.5 KB gzipped) with:

- `wasm_simd.h` and `wasm_simd128.h` — 128-bit SIMD with the same names as Clang's
  `wasm_simd128.h`. Needs `-msimd128`.
- `wasm_gpu.h` — a small C GPU library. Built-in 2D and 3D pipelines run on WebGPU and on WebGL2;
  custom WGSL shaders and compute need WebGPU.
- `webgpu.h` — the standard C WebGPU header and implementation, for porting existing code.

In a web page the pack is fetched the first time a source includes one of these headers. On the
command line its files are in the sysroot. The command-line runner has no GPU and refuses GPU
imports with a message. GPU code has been tested in Chrome only.

---

## 8. Using it from a web page

### The package

`node scripts/build_npm.mjs` builds the npm package in `build/npm/package` and packs it to
`build/npm/wasmicc-<version>.tgz` (about 150 KB). It is not published to npm yet. Its `dist/`
folder holds everything a page needs:

```
dist/wasmicc.wasm           the C compiler
dist/packs/                 manifest.json, libc, env and power packs
dist/wasmicc_embed.mjs      the compiler API         (import "wasmicc")
dist/wasmicc_host.mjs       runs compiled programs   (import "wasmicc/host")
dist/wasmicc_gpu.mjs, dist/wasmicc_webgpu.mjs        GPU hosts ("wasmicc/gpu", "wasmicc/webgpu")
dist/wasmicc_run.mjs        command-line runner      (npx wasmicc-run program.wasm)
```

The package is C only: it does not contain `wasmicc++.wasm` or the C++ runtime pack. Serve the
`dist/` folder as it is from any static host; no special server headers and no backend are
needed. Keep the compiler and the packs from the same version: the manifest records each pack's
SHA-256 and version, and the compiler refuses packs that do not match.

### Compiling and running

```html
<script type="module">
  import { wasmiccCreateCompiler } from "./dist/wasmicc_embed.mjs";
  import { wasmiccCreateHost, runMain } from "./dist/wasmicc_host.mjs";

  // With no options, the compiler and packs are loaded from next to wasmicc_embed.mjs.
  const cc = await wasmiccCreateCompiler({ useWorker: true });

  const res = await cc.compile({
    files: { "/main.c": '#include <stdio.h>\nint main(void) { puts("hi"); return 0; }\n' },
    args: ["/main.c", "-o", "/out.wasm"],
  });
  if (!res.ok) throw new Error(res.stderr);

  const host = wasmiccCreateHost({ onStdout: (text) => console.log(text) });
  const { instance } = await WebAssembly.instantiate(res.wasm, host.importObject);
  host.bindMemory(instance.exports.memory);
  const status = runMain(instance); // runs main and atexit handlers, flushes stdout
</script>
```

`wasmiccCreateCompiler(options)`:

- `wasmUrl` or `wasmBytes` — the compiler;
- `manifestUrl` or `manifest` — the pack list (`baseUrl` overrides where packs are fetched from);
- if none of these four is given, `wasmicc.wasm` and `packs/manifest.json` next to
  `wasmicc_embed.mjs` are used. This works in browsers and in Node (where `file:` URLs are read
  from disk). If only some are given, nothing is assumed: a missing manifest means no packs;
- `useWorker` — compile in a Web Worker;
- `autoLoadPacks` — set to `false` to stop automatic loading of the power pack.

It returns `{ compile, loadPack, hasPack, terminate }`. `compile({ files, args })` returns
`{ ok, rc, wasm, diags, stderr }`. Each entry of `diags` has `severity`, `file`, `line`, `col`,
`length`, `message` and `fix`. One compiler instance can be reused for many compiles without
leaking memory.

`wasmiccCreateHost(options)` takes `onStdout`, `onStderr`, `stdin` (a string or bytes the
program reads as its input, or a function `(maxBytes) => string | bytes | null` called
synchronously whenever the program needs more; `null` or empty means end of input), `canvas`, `kvStore`, `jsImports` and related options, and returns
`importObject`, `bindMemory` and `pushEvent`. `runMain(instance)` returns the exit status;
`exit()` inside the program ends it with that status.

A program that draws calls `sys_on_frame(fn)` from `wasm_sys.h` and returns from `main`. The page
then calls `fn` once per display frame:

```js
const status = runMain(instance);
const loop = startFrameLoop(instance, host);   // from wasmicc_host.mjs; returns { stop, done }
const result = await loop.done;                // { status } when the program stops or calls exit()
```

`wasmiccAttachInput(canvas, host)` feeds keyboard and pointer events on the canvas to
`wasm_input.h`. The GPU hosts are separate modules: `wasmiccCreateGpuHost` (`wasm_gpu.h`) and
`wasmiccCreateWebGpuHost` (`webgpu.h`); add their `imports` to the import object as
`wasmicc_gpu` and `wasmicc_webgpu`.

To keep the page responsive, run the program in a Web Worker. Hand the canvas over with
`canvas.transferControlToOffscreen()` and pass the result to the host as `canvas`. The host's
`onResize(w, h)` option reports the canvas size. On the page, call
`wasmiccAttachInput(canvas, { pushEvent: (...args) => worker.postMessage(args) }, { size: () => [w, h] })`
and call `host.pushEvent(...args)` in the worker. `platform/playground/app.mjs` and
`runner.worker.mjs` show all of this in use.

`exportStandaloneHtml({ title, wasmBytes, entry, stdin })` returns one HTML file that contains
the program and runs when opened from disk. It supports the C library and `wasm_gfx.h`, including
frame callbacks; it does not include the GPU hosts or `wasm_js.h`.

### The playground

`platform/playground/` is the editor in the browser, and a worked example of the API above. It is
**C only**: it loads `wasmicc.wasm` and never `wasmicc++.wasm`, and refuses to create C++ files.

- The editor is [CodeMirror 6](https://codemirror.net/) (MIT) with its C mode: syntax colours,
  bracket matching, auto-indent, search (Ctrl+F), undo per file and errors underlined in place.
  It is bundled into `platform/playground/vendor/codemirror.mjs` by
  `node scripts/vendor_codemirror.mjs`, with every bundled package's license next to it, so the
  page loads nothing from other sites. The bundle is about 135 KB gzipped and only the playground
  loads it.
- A project is a tree of files and folders, kept in the browser's private file system. Every `.c`
  file in every folder is compiled and linked together. `#include "x.h"` looks next to the
  including file first, then from the project folder (`-I /project`), so `#include "lib/x.h"`
  works from anywhere.
- Files open in tabs. Files and folders can be created, renamed or moved (rename to a new path),
  deleted, and downloaded one at a time. Files with errors or warnings are marked in the tree and
  the tabs.
- Download (↓ at the top of the file list) saves the whole project as a `.zip`. Import (↑) adds
  files, or replaces the project with a `.zip`. Dropping files, a folder or a `.zip` on the file
  list or the editor does the same. "Open folder" (Chromium only) replaces the project with a local
  folder. Imports keep text files only and skip hidden folders, `node_modules` and `build`.
- The flags box takes any `wasmicc` flags.
- Output is a terminal, as on the command line: when the program reads input it waits, and you
  type into the Output panel. Enter sends the line, Ctrl+D ends input (`EOF`) and Ctrl+C stops
  the program. Pasting several lines sends each one. `stdout` is flushed before every read, so a
  prompt printed without a newline shows before the program waits.
- The other panels: Diagnostics (click one to jump to it), Canvas (shown when the program draws)
  and Memory (shown with `-g`: memory size, stack pointer and a hex view after the run).
- The results sit beside the editor or below it (the button at the right of the results bar). Drag
  the line between them to resize; double-click it to reset. The file panel hides with the button
  at the top left or Ctrl+B. The layout is remembered.
- Every program runs in a Web Worker, so the page never freezes and Stop ends a program that
  never returns. Programs that draw get the canvas as an `OffscreenCanvas`.
- A program in a worker cannot receive messages while it runs, so it cannot simply wait for a
  line from the page. To read input it makes a synchronous request to `__stdin`, which the
  playground's service worker (`sw.js`) holds open until you press Enter. This needs no special
  server headers, so it works on GitHub Pages. Until the service worker has started (the first
  seconds of a first visit) a program reads an empty input.
- Hot reload recompiles and reruns a moment after each edit. "Work offline", in the status bar,
  caches the compiler, every pack and the examples; the compiler and the packs C needs are also
  cached on the first visit.
- Examples: hello world, reading input, structs and pointers, modules and folders, a bouncing ball
  (`wasm_gfx.h`), decoding a PNG with the unmodified `stb_image.h`, a SIMD loop (`-msimd128`)
  and a WebGPU triangle (`-lwebgpu`).

### The site

`node scripts/build_site.mjs` builds the docs site and the playground into `build/site/`:

```
index.html, <section>.html   this file, one page per section
assets/                      site.css, theme.js, highlight.mjs, fonts/
playground/                  the playground
wasmicc/                     the npm package's dist/ folder: compiler, packs, host files
```

The site ships its own fonts, Inter and JetBrains Mono (Latin subset), in `platform/site/fonts/`
with their licenses (SIL Open Font License 1.1). It loads nothing from other sites.

Every URL in the site is relative, so it works at a domain root or under a sub-path such as
`https://<user>.github.io/wasmicc/`. To try it locally:

```sh
node scripts/serve_site.mjs --build    # http://127.0.0.1:8080/wasmicc/ (pass a port to change it)
```

`.github/workflows/pages.yml` publishes `build/site` to GitHub Pages on every push to `main` that
changes the docs or the sources the site is built from. It can also be run by hand.

---

## 9. Host ABI

A compiled program talks to its host through a fixed, versioned set of WebAssembly imports in four
groups: graphics, input, audio and system (clocks, frame callback, key-value storage), plus `env` for
stdin, stdout, stderr and `exit`. The GPU
libraries add optional groups. Values crossing the boundary are only integers, floats and pointers
into linear memory.

Hosts:

- the browser shim, `platform/host_abi/wasmicc_host.mjs`;
- the runner, `platform/host_abi/wasmicc_run.mjs`, which uses the same shim on Node or Bun.

A host that lacks a group the program imports refuses it with one message naming the library.

The same host works for Rust compiled with standard `rustc`: `platform/bindings/` is a small
bindings crate over the four groups.

---

## 10. Debugging

- **Diagnostics** give file, line and column, show macro expansion steps, and suggest a fix where
  there is a likely one (for example a missing `;` on the right line). The compiler recovers and
  reports up to 20 errors by default.
- **`-g`** adds a `name` section and debug records, and makes the program trap with a source
  location on: null pointer use, out-of-bounds access to arrays of known size, stack overflow,
  and use of a stack variable after its function returned. Debug `malloc` traps on invalid and
  double `free`.
- **`-ftrapv`** traps on signed integer overflow.
- Without these flags none of the checks are in the output.
- With `-g`, the playground's Memory tab shows the size of memory, the stack pointer after the
  run and a hex view of linear memory.

---

## 11. Compatibility with GCC and Clang

- The same source builds with `clang --target=wasm32` using the sysroot in `build/dist/sysroot`.
- Struct layout, padding, bitfields, varargs and the stack pointer follow the wasm32 C ABI that
  Clang uses.
- Generated WebAssembly uses only: the 1.0 core, sign-extension, non-trapping float-to-int, bulk
  memory and mutable globals. SIMD only with `-msimd128`.
- Known differences: 64-bit `long double`; flags accepted without effect (section 3); `math.h`
  accuracy (section 5).

---

## 12. Sizes and speed

| File | Size (gzip) |
| --- | --- |
| `wasmicc.wasm` (C) | 59.5 KB (165,700 bytes raw) |
| `wasmicc++.wasm` (C and C++, C++ headers built in) | 97.7 KB (307,453 bytes raw) |
| `libc` pack | 44.8 KB |
| environment headers pack | 3.8 KB |
| `stl-rt` pack (C++ only) | 0.8 KB |
| `wasmicc_host.mjs` | 5.9 KB |
| `wasmicc_embed.mjs` | 5.3 KB |
| power pack (optional) | 17.5 KB |

The base download for C is about 119 KB gzipped.

Program sizes: an empty program is 53 bytes. A hello world with `puts` is 5,845 bytes; one that
calls `printf` is about 16.7 KB, because `printf` always includes the floating-point formatter.

Compile speed, with the browser build: loading the compiler takes under 5 ms; a 300-line program
compiles in 4–10 ms; `stb_image.h` takes 220–285 ms; throughput is about 41,000–52,000 lines per
second.

Run-time speed: on the benchmark set, generated code is on average about 2 to 3 times slower than
GCC/Clang `-O2` native code (copy-heavy code is slower than that).

---

## 13. Building and testing

Source layout:

| Path | Contents |
| --- | --- |
| `core/` | Shared by C and C++: source and diagnostics, preprocessor, lowering, WebAssembly writer, linker, driver. No OS calls. |
| `lang/c/` | The C frontend. |
| `lang/cpp/` | The C++ frontend and C++ headers (experimental). |
| `cli/` | The native command line (the only code that touches the file system). |
| `runtime/` | C library, environment headers, `stl_rt`, SIMD, GPU and WebGPU libraries. |
| `platform/` | Browser embed, host shim and runner, playground, docs site styles, Rust bindings. |
| `scripts/` | Browser build, packs, generators, guardrail checks. |
| `tests/` | `harness.mjs` runs everything; `feature_tests.mjs` is the feature suite. |

Tests:

```sh
node tests/harness.mjs          # everything: corpora, libc, linker, self-hosting, stb_image,
                                # c-testsuite, diagnostics, debug checks, packs, feature suite, sizes
node tests/feature_tests.mjs    # the feature suite only; add a filter, e.g. "c23" or "pp_"
```

The harness needs `zig`, `wasm-tools` and Node on the path, and runs the c-testsuite cases only
if `tests/fixtures/c-testsuite` has been cloned from
[c-testsuite](https://github.com/c-testsuite/c-testsuite). The scripts find the compiler in
`build/<platform>/<arch>/release/`; set `WASMICC_BIN_DIR` to use another folder.

Browser tests need Playwright: `npm ci` and `npx playwright install chromium` in
`tests/browser_deps/`. Then:

```sh
node tests/platform_tests.mjs   # Rust bindings (needs cargo), the docs site and the playground under a sub-path in Chromium
node tests/browser_tests.mjs    # embed API in Chromium
node tests/gpu_tests.mjs        # GPU and WebGPU; needs a real GPU and Chrome (not run in CI)
node tests/webgpu_tests.mjs
node tests/sanitizer_tests.mjs  # GCC or Clang ASan + UBSan build, run over every test program (set CC)
node tests/npm_tests.mjs        # builds the npm package, installs it in a fresh project, uses it from Node and Chromium
```

CI (`.github/workflows/ci.yml`) runs on Windows (zig cc), Linux (GCC) and macOS on Apple silicon
(Apple Clang). Each job builds with warnings as errors, then runs the guardrails, the packs, the
harness, the platform and browser tests, the npm package test, and a CMake build. A separate Linux job runs the
sanitizer check. CI does not run the GPU tests.

Rules for contributions:

- The compiler and runtime: plain C99, no third-party code, no warnings with `-Wall -Wextra`.
- The site and the playground may ship third-party files only as committed copies with their
  licenses next to them (CodeMirror, the fonts), never loaded from other sites.
- No `<stdio.h>` or OS calls in `core/` or `lang/`.
- No C++ concepts in `core/` or `lang/c/`; the C-only build must contain no C++ code.
- The only spellings of the name are `wasmicc` and `WASMICC`.
- The C compiler compiles itself, and that build must give byte-identical output.

To add a feature check, add an entry to the matching `tests/feature_corpus_*.mjs` file with a
status. When something starts working, change its status from `limitation` to `supported` and
update this file in the same change.

---

## 14. Known limitations

- C++ is experimental; see [section 4](#c-experimental).
- Only the first dimension of a VLA may be a runtime value.
- No `_Complex`, inline `asm`, `setjmp`/`longjmp` or threads.
- `-w`, `-Werror` and `-pedantic` have no effect.
- `math.h` transcendental functions: about 12 significant digits.
- Hello world programs are larger than they should be (about 6–17 KB).
- Large files compile slowly (`stb_image.h`: about a quarter of a second).
- Browser testing has covered Chrome only.
- The runner is a Node/Bun script, not a native binary.
- The playground is C only.
