# Azur: language specification

23 Dec 2026 · @Azzury

Azur is a language with a syntax close to Lua, typed by default and compiled to a native binary. It targets games, performance and code written by AIs. Files have the extension `.azr`.

## Goals

Azur must be almost as simple as Lua, with a speed between Go and Rust.

- **Speed**: much faster than Python on computation, close to Rust in the best cases.
- **Writing**: faster to write than Rust, for a human as well as for an AI.
- **Evolution**: a small core, easy to modify.

## Decisions

These choices are fixed. The details that are still proposed are gathered in the open questions.

| Subject | Choice |
| --- | --- |
| Output | Native binary via LLVM, then a separate Luau transpiler |
| Platform | Linux and Windows, x86-64 |
| Compiler | Written in C with LLVM, then rewritten in Azur |
| Syntax | Lua style, a single way to write each thing |
| Types | Typed by default with inference, explicit `any` |
| Nil | Forbidden, unless the type ends with `?` |
| Tables | Table with a declared type: struct. `any` table: dynamic |
| Arrays | Start at 1 |
| Variables | `local` mandatory, no globals |
| Errors | `error` and `pcall` |
| Contracts | `requires` and `ensures`, checked at run time |
| Diagnostics | Compile errors available as JSON |
| Concurrency | Coroutines, after v0 |

## Syntax

A program starts with the `main` function. Blocks end with `end`, without semicolons.

```lua
-- comment
function square(n: int): int
  return n * n
end

function main()
  local total = 0

  for i = 1, 10 do
    if i % 2 == 0 then
      total += square(i)
    elseif i == 9 then
      break
    end
  end

  while total > 100 do
    total -= 10
  end

  print(total)
end
```

To keep a single possible way of writing:

- Strings use double quotes only.
- Calls always have parentheses: `print("hello")`, never `print "hello"`.
- The parameters and the return of a function are always typed, except for an anonymous function where they are already known.
- `azur fmt` imposes the formatting, without options.

Assigning a variable that was never declared is a compile error. A `local` placed at the top of a file is visible in that whole file.

## Types

The type of a local variable is inferred from its value, and does not change afterwards.

| Type | Content | Example |
| --- | --- | --- |
| `int` | Signed 64-bit integer | `42` |
| `float` | 64-bit floating point | `3.14` |
| `bool` | True or false | `true` |
| `string` | Immutable UTF-8 text | `"Azur"` |
| `T?` | A value of type T, or `nil` | `string?` |
| `any` | Type known only at run time | `local x: any = 5` |
| `(T) -> R` | A function | `(int) -> int` |
| `enum` | One of several cases, each with its values | `Shape.Circle(2.0)` |

A `T?` value must be tested before use. Inside the `if`, the compiler knows it is no longer `nil`.

```lua
local nickname: string? = findNickname(12)

if nickname ~= nil then
  print(nickname)
end
```

No conversion between `int` and `float` is automatic: you must write `float(n)` or `int(x)`. The `/` operator gives a `float`, `//` gives an integer division.

`any` costs more, because each operation checks the type at run time.

### Enums

An `enum` lists the cases of a value. `match` runs the block of the case it finds, and gives a name to its values:

```lua
enum Shape = { Circle(radius: float), Rect(width: float, height: float), Empty }

function area(shape: Shape): float
  match shape
    case Circle(r) then return 3.14 * r * r
    case Rect(w, h) then return w * h
    case Empty then return 0.0
  end
end

function main()
  print(area(Shape.Circle(2.0)))
  print(Shape.Empty)
end
```

A `match` that forgets a case does not compile: adding a case to an `enum` shows every place to complete.

## Tables and memory

The table remains the only data structure, but its type decides its shape in memory.

| Writing | Compiled shape | Access |
| --- | --- | --- |
| `{ name: string, hp: int }` | Struct | Fixed position, the fastest |
| `{int}` | Contiguous array, starting at 1 | Direct, out of bounds: error |
| `{[string]: int}` | Hash table | Returns `int?` |
| `any` | Dynamic table | The slowest |

```lua
type Player = { name: string, hp: int }

function Player.heal(self: Player, amount: int)
  self.hp += amount
end

function main()
  local bob: Player = { name = "Bob", hp = 50 }
  bob:heal(20)

  local scores: {int} = { 10, 20, 30 }
  print(scores[1])  -- 10
end
```

A table is passed by reference: modifying it in a function modifies it everywhere.

Memory uses reference counting. A table is freed as soon as nothing refers to it any more, without pauses.

Two tables that refer to each other would never be freed. The `weak` keyword marks the reference that does not count:

```lua
type Node = { value: int, children: {Node}, weak parent: Node? }
```

### Methods on basic types

A method can be added to any type, including `string` or `{int}`, directly in Azur:

```lua
function {int}.sum(self: {int}): int
  local total = 0
  for i = 1, #self do
    total += self[i]
  end
  return total
end
```

It is then called with `scores:sum()`. The standard library is written in Azur as much as possible, with a single name per operation.

## Errors and contracts

`error` interrupts the current function, `pcall` catches the error. An error that is never caught stops the program with the file and the line.

`pcall` returns three values: the success, the result (`T?`) and the message (`string?`).

```lua
local ok, rest, message = pcall(withdraw, 50, 100)

if not ok then
  print(message)
end
```

A contract describes what a function requires and what it guarantees. It is placed between the signature and the body.

```lua
function withdraw(balance: int, amount: int): int
  requires amount > 0 and amount <= balance
  ensures result >= 0
  return balance - amount
end
```

- `requires` is tested on entry to the function.
- `ensures` is tested just before the return, where `result` is the returned value.
- A contract that is not respected raises an `error` that quotes the condition.
- Contracts are active by default and removed with `--release`.

## Modules

A file is a module. Everything in it is private, except what is marked `export`.

```lua
-- player.azr
export type Player = { name: string, hp: int }

export function create(name: string): Player
  return { name = name, hp = 100 }
end
```

```lua
-- main.azr
import "player" as player

function main()
  local bob = player.create("Bob")
  print(bob.name)
end
```

Imports are placed at the top of the file. Two modules that import each other cause a compile error.

## C libraries

Azur calls an existing C library with `extern`, without glue code. SQLite, raylib or curl thus become usable.

