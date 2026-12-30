# Compiler architecture

State: v1.2.

## Tools used

Versions checked on 24 December 2026: LLVM 23.1.7, GCC 16.2.1, glibc
2.44+r95, Valgrind 3.25.1. The LLVM API changes between
major versions: if `codegen.c` no longer compiles after an update, first compare
with `llvm-config --version`.

On Linux, programs are assembled by `cc` (GCC), which must therefore be installed. On Windows, by
`ld.lld.exe`, given with azur.

## The path of a program

```
file.azr → main.c → modules.c → lexer.c → parser.c → checker.c → codegen.c → linker → executable
```

1. **modules.c**, called by main.c, reads `prelude.azr`, the program's file and all
   those it imports. Their text stays loaded until the end, because the tokens point
   into it instead of copying it.
2. **lexer.c** splits the text. Each call to `lexer_next` returns a `Token`:
   its kind, its text, its line, its column and its value if it is a number.
   Spaces and comments disappear here.
3. **parser.c** asks for the tokens one by one and builds the tree described in
   `ast.h`: a `Program` contains `Module`s (one per file). A `Module` contains
   `Structure`s (declared types), `Function`s and its `local`s. A `Function` contains
   `Statement`s, which contain `Expression`s.
   A module always comes after those it imports: the prelude is first, the
   program's file last. The checker and the code generator follow this order.

4. **checker.c** checks names and types, and completes the tree: each
   `Expression` gets its `type`, and each use of a variable points
   to its declaration (`Variable`). These fields are marked `[checker]` in
   `ast.h`. The code generator therefore has no variable name to look up.

5. **codegen.c** translates the tree into LLVM code, has LLVM check it
   (`LLVMVerifyModule`), optimizes it and writes an object file `.o`.

6. **linker.c** runs the linker, which assembles this `.o` and `runtime.o` into an executable.
   `runtime.o` comes from `runtime/runtime.c`. It and `prelude.azr` must stay next to
   `azur`.

The commands are in the `commands` table of `main.c`.

## Reading the tree

`build/azur --tree file.azr` shows how your code is understood. Each
operation is in parentheses: `1 + 2 * 3` is printed `(1 + (2 * 3))`. An
`elseif` is printed as an `if` in an `else`, because that is how it is stored.

## The parser

- One function per grammar rule, with the rule in a comment.
- The precedences are all in `binary_precedence`.
- At the first syntax error, the current token becomes the end of the file:
  all the functions in progress finish by themselves. A single syntax error
  is therefore reported per compilation.
- For an editor (`is_tolerant`), it goes on after an error: it skips to a line where a statement or
  a declaration can start again. See "The language server".
- The tree has at most `AST_MAX_DEPTH` levels (`ast.h`). Beyond that, error E0019
  prevents the recursive functions from exhausting the stack. `enter_level` counts
  parentheses and blocks, `update_height` the long chains `1 + 1 + ...`.

## The checker

Three small files help `checker.c`, through `checker_internal.h`: `suggestions.c` (did you
mean ...?), `captures.c` (variables used by an anonymous function) and `nil_tracking.c`
(which `T?` cannot be nil here).

- A type written in the source is first a simple name (`TYPE_NAMED`).
  `resolve_type` replaces it with what it designates. Always compare two types with
  `same_type`, never with `==`.
- `type Rows = {{int}}` is a `Structure` with an `alias`, and no fields. `use_structure` makes each use
  of this name the same type as the alias (`types_follow_alias`), so the other rules see no alias.
  `Type.alias` only remembers what was written, for `azur lsp`.
- An `enum` is a `Structure` too, and so is each of its `cases`: their fields are the values they carry.
  The parser sees `Shape.Circle(2.0)` as a call, and `Shape.Empty` as a field. `check_case_value` makes an
  `EXPRESSION_CASE` of them. A `match` is a statement whose body is a list of `STATEMENT_CASE`.
- A table `{ ... }` does not say its type: `check_value_as` gives it that of
  the place where it goes (variable, field, argument or returned value).
- A method is a `Function` whose `receiver` is not `NULL`. In a call
  `bob:heal(20)`, `bob` is simply the first argument: the code generator
  therefore treats methods like other functions.
- An `extern` function is a `Function` without a body, with `library`. Seen from Azur, it
  takes `int`s and `string`s (`type_to_c`, `type_from_c`). The code generator converts in
  `call_extern`, and `linker.c` adds `-lNAME` to the linker.
