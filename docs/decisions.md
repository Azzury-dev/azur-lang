# Decisions taken autonomously

Each line is a point the spec left unclear. Criteria: the simplest,
close to Lua, compatible with a future Luau transpiler.

Azzury validated the choices of v0.1 and v0.2 on 24 December 2026.

## v0.1

| Subject | Decision | Reason |
| --- | --- | --- |
| JSON: unreadable file | Error E0902 in the array, line 0 and column 0 | A tool that reads the JSON must not have to read stderr too. |
| `break` | Always last in its block | As in Luau, and as `return` in Azur. |
| `for` counter | `local i = ...` is allowed in the body | The body is an inner block, as in Lua. |
| `1 / 0` | Gives `inf`, no error | As in Lua and Luau: `/` is an operation on `float`s. |
| `int(n)` with an `int`, `float(x)` with a `float` | Compile error | A useless conversion often hides a mistake. |
| `1.` and `.5` | Refused | A single way to write a number, and `1..2` stays readable. |
| `a .. b .. c` | Read from left to right (right to left in Lua) | The result is the same, and the parser stays uniform. |
| `<` on `string`s | Refused | Not requested, and the order of accented letters deserves a real decision. |
| `string("a")` | Compile error | Useless conversion, like `int(n)`. |
| String on several lines | Refused | A forgotten quote is then reported on the right line. |
| Null byte in a string | Refused | Strings can thus be given as they are to C libraries. |
| `1e-400` | Becomes `0.0`, no error | As in Lua: a number that is too small is rounded, like any `float`. |

## v0.2

| Subject | Decision | Reason |
| --- | --- | --- |
| Word `type` | Keyword, never a name | A single simple rule. A field therefore cannot be named `type`. |
| `local p = { x = 1 }` | Error: type to specify | Guessing the struct from its fields would be ambiguous and fragile. |
| `==` between tables | Compares the reference | As in Lua and Luau. |
| `print` of a table | Refused | Lua prints an address, which helps nobody. |
| `nil` test on a field | Does not count, a variable is needed | A call could modify the field between the test and the use. |
| `x == 5` with `x: int?` | Error, test `nil` first. Changed in v1.0-rc2 | A single way to use a `T?`. |
| `T?` field missing from a table | Is `nil` | As in Lua, without risk since the type says so. |
| Cycles between tables | Known leak until `weak` (v0.4) | Planned by the spec. |
| `t[#t + 1] = v` and `t[#t] = nil` | Only ways to add and remove | Usual writing in Lua and Luau, no function to add. |
| `{T?}` | Refused | `t[#t] = nil` would mean two things, and `#t` would be ambiguous as in Lua. |
| Type of `{ 1, 2 }` | That of the first value | Simple to predict: the others must follow. |
| `Player.heal(bob, 20)` | Refused, only `bob:heal(20)` exists | A single way to write each thing. |
| Function stored in a type without `self` (constructor) | Refused | An ordinary function is enough: `createPlayer("Bob")`. |
| Method with the name of a field | Refused | In Luau, the field would hide the method. |
| `c_string` returned by C | Becomes `string?`, copied | C often returns `NULL`, and we do not know who owns the original. |
| `int`, `float`, `bool` in `extern` | Allowed in addition to `c_int` and `c_string` | C's `int64_t`, `double` and `bool` have exactly the same shape. |
| Folder of a library | Variable `LIBRARY_PATH`, already understood by GCC | No option to add to `azur`. |
| `T?` variable modified in a loop | Becomes a `T?` again from the start of the loop | Cautious and simple rule: a single read in the loop is enough. |

## v0.2.1

