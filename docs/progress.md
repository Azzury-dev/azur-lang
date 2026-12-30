# Progress

To resume: read `CLAUDE.md`, `docs/spec.md`, `docs/architecture.md`, then
this file. `git log` gives the detail of what is done.

## Done

- v0 (tag `v0`).
- v0.1 (tag `v0.1`): errors in JSON, `for` and `break`, `float`, `string`.
- v0.2 (tag `v0.2`): structs, `T?`, arrays, methods, `extern`.
- Comparative test with Python and JavaScript (`docs/benchmarks.md`).
- Examples to try in `examples/`.
- v0.2.1 (tag `v0.2.1`): strings, keyboard, file `local`, infinite recursion.
- Test with fresh AIs, two rounds (`docs/ai-test.md`).
- Speed of `strings` and `structs`: at the level of JavaScript or better.
- v0.3 (tag `v0.3`): `error`, `pcall`, contracts, `--release`, modules.
- v0.4 (tag `v0.4`): dictionaries, `pairs`, `ipairs`, `weak`, `any`, `type(x)`, `azur fmt`.
- v0.5 (tag `v0.5`): project in English, functions as values, library, shorthands.
- v0.6 (tag `v0.6`): packages.
- v0.7 (tag `v0.7`): C pointers and callbacks, coroutines, HTTP and WebSocket.
- v0.8 (tag `v0.8`): installation, README, VS Code, automatic tests.
- v1.0-rc1 (tag `v1.0-rc1`): Discord package, test with AIs, full review.
- v1.0-rc2 (tag `v1.0-rc2`): `==` between a `T?` and a `T`, redefining what Azur provides.
- v1.0-rc3 (tag `v1.0-rc3`): a variable can have the name of a function provided by Azur.
- v1.0-rc4 (tag `v1.0-rc4`): reserved words, tables of options for HTTP and WebSocket.
- **v1.0** (tag `v1.0`), 28 December 2026: the same code as `v1.0-rc4`, tried by Azzury with the real
  Discord. A GitHub release holds the VS Code extension.
- v1.1-rc1 (tag `v1.1.0-rc1`): Windows, automatic releases.
- **v1.1.0** (tag `v1.1.0`), 29 December 2026: the same code as `v1.1.0-rc1`, whose installer Azzury
  tried on a real Windows, in a folder with a space.
- v1.2-rc1 (tag `v1.2.0-rc1`): language server `azur lsp`, VS Code extension that uses it.
- **v1.2.0** (tag `v1.2.0`), 29 December 2026: the compiler of `v1.2.0-rc1`, tried by Azzury in VS Code. In the
  extension, the list of suggestions now opens while typing even with an AI assistant.

## Summary of v0.5

1. The whole project is in English. The error codes did not change.
2. Functions are values: `(int) -> bool`, anonymous functions, `local function`, captures.
3. Captured variables that change live in a counted box; the others are copied. No leak.
4. Library without import: `sort`, `trim`, `contains`, `insert`, `filter`, `format`...
5. Library with import: `std/json`, `std/file`, `std/math`, `std/time`.
6. An unused function does not make the executable bigger: 17 KB for an empty program.
7. Shorthands: `+= -= *= ..=`, `` `Bob has {hp} HP` ``, `x or value`, `continue`.
8. `azur fmt` writes `x += 1` in place of `x = x + 1`.
9. The review found 9 defects, all fixed and tested. The most serious: an `ok` of `pcall`
   changed by a closure, and a parameter changed by a contract.
10. No slowdown measured on the five programs of `benchmarks/`.

## Summary of v0.6

1. `azur init`, `add`, `remove`, `install` and `update`. Guide: `docs/packages.md`.
2. A package comes from `user/repo`, a git address or a folder, with `@version`.
3. `azur.toml` describes the project, `azur.lock` notes the commit and a fingerprint.
4. `import "pkg/colors" as colors`. `std/` and `pkg/` are reserved.
5. One version per package, the highest asked for. A conflict says who asks for what.
6. Nothing runs during the installation, and nothing is written elsewhere. Files that differ
   from `azur.lock` are refused, a package cannot leave its folder nor hide a C library.
7. After `azur install`, everything compiles offline.
8. `source.c` is the only file that knows where packages come from.
9. The review found a crash with a cycle of packages, a way out through `std/..` and projects
   left half changed. The choice of versions and the installation were rewritten.
10. No slowdown measured on the five programs of `benchmarks/`.

## Summary of v0.7

1. `extern`: `c_pointer` for the addresses of C, and Azur functions given to C.
2. `import "std/coroutine"`: `create`, `resume`, `yield`, `status`, as in Lua.
3. An error goes through `resume` and is caught by `pcall`. Infinite recursion is detected.
4. An abandoned coroutine is freed with everything it holds. No leak.
5. A round trip between two coroutines: 0.5 microsecond. A creation: 1.1.
6. `import "std/http"`: `get`, `post`, `request`. Certificates are always checked.
7. `import "std/websocket"`: `connect`, then `send`, `receive`, `close`.
8. Only the programs that import one of these two need libcurl.
9. The review found 10 defects: a field that gave access to the memory of the runtime, a timeout
   ignored, no limit on what a server can send, messages lost by `close`...