- For an Azur function given to C, `generate_callback` creates a function with the types of C,
  which converts them and calls the Azur one. `Program.has_callbacks` says that an `extern` call
  can then fail: it is followed by `leave_if_failed`.
- `expect_type` accepts a `T` or `nil` in place of a `T?`, and notes the conversion in
  `converted`. The code generator does it in `convert_to_optional`.
- The `nil` tracking is in `is_not_nil`, a bool per variable. `learn_from` reads a
  condition, `save_not_nil` and `merge_not_nil` handle the branches of an `if`,
  `forget_assigned` prepares the loops.
- A file `local` is a `Variable` with `is_global`. Any called function can
  modify it: the code generator therefore treats it like a field, and the `nil` tracking ignores it.
- A call with missing `T?` arguments is completed with `nil`s (`check_arguments`).
- Two passes: the signatures of all the functions, then their bodies. A
  function can therefore be called before its definition. Signature errors
  come out first.
- `print`, `int`, `float`, `string`, `error` and `type` are in `builtin_names`, and their rules in
  `check_builtin_call`. The code generator translates them in `generate_builtin_call`.
- What is faulty gets `TYPE_UNKNOWN`, which all the rules accept
  silently. This is what avoids cascading errors: a new rule must
  go through `expect_type`, or ignore `TYPE_UNKNOWN` itself.
- The visible variables form a list, the most recent first. The
  first one found is therefore the right one, and `leave_block` removes those of the block.

## The code generator

`build/azur --llvm file.azr` shows the LLVM code before optimization. Try it
on a small program while reading `codegen.c`.

- Each variable has a slot in memory (`alloca`), reserved at the start of the
  function. The optimizer then turns them into registers.
- `if`, `while`, `and`, `or` create blocks. `continue_in` chooses the block where
  the rest of the code goes. After a `return`, a block is finished: `block_is_finished`.
- The value of an `enum` is an object like a struct, with the number of its case before its fields. A case
  without values is a constant (`case_constant`). `match` is an LLVM `switch` on this number, and
  `enum_text` writes the function that gives the text of an enum, only if a program needs it.
- A `for` counts its turns in advance (`generate_for_bounds`). Testing `i <= end`
  at each turn would make `i` overflow when the end is the largest `int`.
- `fail_if` adds a check: if the condition is true, the program calls
  a function of `runtime.c` that reports the error, then leaves the function.
- `generate_binary` chooses between `generate_float_operation` and
  `generate_int_operation` according to the type of the left side.
- An Azur function `f` is called `azur_fn_f` in the executable, and those of the
  runtime `azur_rt_...`. No name can therefore clash with those of C.
  Only an `extern` function keeps its real name: `main` and `azur_...` are
  forbidden for it.
- An "internal compiler error" (E0904) is a fault of `codegen.c`, not
  of the Azur program.

## Shortcuts

- `x += 1`: the parser builds the tree of `x = x + 1`. For `t[i] += 1`, the left side is a
  node `EXPRESSION_OLD_VALUE`: the code generator computes `t` and `i`, reads the element,
  then stores it, so `i` is computed only once.
- `` `a {b}` ``: a single token for the lexer. The parser goes back to its start and asks for
  its pieces (`lexer_next_piece`). It is translated like `..`: all the pieces are glued at once.
- `x or value`: same node as the ordinary `or`. The type of the left side tells them apart
  (`has_default` in the checker, `generate_default` in the code generator).

## Functions as values

A function used as a value is an object, the **closure**: the address of the code, then the
captured variables. The code receives this object as its first argument (`call_azur`).

- The checker reads the body of an anonymous function where it is written, so it sees the
  variables around it. `capture_variable` notes each one in the list `captures`: `outer` is
  the variable outside, `inner` the one inside. If the function is itself inside an
  anonymous function, that one captures the variable too.
- A captured variable that nobody modifies is copied into the closure. If it is modified, the two
  functions must see the same one: it lives in a counted object, the **box** (`is_shared`,
  `create_box`), that each owns. `is_shared_name` decides this at the declaration, by looking for
  the name in the whole function.
- `is_not_nil` and `is_assigned` are only up to date in the variable of the author:
  `variable->declared`.