| Subject | Decision | Reason |
| --- | --- | --- |
| Standard library | `runtime/prelude.azr`, compiled with each program | The spec wants it in Azur as much as possible, and a function is added in a few lines. |
| Last `T?` parameters | May be missing from a call | As in Luau, and as the `T?` fields of a table. Needed for `s:sub(i)`. |
| `s:find` | Exact string, returns only the start (`int?`) | Lua patterns are a small language of their own. The end is computed with `#`. |
| Converting a string | `s:to_int()` and `s:to_float()` | `int(x)` would return sometimes `int`, sometimes `int?`. |
| `join` and `byte` | Added with `split` and `sub` | Joining many strings with `..` is slow, and comparing letters needs their value. |
| Arguments | `program_args()`, without the program name | Lua's `arg` would be a global variable. |
| File `local` | Its computation cannot call a function of the same file | That function could read a `local` that has no value yet. |
| Infinite recursion | Signal caught, message without a line | A check at each call slowed `fib(40)` by 22%. |
| `return f(n)` | Never becomes a loop, unlike Lua | Otherwise an infinite recursion, a frequent error, would run silently. |
| Counters written in LLVM | `retain` and `release` are in `codegen.c`, not in `runtime.c` | 21% less on `structs`, for about forty lines. |
| Pool of small objects | Not added | Gain on a single benchmark, and Valgrind would no longer see objects used after being freed. |

### Proposed after v0.2.1, to be validated

Taken from the test with AIs (`docs/ai-test.md`). Nothing is done, because the spec does not plan them
or says the opposite.

- `<` and the other comparisons between strings, byte by byte. The spec refuses them.
- A provided sort for arrays. Without a function as parameter, only for `{int}`,
  `{float}` and `{string}`.
- A format with N decimals, a function that strips the spaces around a string, the inverse of
  `s:byte(i)`, and the `\r` escape.

## v0.3

| Subject | Decision | Reason |
| --- | --- | --- |
| Method of `pcall` | After each call, a test: did the called function fail? If so, its objects are released and we return | Ordinary code, without `longjmp` or an exception table, which will also work under Windows. |
| Cost of `pcall` | These tests exist only if the program contains a `pcall` | `fib(40)`: no slowdown without `pcall`, 18% with. At most 4% on the benchmarks. |
| Form of `pcall` | Only `local ok, result, message = pcall(f, x)` | Azur has neither functions as values nor several values elsewhere. `pcall` is therefore a keyword. |
| Caught message | Without code or position | It is the text given to `error`, to show as is. Lua adds the position to it. |
| `ok` true or false | Says whether the result and the message are `nil` | The spec's example, `if not ok then print(message) end`, must compile. |
| Text of a contract | The condition as written in the file | The author finds it with a simple search. |
| `requires x ~= nil` | Teaches the compiler nothing | Otherwise `--release`, which removes this check, would make the program wrong. |
| `--release` | Keeps all the checks except contracts | Cautious while waiting for your decision on `--unchecked`. Measured gain: 3% at most. |
| Path of an import | From the file that writes it, without `.azr` | The program works from any folder. |
| `export` | Not on a `local` | A module keeps control of its variables. It can be added later without breaking anything. |
| Exported method | Follows its type everywhere | Otherwise `player.weapon:hit()` would force importing `weapon` without naming it. |
| Private type in an exported function | Allowed | Used to hide details. Refusing it would force exporting everything. |

## v0.4