10. No slowdown measured on the five programs of `benchmarks/`.

## Summary of v0.8

1. `make install` puts `azur` in `~/.local`, without sudo. It works from any folder.
2. `make uninstall`, and `PREFIX` for another folder.
3. `azur --version` and `azur --help`.
4. `README.md`: example, installation, benchmarks, limits, and the help of an AI.
5. MIT license.
6. `editors/vscode`: colors, and errors when a file is opened or saved. `make vscode` builds
   the file to install.
7. GitHub Actions runs `make test` and `make asan` at each push, in an Arch Linux container.
8. The review found an extension that VS Code removed, old errors that came back, and a test
   that failed 2 times out of 100. Valgrind found a `receive` that outlasted its timeout.
9. The tests run as an ordinary user: root ignores the permissions of the files.
10. No slowdown measured on the five programs of `benchmarks/`.

## Summary of v1.0-rc1

1. `packages/discord`: slash commands, reconnection, limits of Discord respected.
2. `examples/discord_bot`: the same `/ping` bot in Azur, JavaScript and Python.
3. Tested with an imitation of Discord on this computer. The token only comes from
   `DISCORD_TOKEN`, and is never shown nor written.
4. Test with AIs: 8 hard exercises on several files, 1.48 times the lines of Python.
5. Fields can be called `type`, `as`, `match`... like in JSON data.
6. The full review found no leak nor wrong result, but a crash of `azur check` on an unknown
   type before a method, and a check that never ended with many linked types.
7. Also fixed: dictionaries that became very slow with some `int` keys, two `azur add` at the
   same time, and a loss of `azur.toml` if the computer stopped at the wrong time.
8. `checker.c` is cut in four files. One helper replaces three copies in `codegen.c`.
9. `docs/v1-freeze.md`: what v1 freezes, and what to change before.
10. No slowdown on the five programs of `benchmarks/`. Reading a small dictionary with `int`
    keys costs up to 5 % more, the price of the repair in 7.

## Summary of v1.0-rc2

1. `==` and `~=` work between a `T?` and a `T`: `nil` is simply different.
2. They work for every type, in both directions. Two `T?` still cannot be compared together.
3. `not x == 5` with a `T?` gets the usual advice: `not (x == 5)` or `x ~= 5`.
4. A file can redefine a function or a method that Azur provides, even `print` or `error`.
5. The other files and the library keep the one of Azur.
6. A redefined method cannot be exported (E0188). A redefined function can.
7. Not covered: a variable still cannot have the name of a provided function.
8. Specification, guide for AIs, architecture and decisions updated.
9. The review found no wrong result and no leak, only messages and docs to correct.
10. No slowdown on the five programs of `benchmarks/`.

## Summary of v1.0-rc3

1. A variable or a parameter can have the name of a function provided by Azur: `local char = 1`.
2. It hides this function until the end of its block, as in Lua.
3. `local char = char(65)` works: the value is computed before the variable exists.
4. Calling such a variable is an error (E0175), unless it holds a function.
5. The name of a function of the same file is still refused (E0120).
6. `pairs` and `ipairs` in a `for` do not change, nor the names of the types.
7. The other files and the library are not affected.
8. Only `checker.c` changed: `check_variable_name` and `is_variable_call`.
9. Four old error tests expected the refusal: they now expect the new rule.
10. Two rare cases remain where a new name in Azur breaks a program: see `docs/v1-freeze.md`, 1.

## Summary of v1.0-rc4

1. `match`, `enum`, `const`, `repeat` and `until` are reserved for a future version (E0037).
2. `match`, `enum` and `const` can still name a field, as the other words that Lua does not have.
3. `goto` is not reserved. `continue` already existed.
4. `http.request(url, { method = "PUT", body = text, timeout = 5.0 })`: every field is optional.
5. `websocket.connect(url, { headers = h, timeout = 5.0 })`: it had the same problem.
6. `http.get`, `http.post`, the rest of `std/` and the discord package did not need it.
7. `json.encode` refuses a table with the keys `7` and `"7"`, which would write the same key twice.
8. An empty table still gives `[]` in JSON: see `docs/v1-freeze.md`, 6.
9. `docs/packages.md` says how to change a package without breaking programs.
10. Everything in `docs/v1-freeze.md` is decided. The rest can come after v1.

## Summary of v1.1-rc1

1. Azur works on Windows 10 (1903) and 11, x86-64, with the same tests as on Linux.
2. azur.exe needs neither MSYS2 nor a C compiler: it comes with LLVM, a linker and the libraries.
3. The programs are a single `.exe`, with `std/http` too. The certificates are those of Windows.
4. What depends on the system is in pairs of files, behind the same `.h`: see `docs/architecture.md`.
5. A Linux archive with LLVM and libcurl inside, tried on Ubuntu 22.04, the latest Ubuntu and Fedora.
6. A tag `v*` publishes the installer, the `.zip`, the `.tar.gz`, the `.vsix` and `SHA256SUMS`, only if
   every test passes on both systems. A tag `-rc` gives a pre-release: `docs/releasing.md`.