- After `local function f`, `f` seen from its body is the closure itself (`self`), not a
  capture: it would keep itself alive.
- A function used by its name has a constant closure (`generate_named_value`).
- `generate_lambda_code` translates the body in the middle of the function around, then
  restores the state of the code generator.

## Dictionaries

`Dictionary` (`runtime.c`) keeps its keys and values in `entries`, in insertion order. `slots`
says where to find a key in `entries`. Removing a key only marks its slot. When
`entries` is full, `grow_dictionary` copies the slots still in use.

`codegen.c` receives the address of a value, then reads or writes it itself: `runtime.c` does
not need to know its type. `for ... in` stores the table in a hidden variable,
`statement->collection`, which keeps it alive during the loop.

## The weak fields

A struct targeted by a `weak` field (`has_weak_users`) has a hidden field after the header. It
holds a `Weak` object (`runtime.c`), created on first use. The `weak` field
holds the address of this object and not that of the struct: `field_content` prepares it,
`azur_rt_weak_target` finds the struct again. When the latter dies, its `destroy` function calls
`azur_rt_forget_target`, and all its `weak` fields become `nil`.

## The any values

- An `any` is the address of an `Any` object (`runtime.c`), which holds the kind of the value and
  the value. `nil` is the null address.
- `expect_type` (`checker.c`) accepts an `any` in place of a simple type, or the reverse, and
  notes the conversion in `Expression.converted`. `ast_value_type` gives the type after it:
  **the code generator must use it** instead of `expression->type` for an operand.
- `convert_to_any` and `convert_from_any` (`codegen.c`) do the conversion.
- An `any` table is a `Dictionary` of type `type_any_table`. `x.name` therefore follows the same
  path as `d["name"]`: `generate_lookup`.

## azur fmt

- `format.c` does not follow the usual path: `modules_load_alone` reads a single file and the
  parser checks that it is well written, then `format_source` starts again from the tokens.
- `token_indent` chooses the indentation of a line, `needs_space` the space between two tokens.
  Neither looks at the starting spaces: running `azur fmt` again therefore changes nothing.
- A new keyword that opens a block is added in `is_opener` and in `starts_block` (`cursor.c`), and a new operator between
  `TOKEN_PLUS` and `TOKEN_ASSIGN` needs nothing.
- `replace_file` (`main.c`) writes a neighboring file, then renames it.

## Modules

- `load_import` (`modules.c`) loads a file just before the one that imports it.
  `is_loading` is true as long as its own imports are not loaded: coming back to
  such a file is a cycle.
- The parser recognizes `player.create()` and `player.Player` because it already knows the imports
  of the file. The call keeps the module name in `Expression.module`, the type in
  `Type.module`.
- `is_visible` (`checker.c`) decides whether a name written without a module can designate a function.
  `find_imported_function` and `find_imported_structure` look for those written with one.
- `locate_import` finds the file: beside the importer, in the library for `std/`, or in the
  package for `pkg/`. `Module.package_folder` then forbids leaving this package.
- Two functions with the same name in two files do not clash: LLVM renames the second.

## Packages

`packages.c` contains the commands. They all follow the same path: `resolve` chooses the
versions, in rounds, until a round changes nothing; `install` renames the packages and the two
files into their place, or undoes everything. The comment at the top of the file says more.

- `source.c` is the only file that knows where packages come from. To add a central registry:
  a new form of address in `source_parse`, and its case in `source_fetch` and `source_latest`.
- `files.c` copies, deletes and hashes folders. `system.h` starts git, without a shell.

When compiling, `packages_check` compares each imported package with `azur.lock`.
`tests/run_packages.sh` plays all this with git repositories in `build/`, without Internet.

## Coroutines

`runtime/std/coroutine.azr` checks, `runtime/coroutine.c` does. Each coroutine has its stack, and
`switch.h` goes from one to the other: `swapcontext` on Linux, the Fibers on Windows. To free an abandoned one, `cancel` makes its `yield`
return with `azur_rt_has_failed`: each function in progress releases its objects, as for an error.
`is_cancelled` prevents a `pcall` from stopping this error.

## Network

`runtime/network.c` calls libcurl. A `Connection` starts like any object, with a counter and a
`destroy` function: Azur sees a table of type `Handle`, frees it like the others, and `destroy`
closes the connection. `tests/run_network.sh` starts a server in Python on this computer.

## Memory