| Subject | Decision | Reason |
| --- | --- | --- |
| Order of `pairs` | Insertion order | The same program always prints the same thing. Lua promises no order, so nothing is broken. |
| Key added during `pairs` | Error E0213, at run time | In Lua, the iteration becomes unpredictable. A clear error is better. |
| `#d` | Number of keys | Useful, and free: this number is already known. A Luau transpiler will have to count it with a function. |
| Allowed keys | `string` and `int` | A table as key would be compared by address, and a `float` raises the `nan` problem. |
| Method of `weak` | The field holds the address of a small counted object, which knows the struct and forgets it when it dies | Ordinary counting does not change. Only structs targeted by a `weak` field have 8 more bytes. |
| Where to write `weak` | Only before a `T?` field, with `T` a struct | It is the spec's case, a parent and its children. |
| `x + y` between two `any`s | Refused at compile time | The result would itself be unknown. A `local n: int = x` beforehand is enough, and makes the error more precise. |
| Content of an `any` | Simple types and tables written in place, no struct | A struct does not have the name of its fields at run time. Adding it would cost memory to all of them. |
| `type(x)` | A function, although `type` is a keyword | Same writing as in Lua. It tells `int` and `float` apart, which Lua calls `number`. |
| `#x` for an `any` table | Number of keys | Same rule as for a dictionary. For a list without holes, it is also Lua's answer. |
| Line breaks and `azur fmt` | It keeps the author's | Breaking lines needs many rules, and changes the layout chosen for a table. |
| `azur fmt` works on | Tokens, not the tree | The tree has neither comments nor parentheses. |
| Safety of `azur fmt` | It rereads its result, and stops if a token or a comment changed | A layout bug must never damage a source. |

## v0.5

### Where the extra lines come from

The solutions of the AI test (1,373 lines of Azur, about 2.5 times the lines of Python) were
sorted by kind of line:

| Kind of line | Share | Answer |
| --- | --- | --- |
| `end` | 25% | Kept: it is the shape of Lua. A short `if` fits on one line. |
| `local x = 0` or an empty table, then a loop that fills it | 5% | Standard library |
| `nil` tests | 6% | `x or value` |
| `x = x + 1` | 4% | `+=` |
| `t[#t + 1] = v` | 3% | Kept: a single way to add. |
| Functions rewritten in each program: sort, trim, order of strings, search in an array | About a third of the rest | Standard library, with functions as values for `sort` |

So the priorities are the library and `x or value`, before the shortcuts.

| Subject | Decision | Reason |
| --- | --- | --- |
| `x or value` | Added, on a `T?` and an `any` | Not requested. `counts[k] = (counts[k] or 0) + 1` replaces five lines, and AIs wrote it on their own. Same meaning in Luau. |
| `bool? or value` | Refused | In Lua, `false or true` gives `true`: a trap for whoever only thinks of `nil`. |
| `data.name or "?"` | Has the type of the right side | An `any` read from JSON becomes a typed variable in one line. |
| `continue` | Added | Not requested. Exists in Luau, and avoids nesting the whole body of a loop in an `if`. |
| Strings with values | Backquotes, as in Luau | The transpiler will have nothing to do. No text inside a value: hard to read. |
| Type of a function | `(int) -> bool`, `() -> ()` for no result | Same writing as in Luau. |
| Types of an anonymous function | Optional where a function is expected | `t:sort(function(a, b) return a.hp > b.hp end)` stays short, without guessing from the body. |
| `local function` | Added | Like Lua, and the only way for an inner function to call itself. |
| Its name cannot be modified | E0178 | It would need a function that owns itself, never freed. |
| Captured variable | Copied if nobody modifies it, otherwise shared | The author sees only the behavior of Lua, and pays only when needed. |
| Result of an anonymous function | Guessed from its first `return` if nothing says it | `pcall(function() return f(x) end)` stays short. The parameters cannot be guessed. |
| Generic methods | Only in the library | `sort` and `contains` for any array, without adding generics to the language before v1. |
| `t:sort()` | In place, stable, without argument only for `int`, `float` and `string` | Like Lua. The stable order avoids surprises between two runs or two languages. |
| `t:insert(i, v)` | Position required | To add at the end, `t[#t + 1] = v` stays the single way. |
| Names | `contains`, `starts_with`, `trim`, `replace`, `upper`... | Those of Lua if they exist, otherwise the most common ones, that AIs guess. |
| `s:replace` | Without patterns | Like `find` and `split`. |
| `x:format(2)` | Only on a `float` | An `int` is written with `string(n)` and aligned with `pad_left`. |
| `export` in the prelude | Required for a visible function | Its internal functions no longer take names from the programs. |
| `abs`, `min`, `max` | Methods, `a:max(b)` | `math.max` would need one name for `int` and another for `float`. An error message gives the new writing. |
| `std/file` | A failure calls `error` | A `bool` result would be forgotten, and the failure silent. |
| `std/json` | Works on `any`, not on structs | A struct would need code generated for each type. To see again after v1. |
| `null` in JSON | `nil`, so an absent key | A special value would have to be tested everywhere. |
| `math.pi()` | A function | A module does not export its `local`s. |
| Executables | Without debug information nor unused functions | An empty program goes from 110 KB to 17 KB. |
| `print` as a value | Refused, E0176 | It accepts several types: no function type describes it. |
| E0021 and E0023 | Reported by the checker | `p.on_hit(5)` is now valid if the field is a function. |
| E0027 | Not used anymore | Anonymous functions exist. The number will not be reused. |
| `/=`, `//=`, `%=` | Not added | Not requested, and rare in the solutions. |
| `t[f()] += 1` | Calls `f` once | As in Luau. |
| `x = x + 1` in `azur fmt` | Becomes `x += 1`, except with a call in the place | One way to write. With a call, the meaning would change. |