7. The installer needs no administrator rights, and gives back the `PATH` when it is uninstalled.
8. `azur fmt`, `add` and `remove` keep the line endings of Windows.
9. The two reviews made 25 remarks, among them: `azur fmt` cut a file with a zero byte, a package
   could make Windows contact another computer, Ctrl-C lost during a compilation, a PATH not
   exactly restored. All are fixed, except the terminal left in UTF-8, in the known limits.
10. No slowdown on the five programs of `benchmarks/`.

## Summary of v1.2-rc1

1. `azur lsp`: a language server, with the lexer, the parser and the checker of `azur check`. No dependency.
2. Suggestions by type, documentation, help on the parameters, definition, renaming, formatting, errors live.
3. It works on incomplete code: `bob.` gives the fields and the methods of `bob`.
4. The VS Code extension uses it on Linux and Windows, with snippets. Without azur, or with an old one, the colors
   and the snippets stay, and one message says what to do.
5. `docs/editors.md`: Neovim, tried with 0.13, and Zed, not tried.
6. 1,000 lines: from 6 to 47 ms between a change and the answer, on the computer of Azzury. Memory is stable.
7. Tests: an imitation of an editor, thousands of files cut at random, also with AddressSanitizer.
8. A crash of `azur check` found on the way, already in v1.1.0: `local ok, r, m = pcall(f)` if `f` returns nothing.
9. The review made 16 remarks, all fixed. The most serious: a renaming that changed the meaning of a program, a
   wrong `azur.toml` that stopped everything, an `import` that made Windows contact another computer.
10. `make -j8 test` runs the tests together: 3 min 30 instead of 9 min on Windows. No slowdown on `benchmarks/`.

## Summary of v1.3

1. `std/os`: `os.exit(code)`. An error that nothing catches gives 1, and `azur run` passes the code on.
2. `"abc":upper()` without parentheses, `type Rows = {{int}}` for another name of a type.
3. `enum` and `match`: a missing case, a repeated one or a wrong number of values does not compile.
4. An `enum` can contain itself, and `print` writes it: `Circle(2.0)`, `Empty`.
5. `case` is not a keyword: a v1.0 program can keep a variable with this name.
6. `std/terminal`: `read_key()`, with a limit of time for games. Tested in real terminals on both systems, Ctrl-C
   and Ctrl-Z included.
7. `azur fmt`, `azur lsp` and the VS Code extension know all of it. VS Code places `case` and `end` while typing,
   tried in the real one.
8. The review found no wrong code in `enum` and `match`. The most serious: on Linux, a Ctrl-C in the middle of a
   key was lost.
9. The other defects are fixed too, except the rare ones, written in the known limits.
10. No slowdown on `benchmarks/` compared with v1.2.0.

## In progress

v1.4, on the branch `v1.4`: only additions. Neither merged nor published without the agreement of Azzury.

1. Done: `os.print_error(text)`.
2. To do: `t:slice(i, j)`.
3. To do: an `any` table, for example from `json.decode`, converted to a type. An error gives the path of the field.
4. To do: `azur init` writes `CLAUDE.md` and `AGENTS.md`, with the guide for AIs.

None of these existed in v1.3. `azur init` did, without these two files.

## Before that

v1.3, on the branch `v1.3`. Not to be published without the agreement of Azzury.

1. Done: `std/os` and `os.exit(code)`, exit codes tested.
2. Done: `"abc":upper()` without parentheses.
3. Done: `type Rows = {{int}}`, another name for a type.
4. Done: `enum` and `match`, syntax approved by Azzury. A `match` that forgets a case does not compile.
5. Done: `std/terminal` and `read_key()`, then its limit of time: `read_key(0.05)`.
6. Done: indentation of `case` and `end` in VS Code.
7. Next: `v1.3.0-rc1`, that Azzury tries before `v1.3.0`.

## To do

- Put `packages/discord` in its own repository.
- Try Zed, or write a real extension for it with a Tree-sitter grammar.
- After v1.2: transpiler to Luau, compiler written in Azur.
- Have the recent choices in `docs/decisions.md` validated.
- Comparative test with Rust, which is not installed.

## Known limits

- Two tables that refer to each other are never freed, unless one of the two
  fields is `weak`. An `any` table that contains itself never is.
- Emptying a large dictionary by always removing its first key with `pairs` is slow.
- A `pcall` in the program slows down function calls: 18% on `fib(40)`.
- An `any` cannot contain a struct, nor a typed array or dictionary.
- `azur fmt` does not break lines that are too long.
- An infinite recursion gives a message without line or column.
- An enum that carries an array or a dictionary of itself can be in a cycle, never freed: `weak` only marks
  the field of a struct.
- Tens of thousands of aliases that use each other in a chain stop the compiler (stack, or time).
- `read_key` on Linux: without a limit of time, what is typed between two calls is shown. `kill -9` during a
  wait leaves the terminal without echo (`reset` repairs it). On Windows, the window of Git Bash is not a terminal for the programs: it
  waits for Enter.