A struct, an array or a `string` created at run time is a counted object: `Object` in `runtime.c`. Its
count gives the number of places that own it. The code generator follows
three rules:

1. Reading a variable of the function **borrows** its object, without touching the count. A
   variable shared with an anonymous function is treated like a field.
2. Any other expression gives an **owned** object: it must be stored or
   released. `generate_operand` and `release_operand` make this choice for you. A field
   or a file `local` is also borrowed, but only if no call can modify it before its
   use (`contains_call`).
3. To store or return a value, use `generate_owned`, which always owns
   the result.

`release_variables` releases the variables of a block. A `return` releases all those
of the function, a `break` those of the loop. Arguments are borrowed during
the call, so a parameter is not released, unless it is modified in the function.

Strings written in the code have a negative count, and are never released.

`generate_counting` writes `.retain` and `.release` itself in LLVM, for speed. When a
count reaches zero, `.release` calls `azur_rt_destroy`, in `runtime.c`.

A struct starts in memory like `Object`, then come its fields
(`struct_layout`). If it contains objects, `create_destroy` produces the function
that releases them. Dead objects wait in a list (`azur_rt_drop`) instead of
being freed one inside another: a long linked list therefore does not empty the stack.

An array is an `Array` in `runtime.c`: length, capacity and address of the values.
The produced code reads these fields directly (`array_layout`), so that `t[i]` is
fast. If you change `Array`, also change `declare_array_functions`.

A counted `T?` is the same address, null for `nil`. For `int?`, `float?` and `bool?`,
it is a pair: a bool that says whether the value exists, then the value.

**Known limit**: two tables that refer to each other are never freed,
unless a `weak` field breaks the cycle. An `any` has no `weak`.

## Run-time errors and pcall

An error calls an `azur_rt_...` function of `runtime.c`, which ends in `raise_error`.
Without a `pcall` in progress, the program stops there. Otherwise:

1. `raise_error` keeps the message, sets `azur_rt_has_failed` to true and returns.
2. The produced code jumps to the block given by `failure_block`. This block releases an object, then jumps
   to the one that releases the previous one, and so on: objects of the current computation, then
   variables. The last one does a `return` without a real value.
3. The caller reads `azur_rt_has_failed` right after the call (`leave_if_failed`) and does
   the same, up to the function that contains the `pcall`.
4. `azur_rt_end_pcall` sets the variable back to false and gives the message.

The objects of the current computation are in the `held` list of the code generator. `generate_operand` and
`release_operand` keep it up to date. **If you keep an owned object while code that
can fail runs, surround it with `hold` and `let_go`**, otherwise an error will lose it. Then add
the case to `tests/programs/pcall.azr`.

Without any `pcall` in the program, `leave_if_failed` produces nothing.

`generate_contracts` translates a contract like an `if` that reports error E0212: the
`requires` at the start of the function, the `ensures` before each return.

## The runtime

`runtime.c` contains `print`, the run-time errors and the real `main`, which
calls `azur_start`. Produced by `generate_start`, it computes the file
`local`s then launches the program's `main`.

`prelude.azr` contains the functions provided by Azur, written in Azur. The checker
shows them to all files, and only those that are used are translated.

A method of the library for `{T}` or `{[K]: T}` is **generic** (`is_generic`). It is only read, neither
checked nor translated. When `find_or_create_method` meets a new receiver, for example `{int}`,
`parser_parse_instance` reads its text again with `int` in place of `T`. This gives an ordinary
function, placed just after the generic one: the next calls find it like any other. A program
cannot write one: `T` would be an unknown type there.

A file can redefine what Azur provides. `find_function` and `find_method` (`checker.c`) look first
in the current file, then in the others. The library is not affected: a generic method is checked
as a part of the prelude, which only sees the methods that a file exports with their struct, and
never calls one.

A variable can also hide a function of Azur: `is_variable_call` looks at the variables before
`find_function`. `check_variable_name` only refuses the names of the functions of the file.

The files of `runtime/std/` are ordinary modules, read only if a program imports them
(`is_library_import` in `modules.c`). `library.c` is their C part. The linker leaves out of the
executable the functions of `runtime.c` and `library.c` that nobody calls (`--gc-sections`).

## How to add a provided function