## v0.6

| Subject | Decision | Reason |
| --- | --- | --- |
| Format of the project file | A small part of TOML | Known, readable, and colored by editors. The reader fits in 200 lines, without a dependency. |
| Place of the packages | `pkg/` in the project | Visible, easy to delete, and no hidden state in the home folder. |
| Main file of a package | `NAME.azr` | The errors show a useful name, unlike `init.azr` everywhere. |
| Choice of versions | The highest one asked for, as in Go | Always the same result, without a solver nor `^` and `~`. |
| A local folder | Copied | A single rule for all: what is in `azur.lock` is what is compiled. |
| `http://` | Refused | Anyone on the way could replace the package. |
| Files modified in `pkg/` | Compilation refused | Otherwise the program would work on a single computer. |
| C libraries of a package | Declared in its `azur.toml` | Whoever installs it knows what to install, and that it calls C. |
| Choice of the versions | In rounds, until nothing changes | The order of the dependencies does not matter, and what an abandoned version asked for is forgotten. |
| `azur update` and a version like `1.2.0` | Its commit in `azur.lock` is kept | A tag that moves is a mistake or an attack. Only branches and folders are read again. |
| Installation | Everything is prepared aside, then renamed; undone on failure | Never a project half changed. |
| Unknown setting in `azur.toml` | Error | It is a typing mistake. A new setting will increase `format`. |

## v0.7

| Subject | Decision | Reason |
| --- | --- | --- |
| Address of C | A single type, `c_pointer` | Enough to use a library. A type per library would be more safe, but one more notion. |
| `NULL` | `c_pointer?` | The author cannot forget to test it. |
| Functions given to C | Without capture | C keeps only an address. Each library has its own way to pass data, or none. |
| Coroutines | `import "std/coroutine"`, like `std/math` | A single rule for the library. Costs nothing to programs that do without. |
| Error in a coroutine | Goes through `resume` | In Lua, forgetting to test `ok` hides the error. |
| Values exchanged | `any` | A typed coroutine would need generics. A captured variable gives typed values. |
| Changing stacks | `ucontext`, of the C library | Slower than assembly (0.5 microsecond for a round trip), but readable and portable. |
| Network | Through libcurl, one call at a time | Certificates, proxies and compression are difficult to do well. Waiting is the simplest to read. With several things to watch, `receive(timeout)` gives back control. |
| Lost WebSocket connection | `receive` gives `nil` and `close_code` 1006, as in browsers | A server that leaves is not a mistake of the program. |
| `library.a` | An archive in place of `library.o` | The linker takes `network.o`, and so libcurl, only if it is needed. |

## v0.8