```lua
extern "raylib" function InitWindow(width: c_int, height: c_int, title: c_string)
```

The types `c_int` and `c_string` follow the sizes of C, because an Azur `int` is 64 bits. Azur does not guarantee the safety of the called code.

## Compiler

The compiler turns an `.azr` file into an executable in five passes:

1. **Lexer**: splits the text into tokens.
2. **Parser**: builds the tree of the program.
3. **Checker**: resolves names, infers and checks types.
4. **Code generator**: produces the LLVM code, which optimizes it.
5. **Linker**: assembles the code and the Azur runtime into an executable.

The runtime, written in C, contains memory, strings, tables and `print`. The code specific to Windows or Linux is in separate files, behind the same `.h`: see `docs/architecture.md`.

The development environment is Linux, with GCC and LLVM. The Windows version is built on Windows, with MSYS2 and MinGW-w64.

| Command | Effect |
| --- | --- |
| `azur build main.azr` | Creates the executable `main`, `main.exe` on Windows, next to the source |
| `azur build main.azr --release` | Optimizes and removes contracts |
| `azur run main.azr` | Compiles then runs, and returns the exit code of the program |
| `azur check main.azr` | Checks without compiling |
| `azur check main.azr --json` | Checks without compiling, errors as JSON |
| `azur fmt main.azr` | Formats the file |
| `azur lsp` | Answers an editor: errors, suggestions, documentation, renaming |
| `azur --llvm main.azr` | Prints the generated LLVM code, before optimization |
| `azur --tree main.azr` | Prints the tree of the program without checking types, to understand or debug |

Each error has a stable code, a position and, if possible, a fix:

```json
{
  "code": "E0101",
  "message": "unknown variable: 'scroe'",
  "file": "main.azr",
  "line": 4,
  "column": 3,
  "suggestion": "score"
}
```

`azur check main.azr --json` writes to standard output an array of these errors, one per line, or `[]` if there are none. `suggestion` is absent when there is none. The exit code is `0` without errors, `1` otherwise. An unreadable file gives an error at line 0.

### Fast compilation

`azur build` and `azur run` limit optimizations to compile quickly. Heavy optimizations are reserved for `--release`.

### Guide for AIs

A short guide summarizes the syntax, the types and the pitfalls for someone who knows Lua. It is given to the AI at each session, and its examples are compiled by the tests.

## Implementation steps

Each version must compile real programs before moving to the next.

1. **v0**: `int`, `bool`, `local`, functions, `if`, `while`, `print` of an integer. Final test: a recursive Fibonacci compiled to a Linux executable.
2. **v0.1**: `float`, `string`, `for`, errors in JSON.
3. **v0.2**: structs, arrays, methods, reference counting, C libs, `T?`.
4. **v0.3**: `error`, `pcall`, contracts, modules.
5. **v0.4**: dictionaries, `any`, `weak`, `azur fmt`.
6. **v0.5**: project in English, functions as values, anonymous functions with capture, standard library, `+= -= *= ..=`, strings with values `` `Bob has {hp} HP` ``.
7. **v0.6**: packages: `azur init`, `add`, `remove`, `install`, `update`, project file and lock file.
8. **v0.7**: opaque pointers and Azur functions passed to C, coroutines, `std/http` and `std/websocket`.
9. **v0.8**: `make install`, README, VS Code extension, automatic tests on GitHub.
10. **v1.0-rc1**: Discord package and demo bot, second test with an AI, full review, list of what will be frozen.
11. **v1.0-rc2**: `==` between a `T?` and a `T`, a file can redefine what Azur provides.
12. **v1.0-rc3**: a variable or a parameter can have the name of a function provided by Azur.
13. **v1.0-rc4**: words reserved for later, tables of options in `std/http` and `std/websocket`.
14. **v1.0**: published on 28 December 2026, after Azzury's trial with the real Discord.
15. **v1.1**: Windows, published files for both systems, made by GitHub.
16. **v1.2**: language server `azur lsp`, used by the VS Code extension.
17. **v1.3**: `os.exit`, methods right after a text, aliases of types, `enum` and `match`, reading a key.
18. **v1.4**: error output, slices of arrays, `any` tables converted to a type, `azur init` for AI assistants.
19. **Afterwards**: Luau transpiler for Roblox, then a compiler rewritten in Azur, able to compile itself.

### Details of v0

v0.1 extends some of these rules to `float` and `string`: see the next section.