1. `runtime/prelude.azr`: write it in Azur, with `export`. A method is added as in a program.
2. If it needs C, write an `azur_rt_...` function in `runtime.c`, and declare it
   with `extern "azur"` at the top of the prelude. Nothing checks that the parameters
   match. A string or an array returned by C must be new: Azur owns it.
3. `tests/programs/` and `docs/spec.md`: a program and the rule.

`print`, `int`, `float` and `string` accept several types: they are therefore in the
compiler. The code generator also calls functions of `runtime.c` directly,
declared in `declare_runtime` (`codegen.c`).

## Temporary files

The `.o` goes into a temporary folder, deleted even on failure. Meanwhile,
Ctrl-C is delayed so that the deletion always takes place. `azur run`
deletes the executable just before running it: Linux allows it if the file
is already open.

## Known limits

The message of an infinite recursion (E0210) does not give the line: `runtime.c` receives
only a signal on Linux, an exception on Windows (`platform_*.c`). LLVM must not turn `return f(n)` into a
loop, otherwise the stack never fills: see `disable-tail-calls` in
`add_internal_function`.

An error inside a provided function (`n:abs()`, `json.decode(text)`) shows the line of the
library, not the one of the program. Showing the caller would cost time at each call.

A table written in the code with thousands of computed values takes seconds to compile
(5 s for 4,000 dictionary entries).

## Errors

All the compiler's messages are in the table of `diagnostic.c`, each with
a stable code. Those of compiled programs are at the top of `runtime.c`. The lexer prints nothing: it returns a `TOKEN_ERROR` that contains the
kind of error, and the parser prints it. The lexer can therefore continue and find
several errors at once.

When something is missing, the error shows the token found instead. If it
is on another line, it shows the end of the incomplete line instead. See
`error_position` in `parser.c`.

Each message is written in memory between `start_report` and `finish_report`. It is
`finish_report` that chooses between text and JSON, according to the `json` field of
`Diagnostics`. This structure follows the whole compilation and counts the errors.

To add an error: a kind in `DiagnosticKind` (`diagnostic.h`), then
its code and its message in `diagnostic_texts` (`diagnostic.c`). Then choose
the `diagnostic_report_...` function whose shape fits.

## Installation and editor

- `make install` copies what `build/` contains and programs need into `~/.local/lib/azur`, with a
  link in `~/.local/bin`. `main.c` finds these files beside the real executable.
- `editors/vscode`: `syntaxes/` for the colors, `snippets/`, `client.js` which talks with `azur lsp`, and
  `extension.js` which connects it to VS Code. A new keyword is added in the list of
  `syntaxes/azur.tmLanguage.json`; `azur lsp` suggests it by itself.
- `.github/workflows/tests.yml` runs the tests on both systems at each push, makes the files to
  download and tries them. `release.yml` publishes them: see `docs/releasing.md`.

## The language server

```
editor → lsp.c → documents.c → modules.c → lexer.c → parser.c → checker.c → answer
```

`azur lsp` uses the same steps as `azur check`. At each change of a text, `documents.c` analyzes the
whole file and its imports again: a few milliseconds for 1,000 lines. Nothing is kept from one
analysis to the next, so nothing can be out of date.

- `lsp.c`: reads the messages, calls one function per request, writes the answers.
- `json.c`, `text.c`: read JSON, build a text piece by piece.
- `locations.c`: lines and columns of the editor, addresses `file://`.
- `documents.c`: the open files and their `Analysis`: a `Program` and its errors.
- `names.c`: walks the checked tree, and gives each name with what it designates. Hover, definition
  and renaming all use it. A new kind of node that contains a name must be added there.
- `describe.c`: the text shown for a name. A new function known by the checker (`print`...) must be
  added to `builtins`.
- `cursor.c`: what is around the cursor, read from the tokens: comment, string, call.
- `completion.c`: adds a `_` at the cursor and analyzes this text. `bob.` becomes `bob._`: the node called `_`
  says what is expected there.
- `rename.c`: finds the uses in the files of the project, then analyzes them again with the new name before
  answering.

`EditorRequest`, in `ast.h`, is what the other steps know of the editor:

- `is_tolerant`: the parser and `modules.c` go on after an error. A missing value is an
  `EXPRESSION_MISSING`, an import not found is an empty module. The errors that follow from it are hidden
  (`is_muted`).
- `read`: gives the text of an open file, instead of the one of the disk.
- `cursor` and `visible`: the checker notes there the variables seen from the cursor.