| Subject | Decision | Reason |
| --- | --- | --- |
| Installed files | All in `lib/azur`, and a link in `bin` | `azur` finds its files beside the real executable, installed or in `build/`. |
| VS Code extension | A single JavaScript file, without dependency nor build step | Easy to read. `make vscode` only puts it in a zip: VS Code removes an extension added with a link. |
| `azur.path` | Cannot be set by an opened project | A project could otherwise run its own program. |
| Checked files | When opened and saved, not at each key | `azur check` reads the files on disk. |
| Pings of a WebSocket | Answered by `network.c`, not by libcurl | With a server that sends pings without stopping, libcurl kept `receive` well after its timeout. |
| `make valgrind` | 6 programs at a time | One per core used more than 5 GB of memory. |

## v1.0-rc1

| Subject | Decision | Reason |
| --- | --- | --- |
| Fields called `type`, `as`... | Allowed, for the keywords that Lua does not have | JSON data often has a `type`. In Lua, `end` and the others are not allowed either. |
| Discord package | In `packages/discord`, used by its folder | It is an example of a package. To publish it, copy it into its own repository. |
| Tests of the Discord package | An imitation of Discord on this computer, given by `DISCORD_API` | No token and no Internet in the tests. |
| `bot.mjs` and `bot.py` | Without a Discord library | They do the same work as the Azur package, so the comparison is honest. |
| Error inside a provided function | Shows the line of the library | Showing the caller would cost time at each call. |
| Module, function or `local` used in the wrong place | Its own message (E0185, E0152) | "Unknown variable" was false: the name exists. |
| `checker.c` | Three independent parts have their own file | 2,800 lines were too many to read. |
| Place of the `int` keys | One more term, for the keys above 16 million | `d[y * 1048576 + x]` was 100 times too slow. Reading a small dictionary costs 1 to 5 % more; the usual methods cost up to 40 % more on a large one. |

## v1.0-rc2

| Subject | Decision | Reason |
| --- | --- | --- |
| `==` between a `T?` and a `T` | Allowed, `nil` is different (Azzury) | The first cause of errors of the AIs, and Lua accepts it. |
| `if x == 5 then` | Does not make `x` a `T` | Only a test of `nil` does: a single rule. Can be added later. |
| Redefining what Azur provides | Allowed, for the file that does it only (Azzury) | A function added to Azur later does not break the programs that already have it. |
| `print`, `error`, `int`... | Can be redefined too | The same rule for everything that Azur provides. |
| Methods of the types of `std/` | Can be redefined too | They are also provided by Azur. |
| Exporting a redefined method | Error E0188 | `s:trim()` has no room for the name of a module: another file would not know which one it calls. |
| Variable with the name of a provided function | Allowed, it hides the function until the end of its block (Azzury) | As in Lua. A function added to Azur later does not break the programs that have such a variable. |
| `local string: string? = nil`, assigned, when an anonymous function of the same function calls `string(n)` | The test of `nil` may be ignored: E0109, rename the variable | `is_shared_name` only compares names, as for two variables with the same name. It can refuse a correct program, never accept a wrong one. |
| Variable with the name of a function of the file | Still refused (Azzury) | In a file, a name designates a variable or a function, never both. |

## v1.0-rc4

| Subject | Decision | Reason |
| --- | --- | --- |
| `match`, `enum`, `const`, `repeat`, `until` | Reserved, error E0037 (Azzury) | Adding them after v1 would break the programs that use them as names. |
| `goto` | Not reserved (Azzury) | Azur will never have it. |
| Fields called `match`, `enum`, `const` | Allowed, not `repeat` nor `until` | The rule of the other keywords: refused only if Lua refuses them. |
| `http.request`, `websocket.connect` | One table of options (Azzury) | A new option is a new field, without `nil, nil` in the calls. |
| `http.get`, `http.post` | Keep `headers` as last parameter | They are short forms. The rest is for `http.request`. |
| `Socket.receive(timeout)`, `Socket.close(code)`, `Bot.command` | Not changed | At most one optional parameter. A table can still be added at the end later, without breaking the calls. |
| Keys `7` and `"7"` in `json.encode` | `error` | Writing the same key twice loses one of them without a word. |
| Empty table in JSON | Still `[]` | Not a small change: see `docs/v1-freeze.md`, 6. |
| Name of a future search with a function | `t:find_if(test)` | Decided now, not added. |

