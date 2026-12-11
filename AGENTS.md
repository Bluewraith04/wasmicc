# `wasmicc` Agent Guidelines

## Commit Messages

- Write a short, plain, direct single-line subject that states what the commit contains.
- Follow the subject with a blank line and a single short paragraph (3–5 sentences) giving concrete detail in plain, direct English.
- Do not use internal tracking words such as `phase`, `milestone`, `checkpoint`, `M1`–`M5`, or `CP` that require prior context to understand.
- Avoid unnecessary technical jargon when simpler words say the same thing clearly.

## Project Guardrails

- **Naming**: Use only `wasmicc` (all lowercase) and `WASMICC` (all uppercase) across filenames, symbols, macros, comments, and build scripts.
- **Language & Dependencies**: Write the compiler in plain C99 with zero third-party dependencies and zero compiler warnings (`-Wall -Wextra`).
- **No OS Calls in Core or Frontends**: Do not include `<stdio.h>` or call operating-system or file-system APIs anywhere in `core/` or `subprojects/`. All file reads go through the host's virtual loader interface.
- **C and C++ Separation**: Keep `core/` and `subprojects/c/` free of C++ concepts and symbols.
- **Build & Docs**: Build with `xmake` (`zigcc` toolchain on this machine). `docs/` is gitignored and holds the project specifications and status checklists.