To add a request: see the top of `lsp.c`.

## Linux and Windows

Only these files know the system. Each pair has the same functions, described in its `.h`, and the
Makefile chooses one of the two:

| Interface | Linux | Windows | Role |
| --- | --- | --- | --- |
| `src/system.h` | `system_linux.c` | `system_windows.c` | files, folders, other programs, Ctrl-C |
| `src/linker.h` | `linker_linux.c` | `linker_windows.c` | the command of the linker; `linker.c` has the rest |
| `runtime/platform.h` | `platform_linux.c` | `platform_windows.c` | stack overflow, console, clock, network waits |
| `runtime/keyboard.h` | `keyboard_linux.c` | `keyboard_windows.c` | one key of the terminal, for `std/terminal`. `keyboard.c` names it |
| `runtime/switch.h` | `switch_linux.c` | `switch_windows.c` | stacks of the coroutines |

- `long` has 32 bits on Windows: use `int64_t` or `size_t`. Print them with `PRId64` and `%zu`.
- `windows/azur.manifest` goes into azur.exe and into each program: it makes the ordinary C functions
  take and give UTF-8.
- On Windows, `windows/collect.sh` puts beside azur.exe the linker, its DLLs and, in `lib/`, the
  libraries of `windows/libraries.txt`. `linker_windows.c` uses nothing else.
- `BUNDLE=yes` puts LLVM and libcurl in azur. `release/build_curl.sh` builds this libcurl, only with
  HTTP and WebSocket.
- `windows/setup.iss` is the installer.

To try the Windows version without Windows, Wine is enough for almost everything, except the
certificates: it accepts the wrong ones.

## The tests

- `make test`: runs everything. `make -j8 test` runs several scripts together, each in its own folder of
  `build/`.
- `make asan`: the same with AddressSanitizer, which finds leaks and invalid
  accesses.
- `make valgrind`: looks for the same problems with Valgrind, in
  `tests/run_valgrind.sh`. Takes less than a minute. If it refuses to start
  ("function redirection"), glibc is no longer up to date: `sudo pacman -Syu`.
- `tests/test_lexer.c`: tests the lexer directly.
- `tests/run_programs.sh`: tests the whole compiler on five folders.
  - `tests/errors/NAME.azr`: faulty program, expected message in `NAME.expected`.
  - `tests/trees/NAME.azr`: correct program, expected tree in `NAME.expected`.
  - `tests/valid/NAME.azr`: correct program, accepted without any message.
  - `tests/programs/NAME.azr`: program that is run. `NAME.expected` contains what it
    prints, then `[code N]`, its exit code.
  - `tests/json/NAME.azr`: checked with `--json`, same format of `NAME.expected`.
- `tests/run_depth.sh`: builds very deep programs and checks E0019.
- `tests/run_leaks.sh`: runs `tests/programs/` under Valgrind. Any new counted
  value needs a program here, with `return` and `break`.
- `tests/run_format.sh`: `azur fmt` on `tests/format/`, then on all the files of the project.
- `tests/run_lsp.sh`: `azur lsp`, with an imitation of an editor in Python.
  - `tests/lsp/protocol.py`: the answers. `test_same_errors_as_check` compares it to `tests/errors/`.
  - `tests/lsp/stress.py`: files cut at random, memory, less than 100 ms for 1,000 lines. A file that stops
    the server stays in `build/`, and the message says where.
- `tests/run_extension.sh`: the VS Code extension, with an imitation of VS Code and Node.
- `tests/run_terminal.sh`: `std/terminal`, with a real terminal that Python controls. It checks that the
  terminal is put back after Ctrl-C, Ctrl-Z, a signal and an error.
- `tests/run_guide.sh`: compiles and runs the examples of `docs/ai-guide.md`.
- `tests/run_build.sh`: difficult file names, temporary files.
- `tests/run_installed.sh` and `tests/windows/installed.py`: the published files, as a user has them.
- `tests/system.sh`: what the scripts need to run on Windows too. `skip_on_windows` leaves out a test,
  and requires a reason. For a file of `tests/programs/`, add a line in `tests/windows_skips.txt`.

## How to add a keyword

For `const`, `repeat` and `until`, steps 1 to 3 are done: remove the word from `is_reserved_word` in
`parser.c`, and move it among the other keywords of `TokenKind`, for `azur lsp`.