## v1.1

| Subject | Decision | Reason |
| --- | --- | --- |
| Compiler for Windows | MSYS2, UCRT64 | Its C library is part of Windows 10 and 11: nothing to add to the programs. |
| LLVM on Windows | A DLL, shared by azur.exe and ld.lld.exe | Written once instead of twice: 150 MB less. |
| Linker on Windows | `ld.lld.exe`, given with azur | The users have no C compiler. LLVM provides it. |
| Linker on Linux | Still `cc` | Every distribution has it, and it knows where its C library is. |
| Texts in UTF-8 on Windows | A manifest in azur.exe and in each program | The same C code as on Linux. Windows 10 version 1903 is needed, from 2019. |
| Infinite recursion on Windows | Seen by an exception handler, the message written by another thread | The stack that is full has no room to write it. |
| Main stack on Windows | 8 MB, 16 MB for azur.exe | 8 MB is the usual size on Linux. By default, Windows gives 1 MB. |
| Published Linux version | Built on Ubuntu 22.04, LLVM and libcurl inside | It works with every glibc from 2.35. A build on Arch would only work on Arch. |
| libcurl | Built by us for the published versions, HTTP and WebSocket only | The one of a system brings many other libraries. |
| Certificates | Schannel on Windows, those of the system on Linux | They follow the updates of the computer. |
| Certificate whose revocation cannot be checked | Accepted, a revoked one is refused | As browsers do: the server that answers can be down. |
| Line endings | `azur fmt`, `azur add` and `azur remove` keep `\r\n` | An editor of Windows writes them: otherwise each command would change the whole file for git. |
| `git.exe` on Windows | Only looked for in the `PATH`, never in the current folder | A downloaded project could otherwise start its own program. The same for azur.exe in VS Code. |
| `make asan` | On Linux only | GCC has no AddressSanitizer on Windows. The code that differs there is small. |
| Installer | Inno Setup, for the current user | No administrator rights. It is free and already on the computers of GitHub. |
| `azur --version` of a candidate | `1.1.0`, without `-rc1` | As for v1.0. The final tag builds the files again, with the latest LLVM 23: try them too. |
| Test left out on Windows | Only with a reason, printed by the tests | An absence without a word would look like a success. |

## v1.2

| Subject | Decision | Reason |
| --- | --- | --- |
| Language server | A command of azur, `azur lsp` | The same lexer, parser and checker: an editor can never disagree with the compiler. Nothing else to install. |
| Change of a file | Everything is analyzed again | A few milliseconds for 1,000 lines. An incremental analysis is where the bugs of the other servers are. |
| Incomplete code | A `_` added at the cursor, then the normal analysis | No second parser that guesses. |
| Errors after a syntax error | The parser goes on only for an editor | `azur check` keeps one syntax error at a time, as promised by v1. |
| Names and types in a file with a syntax error | Not reported | What was skipped could declare them: the errors would be false. |
| Methods after a dot | Suggested, the dot becomes a colon | Many languages write a dot. The error would come just after. |
| Renaming | Checked by analyzing the result, refused in doubt | A wrong renaming damages several files at once. |
| Renaming with an error in another file | Refused if this file contains the name | Its uses cannot all be known. |
| Files searched for a renaming | The folder of `azur.toml`, without `pkg/` nor the folders that start with a dot. 20,000 entries at most | The packages come from elsewhere. Without `azur.toml`, the folder could be the whole disk. |
| `import "//computer/file"` in an editor | Not found, without looking | Opening it would send the name of the user to this computer, only by opening a downloaded project. `azur check` still accepts it: the user asked for it. |
| JSON and protocol | Written by hand, in `json.c` and `lsp.c` | No dependency other than LLVM and libc. The part that is needed is small. |
| VS Code extension | No npm package: `client.js` replaces `vscode-languageclient` | No build step, nothing to update. It is about 130 lines. This replaces the single file of v0.8. |
| azur missing or too old in VS Code | One message, colors and snippets stay | The extension can be updated before azur. |
| List of suggestions in VS Code | Opens while typing in `.azr` files, whatever the general setting | With `offWhenInlineCompletions`, an AI assistant hides it. `"[azur]"` in the settings of the user still decides. |
| Zed | A setting that borrows the Lua extension | Zed requires a Tree-sitter grammar for a language: too much for v1.2. |