- **Operators**: `+ - * // %`, the unary minus `-x`, `== ~= < <= > >=`, `and or not`.
- **Precedence**, from weakest to strongest, as in Lua: `or`, then `and`, then comparisons, then `+ -`, then `* // %`, then `not` and the unary minus. `not a == b` therefore means `(not a) == b`.
- **Associativity**: at equal precedence, we compute from left to right. `1 - 2 - 3` means `(1 - 2) - 3`.
- **Variables**: `local` always needs a value. The type is optional: `local x: int = 5`.
- **`return`**: always last in its block, with or without a value.
- **Statements**: only a function call can serve as a statement, not an expression like `x + 1`.
- **Scope**: a variable is visible until the end of its block. Redeclaring it in the same block is an error, in an inner block it is allowed. `_`, for the values that are not used, can be redeclared everywhere. A file `local` is not visible in the values of the file `local`s written above it, even inside an anonymous function. The parameters belong to the same block as the body of the function.
- **Types**: the type of a variable never changes. `+ - * // %` and `< <= > >=` need two `int`s. `==` and `~=` need two values of the same type, or a `T?` and a `T`. The conditions of `if` and `while` are `bool`s.
- **`not a == b` with `int`s**: error that suggests `not (a == b)` or `a ~= b`. Same with the other comparisons.
- **Functions**: a function can be called before its definition. Two functions of a file cannot have the same name. A file can redefine a function provided by Azur, see "Details of v1.0". A variable or a parameter cannot have the name of a function of the same file (E0120). It can have the name of a function provided by Azur.
- **`main`**: mandatory, without parameter or return type.
- **Function without a return type**: it returns nothing. Using its result is an error, a bare `return` is allowed there.
- **Function with a return type**: every path must end with a `return` with a value. A `while` never counts as a safe path, even `while true`.
- **Ignored result**: calling a function without using its value is allowed.
- **Several errors**: name and type errors are reported together. A faulty expression does not cause other errors further on. An unknown name is accompanied by the closest name, if there is one.
- **Depth**: at most 1000 levels of parentheses, blocks, `elseif`s or chained operations like `1 + 1 + 1`. Beyond that, compile error.
- **Integer division**: `//` rounds down, as in Lua. `-7 // 2` gives `-4`.
- **Division by zero**: with `//` as with `%`, the program stops with error E0202.
- **Overflow of an `int`**: the program always stops with error E0201. This concerns `+ - *`, the unary minus, and the smallest `int` divided by `-1`. The case of `--release` will be decided after v0.
- **Logic**: `and`, `or` and `not` only accept `bool`s and give a `bool`. `and` and `or` evaluate the right-hand part only if necessary.
- **Remainder `%`**: it has the sign of the divisor, as in Lua. `-7 % 2` gives `1`, `7 % -2` gives `-1`. We always have `a == a // b * b + a % b`, except if `a // b` overflows: the smallest `int` `% -1` gives `0`, without error.
- **Comments**: `--` until the end of the line. There is no multi-line comment.
- **Names**: ASCII letters, digits and `_`, not starting with a digit.
- **Integers written in the code**: in decimal, from `0` to `9223372036854775807`. The minus sign is a separate operator.
- **Keywords**: `and do else elseif end false function if local not or return then true while`.
- **Run-time errors**: same format as those of the compiler, with file, line and column. What `print` has already printed stays visible.
- **Exit code**: `0` if `main` finishes, `1` after an error that nothing catches, or the code given to `os.exit`. `azur run` gives the same one.
- **Evaluation order**: from left to right, for operations as for arguments.
- **Optimization**: `--release` adds some, since v0.3.
- **Infinite recursion**: the program stops with error E0210, without line or column. See v0.2.1.
- **Error messages**: in English, in the format `file:line:column: error CODE: message`. Columns count characters starting at 1.

### Details of v0.1

- **`for`**: `for i = start, end do` or `for i = start, end, step do`, with `int`s only. The end bound is included. The bounds and the step are computed only once, before the loop.
- **Step**: `1` if not written. A step of `0` stops the program with error E0204.
- **Limits**: no loop overflows, even up to the largest or the smallest `int`.
- **Counter**: it exists only in the loop and cannot be modified.
- **`break`**: leaves the nearest `for` or `while` loop. Always last in its block, and forbidden outside a loop.
- **Keywords added**: `for` and `break`.
- **`float`**: 64 bits, written `3.14`, `1e9` or `1.5e-3`. A digit is needed on each side of the point: neither `1.` nor `.5`. A number that is too large is a compile error.
- **Operations**: `+ - * /`, the unary minus and the comparisons accept two `int`s or two `float`s, never a mix. `//` and `%` remain reserved for `int`s.
- **`/`**: always gives a `float`, even with two `int`s: `6 / 2` gives `3.0`. Dividing by zero gives `inf`, `-inf` or `nan`, without error, as in Lua.
- **Conversions**: `float(n)` takes an `int`. `int(x)` takes a `float` and cuts toward zero: `int(-3.9)` gives `-3`. If it does not fit in an `int`, the program stops with error E0205.
- **NaN**: any comparison with NaN is false, except `~=`. `not (a < b)` is therefore not equivalent to `a >= b` for `float`s.
- **`print`**: a single argument, `int`, `float`, `bool` or `string`. A `float` is printed with enough digits to be read back without loss, and always with a point or an exponent: `3.0`, `1e+20`.
- **`string`**: immutable UTF-8 text, between double quotes, on a single line. Escapes: `\n`, `\t`, `\"` and `\\`. The null byte is forbidden.
- **Operations on strings**: `..` joins two `string`s, `#s` gives the number of bytes (and not of letters: `#"é"` is `2`), `==` and `~=` compare the content. `<` and the other comparisons are refused.
- **`string(x)`**: converts an `int`, a `float` or a `bool`, with the same text as `print`.
- **Precedence of `..`**: between the comparisons and `+ -`, as in Lua. **Precedence of `#`**: that of `not`.
- **Memory**: a `string` created at run time is freed as soon as nothing refers to it any more. Those written in the code are never counted.
- **Reserved names**: `print`, `int`, `float` and `string` can name neither a function nor a variable.

### Details of v0.2

- **Declaring a type**: `type Point = { x: int, y: int }`, only at file level, before or after its use. A type contains at least one field, and can contain itself. A trailing comma is allowed.
- **Creating a struct**: `{ x = 1, y = 2 }`. The type comes from where the table goes: variable with a written type, field, argument or returned value. `local p = { x = 1, y = 2 }` is therefore an error. All fields are mandatory, in any order, except those of type `T?` which are then `nil`.
- **Fields**: `p.x` reads, `p.x = 3` writes. The name of a field can be that of a function or of a type, or a keyword that Lua does not have: `type`, `as`, `import`, `export`, `extern`, `continue`, `weak`, `pcall`, `requires`, `ensures`, `match`, `enum`, `const`.
- **Reference**: `local q = p` refers to the same table. `==` and `~=` tell whether it is the same table, not whether the content is equal.
- **`print`**: refuses a table and a `T?`.
- **Arrays**: `{int}` is an array of `int`s. `{ 1, 2, 3 }` is understood alone from its first value, `{}` needs a type: `local t: {int} = {}`. `#t` gives its length.
- **Indices**: from `1` to `#t`. Reading elsewhere stops the program with error E0207.
- **Adding and removing**: `t[#t + 1] = v` adds an element at the end. `t[#t] = nil` removes the last one. An array therefore never has a hole: writing further gives E0207, removing another element gives E0208.
- **No `{T?}`**: an array never contains `nil`.
- **Methods**: `function Player.heal(self: Player, amount: int)` adds a method to a type: struct, array or basic type. The first parameter is always `self`, of the type written before the point.
- **Calling a method**: `bob:heal(20)`, and only this way. `Player.heal(bob, 20)` does not exist. A number, a string or a table written directly need parentheses: `({ 1, 2 }):sum()`.
- **Method names**: two types can each have their own `sum`. A method cannot have the name of a field of its struct.
- **`extern`**: `extern "m" function sqrt(x: float): float`, at file level. The name between quotes is the one given to the linker: `"m"` for `libm`. For a library outside the system folders, the environment variable `LIBRARY_PATH` is needed.
- **Possible types with `extern`**: `c_int`, `c_string`, `int` (64 bits), `float` (`double`) and `bool`. `c_int` and `c_string` are not used anywhere else.
- **Conversions with C**: we give an `int` for a `c_int`, and the program stops with error E0209 if it does not fit in 32 bits. We give a `string` for a `c_string`. A returned `c_string` becomes a `string?`, because C can return `NULL`. It is copied, and the original is never freed.
- **Names forbidden with `extern`**: `main`, and those that start with `azur_`.
- **Not yet possible with `extern`**: functions with a variable number of arguments like `printf`, pointers and C structs.
- **Keywords added**: `type`, `nil` and `extern`.
- **`T?`**: a `T` or `nil` is stored directly in a `T?`. The reverse needs a test. `T??` is refused, and so is `local x = nil`, because the type is unknown.
- **Testing `nil`**: `==` and `~=` compare a `T?` to `nil`, or to a `T`: see "Details of v1.0". After a test of `nil`, the compiler then follows the variable: in `if x ~= nil then`, after `if x == nil then return end`, to the right of `x ~= nil and`, after `while x == nil do … end`, or after `x = 5`. Putting a `T?` value back into `x` cancels what was known. A loop that modifies `x`, even with a `T`, also forgets it from its start: use a variable of type `T` then.
- **`T?` field**: the test only counts for a variable. You must therefore write `local target = p.target`, then test `target`.