1. `lexer.h`: add `TOKEN_...` in the "Keywords" part.
2. `lexer.c`: add a line in `keywords` and one in `token_names`.
3. `tests/test_lexer.c`: add it in `test_keywords`.
4. `docs/spec.md`: add it to the list of keywords.
5. `parser.c`: for a statement, add a `case` in `parse_statement`,
   its `parse_...` function, and a kind in `StatementKind` (`ast.h`). GCC
   then points out the `switch` to complete in `ast.c` for printing.
6. `tests/trees/statements.azr` and `.expected`: add an example.
7. `checker.c`: add a `case` in `check_statement` and its function
   `check_...`. Also check whether `always_leaves` is concerned.
8. `tests/valid/` and `tests/errors/`: add a correct and a faulty example.
9. `codegen.c`: add a `case` in `generate_statement` and its function
   `generate_...`, modeled on `generate_while`.
10. `tests/programs/`: add a program that uses it.

## How to add an operator

1. `lexer.h`: add `TOKEN_...` in the "Operators" part.
2. `lexer.c`: add a line in `token_names` and a `case` in
   `scan_symbol`. If the operator has two characters, follow the model of `<=`.
3. `tests/test_lexer.c`: add it in `test_symbols`.
4. `docs/spec.md`: add it to the list of operators.
5. `parser.c`: for a binary operator, add a `case` in
   `binary_precedence`. Nothing else: the tree keeps the operator's token.
   For a unary operator, complete the condition of `parse_unary`.
6. `tests/trees/priorities.azr` and `.expected`: add an example.
7. `checker.c`: add a `case` in `binary_result`, next to the operators that
   have the same types. For a unary operator, complete `unary_result`.
8. `tests/errors/types_operands.azr` and `.expected`: add a wrong type.
9. `codegen.c`: add a `case` in `generate_int_operation`,
   `generate_float_operation` or `generate_unary`.
   Without it, compilation stops with E0904.
10. `tests/programs/`: add a program that uses it, errors included.

### Finished example: `%`

Here is everything that was modified for `%`. Follow the same list for another
operator, with `git grep TOKEN_PERCENT` to find each place in the code.

| File | Change |
| --- | --- |
| `src/lexer.h` | `TOKEN_PERCENT` in `TokenKind` |
| `src/lexer.c` | a line in `token_names`, a `case '%'` in `scan_symbol` |
| `src/parser.c` | a `case` in `binary_precedence`, with `*` and `//` |
| `src/checker.c` | a `case` in `binary_result`, with the other computations on `int` |
| `src/codegen.c` | a `case` in `generate_int_operation`, which calls `floor_remainder` |
| `tests/test_lexer.c` | the symbol and its token in `test_symbols` |
| `tests/trees/priorities` | `1 + x % 2`, `-x % 2`, `8 % 5 * 2`, `8 * 5 % 2` |
| `tests/errors/types_operands` | `n % b`, with `b` of type `bool` |
| `tests/programs/remainder` | the signs, the bounds, the link with `//` |
| `tests/programs/remainder_by_zero` | the stop with E0202 |
| `docs/spec.md` | operators, precedences, types and remainder rule |

Nothing to change in `ast.c`, which prints the token's text, nor in `runtime.c`,
because the division by zero error already existed.

The only real work is in `floor_remainder` (`codegen.c`). Before writing such a
function, look for the cases where the processor instruction does not follow
Azur's rule. For `%`, there were three, explained in its code:

1. Dividing by zero: `fail_if_zero`, shared with `//`.
2. The smallest `int` `% -1`: would crash, while the result is 0.
3. The sign of the remainder: -1 for `-7 % 2`, instead of 1.

## How to add a type

For the lexer and the parser, a type is an ordinary name: nothing to change there, unless
its values are written in a new way (like `3.14`).

1. `types.h` and `types.c`: add `TYPE_...` in `TypeKind`, and its constant
   `type_...`.
2. `checker.c`: add its name in `basic_types`, then decide
   which operators accept it in `binary_result` and `unary_result`.
3. `docs/spec.md`, `tests/valid/` and `tests/errors/`: the rule and its examples.
4. `codegen.c`: add it in `llvm_type`, then its values in
   `generate_expression` and its operations in `generate_binary`.
5. `tests/programs/`: add a program that uses it.
