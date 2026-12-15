# wasmicc

wasmicc is a C compiler that turns C source code into WebAssembly. It is small enough to run
inside a web page, so C programs can be compiled and run in a browser tab with nothing installed
and no server involved. The same compiler also runs as a normal command-line program.

There are two builds:

- `wasmicc` compiles C (C99, C11, C17 and common C23 features).
- `wasmicc++` also compiles C++. C++ support is experimental and most of it does not work yet.

## What it does

- Reads C source and writes a `.wasm` file directly. There is no LLVM, Clang or Emscripten inside.
- Includes a small C library (stdio, stdlib, string, math and the other standard headers), a linker,
  and headers for graphics, input, audio, time, storage and calling JavaScript.
- Runs in a browser through a small JavaScript wrapper, or on the command line. Both give the same
  output for the same input.

## How it is built

- The compiler is written in plain C99 with no third-party code. The compiler core does no file or
  OS calls; files reach it through a loader supplied by the host, which is how one codebase works
  in both the browser and the terminal.
- [xmake](https://xmake.io) is the build system (`xmake.lua`). `CMakeLists.txt` is generated from it
  by `scripts/gen_cmakelists.mjs` for people who prefer CMake.
- [Zig](https://ziglang.org)'s `zig cc` (Clang) builds the native and WebAssembly versions of the
  compiler and is the reference compiler the tests compare against.
- [Node.js](https://nodejs.org) runs the build scripts, the browser-side JavaScript and the tests.
  `wasm-tools` validates output; `wasm-opt` (Binaryen) shrinks the browser build when present.

## Trying it

See [docs.md](docs.md) for building, the command line, what the language and library support,
using it from a web page, and the known limitations.

Quick start, with xmake, Zig and Node installed:

```sh
xmake f -m release --toolchain=zigcc
xmake
node scripts/build_packs.mjs
```

Then compile and run a program:

```sh
build/windows/x64/release/wasmicc hello.c -o hello.wasm
node platform/host_abi/wasmicc_run.mjs hello.wasm
```

(The output folder is `build/<platform>/<arch>/release`.)

To try the docs site and the in-browser playground (C only): `node scripts/serve_site.mjs --build`,
then open `http://127.0.0.1:8080/wasmicc/`.

## License

MIT. See [LICENSE](LICENSE). `tests/fixtures/stb_image.h` is by Sean Barrett and keeps its own license (public domain or MIT).