### Details of v0.2.1

- **`local` at the top of a file**: visible in the whole file, even before its line. The values are computed in order, before `main`: one therefore cannot use a file `local` placed further down. Their computation cannot call a function of the same file, which could read a `local` that still has no value.
- **`T?` at the top of a file**: testing `nil` does not count, as for a field. The value must first be copied into a variable.
- **Optional arguments**: the last parameters of type `T?` can be missing from a call, and are then `nil`.
- **`s:sub(i, j)`**: bytes `i` to `j`, as in Lua. `j` is `-1` if missing. A negative number counts from the end.
- **`s:find(text, start)`**: position in bytes of `text`, or `nil`. Returns an `int?`. `start` is `1` if missing. Lua patterns do not exist: `"."` looks for a point.
- **`s:split(separator)`**: returns a `{string}`. `",":split(",")` gives two empty strings. An empty separator cuts between all the bytes.
- **`texts:join(separator)`**: the inverse of `split`, on a `{string}`.
- **`s:byte(i)`**: value of the byte, from `0` to `255`, or `nil`.
- **`s:to_int()` and `s:to_float()`**: return `int?` and `float?`, or `nil` if the string is not a number that fits in that type. Surrounding spaces are allowed. `"3.0"` is not an `int`.
- **`read_line()`**: next line of the input, without its line break, or `nil` at the end.
- **`program_args()`**: `{string}` that contains the arguments, without the program name. `azur run main.azr a b` passes them.
- **Infinite recursion**: the program stops with error E0210. All the `print`s already done are shown. A function that ends with `return f(n)` counts like any other: it never becomes a loop, and can therefore fill the stack. With `ulimit -s unlimited`, this error does not exist.
- **Reserved names added**: `read_line` and `program_args`. No variable can have these names. The names of the methods above remain free.

### Details of v0.3

- **`error(message)`**: takes a `string`. Counts as an exit from the function, just like a `return`.
- **Uncaught error**: the program stops with code E0211, the message and the position of `error`.
- **`pcall`**: `local ok, result, message = pcall(f, a, b)`, and only in this form. `f` is the name of a function written in Azur. The last names can be missing, and `pcall(f, a)` alone is allowed.
- **Function without a result**: `local ok, message = pcall(f, a)`.
- **`ok` and `nil`**: when `ok` is true, `result` is no longer a `T?` but a `T`. When it is false, `message` is a `string`. This stops if one of these variables is modified.
- **What `pcall` catches**: `error`, a contract not respected, and errors E0201, E0202, E0204, E0205, E0207, E0208 and E0209. The message contains neither code nor position.
- **What it does not catch**: an infinite recursion, exhausted memory, an output that cannot be written, and an error in the computation of the arguments, which happens before the call.
- **Memory**: an error releases all the objects of the functions it passes through. Tables already modified stay modified.
- **Contracts**: as many `requires` and `ensures` as wanted, right after the signature. Each condition is a `bool`, and only sees the parameters and the file `local`s.
- **`ensures`**: also sees `result`, if the function returns something. A modified parameter has its last value there. A parameter cannot be named `result` in a function that has an `ensures`.
- **Contract not respected**: error E0212, at the position of the condition, with its text: `contract broken: requires amount > 0`.
- **Contracts and `nil`**: `requires x ~= nil` does not turn `x` into a `T`, because `--release` removes this check.
- **`--release`**: only with `azur build`, last. Removes contracts and optimizes more. All the other checks remain, including overflow. A condition must therefore modify nothing.
- **Import**: `import "folder/player" as player`. The path starts from the folder of the file that writes it, without `.azr`. The same file imported in several places is loaded only once.
- **Using a module**: `player.create("Bob")`, `player.Player` for a type, and `pcall(player.create, "Bob")`. No variable and no function can have the name of a module imported in that file.
- **`export`**: before `function`, `type` and `extern`. A file `local` stays private: an exported function can read or modify it.
- **Exported methods**: a method written in the same file as its type works everywhere that type arrives. A method added to another type, like `string` or `{Player}`, needs its file to be imported. Two imported modules cannot add the same one.
- **Private type**: an exported function can receive or return a type that is not exported. The other file then uses its values, but cannot write its name.
- **Types with the same name**: two files can each have a type `Point`. They are two different types, even with the same fields.
- **Order**: the `local`s of an imported module are computed before those of the file that imports it.
- **`main`**: only the one in the file given to `azur` is run. `azur check` accepts a file without `main` if it has an `export`.
- **Keywords added**: `pcall`, `requires`, `ensures`, `import`, `export` and `as`. **Reserved name added**: `error`.

### Details of v0.4