## v1.3

| Subject | Decision | Reason |
| --- | --- | --- |
| `os.exit` | In `std/os`, with an import | A new name visible everywhere could be the one of a variable. The other functions that depend on the system have an import too. |
| Exit code | Between 0 and 255, otherwise an error | Linux only keeps one byte: 256 would say that all went well. The same rule on Windows. |
| `os.exit` in a `pcall` | Stops the program | As in Lua. An exit that something can catch is an `error`. |
| `"abc":upper()` | Accepted, Lua requires parentheses | Not ambiguous in Azur: nothing else puts a colon and a name after a text. |
| Alias of a type | The same type, not a new one | `type Id = int` must be simple: a different type would require conversions everywhere. As in Luau. |
| `case` | Not a keyword: it only has a meaning in a `match`, before a name (Azzury) | It was not reserved in v1.0: a program can have a variable called `case`. |
| `match` | Only on an `enum` (Azzury) | On an `int` or a `string`, it would only be another way to write `if`, and the compiler could not say that a case is missing. |
| `==` on an `enum` whose cases carry values | Refused, `match` instead (Azzury) | Comparing addresses would surprise, comparing contents would hide a long computation. |
| Values of a case | All of them, always: no omitted `T?` | A forgotten value must be seen, the same rule when creating and in a `case`. |
| Case without values | `Shape.Empty`, never `Shape.Empty()` | A single way to write it. |
| `enum` | Its values cannot be modified | So its text always ends: what can be modified, like a table, is written `...`. |
| Text of an `enum` | `Say("hi", 3)`: strings between quotes, `...` for a table or a function | The quotes show where a string starts and ends. `print` does not write tables either. |
| `read_key` | In `std/terminal`, gives a `string?` | An enum would be heavier: a key is often a letter, compared with `==`. The names have at least two letters, so they are never a character. |
| Limit of time of `read_key` | `read_key(0.05)` gives `"timeout"` | `nil` is already the end of the input: a game that confused them would never end. `"timeout"` is not a key, so `if key == "up"` needs nothing more. In seconds, like `time.sleep`. |
| Limit of time without a terminal | Ignored | A file answers at once. |
| Terminal of Linux during `read_key` | Changed only during the wait, except after a call with a limit of time | Whatever stops the program elsewhere, there is nothing to put back. But a game calls it again and again: a held key was written over it 7 times out of 10. The terminal then waits for the end of the program, a `read_line`, a `read_key()` or a signal. |
| Indentation of `case` and `end` in VS Code | Given by `azur lsp` while typing | The rules of VS Code only know the line above: they cannot go back two steps at the `end` of a `match`. |
| Ctrl-C during `read_key` | Stops the program, as usual | A program that forgets this case could no longer be stopped. |
| Error output | `os.print_error(text)`, a `string` only | In `std/os`, so no name is taken from the existing programs. `` `{x}` `` already writes the other types. |
| `t:slice(i, j)` | The positions of `s:sub` | One rule to remember for both. The name was already chosen in `docs/v1-freeze.md`. |
| A program that already exports a method `slice` | Allowed, it keeps its own | E0188 would have refused a program of v1.0. |
| `(3):max(7)`, `({ 1, 2 }):sort()` | Still with parentheses | `{ 1, 2 }:sort()` would only change a table that nobody keeps, and numbers are read more easily. |
