# Azur
Compiled language, Lua-style syntax, .azr files.
Compiler written in C (C17) with LLVM, for Linux and Windows.
docs/spec.md is the reference. If the code and the spec disagree, say so.
Everything in the repository is in English: code, comments, error messages, docs, tests,
examples, commit messages.

## Architecture
- One file = one step. In src/:
  - main.c: command line, chains the steps.
  - linker.c, with linker_linux.c or linker_windows.c: runs the linker.
  - system_linux.c, system_windows.c: files, folders, other programs. Same system.h.
  - memory.c: memory allocation for the compiler.
  - lexer.c: text → tokens.
  - ast.c: tree nodes, creation, printing and freeing.
  - types.c: creation, comparison and freeing of types.
  - parser.c: tokens → tree.
  - modules.c: loads the program file and the files it imports.
  - checker.c: names and types. Helped by suggestions.c, captures.c and
    nil_tracking.c.
  - codegen.c: tree → object file.
  - format.c: azur fmt, tidies up a source file.
  - diagnostic.c: every error message.
  - packages.c: azur init, add, remove, install and update.
  - project.c: reads and writes azur.toml and azur.lock.
  - source.c: where packages come from (git, local folder).
  - lsp.c: azur lsp, the server for the editors. Helped by documents.c (open files),
    names.c, describe.c, cursor.c, completion.c, rename.c, locations.c, json.c.
  - text.c: a text built piece by piece.
  - files.c, sha256.c, version.c: files and folders, fingerprints, version numbers.
- runtime/prelude.azr: functions provided by Azur, written in Azur.
- runtime/std/*.azr: what `import "std/..."` gives: json, file, math, time,
  os, terminal, coroutine, http, websocket.
- runtime/runtime.c: linked into every Azur program (print, runtime errors).
- runtime/library.c: the C part of runtime/std (files, time, random numbers).
- runtime/coroutine.c: the C part of std/coroutine. switch_linux.c, switch_windows.c: its stacks.
- runtime/platform_linux.c, platform_windows.c: what the runtime asks of the system.
- runtime/keyboard.c, keyboard_linux.c, keyboard_windows.c: the C part of std/terminal.
- runtime/network.c: the C part of std/http and std/websocket, the only file that uses libcurl.
- Makefile: build, tests, Valgrind.
- windows/: manifest, installer and libraries given with azur.exe.
- release/: makes the files that users download. docs/releasing.md: how to publish a version.
- packages/discord/: the discord package. examples/discord_bot/: its bot.
- editors/vscode/: the VS Code extension, a client of azur lsp. .github/workflows/: tests at each push.
- examples/: programs to try. benchmarks/: comparison programs and their results.

docs/architecture.md gives the path of a program through the compiler, and "how to add a
keyword, an operator, a type". Keep it up to date.

## Readable code
- One person must be able to maintain and change all of it alone. When in doubt, choose the
  solution that is easiest to understand, not the cleverest one.
- Short functions (aim for 40 lines at most), one job each.
- Explicit names.
- Comments explain why, not what the line already says.
- At the top of each file: its role, what it receives, what it produces.
- No complex macros, no mutable global variables.
- No dependency other than LLVM and libc. std/http and std/websocket may use
  libcurl, linked only into the programs that import them.
- Every LLVM call stays in src/codegen.c.

## Changes
- v1.0 is published. Nothing listed in docs/v1-freeze.md may break before a 2.0.
- A change updates the compiler, a test and the spec.
- Unclear point: the simplest solution, close to Lua and compatible with a
  future Luau transpiler. Write it in docs/decisions.md with its reason.
- One commit per feature. Keep docs/progress.md up to date.
- Never force-push, never move a published tag.

## Tests
- Compile with -Wall -Wextra -Werror.
- make test and make asan green before each commit, make valgrind before each tag.
- Never weaken or remove a test to make it pass.
- Zero leaks in our code under Valgrind. No leak in compiled programs, even with return or
  break in the middle of a loop.
- Before each tag: a review (bugs, leaks, overcomplicated code), then fixes, then a 10-line
  summary in docs/progress.md. Run benchmarks/measure.py again, and report any slowdown
  above 5 %. docs/releasing.md: how to publish.