- **Dictionaries**: `{[string]: int}`. A key is a `string` or an `int`. A value cannot be a `T?`.
- **Creating**: `local d: {[string]: int} = {}` or `{ bob = 3, ["Léa B"] = 5 }`. As in Lua, `bob = 3` has the string `"bob"` as key. The type must be written, or come from where the table goes.
- **Reading**: `d[k]` is a `T?`, `nil` if the key is absent. To use it, copy it into a variable and test that.
- **Modifying**: `d[k] = v` adds or replaces. `d[k] = nil` removes, and does nothing if the key is absent.
- **`#d`**: number of keys. In Lua, `#` cannot do this.
- **Iterating**: `for key, value in pairs(d) do`, in insertion order, and `for i, value in ipairs(t) do` for an array. The second variable is optional. `ipairs` rereads the length at each turn: adding an element at each turn never ends. Removing a key then putting it back during `pairs` is an addition, hence an error. `pairs` and `ipairs` exist only in a `for`.
- **Modifying during `pairs`**: replacing a value and removing a key are allowed. Adding a key raises error E0213.
- **`weak`**: before a field of type `T?`, where `T` is a struct: `weak parent: Node?`. The field does not keep the struct alive, and is `nil` as soon as it is freed. It is read and modified like any other field.
- **Limit of `weak`**: neither variable, nor array element, nor dictionary value. A table stored only in a `weak` field is freed immediately. An `any` table that contains itself is therefore never freed.
- **`any`**: contains an `int`, a `float`, a `bool`, a `string`, `nil`, or a table written where an `any` is expected: `local j: any = { name = "Bob", tags = { "a", "b" } }`. No struct, no typed array, no typed dictionary. `any?` is refused, because an `any` can already be `nil`.
- **Taking a value out of an `any`**: just put it where a type is expected, like `local n: int = x`, an argument or `if x then`. The check happens at run time: another type raises error E0214. For a `T?`, `nil` is accepted. `int` and `float` remain different.
- **Operators**: the other side gives the type, so `x + 1` expects an `int`. Between two `any`s, `+ - * /` and the order comparisons are refused at compile time. `==` compares an `any` to anything it can contain, and `1 == 1.0` is true as in Lua.
- **`type(x)`**: gives `"int"`, `"float"`, `"bool"`, `"string"`, `"table"` or `"nil"`.
- **`any` table**: its keys are `string`s or `int`s, mixed. `x.name` and `x["name"]` are the same thing, `nil` if the key is absent. Giving `nil` to a key removes it. `#x` counts the keys. `pairs(x)` gives everything, `ipairs(x)` goes from 1 to the first absent key.
- **`print` and `string`**: accept an `any`. A table gives the text `table`.
- **`{any}` and `{[string]: any}`**: allowed. In a dictionary, a `nil` value removes the key.
- **`azur fmt`**: replaces the file. It fixes the indentation (2 spaces per block), the spaces between words, and keeps at most one empty line in a row. It keeps the author's comments and line breaks: it neither cuts nor joins any line. The line endings stay those of the file: `\r\n` if its first line ends so, `\n` otherwise. Before v1.1, `\r\n` became `\n`. A badly written file is not modified. Imports are not read.
- **Keywords added**: `in` and `weak`.

### Details of v0.5

- **`+=`, `-=`, `*=`, `..=`**: `x += 1` means `x = x + 1`, for a variable, a field or an element. In `t[f()] += 1`, `f` is called only once. There is no `/=`, `//=` nor `%=`.
- **Strings with values**: `` `Bob has {hp} HP` ``, as in Luau. A value is any expression of type `int`, `float`, `bool`, `string` or `any`, written as `print` would do. The text fits on one line, and a value cannot contain another text between backquotes. `` \` `` and `\{` give a simple backquote and a simple brace.
- **`x or value`**: if `x` is a `T?`, gives `value` when `x` is `nil`, otherwise `x` as a `T`. `value` is only computed if needed. If `x` is an `any`, `value` gives the type of the result: `local name = data.name or "?"` is a `string`, and another type in `data.name` raises error E0214. As in Lua, an `any` that contains `false` also gives `value`. A `bool?` is refused on the left (E0184): test it.
- **`continue`**: goes to the next iteration of the nearest loop. Always last in its block, like `break`.
- **`azur fmt`**: rewrites `x = x + 1` as `x += 1`, unless the place contains a call or the change would lose a comment.
- **Functions as values**: the type `(int, string) -> bool` takes an `int` and a `string` and gives a `bool`. `() -> ()` takes and gives nothing. `((int) -> int)?` is a function or `nil`. Two functions are equal if they are the same object.
- **What gives a function**: the name of a function written in Azur, without parentheses (`square`, `player.create`), or an anonymous function `function(n: int): int return n * 2 end`. `print`, the other provided functions and the `extern` functions are not values: write a function around.
- **Types not written**: where a function is expected, an anonymous function can omit the types of its parameters and of its result: `apply(function(n) return n * 2 end, 5)`. Elsewhere, a parameter without a type is an error, and the first `return` gives the type of the result. After `local function f`, the types are always written.
- **`local function f(...) ... end`**: a function inside another, which can call itself. It cannot be replaced afterwards.
- **Captured variables**: an anonymous function uses the variables around it, as in Lua: if one of the two modifies a variable, the other sees it. Each turn of a loop has its own variables.
- **`nil` and captured variables**: a variable captured and modified somewhere can change at any call. Testing it proves nothing: copy it first, like a field.
- **Calls**: `f(x)`, `p.on_hit(5)` for a field, `handlers[1](5)`, `make()(5)`. `pcall(f, x)` accepts any function.
- **Provided without import**: the methods and functions of the table below, all in `runtime/prelude.azr`. An unused function is not put in the executable.
- **Limits**: a function does not go into an `any`, and is not printed. As for tables, a function stored in a table that it captures is never freed: capture a `weak` field instead, or set the field to `nil`. A file `local` can hold a function, but none can run while the file `local`s are computed.
- **Order of strings**: `<`, `<=`, `>` and `>=` compare two strings byte by byte. Uppercase letters without accents therefore come before lowercase ones, and accented letters after.
- **Escape added**: `\r`.
- **Keyword added**: `continue`.

| For | Provided |
| --- | --- |
| Any array | `t:sort(before)`, `t:find(v)`, `t:contains(v)`, `t:insert(i, v)`, `t:remove(i?)`, `t:filter(keep)`, `t:slice(i, j?)` (v1.4) |
| `{int}`, `{float}`, `{string}` | `t:sort()`, from the smallest to the largest |
| Any dictionary | `d:keys()`, in insertion order |
| `string` | `s:contains(x)`, `s:starts_with(x)`, `s:ends_with(x)`, `s:trim()`, `s:replace(old, new)`, `s:upper()`, `s:lower()`, `s:rep(n)`, `s:pad_left(length, fill?)`, `s:pad_right(length, fill?)` |
| `int` and `float` | `x:abs()`, `x:min(y)`, `x:max(y)` |
| `float` | `x:format(decimals)` |
| Others | `char(byte)`, `read_lines()`. A program cannot reuse these two names |

`sort` changes the array itself, and two equal elements keep their order. `find` and `contains` compare like `==`: two tables are equal if they are the same one. `insert` and `remove` stop the program outside of the array (error E0211). A program cannot give a method of this table to an array or a dictionary.

`import "std/..."` gives the rest. `std/` is reserved: it always designates the library, never a folder of the project (written `"./std/..."`), and cannot contain `..`. `pkg/` is reserved for packages.

| Import | Provided |
| --- | --- |
| `std/json` | `decode(text): any`, `encode(value: any): string` |
| `std/file` | `read(path): string`, `write(path, text)`, `append(path, text)`, `exists(path): bool`, `is_folder(path): bool`, `list(path): {string}`, `create_folder(path)`, `remove(path)` |
| `std/math` | `sqrt`, `pow`, `exp`, `log`, `log2`, `log10`, `sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `atan2`, `pi()`, `floor(x): int`, `ceil(x): int`, `round(x): int`, `random(first, last): int`, `random_float(): float`, `seed(n)` |
| `std/os` | `exit(code)`, `print_error(text)` |
| `std/terminal` | `read_key(seconds: float?): string?` |
| `std/time` | `now(): float`, `clock(): float`, `sleep(seconds)`, `format(seconds, pattern): string`, `format_utc(seconds, pattern): string` |

- **Failures**: they call `error`, with the reason: `cannot read "a.txt": No such file or directory`. `pcall` catches them.
- **JSON**: `null` becomes `nil`, so the key is absent, and an array that contains `null` keeps a hole: written again, it is an object. A number without point nor exponent is an `int`, or a `float` if it is too large. An empty table is written `[]`. More than 500 tables inside one another are refused, when reading and when writing.
- **Method of a written text** (v1.3): `"a,b":split(",")` and `` `{n}`:pad_left(3) ``, with or without parentheses around the text. A number or a table still needs them: `(-3):abs()`.
- **Alias** (v1.3): `type Formula = ({[string]: float}) -> float` gives another name to a type. Both names are the same type: nothing to convert, and a method of one is a method of the other. An alias can use types declared further down and other aliases, but not itself (E0189), unless a struct is in between: `type Trees = {Tree}` with `type Tree = { children: Trees }`. After `=`, `{ name: type }` declares a struct, everything else is an alias. `export type` works for both.
- **Enum** (v1.3): `enum Name = { Case, Case(name: type, ...) }`, at the top of a file, with `export` for the other files. A value is created by `Name.Case(value, ...)`, with all its values in order, or `Name.Case` if it carries none. It cannot be modified. A case can carry any type, even its own enum: `enum Expr = { Num(value: float), Add(left: Expr, right: Expr) }`. An enum can have methods and an alias, and be in a `T?`, an array, or the values of a dictionary, but not in an `any`. In a function, a variable with the name of the enum hides it.
- **`match`** (v1.3): `match value`, then cases `case Name(a, b) then block`, then perhaps `else block`, and a single `end`. Only for an enum: a `T?` is tested first (E0196). Each case is written at most once (E0194), with its name alone and one variable per value (E0192), `_` for those that are not used. Without `else`, all the cases must be there (E0195). The variables of a case exist until the next one; changing them does not change the value. `break`, `continue` and `return` work as in an `if`, and a `match` whose blocks all leave needs no `return` after it.
- **`case`** (v1.3): not a keyword. In a `match`, `case` followed by a name starts a case; everywhere else, it is an ordinary name.
- **`==` between enums** (v1.3): allowed if no case of the enum carries a value, otherwise refused (E0197), also through `find` and `contains`. Comparing with `nil` is always allowed.
- **Text of an enum** (v1.3): `print`, `string(x)` and `` `{x}` `` give `Circle(2.0)`, `Empty`, `Add(Num(1.0), Num(2.0))`. A string is between quotes, and a table or a function is written `...`. This text is only meant for reading: a quote or a line break in a string is written as it is. A value nested hundreds of thousands of times fills the stack (E0210).
- **`os.exit(code)`** (v1.3): stops the whole program at once, with this exit code, between 0 and 255. Neither `pcall` nor a coroutine catches it. What was printed stays visible. It counts as an exit from the function, like `error`: no `return` is needed after it.
- **`t:slice(i, j)`** (v1.4): a new array with the elements `i` to `j`, with the positions of `s:sub`: `j` is `-1` if missing, a negative number counts from the end, and it is never an out-of-bounds error. The tables inside are the same ones, not copies.
- **`os.print_error(text)`** (v1.4): writes a line on the error output, while `print` writes on the standard one. The user still sees it when the output goes to a file or to another program. What `print` wrote before comes first. It does not stop the program: `error` or `os.exit` do.
- **`terminal.read_key()`** (v1.3): waits for a key, without Enter and without showing it. Gives its character (`"a"`, `"é"`, `" "`), or its name: `enter`, `escape`, `backspace`, `tab`, `up`, `down`, `left`, `right`, `home`, `end`, `page_up`, `page_down`, `insert`, `delete`, `f1` to `f12`, `ctrl+a` to `ctrl+z`. In a terminal, Ctrl-H, Ctrl-I, Ctrl-J and Ctrl-M are the same as `backspace`, `tab` and `enter`, and on Linux Ctrl-Z suspends the program. Shift only changes the characters, Alt is ignored, and a key without a name is skipped. Ctrl-C stops the program as usual. The terminal only changes during the wait, and is put back before the program goes on or stops. If the input is not a terminal, its characters are given one by one, then `nil`. With a number of seconds, as in `read_key(0.05)`, it waits at most this time then gives `"timeout"`; `0.0` only looks if a key was already pressed. On Linux, the terminal then does not show the keys between two calls either, until the end of the program, a `read_line` or a `read_key()` without a limit. Without a terminal, the limit is ignored.
- **`random`**: good for a game, not for a secret.

### Details of v0.6

- **Commands**: `azur init`, `add`, `remove`, `install` and `update`, in the folder of the project. How to use them and how to create a package: `docs/packages.md`.
- **Import**: `import "pkg/colors" as colors` reads `pkg/colors/colors.azr`, in the folder of `azur.toml`: that of the main file, or the first one above it. `import "pkg/colors/names" as names` reads `names.azr` of the same package.
- **Address**: `user/repo` for GitHub, a git address (`https://`, `ssh://`, `git@`), a folder that starts with `./`, `../` or `/`. `@` and a version follow: three numbers (tag `v1.2.0` or `1.2.0`), a branch or a commit. Without a version, `azur add` takes the latest one.
- **`azur.toml`**: `format`, `name`, `version`, `azur` (oldest version that works), `c_libraries`, and the section `[dependencies]`. It is a small part of TOML: texts without `\`, lists on one line. An unknown setting is an error.
- **`format`**: number of the format of `azur.toml` and `azur.lock`. An older azur refuses a more recent format instead of misreading it.
- **Choice of versions**: the highest one asked for, if all are compatible: same first number, and same second number before 1.0.0. Otherwise, error E0914 says who asks for what. A version that nobody asks for is never chosen, except by `azur update`.
- **`azur.lock`**: name, address, version, commit and SHA-256 fingerprint of each package. Different files are refused, by `azur install` as by the compilation.
- **Dependency of a dependency**: visible in `pkg/` like the others. A package from git cannot depend on a folder of the computer.
- **Choice of the versions**: the highest version asked for by the packages kept. The order of the dependencies does not matter.
- **Safety**: nothing is run during the installation. An installation that fails changes nothing. No file is written outside of `pkg/`, `azur.toml` and `azur.lock`. A package can only import its own files, `std/` and `pkg/`, and must declare its C libraries.

### Details of v0.7

- **`c_pointer`**: address given by C, which Azur can only keep, compare with `==` and give back. Unlike `c_int` and `c_string`, it is a type like the others: in a local, a field... An `extern` function that returns a `c_pointer` gives a `c_pointer?`: `nil` is `NULL`. A `c_pointer?` parameter accepts `nil`. Nothing frees it: call the function planned for that by the library.
- **Function given to C**: `extern "c" function f(visit: (c_string, c_int) -> c_int)`. Seen from Azur, `visit` is a `(string?, int) -> int`: a string or an address that comes from C can be `nil`. C has no place for captured variables, so only a function of the file, or an anonymous one that uses no `local` of another function, is accepted. The file `local`s are allowed.
- **Error in such a function**: C receives 0 at each call until it returns, then the error goes on in Azur, up to the `pcall`. C must only call it in the main thread, and never after the end of `main`: the file `local`s no longer exist (`atexit`).
- **Missing arguments**: the last parameters of type `any` can be missing, like those of type `T?`.
- **Coroutines**: `import "std/coroutine" as coroutine`, then `create(f)`, `resume(co, value)`, `yield(value)` and `status(co)`, as in Lua. `f` takes no parameter and returns nothing: it captures what it needs. The values exchanged are `any`s. The type is `coroutine.Coroutine`.
- **`resume` returns the value given to `yield`**, or `nil` at the end. Unlike Lua, it does not return `ok` first: an error goes through it as through any call. To catch it: `pcall(coroutine.resume, co)`. The coroutine is then dead. The value of the first `resume` is ignored, because `f` takes no parameter.
- **Abandoned coroutine**: freed like any object, with everything its calls in progress hold. None of its code runs again.
- **Stack**: 4 MB per coroutine, that Linux only gives as it is used. An infinite recursion gives error E0210. Linux usually allows about 32,000 stacks at the same time; beyond that, error E0206. On Windows, the main stack is 8 MB, written in the program.
- **`std/http`**: `http.request(url, { method = "PUT", body = text, headers = h, timeout = 5.0 })`, where the table (`http.Options`) and each of its fields can be missing: `method` is then `"GET"`. `http.get(url, headers)` and `http.post(url, body, headers)` are short forms, where `headers` can be missing. They give an `http.Response`: `status`, `body` and `headers`, whose names are in lower case. A status like 404 is a response. Without a response, `error`: no network, or more than `timeout` seconds in all, 30 by default. Redirections are followed, 10 at most; after a 301, 302 or 303, a `POST` becomes a `GET`, as in browsers. `Authorization` and `Cookie` are not sent to another server, the other headers are. A body of more than 100 MB is an error.
- **`std/websocket`**: `websocket.connect(url, { headers = h, timeout = 5.0 })`, where the table (`websocket.Options`) and each of its fields can be missing, gives a `websocket.Socket`. `socket:send(text)`, `socket:receive(timeout)`, `socket:close(code)`, `socket:is_open()`, `socket:close_code()`. `receive` gives `nil` if nothing came in time, or if the connection is closed. Without a timeout, it waits as long as needed. The pings of the server get their answer during `receive`. A socket that nothing refers to is closed. A message of more than 100 MB closes the connection, with the code 1009. `close` accepts 1000, or 3000 to 4999, and waits one or two seconds at most for the other side.
- **libcurl**: only the programs that import one of these two need it. The certificates of `https://` and `wss://` are always checked.

### Details of v0.8

- **`make install`**: `azur` in `~/.local/bin`, its files in `~/.local/lib/azur`. `PREFIX` changes the folder. `azur` works from any folder.
- **`azur --version`** prints `azur 1.0.0`, **`azur --help`** the list of commands.
- **`editors/vscode`**: colors, and the errors of `azur check --json` when a file is opened or saved.

### Comparative test at v0.2

Five small programs are written in Azur, Python, JavaScript and Rust. Three measurements decide what comes next: speed, code length and the number of attempts by the AI before a correct program. If Azur wins on none, the project stops or changes its goal.

### Demo of v1: a Discord bot

The same bot is written in Azur, JavaScript and Python, with the same commands. The demo compares idle RAM, RAM under load, computation time per command and size to deploy.

The response time seen by the user will be close in the three languages, because the network dominates. The expected advantage of Azur is RAM and deployment as a single binary.

The connection to Discord goes through a C library: libcurl or Concord. A first bot limited to `/ping` serves as a trial from v0.4.

### Details of v1.0

- **`==` and `~=` between a `T?` and a `T`**: `nil` is different from every `T`. So `maybe == 5` is `false` if `maybe` is `nil`, and `maybe ~= 5` is `true`. Works for every `T`, in both directions. The comparison does not tell the compiler that `maybe` is not `nil`: only a test of `nil` does. Two `T?` cannot be compared together: replace the `nil` of one with `or`.
- **Redefining what Azur provides**: a file can write its own `function char(...)`, `function print(...)`, `function string.trim(...)` or `function {int}.sort(...)`, with the parameters and the result it wants. The function of the file wins everywhere in this file, and only there: the other files, and the functions of Azur, keep the one of Azur.
- **`export` and redefinition**: a redefined method cannot be exported (E0188), since it is only for its own file. Except `slice`: Azur only provides it since v1.4, so a program could already export its own. A redefined function can be, because the other files write the name of the module: `player.char(65)`.
- **Variables with the name of a function of Azur**: `local char = 1` and `function f(string: string)` are allowed. The variable hides the function until the end of its block, as in Lua: `char(65)` is then an error (E0175), unless the variable holds a function. The value is computed before: `local char = char(65)` calls the function of Azur. The types keep their names: `local int: int = 5`.
- **Reserved words**: `const`, `repeat` and `until` do nothing yet, and cannot be used (E0037): a future version can then give them a meaning without breaking programs. `match` and `enum` were reserved too, until v1.3. `match`, `enum` and `const` can name a field, `repeat` and `until` cannot, as in Lua. `goto` is an ordinary name.
- **Same key twice in JSON**: `json.encode` calls `error` if a table has the keys `7` and `"7"`, which are the same in JSON.
- **What cannot be redefined**: the types of Azur, `type(x)` and `pcall`, whose names are keywords, `pairs` and `ipairs` in a `for` (a variable with this name changes nothing there), and the methods that an imported file adds to a type (E0151).

## Evolution rules

- Before v1, everything could change, even if existing code broke.
- Since v1.0, what `docs/v1-freeze.md` lists is frozen. A change that breaks code requires a new major version. `azur fmt` converts the old code when possible.
- Each change updates together the compiler, a test and the guide for AIs.
- An addition is written in Azur if possible, otherwise in the runtime, and as a last resort in the syntax.

## Open questions

The specification assumes an answer to each of these points. They remain to be confirmed.

- [x] Memory: reference counting with `weak`, in v0.4.
- [x] Overflow of an `int`: stop with an error.
- [ ] Overflow of an `int` in `--release`. Proposal: `--release` keeps these checks, and a separate option `--unchecked` removes them. See the measurements in `docs/benchmarks.md`.
- [ ] Integers on Roblox: a Luau number is exact only up to 2^53. Limit `int` to this range in the transpiler?
- [x] Conversions between `int` and `float`: always explicit, frozen by v1.0.
- [x] Methods: `function Player.heal(self: Player, …)` is the only writing, frozen by v1.0.
- [x] Modules: `export` and `import … as …`, in v0.3.
- [x] Compiler messages: in English.

### Editors, in v1.2

`azur lsp` follows the Language Server Protocol, on the standard input and output. How to use it: `docs/editors.md`.

- **Requests**: `completion`, `hover`, `signatureHelp`, `definition`, `prepareRename`, `rename`, `formatting`, `onTypeFormatting` (v1.3: a line that starts with `case`, `else`, `elseif` or `end`). Another one gets the error -32601.
- **Errors**: those of `azur check`, with the same codes, and those that follow a syntax error if they can be trusted. The names and the types are not reported in a file with a syntax error: they could be false.
- **At most 100 errors** for each file: the first ones.
- **Imports**: a path to another computer or to a device of Windows is refused without opening it: the editor reads a downloaded project before anybody has looked at it.
- **Errors of an imported file**: shown on its `import`. The text open in the editor counts, not the one of the disk.
- **Broken files**: the server always answers. `bob.` alone on a line gives the fields and the methods of `bob`.
- **Methods**: also suggested after a dot, which becomes a colon.
- **Renaming**: a variable, a function, a method, a field, a type or the name of an import, in the project (the folder of `azur.toml`, otherwise the one of the file). Refused for what belongs to Azur, to a package or to a C library, if the result has a new error, and if a name then designates something else.
- **Documentation**: the lines `--` just above a declaration, and the comment that follows a field on its line.
- `azur build`, `run` and `check` do not change: they still stop at the first syntax error.

### Windows, in v1.1

The language is the same on both systems. What differs:

- **Version**: Windows 10 version 1903 or later, x86-64.
- **Texts**: paths, arguments, environment variables and the console are in UTF-8, as on Linux. `print` writes `\n`, never `\r\n`. `file.read` and `file.write` do not change the bytes.
- **Paths**: `/` and `\` both work. In an `import`, only `/`: the program must compile everywhere.
- **Programs**: a single `.exe`, which only needs the DLLs of Windows, with `std/http` too.
- **`extern`**: `"c"` is the C library of Windows (UCRT), and `"m"` works as on Linux. The other libraries given with azur are listed in `windows/libraries.txt`. Folders in `LIBRARY_PATH` are separated by `;`.
- **`azur run`**: Ctrl-C stops the program, then azur deletes its temporary files.
- **Certificates**: `std/http` uses those of Windows.
- **Messages of the system**: the same text for the usual errors. A few rare ones can differ.
- **`time.format`**: only the patterns of standard C (`%Y`, `%H`, `%z`...) work on both systems. `%s`, `%P` or `%k` exist on Linux only.
- **Packages**: a package cannot import a path of a disk, of another computer or of a device (`C:/x`, `//computer/x`, `con`): error E0181.
